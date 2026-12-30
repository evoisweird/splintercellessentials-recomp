"""UnrealScript lookups in a RAM dump. us.py DUMP find-func SCRIPT_ADDR... | refs HEX... """
import struct,sys
R=open(sys.argv[1],'rb').read(); B=0x08000000
u=lambda a: struct.unpack_from('<I',R,a-B)[0]
def refs(p,lo=0x800000,al=1):
    i=R.find(p,lo); o=[]
    while i>=0:
        if i%al==0: o.append(B+i)
        i=R.find(p,i+1)
    return o
if __name__=='__main__':
    for x in sys.argv[3:]:
        a=int(x,16); print('==',hex(a))
        for r in refs(struct.pack('<I',a)):
            print(' ',hex(r),'before',R[r-B-24:r-B].hex(),'after',R[r-B+4:r-B+28].hex())
def funcs():
    """All structs (functions/states) with a script: (script_start, len, object, namehash, outer, class)."""
    # layout seen: ... flags(0x60070044) name outer(0x..) 0 superfield/next.. script,num
    o=[]
    for r in refs(struct.pack('<I',0x60070044),0x800000,4):
        try: s,n=u(r+0x20-4+0x0),0
        except Exception: continue
        o.append(r)
    return o
