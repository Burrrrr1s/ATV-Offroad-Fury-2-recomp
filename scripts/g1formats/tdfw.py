import sys,struct,math
t=sys.argv[1]
S={1:4,2:4,3:4,4:4,5:4,6:4,7:4,8:0,9:12,10:12,11:12,12:4,13:4,14:8,15:40,16:40,0x12:4,0x13:4,0x14:4,0x15:4,0x16:4,0x17:4}
def run(n,extra):
    b=open(t+n,'rb').read(); o=0; print(n); ox=oz=0; sc=1; s=dict(S); s.update(extra); pts=0; seen=[]
    while o<len(b):
        g=b[o]; o+=1
        if g not in s: print('unknown tag',hex(g),'at',hex(o-1),'prev',[hex(x) for x in seen[-5:]]); break
        d=b[o:o+s[g]]; o+=s[g]; seen.append(g)
        if g==2: ox,=struct.unpack('<f',d)
        if g==3: oz,=struct.unpack('<f',d)
        if g==4: sc,=struct.unpack('<f',d)
        if g==8: pts+=1
        if g==9 and pts<4:
            v=struct.unpack('<3f',d); print('pt',pts,[round(ox+sc*v[0],1),round(sc*v[1],1),round(oz+sc*v[2],1)])
        if g in(15,16):
            v=struct.unpack('<10f',d); print(hex(g),'pos',[round(ox+sc*v[0],1),round(sc*v[1],1),round(oz+sc*v[2],1)],'look',[round(x,3) for x in v[3:6]],'side',[round(x*sc,2) for x in v[6:9]],'w',round(v[9]*sc,2))
        if g in(0x13,0x14,0x15,0x16): print(hex(g),struct.unpack('<f',d))
    print('points',pts,'end',o==len(b))
run(r'\n01\scenes\national\nat01.tdf',{})
run(r'\e05\tracks\env05\env05natE.tdf',{0x18:4,0x19:4,0x1a:4,0x1b:4,0x1c:4,0x28:4,0x29:4})
