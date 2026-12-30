"""Compare the game's imports (named via SHA-1 NIDs of its own stub symbols) with a host's HLE list."""
import re,struct,sys,hashlib
e=open(sys.argv[1],'rb').read(); src=open(sys.argv[2]).read()
names={struct.unpack('<I',hashlib.sha1(n).digest()[:4])[0]:n.decode() for n in set(re.findall(rb'sce[A-Z]\w+',e))}
have={(l,int(n,16)) for l,n in re.findall(r'register_hle\(\s*"(\w+)",\s*(0x[0-9A-Fa-f]+)u?',src)}
print('host registers',len(have),'literal entries')
lib=None; miss={}; ok=0
import subprocess
for line in subprocess.run([sys.executable,'-I','scripts/rawimports.py',sys.argv[1]],capture_output=True,text=True).stdout.splitlines():
    l,n=line.split(); n=int(n,16); nm=names.get(n,hex(n))
    if (l,n) in have: ok+=1
    else: miss.setdefault(l,[]).append(nm)
print('covered',ok); [print(' missing',l,len(v),' '.join(v)) for l,v in miss.items()]
