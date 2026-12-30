import sys,array
b=open(sys.argv[1],'rb').read(); a=array.array('h',b[44:44+(len(b)-44)//4*4]); sr=44100
print('seconds %.1f'%(len(a)/2/sr))
for s in range(len(a)//2//sr):
    w=a[s*sr*2:(s+1)*sr*2]; print(s,'peak',max(map(abs,w)),'rms',int((sum(x*x for x in w)/len(w))**.5))
