import sys,glob,struct,collections,re
t=sys.argv[1]
def meshes(b):
    n=struct.unpack_from('<I',b,8)[0]; o=12+n*(0x80+0x40+12+12+4+4); m=struct.unpack_from('<I',b,o)[0]; o+=4+0x40*m+32
    nl=struct.unpack_from('<I',b,o)[0]; o+=4
    for l in range(nl):
        f,k=struct.unpack_from('<fI',b,o); o+=8
        for i in range(k):
            fl,c,a,z,ts,nv,ns,sz=struct.unpack_from('<4BfHHI',b,o+4); o+=20
            yield fl,nv,ns,b[o:o+sz]; o+=sz
def walk(d):
    o=0; out=[]
    while o+4<=len(d):
        c,=struct.unpack_from('<I',d,o); o+=4; cmd=c>>24&0x7f; n=c>>16&255; imm=c&0xffff
        if cmd>=0x60:
            vn=c>>26&3; vl=c>>24&3; sz=((vn+1)*(32>>vl)*n+31)//32*4; data=d[o:o+sz]; o+=sz; out.append((hex(cmd),n,hex(imm),data))
        elif cmd in(0,0x17): out.append((hex(cmd),))
        else: out.append(('??',hex(c))); break
    return out
H=collections.Counter(); S=collections.Counter(); lens=collections.Counter(); end=collections.Counter()
for p in glob.glob(t+r'\e05\**\*.psg',recursive=True):
    for fl,nv,ns,d in meshes(open(p,'rb').read()):
        w=walk(d); seq=[]; 
        for x in w:
            if x[0]=='0x6c': H[x[3][0]|x[3][1]<<8&0x7f00]+=1; n=x[3][0]; S[(x[1],x[2],x[3][4:].hex())]+=1
            if x[0]=='0x6d':
                f=''.join('D' if struct.unpack_from('<h',x[3],8*i+6)[0]>0 else '-' for i in range(x[1])); 
                for q in re.findall('-+D*',f): lens[(q.count('-'),q.count('D'))]+=1
            if x[0]=='??': end[x]+=1
print('batch sizes',sorted(H.items())); print('tags',S); print('strip shapes (skips,draws)',sorted(lens.items())[:40]); print(end)
