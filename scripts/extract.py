"""Extract executables from the UMD image and list every file with its sector."""
import struct,sys,os
f=open(sys.argv[1],'rb'); out=sys.argv[2]
def rd(l,n): f.seek(l*2048); return f.read(n)
p=rd(16,2048)
def walk(l,n,pre=''):
    b=rd(l,n); i=0
    while i<len(b):
        L=b[i]
        if not L: i=(i//2048+1)*2048; continue
        e=b[i:i+L]; a,=struct.unpack('<I',e[2:6]); s,=struct.unpack('<I',e[10:14]); nm=e[33:33+e[32]]
        if nm not in(b'\0',b'\1'):
            nm=nm.decode('latin1').split(';')[0]
            if '/' in nm or nm in ('.','..'): raise SystemExit('bad name')
            if e[25]&2: yield from walk(a,s,pre+nm+'/')
            else: yield pre+nm,a,s
        i+=L
with open(out+'/files.tsv','w') as t:
    for nm,a,s in walk(struct.unpack('<I',p[158:162])[0],struct.unpack('<I',p[166:170])[0]):
        t.write(f'{a}\t{s}\t{nm}\n')
        if nm.upper().endswith(('.PRX','BOOT.BIN','PARAM.SFO')):
            q=os.path.join(out,nm); os.makedirs(os.path.dirname(q),exist_ok=True); open(q,'wb').write(rd(a,s))
