#!/bin/sh
# Print the disassembly of functions whose name contains $1
awk -v n="$1" '/^[0-9a-f]+ </{p=index($0,n)>0} p' ~/splintercell-recomp/analysis/sc.asm
