"""Bake the subtitle letters (Liberation Sans, SIL Open Font License 1.1) into host/subtitle_font.inc."""
import glob
from PIL import Image,ImageDraw,ImageFont
need=set(range(0x20,0x7f))|set(range(0xa0,0x180))
for f in glob.glob('game/PSP_GAME/USRDIR/DATAPSP/MOVIES/*.SB?'):
    need|={ord(c) for c in open(f,'rb').read().decode('utf-16') if ord(c)>=0x20}
F=ImageFont.truetype('/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf',28); H=38; P=3
miss=[hex(c) for c in need if c not in(0x20,0xa0) and F.getmask(chr(c)).getbbox() is None]; print('glyphs',len(need),'empty',miss)
data=bytearray(); idx=[]
for c in sorted(need):
    adv=round(F.getlength(chr(c))); w=adv+2*P+2
    a=Image.new('L',(w,H)); ImageDraw.Draw(a).text((P,2),chr(c),font=F,fill=255)
    b=Image.new('L',(w,H)); ImageDraw.Draw(b).text((P,2),chr(c),font=F,fill=255,stroke_width=2,stroke_fill=255)
    idx.append((c,adv,w,len(data)))                       # 4 bits letter, 4 bits letter+outline
    data+=bytes((x>>4)<<4|(y>>4) for x,y in zip(a.tobytes(),b.tobytes()))
with open('host/subtitle_font.inc','w') as o:
    o.write('// Made by scripts/make_font.py from Liberation Sans (SIL Open Font License 1.1).\n')
    o.write(f'constexpr int kFontHeight = {H}, kFontPad = {P};\nstruct Glyph {{ char16_t code; std::uint8_t advance, width; std::uint32_t at; }};\nconstexpr Glyph kGlyphs[] = {{')
    o.write(','.join('{%d,%d,%d,%d}'%g for g in idx)+'};\nconstexpr std::uint8_t kFontData[] = {'+','.join(map(str,data))+'};\n')
print(len(data),'bytes')
