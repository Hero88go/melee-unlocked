// Shared MU GX constants and texture snapshots, with the register interpreter
// compiled as one Metal library. No desktop shader binaries or subprocesses.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
static const char* mobileShader = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Vertex {
    packed_float3 pos, nrm;
    uchar4 color[2];
    packed_float2 uv[8];
    uchar matrix, tex[8], pad[3];
};
struct VS {
    float4 projection[4], depth, view, materials[4], lights[40], tex[24], matrices[64], normals[32], post[64];
};
struct Registers {
    uint components, channels, count, dual;
    uint light[4], tex[8], post[8];
    uint stages, test, destAlpha, flags;
    int4 colors[4], k[4];
    uint4 stage[16], swaps[4];
};
struct Out {
    float4 pos [[position]];
    float4 c0,c1;
    float3 t0,t1,t2,t3,t4,t5,t6,t7;
};
float3 transform(constant float4 *m,float4 p) {
    return float3(dot(m[0],p),dot(m[1],p),dot(m[2],p));
}
float4 channel(constant VS& c,uint flags,uint j,float4 color,float3 pos,float3 normal) {
    float4 mat=(flags&1)?color:c.materials[2+j];
    if(!(flags&2)) return mat/255;
    float4 light=(flags&64)?color:c.materials[j];
    uint mask=((flags>>2)&15)|((flags>>7)&240);
    for(uint i=0;i<8;i++) {
        if(!(mask&(1u<<i))) continue;
        constant float4 *l=c.lights+i*5;
        float3 delta=l[3].xyz-pos;
        float distance=max(length(delta),0.00001f);
        float3 dir=delta/distance;
        float attenuation=1;
        uint mode=(flags>>9)&3;
        if(mode==3) {
            float a=max(dot(dir,l[4].xyz),0.0f);
            float b=dot(l[2].xyz,float3(1,distance,distance*distance));
            attenuation=max(dot(l[1].xyz,float3(1,a,a*a)),0.0f)/max(0.00001f,b);
        }
        uint diffuse=(flags>>7)&3;
        float d=diffuse?dot(normal,dir):1;
        light+=l[0]*(attenuation*(diffuse==2?max(d,0.0f):d));
    }
    return saturate(light/255)*mat/255;
}
vertex Out muVertex(uint id [[vertex_id]],const device Vertex *vertices [[buffer(0)]],
                    constant VS& c [[buffer(1)]],constant Registers& r [[buffer(2)]]) {
    Vertex v=vertices[id];
    Out o;
    uint m=min(uint(v.matrix),61u), n=min(m&31u,29u);
    float4 p=float4(transform(c.matrices+m,float4(float3(v.pos),1)),1);
    o.pos=float4(dot(c.projection[0],p),dot(c.projection[1],p),dot(c.projection[2],p),dot(c.projection[3],p));
    o.pos.z=o.pos.w*c.depth.x-o.pos.z*c.depth.y;
    o.pos.xy*=sign(c.depth.zw*float2(-1,1)); o.pos.xy+=o.pos.w*c.depth.zw;
    if(o.pos.w==1) o.pos.xy=round(o.pos.xy*c.view.xy)*c.view.zw;
    float3 normal=transform(c.normals+n,float4(float3(v.nrm),0));
    normal/=max(length(normal),0.00001f);
    float4 colors[2];
    for(uint j=0;j<2;j++) {
        float4 color=(r.components&(8192u<<j))?float4(v.color[j]):float4(255);
        if(j<r.channels) {
            colors[j]=channel(c,r.light[j],j,color,p.xyz,normal);
            colors[j].a=channel(c,r.light[j+2],j,color,p.xyz,normal).a;
        } else colors[j]=color/255;
    }
    o.c0=colors[0]; o.c1=colors[1];
    float3 tex[8]={};
    for(uint i=0;i<r.count;i++) {
        uint t=r.tex[i], row=(t>>7)&31, kind=(t>>4)&7;
        float4 src=float4(0,0,1,1);
        if(row==0) src.xyz=float3(v.pos);
        else if(row==1) src.xyz=float3(v.nrm);
        else if(row>=5 && row<13) src.xy=float2(v.uv[row-5]);
        if(!(t&4)) src.z=1;
        if(kind>=2) tex[i]=float3(colors[kind&1].xy,1);
        else if(kind==1) tex[i]=src.xyz;
        else {
            tex[i]=(r.components&(2u<<i))?transform(c.matrices+min(uint(v.tex[i]),61u),src):transform(c.tex+3*i,src);
            if(!(t&2)) tex[i].z=1;
            if(r.dual) {
                uint idx=r.post[i]&63;
                if(r.post[i]&256) tex[i]/=max(length(tex[i]),0.00001f);
                float4 a=float4(tex[i],1);
                tex[i]=float3(dot(a,c.post[idx]),dot(a,c.post[(idx+1)&63]),dot(a,c.post[(idx+2)&63]));
            }
        }
    }
    o.t0=tex[0];o.t1=tex[1];o.t2=tex[2];o.t3=tex[3];
    o.t4=tex[4];o.t5=tex[5];o.t6=tex[6];o.t7=tex[7];
    return o;
}
bool testAlpha(uint op,uint a,uint b) {
    switch(op&7) {
        case 0:return false; case 1:return a<b; case 2:return a==b; case 3:return a<=b;
        case 4:return a>b; case 5:return a!=b; case 6:return a>=b; default:return true;
    }
}
float4 swizzleTev(float4 v,uint4 s) { return float4(v[s.x],v[s.y],v[s.z],v[s.w]); }
float4 constantColor(constant Registers& r,uint s) {
    if(s<8) return float4((8-s)*0.125f);
    if(s<12) return float4(0);
    float4 k=float4(r.k[s&3])/255;
    return s<16?k:float4(k[(s-16)>>2]);
}
float4 selectTev(uint c,uint a,thread const float4 *v,float4 tex,float4 ras,float4 k) {
    float4 x;
    if(c<12) { x=v[c>>1]; if(c&1) x=x.aaaa; }
    else x=c==12?float4(1):c==13?float4(128.0/255):c==14?k:float4(0);
    x.a=a<6?v[a].a:a==6?k.a:0;
    return x;
}
float4 combine(float4 a,float4 b,float4 c,float4 d,uint op) {
    uint bias=(op>>16)&3, scale=(op>>20)&3;
    bool sub=op&0x40000;
    float4 v;
    if(bias==3) {
        float3 weight=float3(1,scale>=1?256:0,scale>=2?65536:0);
        float x=dot(a.rgb,weight),y=dot(b.rgb,weight);
        if(scale==3) v=d+select(float4(0),c,sub?(a==b):(a>b));
        else v=d+((sub?x==y:x>y)?c:float4(0));
    } else {
        float offset=bias==1?0.5f:bias==2?-0.5f:0;
        v=(d+offset+(sub?-1.0f:1.0f)*mix(a,b,c))*(scale==3?0.5f:float(1u<<scale));
    }
    return (op&0x80000)?saturate(v):clamp(v,-4.0f,4.0f);
}
fragment float4 muPixel(Out in [[stage_in]],constant Registers& r [[buffer(0)]],
                        array<texture2d<float>,8> textures [[texture(0)]],
                        array<sampler,8> samplers [[sampler(0)]]) {
    float3 coords[8]={in.t0,in.t1,in.t2,in.t3,in.t4,in.t5,in.t6,in.t7};
    float4 v[6];
    for(uint i=0;i<4;i++) v[i]=float4(r.colors[i])/255;
    uint rgb=0,alpha=0;
    for(uint i=0;i<r.stages;i++) {
        uint4 stage=r.stage[i];
        uint cc=stage.x,ac=stage.y,order=stage.z,t=order&7;
        float3 stq=coords[(order>>3)&7];
        float4 tex=float4(1);
        if(order&64) tex=textures[t].sample(samplers[t],stq.xy/(stq.z==0?1:stq.z));
        uint channel=(order>>7)&7;
        float4 ras=channel==0?in.c0:channel==1?in.c1:float4(0);
        v[4]=swizzleTev(tex,r.swaps[(ac>>2)&3]);
        v[5]=swizzleTev(ras,r.swaps[ac&3]);
        float4 k=constantColor(r,stage.w&31); k.a=constantColor(r,stage.w>>5).a;
        float4 a=selectTev((cc>>12)&15,(ac>>13)&7,v,tex,ras,k);
        float4 b=selectTev((cc>>8)&15,(ac>>10)&7,v,tex,ras,k);
        float4 c=selectTev((cc>>4)&15,(ac>>7)&7,v,tex,ras,k);
        float4 d=selectTev(cc&15,(ac>>4)&7,v,tex,ras,k);
        rgb=(cc>>22)&3; alpha=(ac>>22)&3;
        v[rgb].rgb=combine(a,b,c,d,cc).rgb;
        v[alpha].a=combine(a,b,c,d,ac).a;
    }
    float4 result=saturate(float4(v[rgb].rgb,v[alpha].a));
    uint a=uint(round(result.a*255)),op=r.test;
    bool x=testAlpha(op>>16,a,op&255),y=testAlpha(op>>19,a,(op>>8)&255);
    uint logic=op>>22;
    if(!(logic==0?(x&&y):logic==1?(x||y):logic==2?x!=y:x==y)) discard_fragment();
    return result;
}
struct RectOut { float4 pos [[position]]; float2 st; };
vertex RectOut muQuad(uint index [[vertex_id]],constant float4 &rect [[buffer(0)]]) {
    float2 point=float2(index&1,index>>1);
    return { float4(point*float2(2,-2)+float2(-1,1),0,1), rect.xy+point*rect.zw };
}
fragment float4 muBlit(RectOut in [[stage_in]], texture2d<float> image [[texture(0)]],
                       constant uint &opaque [[buffer(0)]]) {
    constexpr sampler s(filter::linear,address::clamp_to_edge);
    float4 color=image.sample(s,in.st);
    if(opaque) color.a=1;
    return color;
}
)MSL";
