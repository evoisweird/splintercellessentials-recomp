#!/bin/bash
# glcompare.sh [NAME:MISSION:KEYS ...] - draw the same frames with the CPU and OpenGL renderers and compare them.
# No arguments: every mission. V=last vblank, N=compare every N vblanks. Pictures (CPU | OpenGL | difference x4): build/cmp/NAME
cd "$(dirname "$0")/.." || exit 1
one(){ IFS=: read -r n m k <<<"$1"; d=build/cmp/$n; rm -rf "$d"; mkdir -p "$d" logs
env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 PSPRECOMP_WINDOW_SCALE=1 SCE_NO_MOVIES=1 SCE_RENDERER=gl SCE_GL_COMPARE=${N:-10} SCE_GL_SHOTS=$d PSPRECOMP_RASTER_THREADS=2 SCE_MAP=$m \
 PSPRECOMP_CTRL_PULSE_BUTTONS=0x4000 PSPRECOMP_CTRL_PULSE_START_VBLANK=60 PSPRECOMP_CTRL_PULSE_END_VBLANK=75 SCE_KEYS=${k//=/:} PSPRECOMP_STOP_VBLANK=${V:-300} timeout -k 3 ${T:-80} build/game/splintercell game > logs/cmp_$n.txt 2>&1; r=$?
awk -v n="$n" -v r=$r '/^\[gl-compare\]/{split($3,a,"=");split($4,b,"=");split($5,c,"=");split($2,v,"=");k++;m+=a[2];o+=b[2];if(b[2]+0>=w){w=b[2]+0;wv=v[2];wf=c[2]}}
END{printf "%-20s exit %d  compared %2d  mean diff %.2f  pixels off %.2f%%  worst frame %s: %.2f%% (far off %s)\n",n,r,k,k?m/k:0,k?o/k:0,wv,w,wf}' logs/cmp_$n.txt; grep -aE '^\[gl\] ' logs/cmp_$n.txt | grep -vE 'picture at|GeForce' | sed "s/^/   $n: /" | sort -u; }
export -f one
[ $# -gt 0 ] || set -- $(awk '{print $1":"$1":200=0"}' maps.txt)
printf '%s\n' "$@" | xargs -P${P:-5} -I{} bash -c 'one {}' | cat
