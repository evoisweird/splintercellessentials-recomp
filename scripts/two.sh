#!/bin/sh
# two.sh start|press WHO BUTTONS [X Y] [SECONDS]|look NAME|stop  - two hidden copies, a and b, each with its own save, in build/two
# LAN='delay 2ms' two.sh start: as if on two PCs (10.77.0.1 and .2) with that network between them (tc netem words). ENV_a, ENV_b: for one copy only
B=${B:-${TWO:-$HOME/splintercell-recomp/build/two}}
case $1 in
start) [ ! -e $B/a/pid ] || "$0" stop > /dev/null 2>&1; for w in a b; do d=$B/$w; mkdir -p $d/host $d/shots; rm -f $d/shots/*; [ -e $d/game ] || ln -s ~/splintercell-recomp/game $d/game; cp ~/splintercell-recomp/host/VCSNative.ini $d/host/
  [ -d $d/host/SAVEDATA ] || cp -a ~/splintercell-recomp/host/SAVEDATA $d/host/; echo 0 > $d/pad; done
  export B; if [ -n "$LAN" ]; then setsid unshare -Urnm "$0" lan > $B/lan.txt 2>&1 < /dev/null & else "$0" run a; "$0" run b; fi;;
lan) echo $$ > $B/lan.pid; mount -t tmpfs t /run; mkdir /run/netns; ip netns add pc2; ip link add name lan1 type veth peer name lan2 netns pc2; ip link set lo up; ip addr add 10.77.0.1/24 brd + dev lan1; ip link set lan1 up
  for c in 'ip link set lo up' 'ip addr add 10.77.0.2/24 brd + dev lan2' 'ip link set lan2 up' "tc qdisc add dev lan2 root netem $LAN"; do ip netns exec pc2 $c; done; tc qdisc add dev lan1 root netem $LAN; ip -br addr
  "$0" run a; nsenter --net=/run/netns/pc2 "$0" run b; sleep ${T:-1500};;
run) d=$B/$2; cd $d; eval "extra=\$ENV_$2"
  env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy PSPRECOMP_WINDOW=1 SCE_RENDERER=gl PSPRECOMP_RASTER_THREADS=2 SCE_NO_MOVIES=1 SCE_NET_DIAG=1 SCE_NET_POSITIONS=1 SCE_PAD=$d/pad SCE_GL_SHOTS=$d/shots SCE_GL_SHOT_EVERY=20 \
    $NET_ENV $extra setsid timeout -k 3 ${T:-1500} ~/splintercell-recomp/build/game/splintercell game > $d/log.txt 2>&1 < /dev/null & echo $! > $d/pid;;
press) for w in $(echo $2 | sed 's/./& /g'); do echo "$3 ${4:-0} ${5:-0}" > $B/$w/pad; done; sleep ${6:-0.15}; for w in $(echo $2 | sed 's/./& /g'); do echo 0 > $B/$w/pad; done;;
look) for w in a b; do ls $B/$w/shots/*.ppm > /dev/null 2>&1 || { magick -size 700x397 xc:black $B/$w.png; continue; }; f=$(ls -t $B/$w/shots/*.ppm | sed -n 2p); magick $f -resize 700x $B/$w.png; ls -t $B/$w/shots/*.ppm | tail -n +4 | xargs -r rm; done; magick $B/a.png $B/b.png +append $B/$2.png; tail -qn 0 /dev/null; for w in a b; do echo "$w: $(grep '^\[net\]' $B/$w/log.txt | tail -3 | tr '\n' '|')"; done;;
stop) for w in a b; do kill $(cat $B/$w/pid) 2>/dev/null; done; [ ! -e $B/lan.pid ] || { kill -- -$(cat $B/lan.pid) 2>/dev/null; rm $B/lan.pid; }; sleep 1; for w in a b; do tail -2 $B/$w/log.txt; done;;
esac
