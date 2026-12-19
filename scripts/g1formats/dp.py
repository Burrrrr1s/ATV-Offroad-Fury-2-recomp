import re,sys
src=open(sys.argv[1]).read().rsplit('\nmain()',1)[0]
g={}; argv=sys.argv; sys.argv=['x',sys.argv[3]]
try: exec(src,g)
except Exception as e: print('ex',e)
t=open(argv[2]).read(); m=re.search(r'vu1_image_\d+\[\d*\]\s*=\s*\{(.*?)\};',t,re.S)
b=bytes(int(x,0)&255 for x in re.findall(r'0x[0-9a-fA-F]+|\d+',m.group(1)))
g['disasm'](b,int(argv[4],16))

