#!/usr/bin/env python3
"""Compile the source selection of an existing MU Mac arm64 build for the static iPhone host."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import shlex
import subprocess
import sys

here = Path(__file__).resolve().parent
root = here.parents[2]
out = root/'build-ios/native'
sys.path.insert(0, str(root/'tools'))
import snapshot_audio_ranges

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('mac',type=Path,help='MU Mac source tree with build-mac-arm64-game')
    parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--gcc',type=Path)
    parser.add_argument('--force',action='store_true')
    args = parser.parse_args()
    mac = args.mac.resolve()
    b = mac/'build-mac-arm64-game'
    gcc = args.gcc or mac.parent/'melee-unlocked/build-mac-deps/gcc/aarch64-unknown-linux-gnu/bin/aarch64-linux-gnu-gcc'
    prefix = str(gcc)[:-3]
    for required in (gcc,b/'build.ninja',b/'console-lp64'):
        if not required.exists():
            raise SystemExit('Missing Mac native input ' + str(required))
    out.mkdir(parents=True,exist_ok=True)
    lines = (b/'build.ninja').read_text().splitlines()
    link = next(s for s in lines if s.startswith('build melee_game.so:'))
    objects = link.split(' |')[0].split()[3:]
    recipes = {}
    for i,line in enumerate(lines):
        if not line.startswith('build CMakeFiles/melee_game.dir/') or ': C_COMPILER' not in line:
            continue
        target = line.split(':')[0][6:]
        source = line.split(' ||')[0].split('unscanned_ ')[1].replace('$ ',' ')
        def local(s):
            return s if str(b) in s else s.replace(str(mac),str(root))
        flags = []
        for row in lines[i+1:i+5]:
            if row.startswith(('  DEFINES =','  INCLUDES =','  FLAGS =')):
                flags.extend(local(x) for x in shlex.split(row.split(' = ',1)[1].replace('$ ','\\ ')) if x != '-g')
        recipes[target] = (Path(local(source)),flags)
    if len(recipes)<1000: raise SystemExit('Incomplete native source manifest')
    headers = max(p.stat().st_mtime for folder in ['sourceport/game/include','port/runtime/abi'] for p in (root/folder).glob('*.h'))
    def compile_one(target):
        if target not in recipes:
            # Mac build generates its special SDK maths and event objects separately.
            obj = b/target
            if not obj.is_file() or not target.startswith(('tmce_','CMakeFiles/sdk_math.dir/')):
                raise ValueError('Unrecognised native object ' + target)
            return obj
        source,flags = recipes[target]
        obj = out/target
        obj.parent.mkdir(exist_ok=True,parents=True)
        if not args.force and obj.exists() and obj.stat().st_mtime >= max(headers,source.stat().st_mtime,Path(__file__).stat().st_mtime,(b/'build.ninja').stat().st_mtime):
            return obj
        tmp = obj.with_suffix('.tmp')
        subprocess.run([gcc,*flags,'-I'+str(mac/'sourceport/game/axnative'),'-DMU_IOS=1','-ffixed-x18','-fno-unwind-tables','-fno-asynchronous-unwind-tables',
                        '-c',source,'-o',tmp],check=True,cwd=root)
        os.replace(tmp,obj)
        return obj
    compiled=[]
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for i,obj in enumerate(pool.map(compile_one,objects)):
            compiled.append(obj)
            if i%200==0: print(i,'of',len(objects),flush=True)
    libgcc = subprocess.check_output([gcc,'-print-libgcc-file-name'],text=True).strip()
    linkmap=out/'guest.ldmap'
    guest=out/'guest.o.tmp'
    subprocess.run([prefix+'ld','-r','-T',here/'layout.ld','-Map',linkmap,'-o',guest,*compiled,libgcc],check=True)
    # This relocatable object has a separate zero-based address for each
    # section. Retain the section together with each Mac snapshot exclusion.
    with linkmap.open() as source:
        ranges=list(snapshot_audio_ranges.audio_ranges(source,0))
    missing=set(snapshot_audio_ranges.FILES)-{r[3] for r in ranges}
    if missing:
        raise SystemExit('Missing sound rollback exclusions: '+', '.join(sorted(missing)))
    header=out/'ios_sound_ranges.h'
    header.write_text(''.join(f'{{{str(section=="bss").lower()}, {offset}, {size}}}, // {name}\n'
                              for offset,size,section,name in ranges))
    os.replace(guest,out/'guest.o')
    print('Sound snapshot exclusions:',len(ranges),'ranges,',sum(r[1] for r in ranges),'bytes')
    print('Built',len(objects),'objects in',out/'guest.o')

if __name__ == '__main__':
    main()
