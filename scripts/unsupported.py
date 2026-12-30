"""Name the function containing every instruction the translator could not lower."""
import struct,sys,re,glob,bisect
e=open(sys.argv[1],'rb').read(); sh,=struct.unpack_from('<I',e,32); ss,sn=struct.unpack_from('<HH',e,46)
S=[struct.unpack_from('<10I',e,sh+i*ss) for i in range(sn)]; F=[]
for q in S:
    if q[1]==2:
        st=S[q[6]][4]
        for j in range(q[4],q[4]+q[5],16):
            n,v,z,inf,o,x=struct.unpack_from('<IIIBBH',e,j)
            if inf&15==2 and x: F.append((v,z,e[st+n:e.index(b'\0',st+n)].decode()))
F.sort(); A=[f[0] for f in F]
for g in sorted(glob.glob('generated/generated_unit_*.cpp')):
    for pc,w,m in re.findall(r'rt\.unsupported\((0x\w+?)u?, (0x\w+?)u?, "([^"]+)"',open(g).read()):
        p=int(pc,16); f=F[bisect.bisect_right(A,p)-1]
        print(pc,w,m.split()[0],f'{f[2]}+{p-f[0]:#x}','' if p<f[0]+f[1] or not f[1] else '(past end)')
