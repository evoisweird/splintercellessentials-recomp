"""Contact sheet: ppm2png.py OUT.png frame.ppm..."""
import sys,zlib,struct
def rd(p):
    b=open(p,'rb').read(); t=[];i=0
    while len(t)<4:
        while b[i:i+1].isspace(): i+=1
        if b[i:i+1]==b'#': i=b.index(b'\n',i); continue
        j=i
        while not b[j:j+1].isspace(): j+=1
        t.append(b[i:j]); i=j
    return int(t[1]),int(t[2]),b[i+1:]
I=[rd(p) for p in sys.argv[2:]]; w,h,_=I[0]; c=min(len(I),3 if len(I)>4 else 2); r=-(-len(I)//c)
rows=[]
for k in range(r):
    for y in range(h):
        l=b''.join(I[k*c+x][2][y*w*3:(y+1)*w*3] if k*c+x<len(I) else bytes(w*3) for x in range(c)); rows.append(b'\0'+l)
ch=lambda t,d: struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
open(sys.argv[1],'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w*c,h*r,8,2,0,0,0))+ch(b'IDAT',zlib.compress(b''.join(rows)))+ch(b'IEND',b''))
