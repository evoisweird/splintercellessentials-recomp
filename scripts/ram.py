"""Helpers for a RAM dump (build/ram/*.bin): names, objects."""
import struct,glob,re,sys
B=0x08800000
if len(open(glob.glob('build/ram/ram_*[0-9].bin')[0],'rb').read())!=32<<20: raise SystemExit('size')
R=open(sorted(glob.glob('build/ram/ram_*[0-9].bin'))[-1],'rb').read()
def u32(a): return struct.unpack_from('<I',R,a-0x08000000)[0]
def u16(a): return struct.unpack_from('<H',R,a-0x08000000)[0]
def ok(a): return 0x08800000<=a<0x0a000000 and a%4==0
def cstr(a):
    o=a-0x08000000; e=R.find(b'\0',o,o+80); s=R[o:e]
    return s.decode('latin1') if e>o and all(32<=c<127 for c in s) else None
