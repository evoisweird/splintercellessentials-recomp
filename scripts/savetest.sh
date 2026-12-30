#!/bin/sh
# savetest.sh NAME KEYS [VAR=value...] - first mission in build/sandbox (own copy of the save), sound to build/sandbox/NAME.wav, pictures to build/sandbox/NAME/
B=~/splintercell-recomp/build/sandbox; if [ ! -d $B ]; then mkdir -p $B/host $B/logs; ln -s ../../game $B/game; cp ~/splintercell-recomp/host/VCSNative.ini $B/host/; cp -a ~/splintercell-recomp/host/SAVEDATA $B/host/; fi; cd $B || exit 1; n=$1; k=$2; shift 2; rm -rf $n; mkdir -p $n
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 SCE_NO_MOVIES=1 PSPRECOMP_RASTER_THREADS=4 PSPRECOMP_IO_DIAG=1 PSPRECOMP_AUDIO_SUMMARY=1 PSPRECOMP_AUDIO_WAV=$n.wav \
 PSPRECOMP_FRAME_DUMP_LIMIT=3000 PSPRECOMP_FRAME_DUMP_DIR=$n SCE_MAP=01_1_1_COLUMBIA PSPRECOMP_CTRL_PULSE_BUTTONS=0x4000 PSPRECOMP_CTRL_PULSE_START_VBLANK=60 PSPRECOMP_CTRL_PULSE_END_VBLANK=75 \
 SCE_KEYS=$k PSPRECOMP_STOP_VBLANK=${V:-900} "$@" timeout -k 3 75 ../game/${EXE:-splintercell} game > logs/$n.txt 2>&1; echo "$n exit=$?"
