#!/bin/sh
# go.sh SECONDS LOGNAME [VAR=value...] - rebuild, run, and show the interesting part of the log
cd ~/splintercell-recomp; ./dev.sh sh -c 'ninja -C build/game splintercell > build/host.log 2>&1' || { grep -A3 error build/host.log; exit 1; }
./scripts/run.sh "$@"; grep -vE '^\[recent|sceIoDread|sceIoLseek|sceIoRead' logs/$2.txt | cut -c1-240 | uniq -c | head -${LINES_MAX:-90}
grep '^\[recent' logs/$2.txt | tail -8 | cut -c1-190
