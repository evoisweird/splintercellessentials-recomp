#!/bin/sh
# two.sh start|press WHO BUTTONS [X Y] [SECONDS]|look NAME|stop  - two hidden copies, a and b, each with its own save, in build/two
B=${TWO:-$HOME/splintercell-recomp/build/two}
case $1 in
start) for w in a b; do d=$B/$w; mkdir -p $d/host $d/shots; rm -f $d/shots/*; [ -e $d/game ] || ln -s ~/splintercell-recomp/game $d/game; cp ~/splintercell-recomp/host/VCSNative.ini $d/host/
  [ -d $d/host/SAVEDATA ] || cp -a ~/splintercell-recomp/host/SAVEDATA $d/host/; echo 0 > $d/pad
  (cd $d; exec env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 SCE_RENDERER=gl PSPRECOMP_RASTER_THREADS=2 SCE_NO_MOVIES=1 SCE_NET_DIAG=1 SCE_NET_POSITIONS=1 SCE_PAD=$d/pad SCE_GL_SHOTS=$d/shots SCE_GL_SHOT_EVERY=20 \
    ${NET_ENV} setsid timeout -k 3 ${T:-1500} ../../game/splintercell game > $d/log.txt 2>&1 < /dev/null & echo $! > $d/pid); done;;
press) for w in $(echo $2 | sed 's/./& /g'); do echo "$3 ${4:-0} ${5:-0}" > $B/$w/pad; done; sleep ${6:-0.15}; for w in $(echo $2 | sed 's/./& /g'); do echo 0 > $B/$w/pad; done;;
look) for w in a b; do f=$(ls -t $B/$w/shots/*.ppm | sed -n 2p); magick $f -resize 700x $B/$w.png; ls -t $B/$w/shots/*.ppm | tail -n +4 | xargs -r rm; done; magick $B/a.png $B/b.png +append $B/$2.png; tail -qn 0 /dev/null; for w in a b; do echo "$w: $(grep '^\[net\]' $B/$w/log.txt | tail -3 | tr '\n' '|')"; done;;
stop) for w in a b; do kill $(cat $B/$w/pid) 2>/dev/null; done; sleep 1; for w in a b; do tail -2 $B/$w/log.txt; done;;
esac
