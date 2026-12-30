"""fn_lines.py RUN ELF FROM-TO THREAD SYM_START SYM_SIZE COMMIT OUT.md [OBJ SECTION]: one function's samples of a console run (rex_profile.log with stacks) by its own
source lines, inlined code counted at the line that calls it, with the instructions the samples stand on. SYM_START, SYM_SIZE: hex, from nm -S of the ELF. COMMIT: the
source the build was made from. A Switch build has no line numbers: compile the one file again with the same flags and -g1, check that the function has the same size,
and give that object and the function's section (readelf -SW). (banjo-nx, 2026-12-30)"""
import re,sys,subprocess as sp,collections
run,elf,span,thr,st,sz,commit,out=sys.argv[1:9]; obj,sec=(sys.argv[9:11]+[None,None])[:2]   # (OBJ SECTION: the same function compiled with lines, at offset 0 of its section)
a0,a1=map(float,span.split('-')); st=int(st,16); sz=int(sz,16); B='C:/devkitPro/devkitA64/bin/aarch64-none-elf-'
t=0.0; pcs=collections.Counter(); frames=cpu=0.0; alln=0
for rep in re.split(r'(?m)^(?===== )',open(run+'/rex_profile.log',encoding='utf-8',errors='replace').read())[1:]:
    m=re.match(r'==== ([\d.]+) s .*?game ([\d.]+) fps',rep); s,f=float(m[1]),float(m[2]); a,t=t,t+s
    if a<a0 or t>a1: continue
    frames+=s*f
    for b in re.split(r'(?m)^(?=-- thread )',rep)[1:]:
        m=re.match(r'-- thread (\d+) "([^"]*)": CPU ([\d.]+)%',b)
        if not m or not m[2].startswith(thr): continue
        cpu+=s*float(m[3])/100
        for off,n in re.findall(r'(?m)^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)',b):
            alln+=int(n); o=int(off,16)
            if st<=o<st+sz: pcs[o]+=int(n)
ms=1000*cpu/frames/alln; n=sum(pcs.values())
r=sp.run([B+'addr2line.exe','-e',obj or elf,*(['-j',sec] if sec else []),'-f','-C','-i','-a'],input='\n'.join(hex(x-(st if obj else 0)) for x in pcs),capture_output=True,text=True).stdout.split('\n')
fr={}; cur=None; i=0
while i<len(r):
    if re.match(r'^0x[0-9a-f]+$',r[i].strip()): cur=int(r[i],16)+(st if obj else 0); fr[cur]=[]; i+=1; continue
    if i+1<len(r) and cur is not None and r[i]: fr[cur].append((r[i].strip(),r[i+1].strip()))
    i+=2
dis={}
for l in sp.run([B+'objdump.exe','-d','--no-show-raw-insn',f'--start-address={st}',f'--stop-address={st+sz}',elf],capture_output=True,text=True).stdout.split('\n'):
    m=re.match(r'\s*([0-9a-f]+):\s+(\S+)\s*(.*)',l)
    if m: dis[int(m[1],16)]=m[2]
src={}
def text(path,line):
    p=re.search(r'(app/.*)$',path.replace('\\','/')); p=p[1] if p else None
    if not p: return ''
    if p not in src: src[p]=sp.run(['git','show',f'{commit}:{p}'],capture_output=True,text=True,encoding='utf-8',errors='replace').stdout.split('\n')
    return src[p][line-1].strip()[:150] if 0<line<=len(src[p]) else ''
L=collections.defaultdict(lambda:[0,collections.Counter(),collections.Counter()])
for pc,c in pcs.items():
    f=fr.get(pc) or [('?','?:0')]; o=f[-1]; m=re.match(r'(.*):(\d+)',o[1]); path,line=(m[1],int(m[2])) if m else ('?',0)
    e=L[(path,line)]; e[0]+=c; e[1][re.sub(r'\(.*','',f[0][0]).split('::')[-1]]+=c; prev=dis.get(pc-4,'?'); e[2][dis.get(pc,'?')]+=c
W=[f'samples in the function {n}, {n*ms:.2f} ms a frame; a sample stands on the instruction that waits to retire or the one behind a slow load','', '| line | ms | innermost | standing on | source |','|---|---|---|---|---|']
run_=0
for (p,l),e in sorted(L.items(),key=lambda x:x[0][1]):
    if e[0]*ms<0.03: continue
    W.append(f"| {l} | {e[0]*ms:.2f} | {', '.join(k for k,_ in e[1].most_common(2))} | {', '.join(f'{k} {v}' for k,v in e[2].most_common(3))} | `{text(p,l)}` |")
W+=['','By blocks of 50 lines:','','| lines | ms |','|---|---|']; bl=collections.Counter()
for (p,l),e in L.items(): bl[l//50*50]+=e[0]
W+=[f'| {k}-{k+49} | {v*ms:.2f} |' for k,v in sorted(bl.items()) if v*ms>=0.05]
k=collections.Counter()
for pc,c in pcs.items(): k[dis.get(pc,'?')]+=c
W+=['','Instructions: '+', '.join(f'{a} {b*ms:.2f}' for a,b in k.most_common(14))]
open(out,'w',encoding='utf-8',newline='\n').write('\n'.join(W)+'\n'); print('\n'.join(W[:1]+W[-30:]))
