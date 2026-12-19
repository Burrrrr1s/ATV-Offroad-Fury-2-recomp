import sys
t=sys.argv[1]; b=open(t+r'\e05\tracks\env05\env05_r.pst','rb').read(); print(len(b),b[:120].hex(' ',4))
for hdr in range(60,100,4):
    pass
px=b[-8192:]; print('header bytes before pixels',len(b)-8192, b[:len(b)-8192].hex(' ',4))
w=128
def nib(x,y,hi): v=px[(y*w+x)//2]; return (v>>4 if (x&1)==hi else v&15)
for y in range(0,128,3): print(''.join(' .:-=+*#%@ABCDEF'[nib(x,y,1)] for x in range(0,128,2)))
