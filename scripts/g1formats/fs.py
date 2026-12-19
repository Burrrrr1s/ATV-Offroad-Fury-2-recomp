import sys,os
for root in sys.argv[2:]:
    for d,_,fs in os.walk(root):
        for f in fs:
            p=os.path.join(d,f); b=open(p,'rb').read(); l=b.lower(); k=l.find(sys.argv[1].encode())
            if k>=0: print(p[len(root):],len(b),l.count(sys.argv[1].encode()),'at',k,b[max(0,k-60):k+60])
