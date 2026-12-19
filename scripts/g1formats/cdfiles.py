import struct,re,sys,bisect
f=open(r'C:\re-work\ATV Offroad Fury 2\disc\ATV Offroad Fury 2 (USA) (v2.00).iso','rb')
f.seek(16*2048); p=f.read(2048); out=[]
def walk(l,s,path):
    f.seek(l*2048); d=f.read((s+2047)//2048*2048); o=0
    while o<s:
        n=d[o]
        if n==0: o=(o//2048+1)*2048; continue
        nm=d[o+33:o+33+d[o+32]]; a,b=struct.unpack_from('<I',d,o+2)[0],struct.unpack_from('<I',d,o+10)[0]
        if nm not in (b'\0',b'\1'):
            q=path+'/'+nm.decode('latin1')
            if d[o+25]&2: walk(a,b,q)
            else: out.append((a,b,q))
        o+=n
walk(struct.unpack_from('<I',p,158)[0],struct.unpack_from('<I',p,166)[0],''); out.sort(); L=[x[0] for x in out]; last=None
for ln in open(sys.argv[1],errors='replace'):
    m=re.search(r'Read lsn=(\d+) n=(\d+)',ln)
    if m:
        l=int(m[1]); q='OVERLAY' if l>=0x800000 else out[bisect.bisect_right(L,l)-1][2]
        if q!=last: print(q,end='  '); last=q
    elif '[hw] vblank' in ln: print('\n'+ln.split(',')[0])
