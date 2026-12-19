import struct,sys
b=open(sys.argv[1],'rb').read(); n=struct.unpack_from('<I',b,4)[0]; o=8; print('materials',[b[o+i*0x82:o+i*0x82+64].split(b'\0')[0] for i in range(n)]); o+=n*0x82; nl,=struct.unpack_from('<I',b,o); o+=4+4*(nl-1); P=[]
for l in range(nl):
    k,=struct.unpack_from('<I',b,o); o+=4
    for i in range(k):
        m,ns=struct.unpack_from('<2I',b,o); o+=8
        for s in range(ns):
            c,=struct.unpack_from('<I',b,o); o+=4; P+=[struct.unpack_from('<3f',b,o+32*j) for j in range(c)]; o+=c*44
print('lods',nl,'box',[(round(min(p[a] for p in P),1),round(max(p[a] for p in P),1)) for a in range(3)],len(b)-o)
