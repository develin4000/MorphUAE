#!/bin/sh
# Builds the test guest and libjit.so (see jittest.py).
set -e
cd "$(dirname "$0")"
ppc-morphos-gcc-9 -noixemul -O2 -mcpu=powerpc -fno-pic -ffreestanding -fno-builtin -fno-asynchronous-unwind-tables -c guest.c -o guest.o
/gg/ppc-morphos/bin/ld -T link.ld -e guest -o guest.elf guest.o
python3 -I reloc.py guest.elf guest.bin 0x2dd40000
gcc -Wall -O2 -shared -fPIC -o libjit.so shim.c ../../host/jit.c
