/*
 * Register arguments of library entry points for m68k-amigaos-gcc (bebbo).
 * Force-included into every 68k source file by the Makefile.
 */
#ifndef PPCN_COMPAT_H
#define PPCN_COMPAT_H

#define __REGD0(x) x __asm("d0")
#define __REGD1(x) x __asm("d1")
#define __REGD2(x) x __asm("d2")
#define __REGD3(x) x __asm("d3")
#define __REGA0(x) x __asm("a0")
#define __REGA1(x) x __asm("a1")
#define __REGA2(x) x __asm("a2")
#define __REGA6(x) x __asm("a6")

#endif
