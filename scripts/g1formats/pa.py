import struct,sys,collections
t=sys.argv[1]
for p in (r'\e05\eco\textures\DecidousBillboard.pst',r'\e05\eco\textures\Decidous.pst',r'\dump\eco\textures\nat01lod.pst',r'\dump\eco\textures\oakgy.pst',r'\e05\textures\woodframe.pst'):
    b=open(t+p,'rb').read(); v,ty,nm=struct.unpack_from('<3I',b,0); print(p,v,ty,nm)
    if ty!=1: continue
    pal=[b[12+4*i:16+4*i] for i in range(256)]; A=collections.Counter(x[3] for x in pal); print('  palette alpha',sorted(A.items())[:6],'..',sorted(A.items())[-4:],'first entries',[x.hex() for x in pal[:10]])
    o=12+1024
    for i in range(nm):
        w,h,x,y=struct.unpack_from('<4I',b,o); o+=16; px=b[o:o+w*h]; o+=w*h; a=collections.Counter(pal[q][3] for q in px); print('  mip',w,h,x,y,'alpha0 share %.2f'%(a[0]/w/h),'>=100 %.2f'%(sum(n for k,n in a.items() if k>=100)/w/h))
