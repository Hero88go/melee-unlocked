#!/usr/bin/env python3
"""Static object writer for the MU arm64 game.

Input is the intermediate relocatable object from layout.ld, never a dynamic
library or disc. The Apple linker resolves every reference and signs the final
app as usual. No executable code is generated or loaded by the application.
"""
from pathlib import Path
from struct import pack,unpack_from,iter_unpack
import argparse

def align(n,a):
    return (n+a-1)&-a

def string(buf,at):
    return buf[at:buf.index(b'\0',at)].decode()

# Darwin names for the AAPCS64 imports that require the original Mac ABI adapters.
adapters = {x:'mu_linux_'+x for x in
            ('printf','fprintf','sprintf','snprintf','sscanf','vsprintf','vsnprintf')}
adapters.update({x:'mu_apple_'+x for x in ('sincosf','mkdir','readdir')})

# AArch64 ELF relocation -> Apple relocation, PC-relative, size in log2 bytes.
relocs = {257:(0,0,3), 282:(2,1,2), 283:(2,1,2), 275:(3,1,2),
          311:(5,1,2),312:(6,0,2)}
relocs.update({i:(4,0,2) for i in (277,278,284,285,286,299)})

class Section:
    def __init__(self,name,index,info,raw):
        self.index=index
        self.name=name
        self.size=info[5]
        self.align=max(7,info[8].bit_length()-1)
        self.buf=raw[info[4]:info[4]+info[5]] if info[1]!=8 else b''
        self.flags={'.text':0x80000400,'.bss':1}.get(name,0)
        self.segment='__TEXT' if name in ('.text','.rodata') else '__DATA'
        self.fixups=[]
        self.anchor='mu_native_'+name[1:]

def build(src,dest,target):
    raw=src.read_bytes()
    if raw[:6]!=b'\x7fELF\x02\x01' or unpack_from('<HH',raw,16)!=(1,183):
        raise ValueError('Expected an arm64 GNU relocatable object')
    table=unpack_from('<Q',raw,40)[0]
    stride,n,stridx=unpack_from('<HHH',raw,58)
    headers=[unpack_from('<IIQQQQIIQQ',raw,table+i*stride) for i in range(n)]
    def body(i):
        h=headers[i]
        return raw[h[4]:h[4]+h[5]]
    names=[string(body(stridx),s[0]) for s in headers]
    sections={}
    for name in ['.text','.rodata','.data','.init_array','.bss']:
        i=names.index(name)
        sections[i]=Section(name,len(sections)+1,headers[i],raw)
    for i,h in enumerate(headers):
        if h[2]&2 and h[5] and i not in sections:
            raise ValueError('Unexpected allocated section '+names[i])
    stab=names.index('.symtab')
    symbols=list(iter_unpack('<IBBHQQ',body(stab)))
    strings=body(headers[stab][6])
    # Symbols stay local except the host ABI and the section bounds.
    exports={'mu_game_entry','mu_ios_init_begin','mu_ios_init_end'}
    label={}
    public={}
    imports={}
    debug=[]
    for i,s in sections.items():
        public['_'+s.anchor]=(i,0)
        public['_'+s.anchor+'_end']=(i,s.size)
    for off,kind,other,idx,value,size in symbols:
        if idx not in sections: continue
        name=string(strings,off)
        if name in exports: public['_'+name]=(idx,value)
        if name and kind&15==2 and idx==names.index('.text'):
            debug.append((value,name))
    if '_mu_game_entry' not in public: raise ValueError('Game entry missing')
    for i,h in enumerate(headers):
        if h[1]!=4: continue
        section=sections[h[7]]
        for pos,info,add in iter_unpack('<QQq',body(i)):
            typ=info&0xffffffff
            reloc,pcrel,width=relocs[typ]
            off,kind,other,idx,value,size=symbols[info>>32]
            if pos+(1<<width)>section.size: raise ValueError('Relocation outside section')
            if idx==0:
                name=string(strings,off)
                if add or not name: raise ValueError('Unsupported external reference')
                # Missing weak event hooks in the original build are null pointer slots.
                if kind>>4==2 and typ==257 and section.buf[pos:pos+8]==bytes(8):
                    continue
                key='_'+adapters.get(name,name)
                imports[key]=kind>>4==2
            else:
                at=value+add
                if not 0<=at<=sections[idx].size:
                    raise ValueError((section.name,pos,idx,at))
                key=(idx,at)
                if key not in label: label[key]='mu%d_%x'%key
            section.fixups.append((pos,key,reloc,pcrel,width))

    hdrsize=32
    segsize=72+80*len(sections)
    cmds=segsize+24+24+80
    offset=align(hdrsize+cmds,128)
    code=bytearray()
    vm=0
    for s in sections.values():
        vm=align(vm,1<<s.align)
        s.vm=vm
        s.file=offset+vm if s.buf else 0
        if s.buf:
            code.extend(b'\0'*(vm-len(code)))
            code.extend(s.buf)
        vm+=s.size
    labels=bytearray(b' \0')
    nlist=bytearray()
    sym={}
    def symbol(key,name,flags,where=None,desc=0):
        sym[key]=len(nlist)//16
        sec=sections[where[0]] if where else None
        nlist.extend(pack('<IBBHQ',len(labels),flags,sec.index if sec else 0,
                          desc,sec.vm+where[1] if sec else 0))
        labels.extend(name.encode()+b'\0')
    for key,name in sorted(label.items()): symbol(key,name,0xe,key)
    for name,where in sorted(public.items()): symbol(name,name,0xf,where)
    for name,weak in sorted(imports.items()): symbol(name,name,1,desc=0x40 if weak else 0)
    labels.extend(b'\0'*(-len(labels)%8))
    fixups=bytearray()
    secdata=bytearray()
    for s in sections.values():
        reloff=offset+len(code)+len(fixups) if s.fixups else 0
        for pos,key,reloc,pcrel,width in sorted(s.fixups,reverse=True):
            bits=sym[key]|pcrel<<24|width<<25|1<<27|reloc<<28
            fixups.extend(pack('<II',pos,bits))
        secdata.extend(pack('<16s16sQQIIIIIIII',('__mu_'+s.name[1:]).encode(),
                            s.segment.encode(),s.vm,s.size,s.file,s.align,reloff,len(s.fixups),s.flags,0,0,0))
    header=pack('<8I',0xfeedfacf,0x100000c,0,1,4,cmds,0,0)
    segment=pack('<II16sQQQQIIII',0x19,segsize,b'',0,vm,offset,len(code),7,7,len(sections),0)
    platform={'macos':(1,15),'ios':(2,16),'simulator':(7,16)}[target]
    version=pack('<6I',0x32,24,platform[0],platform[1]<<16,0,0)
    start=align(offset+len(code)+len(fixups),8)
    stab=pack('<6I',2,24,start,len(sym),start+len(nlist),len(labels))
    dstab=pack('<20I',11,80,0,len(label),len(label),len(public),len(label)+len(public),len(imports),*([0]*12))
    obj=header+segment+secdata+version+stab+dstab
    dest.write_bytes((obj.ljust(offset,b'\0')+code+fixups).ljust(start,b'\0')+nlist+labels)
    dest.with_suffix('.map').write_text(''.join('%08x %s\n'%x for x in sorted(debug)))
    print(dest, 'bytes',dest.stat().st_size,'references',len(fixups)//8,'imports',len(imports))

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('source',type=Path)
    parser.add_argument('dest',type=Path)
    parser.add_argument('target',choices=['macos','ios','simulator'])
    args=parser.parse_args()
    build(args.source,args.dest,args.target)
