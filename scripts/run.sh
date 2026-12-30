#!/bin/sh
# run.sh SECONDS LOGNAME [VAR=value...]  - headless run; log in logs/NAME.txt, frames in build/frames/NAME
cd ~/splintercell-recomp; t=$1; n=$2; shift 2; d=build/frames/$n; mkdir -p logs $d; rm -f $d/*.ppm
X="PSPRECOMP_CTRL_PULSE_BUTTONS=0x4000 PSPRECOMP_CTRL_PULSE_START_VBLANK=60 PSPRECOMP_CTRL_PULSE_END_VBLANK=75"
# RASTER_THREADS: 12 spinning threads per run is the default; 3 lets three runs share this 12-thread machine
./dev.sh env $X PSPRECOMP_RASTER_THREADS=3 PSPRECOMP_FRAME_DUMP_LIMIT=3000 PSPRECOMP_FRAME_DUMP_DIR=$d PSPRECOMP_IO_DIAG=1 PSPRECOMP_THREAD_DIAG=1 PSPRECOMP_TRACE_ON_ERROR=1 "$@" timeout -k 3 -s INT $t build/game/${EXE:-splintercell} game > logs/$n.raw 2>&1
echo "$n exit=$?"; M=$(grep -aq "launcher\] SPLINTERCELL_M" logs/$n.raw && echo 1) python3 -I scripts/sym.py < logs/$n.raw > logs/$n.txt; wc -l < logs/$n.txt; echo "frames $(ls $d | wc -l), last $(ls $d | tail -1)"
