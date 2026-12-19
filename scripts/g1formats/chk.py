import sys,glob,struct,os,collections
t=sys.argv[1]
def parse(p,mode):
    b=open(p,'rb').read(); n=struct.unpack_from('<I',b,8)[0]; o=12+n*(0x80+0x40+12+12+4+4); m=struct.unpack_from('<I',b,o)[0]; o+=4+0x40*m+32
    nl=struct.unpack_from('<I',b,o)[0]; o+=4; out=[]
    if nl>8: return None
    for l in range(nl):
        f,k=struct.unpack_from('<fI',b,o); o+=8
        if k>64: return None
        if mode=='lod' or (mode=='first' and l==0): o+=4
        for i in range(k):
            if mode=='mesh': o+=4
            if o+16>len(b): return None
            fl,c,a,z,ts,nv,ns,sz=struct.unpack_from('<4BfHHI',b,o); o+=16
            if c!=1 or sz>len(b): return None
            o+=(sz+15)//16*16; out.append((l,fl,nv,ns,sz,round(ts,1)))
    return len(b)-o,out
for mode in ('first','lod','mesh'):
    c=collections.Counter(); ex=[]
    for p in glob.glob(t+r'\e05\**\*.psg',recursive=True):
        r=parse(p,mode); c['ok' if r and r[0]>=0 else 'bad']+=1
        if r and r[0]>=0: ex.append((os.path.basename(p),r[0],r[1][:4]))
    print(mode,dict(c)); print(ex[:60] if mode!='first' else ex[:2])
