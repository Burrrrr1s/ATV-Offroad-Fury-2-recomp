import struct,sys,collections
for f in ('oakgy','oakor','oakyo','nat01lod','arrowcol','GrayNois'):
    b=open(sys.argv[1]+'\\n01\\'+f+'.tga','rb').read(); w,h=struct.unpack_from('<HH',b,12); n=b[16]//8; o=18+b[0]
    c=collections.Counter(b[o+i*n:o+i*n+n] for i in range(w*h)); print(f,w,h,n,[(('%02x'*n)%tuple((k[2],k[1],k[0])+tuple(k[3:])),v) for k,v in c.most_common(5)])
    if n==4: a=collections.Counter(b[o+i*4+3] for i in range(w*h)); print('  alpha',a.most_common(8))
    m=[i for i in range(w*h) if b[o+i*n+2]>200 and b[o+i*n+1]<70 and b[o+i*n]>200]; print('  magenta-like',len(m), collections.Counter(b[o+i*n:o+i*n+3] for i in m).most_common(4))
