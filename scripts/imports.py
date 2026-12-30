"""List the PSP system functions a module imports, with names from the NID table."""
import struct,sys,csv
e=open(sys.argv[1],'rb').read(); nids={}
for r in csv.reader(open(sys.argv[2])):
    for i,c in enumerate(r):
        if c.lower().startswith('0x') and len(c)==10:
            nids.setdefault(int(c,16),[x for j,x in enumerate(r) if j!=i][-1]); break
sh,=struct.unpack_from('<I',e,32); ss,sn,si=struct.unpack_from('<HHH',e,46)
S=[struct.unpack_from('<10I',e,sh+i*ss) for i in range(sn)]
nm=lambda o:e[S[si][4]+o:e.index(b'\0',S[si][4]+o)].decode()
def rd(a,n):
    for q in S:
        if q[1]==1 and q[3] and q[3]<=a<q[3]+q[5]: o=q[4]+a-q[3]; return e[o:o+n]
stub=next(q for q in S if nm(q[0])=='.lib.stub'); p=stub[4]; end=p+stub[5]; tot=0
while p<end:
    n,ver,attr,sz,var,cnt,nidp,stp=struct.unpack_from('<IHHBBHII',e,p); p+=sz*4
    name=rd(n,64).split(b'\0')[0].decode(); tot+=cnt
    ids=struct.unpack('<%dI'%cnt,rd(nidp,cnt*4)); print(f'{name} ({cnt}):',' '.join(nids.get(i,hex(i)) for i in ids))
print('TOTAL',tot)
