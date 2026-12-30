#!/bin/sh
# movietest.sh NAME EXE [VAR=value...] - run a program with a hidden window and silent device; pictures every 2 s in build/vid
cd ~/splintercell-recomp; n=$1; e=$2; shift 2
if [ -n "$REC" ]; then python3 -I - "/tmp/splintercell-$$.rec" "$REC" <<'P'
import sys,struct
r=bytearray(0x848C0); struct.pack_into('<II',r,0,0x19771225,len(r)); f=dict(x.split('=') for x in sys.argv[2].split(','))
r[9]=int(f.get('ending',0)); l=f.get('line','').encode(); struct.pack_into('<I',r,12,len(l)); r[16:16+len(l)]=l
struct.pack_into('<I',r,9244+36,int(f.get('saved',0))); struct.pack_into('<I',r,9236,int(f.get('lang',0))); struct.pack_into('<I',r,0x848B4,int(f.get('menu',0))); r[0x848BD]=1
open(sys.argv[1],'wb').write(r)
P
H=SCE_HANDOVER=1; fi
exec env $H SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 PSPRECOMP_RASTER_THREADS=2 SCE_MOVIE_SHOTS=build/vid PSPRECOMP_STOP_VBLANK=${V:-60} "$@" build/game/$e game > logs/mv_$n.txt 2>&1
