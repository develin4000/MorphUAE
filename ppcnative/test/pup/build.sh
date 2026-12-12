#!/bin/sh
# Builds test/pup/pupload from host/pup.c's ELF loader.
cd "$(dirname "$0")"
sed -n '/^\/\* ---- The ELF loader/,/^\/\* ---- Helpers/p' ../../host/pup.c > loader.inc
gcc -O1 -g -Wall -Wno-unused -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -o pupload main.c
