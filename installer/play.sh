#!/bin/sh
# Starts the game. play.sh MISSION skips the menu, e.g. ./play.sh 01_1_1_COLUMBIA
# Mouse = camera (also IJKL or the right stick); more under Settings in the main menu.
# WASD move, Space=X, C=Circle, E=Square, R=Triangle, Q/F=L/R, arrows=D-pad, Enter=Start,
# Tab=Select, F11=full screen
# Saves are in host/SAVEDATA, settings in host/settings.ini.
cd "$(dirname "$0")" || exit 1
# The graphics card draws; SCE_RENDERER=cpu uses the old PSP-resolution renderer and
# two thirds of the processor's threads (using all of them makes frames stall).
: "${SCE_RENDERER:=gl}"
t=$(( $(nproc) * 2 / 3 )); [ "$SCE_RENDERER" != gl ] || t=2; [ "$t" -ge 1 ] || t=1
# One name for both programs' windows, as in the menu entry
export SDL_APP_ID=splintercell SDL_VIDEO_WAYLAND_WMCLASS=splintercell SDL_VIDEO_X11_WMCLASS=splintercell
exec env PSPRECOMP_WINDOW=1 SCE_RENDERER="$SCE_RENDERER" PSPRECOMP_RASTER_THREADS="$t" ${1:+SCE_MAP="$1"} \
    ./splintercell game > log.txt 2>&1
