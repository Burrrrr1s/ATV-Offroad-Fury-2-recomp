import sys,glob,struct
t=sys.argv[1]
for p in glob.glob(t+r'\e05\**\*.pst',recursive=True):
    b=open(p,'rb').read()
    if struct.unpack_from('<I',b,4)[0]==2: print(p.split('\\')[-1],len(b),struct.unpack_from('<7I',b,0),b[28:60].hex(' ',4))
for n in ('ban02w','tire'):
    b=open(t+'\\n01\\'+n+'.ipu','rb').read(); print(n,len(b),struct.unpack_from('<16I',b,0),b[64:96].hex(' ',4),b[-8:].hex())
