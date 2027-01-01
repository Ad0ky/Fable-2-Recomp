#!/usr/bin/env python3
"""fable2-nx (2027-01-01): the native texture decoder (app/src/fable2/hotfunc/textures/HuffmanBlocks.h) against the game's own instructions.

  python tools/tests/texture_decoder_test.py [first seed] [last seed]      # needs app/generated, out/renut_image.bin and a C++20 g++ or clang++

The original's PowerPC instructions are taken from the comments of this machine's generated code (nothing of the game is in this file), run in a
small interpreter on random streams (sizes, trees with short and long codes, all modes), and every byte of the picture and around it is compared
with the block loops', with the tables and without."""
import ctypes
import glob
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GEN = os.environ.get('FABLE2_GEN', os.path.join(ROOT, 'app', 'generated'))
FUNCTIONS = ['82B8BA00', '82B8BA70', '82B8F7B8', '82B8F860', '82B8F9F8', '82B8BC08', '82B8D010', '82B8C1C8', '82B8BB60']


def listing():
    found = {}
    for path in glob.glob(os.path.join(GEN, 'renut_recomp.*.cpp')):
        text = open(path, encoding='utf-8', errors='replace').read()
        for f in FUNCTIONS:
            m = re.search(r'^DEFINE_REX_FUNC\(\w*' + f + r'\) \{$(.*?)^\}', text, re.S | re.M)
            if m:
                found[f] = ['@ ' + f] + [l.strip()[3:] if '//' in l else l for l in m[1].split('\n')
                                        if re.match(r'\t// |loc_', l)]
    missing = [f for f in FUNCTIONS if f not in found]
    if missing:
        sys.exit('not in %s: %s' % (GEN, ', '.join(missing)))
    return [l for f in FUNCTIONS for l in found[f]]


M32=0xffffffff; M64=(1<<64)-1
def sx(v,b): v&=(1<<b)-1; return v-(1<<b) if v>>(b-1) else v
def rotl32(v,n): v&=M32; n&=31; return ((v<<n)|(v>>(32-n)))&M32
def mask(mb,me):
    m=0;i=mb
    while True:
        m|=1<<(31-i)
        if i==me: break
        i=(i+1)&31
    return m
class CPU:
    def __init__(s,listing,mem):
        s.F={};cur=None
        for l in listing:
            l=l.strip()
            if not l: continue
            if l[0]=='@': cur=int(l[2:],16); s.F[cur]=([],{}); continue
            c,L=s.F[cur]
            if l.startswith('loc_'): L[int(l[4:12],16)]=len(c); continue
            p=l.split(None,1); op=p[0]; a=[]
            for x in (p[1].split(',') if len(p)>1 else []):
                m=re.match(r'(-?\d+)\((r\d+)\)$',x)
                if m: a+= [int(m[1]),int(m[2][1:])]
                elif re.match(r'r\d+$',x): a.append(int(x[1:]))
                elif x.startswith('0x'): a.append(int(x,16))
                elif x.startswith('cr'): a.append(x)
                else: a.append(int(x))
            c.append((op,a,l))
        s.m=mem; s.r=[0]*32; s.cr={f'cr{i}':0 for i in range(8)}; s.ctr=0; s.n=0
    def ld(s,a,n): a&=0xffffff; return int.from_bytes(s.m[a:a+n],'big')
    def st(s,a,v,n): a&=0xffffff; s.m[a:a+n]=(v&((1<<8*n)-1)).to_bytes(n,'big')
    def call(s,f):
        r=s.r; saved=r[14:32]; sp=r[1]; c,L=s.F[f]; pc=0
        def done(): r[14:32]=saved; r[1]=sp
        def cmp(x,y): return -1 if x<y else 1 if x>y else 0
        while True:
            if pc>=len(c): raise Exception('end %x'%f)
            op,a,l=c[pc]; pc+=1; s.n+=1
            if op=='lwz': r[a[0]]=s.ld(((r[a[2]] if a[2] else 0)+a[1])&M32,4)
            elif op=='lbz': r[a[0]]=s.ld((r[a[2]]+a[1])&M32,1)
            elif op=='lhz': r[a[0]]=s.ld((r[a[2]]+a[1])&M32,2)
            elif op=='ld': r[a[0]]=s.ld((r[a[2]]+a[1])&M32,8)
            elif op in('stw','stb','sth','std'): s.st((r[a[2]]+a[1])&M32,r[a[0]],{'stw':4,'stb':1,'sth':2,'std':8}[op])
            elif op=='stwu': ea=(r[a[2]]+a[1])&M32; s.st(ea,r[a[0]],4); r[a[2]]=ea
            elif op in('lwzx','lbzx','lhzx'): r[a[0]]=s.ld((((r[a[1]] if a[1] else 0))+r[a[2]])&M32,{'lwzx':4,'lbzx':1,'lhzx':2}[op])
            elif op in('stwx','stbx','sthx'): s.st((r[a[1]]+r[a[2]])&M32,r[a[0]],{'stwx':4,'stbx':1,'sthx':2}[op])
            elif op=='li': r[a[0]]=a[1]&M64
            elif op=='lis': r[a[0]]=(a[1]<<16)&M64
            elif op=='addi': r[a[0]]=(r[a[1]]+a[2])&M64
            elif op in('addic','addic.'): 
                r[a[0]]=(r[a[1]]+a[2])&M64
                if op[-1]=='.': s.cr['cr0']=cmp(sx(r[a[0]],32),0)
            elif op in('add','add.'):
                r[a[0]]=(r[a[1]]+r[a[2]])&M64
                if op[-1]=='.': s.cr['cr0']=cmp(sx(r[a[0]],32),0)
            elif op in('subf','subf.'):
                r[a[0]]=(r[a[2]]-r[a[1]])&M64
                if op[-1]=='.': s.cr['cr0']=cmp(sx(r[a[0]],32),0)
            elif op=='subfic': r[a[0]]=(a[2]-r[a[1]])&M64
            elif op=='mullw': r[a[0]]=(sx(r[a[1]],32)*sx(r[a[2]],32))&M64
            elif op in('divw','divw.'):
                x,y=sx(r[a[1]],32),sx(r[a[2]],32); q=abs(x)//abs(y) if y else 0; q=-q if (x<0)!=(y<0) else q
                r[a[0]]=q&M32
                if op[-1]=='.': s.cr['cr0']=cmp(q,0)
            elif op=='mr': r[a[0]]=r[a[1]]
            elif op=='or': r[a[0]]=r[a[1]]|r[a[2]]
            elif op=='and': r[a[0]]=r[a[1]]&r[a[2]]
            elif op=='clrlwi': r[a[0]]=r[a[1]]&mask(a[2],31)
            elif op=='rotlwi': r[a[0]]=rotl32(r[a[1]],a[2])
            elif op=='rlwinm': r[a[0]]=rotl32(r[a[1]],a[2])&mask(a[3],a[4])
            elif op=='rlwimi': k=mask(a[3],a[4]); r[a[0]]=(rotl32(r[a[1]],a[2])&k)|(r[a[0]]&(M64^k))
            elif op=='slw': n=r[a[2]]&63; r[a[0]]=(r[a[1]]<<n)&M32 if n<32 else 0
            elif op=='srw': n=r[a[2]]&63; r[a[0]]=(r[a[1]]&M32)>>n if n<32 else 0
            elif op in('srawi','srawi.'):
                r[a[0]]=(sx(r[a[1]],32)>>a[2])&M64
                if op[-1]=='.': s.cr['cr0']=cmp(sx(r[a[0]],32),0)
            elif op=='cmpwi': s.cr[a[0]]=cmp(sx(r[a[1]],32),a[2])
            elif op=='cmpw': s.cr[a[0]]=cmp(sx(r[a[1]],32),sx(r[a[2]],32))
            elif op=='cmplwi': s.cr[a[0]]=cmp(r[a[1]]&M32,a[2])
            elif op=='cmplw': s.cr[a[0]]=cmp(r[a[1]]&M32,r[a[2]]&M32)
            elif op in('beq','bne','blt','bgt','ble','bge'):
                x=s.cr[a[0]] if len(a)==2 else s.cr['cr0']
                if {'beq':x==0,'bne':x!=0,'blt':x<0,'bgt':x>0,'ble':x<=0,'bge':x>=0}[op]: pc=L[a[-1]]
            elif op=='b':
                if a[0] in L: pc=L[a[0]]
                else: assert 0x82ca2bb0<=a[0]<0x82ca2d00,l; done(); return
            elif op=='bl':
                if 0x82ca2bb0<=a[0]<0x82ca2d00: pass
                elif a[0]==0x82b8bea0: pass
                else: s.call(a[0])
            elif op=='blr': done(); return
            elif op=='mtctr': s.ctr=r[a[0]]&M32
            elif op=='bdnz':
                s.ctr=(s.ctr-1)&M32
                if s.ctr: pc=L[a[0]]
            elif op=='bctr': pc=L[s.ctr]
            elif op in('mflr','mtlr'): pass
            else: raise Exception(l)


HARNESS = r'''
#include "HuffmanBlocks.h"
using namespace fable2::textures;
static uint8_t* M; static uint8_t* P(uint32_t a){return M+(a&0xffffff);}
static Tree TreeAt(uint32_t t){return {P(Load32(P(t+20))),P(Load32(P(t+4))),Load16(P(t+32))};}
template<class T> static void Col(uint32_t src,uint32_t out,int w,int h,int bl,int pi,T&a,T&b,T&c){
  ColourBlocks(Bits(P(src),32+8*(256+62+122)),a,b,c,P(0x83316898),P(0x833162e0),P(out),w>>2,h>>2,bl,pi,[](int){});}
template<class T> static void Al(uint32_t src,uint32_t out,int mode,int w,int h,int bl,int pi,bool f,T&a,T&b,T&c,T&d){
  AlphaBlocks(Bits(P(src),44+8*(64+32+64+32)),f,a,b,c,d,AlphaTables{P(0x83491f70),P(0x83491f10),P(0x83491e10)},P(out),mode,w>>2,h>>2,bl,pi,[](int){});}
extern "C" void colour(uint8_t*m,int table,uint32_t src,uint32_t out,int bl,int pi,uint32_t ti,uint32_t td,uint32_t tt){
  M=m; int w=Load16(P(src)+2),h=Load16(P(src)); 
  Tree a=TreeAt(tt),b=TreeAt(td),c=TreeAt(ti);
  if(table){static Table x,y,z;x.Make(a);y.Make(b);z.Make(c);Col(src,out,w,h,bl,pi,x,y,z);} else Col(src,out,w,h,bl,pi,a,b,c);}
extern "C" void alpha(uint8_t*m,int table,uint32_t src,uint32_t out,int mode,int w,int h,int bl,int pi,uint32_t tr){
  M=m; bool f=(Load32(P(src)+4)&15)==1; Tree a=TreeAt(tr),b=TreeAt(0x834be188),c=TreeAt(0x834be1ac),d=TreeAt(0x834be1d0);
  if(table){static Table x,y,z,u;x.Make(a);y.Make(b);z.Make(c);u.Make(d);Al(src,out,mode,w,h,bl,pi,f,x,y,z,u);} else Al(src,out,mode,w,h,bl,pi,f,a,b,c,d);}
'''


def put(m,a,v,n=4): a&=0xffffff; m[a:a+n]=v.to_bytes(n,'big')
SRC,OUT,Q,VEC=0x80a00000,0x80c00000,0x80b00000,0x80900000
def tree(m,t,n,at):
    put(m,t+4,at); put(m,t+8,at+n*16); put(m,t+12,at+n*16)
    na=at+0x1800; put(m,t+20,na); put(m,t+24,na); put(m,t+28,na+12*1024)
def run(seed):
    R=random.Random(seed); m=bytearray(1<<24); m[0x316000:0x317000]=T
    for i in range(16): m[0x491f70+i]=(i*255+7)//15
    for i in range(64): m[0x491f10+i]=(i*255+31)//63
    for i in range(256): m[0x491e10+i]=min(15,(i*15+127)//255)
    m[0xa00000:0xa10000]=R.randbytes(0x10000); m[0xbf8000:0xc60000]=R.randbytes(0x68000)
    put(m,Q+4,Q+64); put(m,Q+8,Q+64); put(m,Q+12,Q+64+4096)
    w=R.choice([4,8,16,32,64]);h=R.choice([4,8,16,32]); skew=R.random()
    s=SRC&0xffffff
    for at,l in((0xb8d5e8,'82b8d5f8 82b8d650 82b8d6a8 82b8d724'),(0xb8d9e0,'82b8da00 82b8da08 82b8da10 82b8da24 82b8da40 82b8da5c 82b8da78 82b8da94'),(0xb8ddfc,'82b8de1c 82b8de24 82b8de2c 82b8de40 82b8de60 82b8de80 82b8dea0 82b8dec0')):
        for i,x in enumerate(l.split()): put(m,at+4*i,int(x,16))
    c=CPU(LISTING,m); r=c.r; r[1]=0x80700000; r[4]=OUT
    for k in range(3): pass
    def freqs(n,pos):   # bytes of frequencies: some trees skewed, for long codes
        for k in range(n):
            f=(R.randrange(16)|R.randrange(13)<<4) if R.random()<skew else R.choice([1,2,0x10,0x11])
            b=pos+8*k; assert b%4==0
            v=int.from_bytes(m[s+(b>>5)*4:s+(b>>5)*4+4],'big'); sh=b&31
            big=int.from_bytes(m[s+(b>>5)*4+4:s+(b>>5)*4+8],'big'); q=v|big<<32; q=(q&~(255<<sh))|f<<sh
            put(m,s+(b>>5)*4,q&0xffffffff); put(m,s+(b>>5)*4+4,q>>32)
    if seed&1:
        ti,td,tt=VEC,VEC+64,VEC+128
        tree(m,ti,256,VEC+0x10000); tree(m,td,122,VEC+0x20000); tree(m,tt,62,VEC+0x30000)
        put(m,SRC,(h<<16)|w); freqs(440,32)
        pitch=w//4*8+R.choice([0,8,64]); r[3]=SRC;r[7]=8;r[8]=pitch;r[9]=ti;r[10]=td
        put(m,r[1]+84,tt); put(m,r[1]+92,Q)
        pre=m[0xbf0000:0xc60000]; c.call(0x82b8c1c8); what=('colour',w,h,pitch)
        f=lambda b,t: lib.colour(b,t,SRC,OUT,8,pitch,ti,td,tt)
    else:
        mode=R.choice([1,2,3]); tr=VEC
        for a,n,k in((0x834be188,64,1),(0x834be1ac,32,2),(0x834be1d0,64,3),(tr,32,4)): tree(m,a,n,VEC+0x10000*k)
        put(m,SRC,(h<<16)|w); v=int.from_bytes(m[s+4:s+8],'big'); v=(v&~15)|R.choice([1,1,2]); put(m,s+4,v)
        freqs(192,44)
        bl=R.choice([1,4]) if mode==3 else R.choice([8,16]); pitch=(w*bl if mode==3 else w//4*bl)+R.choice([0,16,64])
        r[3]=SRC;r[5]=mode;r[6]=w;r[7]=h;r[8]=bl;r[9]=pitch; put(m,r[1]+84,0)
        put(m,r[1]+100,tr); put(m,r[1]+108,Q)
        pre=m[0xbf0000:0xc60000]; c.call(0x82b8d010); what=('alpha',mode,w,h,bl,pitch)
        f=lambda b,t: lib.alpha(b,t,SRC,OUT,mode,w,h,bl,pitch,tr)
    good=m[0xbf0000:0xc60000]
    for t in(0,1):
        b=bytearray(m); b[0xbf0000:0xc60000]=pre; buf=(ctypes.c_char*len(b)).from_buffer(b); f(buf,t)
        got=b[0xbf0000:0xc60000]
        if got!=good:
            bad=[i for i in range(len(got)) if got[i]!=good[i]]; print('DIFF',seed,what,'table',t,len(bad),hex(bad[0]+0xbf0000)); return False
    ch=sum(x!=y for x,y in zip(pre,good)); return what,c.n,ch

def main():
    global LISTING, T, lib
    LISTING = listing()
    T = open(os.path.join(ROOT, 'out', 'renut_image.bin'), 'rb').read()[0x1316000:0x1317000]
    with tempfile.TemporaryDirectory() as d:
        src, so = os.path.join(d, 'h.cpp'), os.path.join(d, 'h.so')
        open(src, 'w').write(HARNESS)
        subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++20', '-O2', '-shared', '-fPIC', '-I',
                        os.path.join(ROOT, 'app', 'src', 'fable2', 'hotfunc', 'textures'), src, '-o', so], check=True)
        lib = ctypes.CDLL(so)
        first, last = (int(sys.argv[1]), int(sys.argv[2])) if len(sys.argv) > 2 else (0, 40)
        bad = [s for s in range(first, last) if not run(s)]
    print('texture_decoder_test: %d streams, %d different' % (last - first, len(bad)))
    sys.exit(bool(bad))


if __name__ == '__main__':
    main()
