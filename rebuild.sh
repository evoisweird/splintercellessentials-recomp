#!/bin/sh
# rebuild.sh DISC.ISO - build the game from nothing but this repository and your own disc image (ULUS-10070).
# Steps that are already done are skipped; delete a step's output folder to redo it.
set -e
cd "$(dirname "$0")"; iso=$1; J=${JOBS:-10}
need_iso() { [ -f "$iso" ] || { echo "usage: ./rebuild.sh DISC.ISO"; exit 1; }; }
echo "1/5 build container"
podman image exists splintercell-dev || podman build -t splintercell-dev -f Containerfile .
echo "2/5 PSPRecomp, the translator"
if [ ! -d tools/PSPRecomp ]; then
  mkdir -p tools; tar -xJf third_party/PSPRecomp-f6e7d41.tar.xz -C tools
  patch -s -p1 -d tools/PSPRecomp < patches/psprecomp.patch
fi
mkdir -p build logs analysis
./dev.sh sh -c "cmake -S tools/PSPRecomp -B build/framework -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_PROFILE= > /dev/null && ninja -C build/framework -j$J > build/framework.log"
echo "3/5 unpack the disc"
if [ ! -f game/files.tsv ]; then
  need_iso; mkdir -p game; python3 -I scripts/extract.py "$iso" game; python3 -I scripts/extract_all.py "$iso" game
fi
echo "4/5 translate the two game programs to C++"
for p in "SPLINTERCELL generated" "SPLINTERCELL_M generated_m"; do
  set -- $p
  [ -f "$2/generated_registry.cpp" ] || { mkdir -p "$2"
    ./dev.sh build/framework/psp_recomp "game/PSP_GAME/USRDIR/SYSTEM/$1.PRX" --auto "$2" 0x08804000 0x4000 > "analysis/$2.txt" 2>&1; }
done
echo "5/5 compile (several minutes the first time)"
./dev.sh sh -c "cmake -S . -B build/game -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null && ninja -C build/game -j$J splintercell splintercell_m > build/game.log"
echo "Done. Start it with ./play.sh"
