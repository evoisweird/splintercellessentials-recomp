#!/bin/sh
# sheet.sh N RUN - contact sheet of N evenly spaced frames of a run, in build/sheet-RUN.png
cd ~/splintercell-recomp; ls build/frames/$2/*.ppm | awk -v n=$1 '{l[NR]=$0} END{for(i=0;i<n;i++)print l[1+int(i*(NR-1)/(n-1))]}' | xargs python3 -I scripts/ppm2png.py build/sheet-$2.png
