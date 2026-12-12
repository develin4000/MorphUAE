#!/bin/sh
# Host check of the demos (demos/README.txt): builds each demo natively
# against soft.c, a software renderer with the backends' rules, and writes
# a picture of one frame to hostcheck/out/<demo>.ppm. Needs gcc; the
# shim/ headers stand in for the Amiga ones. Run from quarktex/demos/.
set -e
cd "$(dirname "$0")"
mkdir -p out
for d in gears:60 ring:60 warp:200 info:0; do
	name=${d%%:*}; frame=${d##*:}
	gcc -O2 -w -include math.h -Ishim -I.. -o out/$name soft.c ../$name.c -lm
	./out/$name $frame out/$name.ppm
done
