#!/bin/sh
# play2.sh - a second copy of the game on this PC, in a window, to play a match against the one play.sh starts.
# In both: Multiplayer, a profile (with a different name in each). One hosts a game, the other searches for it.
# It keeps its own profile and settings in player2/. Only the window you click on gets the keys, mouse and controller.
here=$(cd "$(dirname "$0")" && pwd); d=$here/player2; mkdir -p "$d/host" && cd "$d" || exit 1
program=$here/splintercell; [ -x "$program" ] || program=$here/build/game/splintercell    # installed, or built here
[ -e game ] || ln -s ../game game
cp "$here/host/VCSNative.ini" host/
if [ ! -e host/settings.ini ]; then
    if [ -e "$here/host/settings.ini" ]; then sed 's/^FullScreen=.*/FullScreen=0/' "$here/host/settings.ini" > host/settings.ini; fi
fi
exec env PSPRECOMP_WINDOW=1 SCE_RENDERER=gl PSPRECOMP_RASTER_THREADS=2 "$program" game > log.txt 2>&1
