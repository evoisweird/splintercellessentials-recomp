"""Print strings / words at guest addresses."""
import sys,struct
b=open('game/PSP_GAME/USRDIR/SYSTEM/SPLINTERCELL.PRX','rb').read()
for a in sys.argv[1:]:
    hi,_,lo=a.partition(','); v=(int(hi,16)<<16)+int(lo) if lo else int(hi,16); o=0x60+v-0x8804000
    print(a,hex(v),repr(b[o:b.index(b'\0',o)][:100]),struct.unpack_from('<I',b,o)[0])
