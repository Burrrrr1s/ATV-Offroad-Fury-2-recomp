import struct,sys,glob
def go(p):
    b=open(p,'rb').read(); o=0
    ver,=struct.unpack_from('<I',b,0); o=4; print(p[-30:],len(b),'version',ver)
    def s():
        nonlocal o
        n=b[o]; o+=1; r=b[o:o+n]; o+=n; return r
    for i in range(256):
        f=b[o]; o+=1
        if not f: continue
        a=s(); c=s(); v=struct.unpack_from('<14f',b,o); vi=struct.unpack_from('<14I',b,o); o+=56; extra=None; d=b''
        if ver==2:
            extra=struct.unpack_from('<9f',b,o); o+=36; f=b[o]; o+=1
            if f: d=s()
        n,=struct.unpack_from('<I',b,o); o+=4; cs=[]
        for k in range(n): cs.append(struct.unpack_from('<I3f3fff',b,o)); o+=36
        print(i,a,c,d,['%.4g'%x if 1e-6<abs(x)<1e7 or x==0 else hex(y) for x,y in zip(v,vi)],extra and ['%.4g'%x for x in extra],[(q[0],'%.3g %.3g'%q[7:]) for q in cs])
    f=b[o]; o+=1
    print('tex1',s() if f else None)
    if ver==2:
        print(struct.unpack_from('<f',b,o)); o+=4; f=b[o]; o+=1; print('tex2',s() if f else None)
    n,=struct.unpack_from('<I',b,o); o+=4; print('count',n,'left',len(b)-o,n*9)
for p in sys.argv[1:]: go(p)

