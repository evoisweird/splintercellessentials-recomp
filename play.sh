#!/bin/sh
# play.sh            - start the game from its menu, in a window
# Space, C or Enter skips a video (not the ending).
# play.sh MISSION    - skip the menu, e.g. ./play.sh 01_1_1_COLUMBIA (names are in maps.txt)
# Mouse = camera (also IJKL, the right stick, a controller's right trackpad or gyro); speed, frame rate and more under Settings in the main menu.
# WASD move, Space=X, C=Circle, E=Square, R=Triangle, Q/F=L/R, arrows=D-pad, Enter=Start, Tab=Select, F11=full screen
cd "$(dirname "$0")" || exit 1; mkdir -p logs
# The graphics card draws, as sharp as the window is large; wide windows (21:9, 32:9) show more at the sides. SCE_RENDERER=cpu ./play.sh uses the old PSP-resolution renderer.
: "${SCE_RENDERER:=gl}"
# CPU drawing threads: two thirds of the CPU threads (using all of them makes frames stall); the graphics card needs hardly any.
t=$(( $(nproc) * 2 / 3 )); [ "$SCE_RENDERER" != gl ] || t=2; [ "$t" -ge 1 ] || t=1
exec env PSPRECOMP_WINDOW=1 SCE_RENDERER="$SCE_RENDERER" PSPRECOMP_RASTER_THREADS="${PSPRECOMP_RASTER_THREADS:-$t}" ${1:+SCE_MAP="$1"} build/game/splintercell game > logs/play.txt 2>&1
