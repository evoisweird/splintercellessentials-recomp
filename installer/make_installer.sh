#!/usr/bin/env bash
# Pack the installer into one file: dist/SplinterCellEssentialsInstaller.run
# It holds the port's source and the recompiler, and nothing from the game.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
top=$tmp/splintercell-installer; pay=$top/payload
mkdir -p "$pay"/{host,tools,licenses} "$root/dist"
cp "$root"/installer/{engine.py,gui.py,start.sh,play.sh,icon.svg,disc-files.txt} "$top"
cp "$root/play2.sh" "$top"
chmod +x "$top"/{start,play,play2}.sh
cp "$root/CMakeLists.txt" "$pay"
# Only what the repository knows: host/ on this computer also has saves and settings
(cd "$root" && git ls-files -z host) | tar cf - -C "$root" --null -T - | tar xf - -C "$pay"
tar xJf "$root/third_party/PSPRecomp-f6e7d41.tar.xz" -C "$pay/tools"
patch -s -p1 -d "$pay/tools/PSPRecomp" < "$root/patches/psprecomp.patch"
rm -rf "$pay"/tools/PSPRecomp/{profiles,tests,docs,.gitignore,tools/ghidra}
cp "$pay/tools/PSPRecomp/LICENSE" "$pay/licenses/PSPRecomp.txt"
find "$top" \( -name __pycache__ -o -name '*.orig' -o -name '*.rej' \) -prune -exec rm -rf {} +
if find "$top" | grep -iE '\.(prx|iso|cso|bin|dsl|pmf|at3|ttf|sfo)$|SAVEDATA|settings\.ini|/generated'; then
    echo "game data or saves in the package" >&2; exit 1
fi
out=$root/dist/SplinterCellEssentialsInstaller.run
cat > "$out.new" <<'X'
#!/bin/sh
# Splinter Cell Essentials installer. Unpacks itself to a temporary folder and starts.
dir=$(mktemp -d "${TMPDIR:-/tmp}/splintercell-installer.XXXXXX") || exit 1
trap 'rm -rf "$dir"' EXIT
trap 'exit 130' INT TERM HUP
tail -n +11 "$0" | tar xzf - -C "$dir" || { echo "This installer is damaged." >&2; exit 1; }
"$dir/splintercell-installer/start.sh" "$@"
exit $?
# ---- archive ----

X
[ "$(wc -l < "$out.new")" = 10 ]
tar czf - -C "$tmp" --owner=0 --group=0 splintercell-installer >> "$out.new"
chmod +x "$out.new"; mv "$out.new" "$out"
ls -lh "$out"
