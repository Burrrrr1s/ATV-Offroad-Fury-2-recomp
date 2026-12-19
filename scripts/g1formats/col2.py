import sys,struct
t=sys.argv[1]; import glob
p=glob.glob(t+r'\e05\**\pallet.col',recursive=True)[0]; b=open(p,'rb').read()
nv,nn,nf,comp=struct.unpack_from('<4I',b,0x44); print('verts',nv,'nodes',nn,'faces',nf,'comp',comp); o=0x54
V=[struct.unpack_from('<3f',b,o+12*i) for i in range(nv)]; o+=12*nv; h,=struct.unpack_from('<I',b,o); o+=4
if h:
    print('normals',[tuple(round(x,3) for x in struct.unpack_from('<3f',b,o+12*i)) for i in range(nv)]); o+=12*nv
for i,v in enumerate(V): print('v',i,[round(x,3) for x in v])
for i in range(nn):
    r=struct.unpack_from('<7f2H',b,o); o+=32; print('node',i,[round(x,4) for x in r[:7]],[hex(x) for x in r[7:]])
for i in range(nf):
    r=struct.unpack_from('<4f3H',b,o); o+=22; print('face',i,[round(x,4) for x in r[:4]],r[4:])
print(hex(o),hex(len(b)))
