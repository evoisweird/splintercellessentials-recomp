"""Bob Jenkins 1996 hash as used by the game's stripped FNames, plus a dictionary built from strings on the disc."""
M=0xffffffff
def mix(a,b,c):
    a=(a-b-c)&M; a^=c>>13; b=(b-c-a)&M; b^=(a<<8)&M; c=(c-a-b)&M; c^=b>>13
    a=(a-b-c)&M; a^=c>>12; b=(b-c-a)&M; b^=(a<<16)&M; c=(c-a-b)&M; c^=b>>5
    a=(a-b-c)&M; a^=c>>3; b=(b-c-a)&M; b^=(a<<10)&M; c=(c-a-b)&M; c^=b>>15
    return a,b,c
def h(k,init=0):
    a=b=0x9e3779b9; c=init; n=len(k); i=0
    while n-i>=12:
        a=(a+int.from_bytes(k[i:i+4],'little'))&M; b=(b+int.from_bytes(k[i+4:i+8],'little'))&M; c=(c+int.from_bytes(k[i+8:i+12],'little'))&M
        a,b,c=mix(a,b,c); i+=12
    t=k[i:]; c=(c+n)&M
    a=(a+int.from_bytes(t[:4],'little'))&M; b=(b+int.from_bytes(t[4:8],'little'))&M; c=(c+(int.from_bytes(t[8:11],'little')<<8))&M
    return mix(a,b,c)[2]
