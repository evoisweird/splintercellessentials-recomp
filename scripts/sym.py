"""Replace guest code addresses on stdin with function names; or `sym.py -d NAME|ADDR [n]` to disassemble."""
import struct,sys,re,bisect,os
P='game/PSP_GAME/USRDIR/SYSTEM/SPLINTERCELL'+('_M' if os.environ.get('M') else '')+'.PRX'  # M=1: the menu program
e=open(P,'rb').read(); sh,=struct.unpack_from('<I',e,32); ss,sn=struct.unpack_from('<HH',e,46)
S=[struct.unpack_from('<10I',e,sh+i*ss) for i in range(sn)]; F=[]; O=[]
for q in S:
    if q[1]==2:
        st=S[q[6]][4]
        for j in range(q[4],q[4]+q[5],16):
            n,v,z,inf,o,x=struct.unpack_from('<IIIBBH',e,j)
            if x and inf&15 in(1,2): (F if inf&15==2 else O).append((v,z,e[st+n:e.index(b'\0',st+n)].decode('latin1')))
F.sort(); O.sort(); A=[f[0] for f in F]; B=[o[0] for o in O]
def name(a,code=True):
    L,K=(F,A) if code else (O,B); i=bisect.bisect_right(K,a)-1
    if i<0: return None
    v,z,n=L[i]
    return n+(f'+{a-v:#x}' if a!=v else '') if a<v+max(z,4) or code and a<0x8b04d88 else None
if __name__=='__main__':
    if len(sys.argv)>2 and sys.argv[1]=='-d':
        a=sys.argv[2]; m=[f for f in F if a in f[2]] if not a.startswith('0x') else [(int(a,16),int(sys.argv[3]) if len(sys.argv)>3 else 128,name(int(a,16)))]
        import subprocess,tempfile
        for v,z,n in m[:4]:
            print(f'== {n} {v:#x} size {z}')
            t=tempfile.NamedTemporaryFile(suffix='.bin'); t.write(e[0x60+v-0x8804000:0x60+v-0x8804000+z]); t.flush()
            r=subprocess.run(['gdb','-batch','-ex','set architecture mips:4000','-ex','set endian little','-ex',f'restore {t.name} binary {v}'],capture_output=True,text=True) if 0 else None
            r=subprocess.run(['objdump','-D','-b','binary','-m','mips:allegrex','-EL',f'--adjust-vma={v}',t.name],capture_output=True,text=True)
            if r.returncode: r=subprocess.run(['objdump','-D','-b','binary','-m','mips:4000','-EL',f'--adjust-vma={v}',t.name],capture_output=True,text=True)
            print(re.sub(r'(0x[89][0-9a-f]{6})\b',lambda k:k[1]+' <'+str(name(int(k[1],16)))+'>',r.stdout or r.stderr))
    else:
        for l in sys.stdin: print(re.sub(r'0x0[89][0-9A-Fa-f]{6}',lambda k:k[0]+('<'+n+'>' if 0x8804000<=int(k[0],16)<0x8b04d88 and (n:=name(int(k[0],16))) else ''),l),end='')
