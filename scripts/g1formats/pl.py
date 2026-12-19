import struct,sys,collections
for p,n in ((sys.argv[1],14883),(sys.argv[2],7500)):
    b=open(p,'rb').read(); d=b[-9*n:]; R=[struct.unpack_from('<BHHHBB',d,9*i) for i in range(n)]
    print(p[-12:],'species',sorted(collections.Counter(r[0] for r in R).items()))
    for k in range(1,6): v=[r[k] for r in R]; print(' field',k,min(v),max(v),'zero',v.count(0))
    g=collections.Counter((r[1]>>11,r[3]>>11) for r in R); print(' most in 1/32 cell',max(g.values()),'distinct pos',len({r[1:4] for r in R})); print(R[:4],R[-3:])
