import sys,glob,struct,os
t=sys.argv[1]
def meshes(b):
    n=struct.unpack_from('<I',b,8)[0]; o=12+n*224; m=struct.unpack_from('<I',b,o)[0]; assert m<200,m; mats=[b[o+4+64*i:o+68+64*i].split(b'\0')[0].decode('latin1') for i in range(m)]; o+=4+0x40*m
    sc=struct.unpack_from('<4f4I',b,o); o+=32; nl=struct.unpack_from('<I',b,o)[0]; o+=4; L=[]; assert nl<20,nl
    for l in range(nl):
        f,k=struct.unpack_from('<fI',b,o); o+=8; M=[]; assert k<99,k
        for i in range(k):
            fl,c,a,z,ts,nv,ns,sz=struct.unpack_from('<4BfHHI',b,o+4); o+=20+sz; M.append((fl,nv,ns,sz,round(ts,1)))
        L.append((round(f,4) if f<1e9 else 'max',M))
    return n,mats,sc,L,len(b)-o
own={os.path.basename(p).lower() for p in glob.glob(t+r'\e05\**\*.psg',recursive=True)}
for d in ('e05','dump'):
    print('=====',d)
    for p in sorted(glob.glob(t+'\\'+d+r'\**\*.psg',recursive=True)):
        n=os.path.basename(p).lower()
        if d=='dump' and n in own or 'mud' in n: continue
        try: r=meshes(open(p,'rb').read()); print(p[len(t)+len(d)+2:],os.path.getsize(p),r[0],r[1],[float('%.3g'%x) for x in r[2][:4]],r[3],r[4])
        except Exception as e: print(p,'FAIL',e)
def tex(d):
    for p in sorted(glob.glob(t+'\\'+d+r'\**\*.pst',recursive=True))[:400]:
        b=open(p,'rb').read(); v,ty,nm=struct.unpack_from('<3I',b,0)
        o=12+(64 if ty==0 else 1024 if ty==1 else 0); s=[]
        if nm>12: yield os.path.relpath(p,t+'\\'+d),ty,'nm=%d'%nm,0; continue
        for i in range(nm):
            w,h,x,y=struct.unpack_from('<4I',b,o); o+=16
            if ty==2: z,=struct.unpack_from('<I',b,o); o+=4+z
            else: o+=w*h//(2 if ty==0 else 1)
            s.append((w,h,x,y))
        yield os.path.relpath(p,t+'\\'+d),ty,s,len(b)-o
A=list(tex('e05')); B=list(tex('dump')); names={a[0].lower() for a in A}
print('== own type 2'); [print(*a) for a in A if a[1]==2][:1]
print('== new'); [print(*a) for a in B if a[0].lower() not in names][:1]
