"""Extract every file listed in files.tsv from the disc image."""
import sys,os
f=open(sys.argv[1],'rb'); out=sys.argv[2]; n=os.path.getsize(sys.argv[1])
for line in open(out+'/files.tsv'):
    a,s,nm=line.rstrip('\n').split('\t'); s=int(s); q=os.path.join(out,nm)
    if int(a)*2048+s>n: print('MISSING (dump ends early):',nm); continue
    if os.path.exists(q) and os.path.getsize(q)==s: continue
    os.makedirs(os.path.dirname(q),exist_ok=True); f.seek(int(a)*2048)
    with open(q,'wb') as o:
        while s: b=f.read(min(s,1<<22)); assert b; o.write(b); s-=len(b)
