"""Live Unreal objects in a RAM dump. Object: +0 vtable, +0x18 outer, +0x1c flags, +0x20 name hash, +0x24 class."""
import struct,pickle
class Dump:
    def __init__(s,path,names='build/names.pkl'):
        s.R=open(path,'rb').read(); s.D=pickle.load(open(names,'rb')); s.O={}
        W=struct.unpack('<%dI'%(len(s.R)//4),s.R); s.W=W
        ram=lambda p: 0x08800000<=p<0x0a000000 and p%4==0
        # the class "Class" is its own class
        cand=[i for i in range(0x800000//4,len(W)-16) if ram(W[i+9]) and (W[i]==0 or ram(W[i]) or True) and W[i+9]==0x08000000+i*4]
        s.meta=[0x08000000+i*4 for i in cand if s.n(W[i+8]).lower()=='class']
    def u(s,a): return s.W[(a-0x08000000)>>2]
    def n(s,h): return s.D.get(h,'#%08x'%h)
    def name(s,o): return s.n(s.u(o+0x20)) if 0x08800000<=o<0x0a000000 and o%4==0 else hex(o)
    def index(s):
        W=s.W; cls={}
        for m in s.meta:
            for i in range(0x800000//4,len(W)-16):
                if W[i+9]==m: cls[0x08000000+i*4]=m
        for i in range(0x800000//4,len(W)-16):
            if W[i+9] in cls and W[i+8] and 0x08afa800<=W[i]<0x08b50000: s.O[0x08000000+i*4]=W[i+9]
        return s.O
    def path(s,o):
        p=[]
        while 0x08800000<=o<0x0a000000 and len(p)<6: p.append(s.name(o)); o=s.u(o+0x18)
        return '.'.join(reversed(p))
    def scripts(s):
        r=[]
        for o,c in s.O.items():
            if s.name(c).lower() in('function','state','class','struct'):
                p,l=s.u(o+0x38),s.u(o+0x3c)
                if 0x08800000<=p<0x0a000000 and 0<l<0x8000: r.append((p,l,o))
        return sorted(r)
    def where(s,a,S):
        import bisect
        i=bisect.bisect_right(S,(a,1<<30,0))-1
        return '%s +0x%x (of 0x%x)'%(s.path(S[i][2]),a-S[i][0],S[i][1]) if i>=0 else '?'
def ann(d,p,l):
    """Readable-ish UnrealScript bytecode: object pointers and hashed names replaced by names."""
    b=d.R[p-0x08000000:p-0x08000000+l]; o=[]; i=0
    while i<len(b):
        if i+4<=len(b):
            v=struct.unpack_from('<I',b,i)[0]
            if v in d.O: o.append('{'+d.path(v)+'}'); i+=4; continue
            if b[i-1:i] in(b'\x1b',b'\x21') and i: o.append('<'+d.n(v)+'>'); i+=4; continue
        o.append('%02x'%b[i]); i+=1
    return ' '.join(o)
def script_at(d,S,a):
    import bisect
    i=bisect.bisect_right(S,(a,1<<30,0))-1
    return d.path(S[i][2])+' = '+ann(d,S[i][0],min(S[i+1][0]-S[i][0],1600))
