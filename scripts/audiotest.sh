#!/bin/sh
# audiotest.sh NAME [EXE] - 25 s of the first mission at normal speed, silent device, recorded to build/NAME.wav
cd ~/splintercell-recomp; env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 SCE_NO_MOVIES=1 PSPRECOMP_RASTER_THREADS=${T:-8} PSPRECOMP_AUDIO_SUMMARY=1 \
 PSPRECOMP_AUDIO_WAV=build/$1.wav SCE_MAP=${MAP:-00_1_1_graveside} PSPRECOMP_CTRL_PULSE_BUTTONS=0x4000 PSPRECOMP_CTRL_PULSE_START_VBLANK=60 PSPRECOMP_CTRL_PULSE_END_VBLANK=75 \
 PSPRECOMP_STOP_VBLANK=1500 timeout -k 3 60 ${2:-build/game/splintercell} game > logs/$1.txt 2>&1; echo "$1 exit=$?"
grep -a 'audio-summary' logs/$1.txt | tail -1 | cut -c1-260
python3 -I - build/$1.wav <<'P'
import sys,array
b=open(sys.argv[1],'rb').read(); a=array.array('h',b[44:44+(len(b)-44)//4*4]); n=len(a)//2
# a dropped-in gap: 40+ exactly silent samples with clear sound right before and after
g=[];i=0
while i<n:
    if a[2*i]==0 and a[2*i+1]==0:
        j=i
        while j<n and a[2*j]==0 and a[2*j+1]==0: j+=1
        if 40<=j-i<=4410 and i>200 and j<n-200:
            f=lambda s:max(abs(x) for x in a[2*s:2*s+400])
            if f(i-200)>150 and f(j)>150: g.append((round(i/44100,2),round((j-i)/44.1,1)))
        i=j
    else: i+=1
print('recorded s %.1f'%(n/44100),'audible gaps',len(g),g[:12])
P
