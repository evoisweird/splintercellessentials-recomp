#!/bin/bash
# presstest.sh VBLANK:HEX[,...] ... - press buttons at those moments in the first mission; says whether the picture comes back
cd ~/splintercell-recomp
one(){ k=$1; n=pt_${k//[:,]/_}; d=build/frames/$n; rm -rf $d; mkdir -p $d; env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 SCE_NO_MOVIES=1 PSPRECOMP_RASTER_THREADS=2 PSPRECOMP_FRAME_DUMP_LIMIT=3000 PSPRECOMP_FRAME_DUMP_DIR=$d SCE_MAP=${MAP:-00_1_1_GRAVESIDE} PSPRECOMP_CTRL_PULSE_BUTTONS=0x4000 PSPRECOMP_CTRL_PULSE_START_VBLANK=60 PSPRECOMP_CTRL_PULSE_END_VBLANK=75 SCE_KEYS=$k PSPRECOMP_STOP_VBLANK=${V:-220} timeout -k 3 80 build/game/splintercell game > logs/$n.txt 2>&1; r=$?
python3 -I - $d "$k" $r <<'P'
import sys,glob,shutil
fs=sorted(glob.glob(sys.argv[1]+'/*.ppm')); f=fs[-1]; b=open(f,'rb').read()[15:][::97]; n=int(f[-10:-4]); m=sum(b)//len(b)
print(sys.argv[2],'exit',sys.argv[3],'last picture',n,'brightness',m,'BLACK' if m<2 or n<200 else 'ok'); shutil.copy(f,sys.argv[1]+'.ppm')
P
rm -rf $d; }
export -f one; printf '%s\n' "$@" | xargs -P5 -I{} bash -c 'one {}' | sort
