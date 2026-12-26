#->=========================================<-
#->= MorphUAE - MUI'fied E-UAE for MorphOS =<-
#->=========================================<-
#->= Version  : 2.1                        =<-
#->= File     : Makefile                   =<-
#->= Author   : Stefan Blixth              =<-
#->= Compiled : 2026-12-14                 =<-
#->=========================================<-

#
# Application specific stuff
#
APPNAME		= MorphUAE
APP_MORPHOS	= $(APPNAME)
BIN_NAME	= $(APPNAME)
APP_MORPHOS_DB	= $(APP_MORPHOS)_db


#
# Compiler tools assign
#
CC_MORPHOS	= ppc-morphos-gcc-9
C++_MORPHOS	= ppc-morphos-g++-9
STRIP_MORPHOS	= ppc-morphos-strip
AR_MORPHOS	= ppc-morphos-ar
RANLIB_MORPHOS	= ppc-morphos-ranlib

#
# Libs and Objects
#
OBJ_MACHDEP	= support.o
LIB_MACHDEP	= libmachdep.a

OBJ_THREADDEP	= thread.o
LIB_THREADDEP	= libthreaddep.a

OBJ_GFXDEP	= morphos-win.o morphos-overlay.o morphos-tinygl.o morphos-p96.o LEDmcc.o
LIB_GFXDEP	= libgfxdep.a

OBJ_SOUNDDEP	= sound.o
LIB_SOUNDDEP	= libsounddep.a

OBJ_JOYDEP	= joystick.o
LIB_JOYDEP	= libjoydep.a

OBJ_GUIDEP	= morphos-gui.o
LIB_GUIDEP	= libguidep.a

OBJ_OSDEP	= od-main.o od-memory.o od-support.o ami-disk.o blkdev-amiga.o
LIB_OSDEP	= libosdep.a

OBJ_KEYMAP	= amiga_rawkeys.o
LIB_KEYMAP	= libkeymap.a

OBJ_DMS		= crc_csum.o getbits.o maketbl.o pfile.o tables.o u_deep.o u_heavy.o u_init.o u_medium.o u_quick.o u_rle.o
LIB_DMS		= libdms.a

OBJ_CAPS	= caps.o
LIB_CAPS	= libcaps.a

OBJ_CPUEMU	= cpuemu_0.o cpuemu_5.o cpuemu_6.o fpp.o softfloat/softfloat.o softfloat/softfloat_fpsp.o compstbl.o compemu_macroblocks_ppc.o compemu_compiler_ppc.o compemu_support.o
LIB_CPUEMU	= libcpuemu.a

OBJ_MAIN	= main.o newcpu.o memory.o events.o custom.o serial.o cia.o blitter.o autoconf.o traps.o ersatz.o keybuf.o expansion.o zfile.o cfgfile.o picasso96.o inputdevice.o gfxutil.o audio.o sinctable.o drawing.o native2amiga.o disk.o crc32.o savestate.o unzip.o uaeexe.o uaelib.o fdi2raw.o hotkeys.o ar.o driveclick.o enforcer.o misc.o missing.o readcpu.o blitfunc.o blittable.o cpustbl.o cpudefs.o writelog.o filesys.o fsdb.o fsusage.o hardfile.o filesys_unix.o fsdb_unix.o hardfile_unix.o bsdsocket.o bsdsocket-morphos.o scsi-none.o uaenative.o uaenative-morphos.o ppcboard.o gayle.o debug.o ppc_disasm.o identify.o


INCDIR		= ./include

#
# Platform specific compiler and linker flags 
#

# Two builds from the same sources:
#   make morphos  -> MorphUAE     generic PowerPC (G3/G4, e5500, ...)
#   make g5       -> MorphUAE-G5  G5 only: -D_ARCH_PWR4 uses the POWER4
#                                 instructions (mfocrf, ...) and avoids
#                                 mcrxr, which the G5 does not have.
# Both use the same object files, so switching between them rebuilds
# everything (see the "flavor" target).
FLAVOR		?= generic
ifeq ($(FLAVOR),g5)
CFLG_CPU	= -D_ARCH_PWR4
BIN_MORPHOS	= $(BIN_NAME)-G5
else
CFLG_CPU	=
BIN_MORPHOS	= $(BIN_NAME)
endif

CFLG_MOS	= -DHAVE_CONFIG_H -DUSE_SAVESTATE -DPICASSO96_SUPPORTED $(CFLG_CPU) -O2 -noixemul -Wno-unused -Wimplicit-function-declaration
#CPPFLG_MOS	= -DUSEDEBUG -D__AMIGADATE__=\"$(shell date "+%d.%m.%y")\"
#LFLG_MOS	= -lz -lm -ldebug
CPPFLG_MOS	= -D__AMIGADATE__=\"$(shell date "+%d.%m.%y")\"
LFLG_MOS	= -lz -lm

.PHONY:	clean usage bootrom cpuemu morphos g5 flavor binary \
	ppcnative ppcnative-clean quarktex quarktex-host quarktex-amiga quarktex-clean

# Running 'make' without arguments shows the usage text
.DEFAULT_GOAL := usage

#
# Boot ROM (filesys.asm -> filesys_bootrom.c), needs vasm
#
VASM		= vasmm68k_mot

bootrom:
	$(VASM) -Fbin -m68000 -spaces -quiet -no-opt -o filesys_bootrom.bin filesys.asm
	od -An -v -w8 -tx1 filesys_bootrom.bin | awk '{ printf " "; for (i = 1; i <= NF; i++) printf "db(0x%s);%s", $$i, (i < NF ? " " : ""); print "" } END { print "" }' > filesys_bootrom.c
	rm -f filesys_bootrom.bin

# CPU emulation (gencpu.c -> cpuemu_0/5/6.c, cpustbl.c, include/cputbl.h).
# gencpu is a host tool, so it is built with the native compiler.
CC_HOST		= gcc

gencpu_host: gencpu.c readcpu.c cpudefs.c missing.c
	printf '#include <stdio.h>\n#include <stdarg.h>\nvoid write_log (const char *f, ...) { va_list a; va_start (a, f); vfprintf (stderr, f, a); va_end (a); }\n' > gencpu_writelog.c
	$(CC_HOST) -O1 -w -Iinclude -o gencpu_host gencpu.c readcpu.c cpudefs.c missing.c gencpu_writelog.c
	rm -f gencpu_writelog.c

cpuemu: gencpu_host
	./gencpu_host --optimized-flags
	mv cputbl.h include/cputbl.h
	rm -f gencpu_host


usage:
	@echo ""
	@echo "  Application - $(APPNAME)"
	@echo " +-----------------------------------------------------------------------+"
	@echo " | clean           - Deletes all files in the obj & release-directories. |"
	@echo " | all             - Builds both MorphUAE and MorphUAE-G5.               |"
	@echo " | bootrom         - Builds filesys_bootrom.c from filesys.asm.          |"
	@echo " | cpuemu          - Regenerates cpuemu_*.c/cpustbl.c/cputbl.h (gencpu). |"
	@echo " +-----------------------------------------------------------------------+"
	@echo " | morphos         - Compiles MorphUAE, generic PowerPC (G4, e5500...).  |"
	@echo " | g5              - Compiles MorphUAE-G5, for G5 CPUs only.             |"
	@echo " | debug           - Compiles a debug-enabled binary for MorphOS.        |"
	@echo " +-----------------------------------------------------------------------+"
	@echo " | ppcnative       - ppcnative.library + 68k WarpOS/PowerUP libraries.   |"
	@echo " |                   (ppcnative/Makefile, into ppcnative/build/)         |"
	@echo " | ppcnative-clean - Cleans the ppcnative build.                         |"
	@echo " | quarktex        - quarktex-host and quarktex-amiga.                   |"
	@echo " | quarktex-host   - quarktexng.library (quarktex/build/morphos/).       |"
	@echo " | quarktex-amiga  - Warp3D, agl, minigl, ogles2 68k libraries           |"
	@echo " |                   (quarktex/build-local.sh, into build/amiga-local/)  |"
	@echo " | quarktex-clean  - Cleans both QuarkTex builds.                        |"
	@echo " +-----------------------------------------------------------------------+"
	@echo ""

all:	morphos g5

#
# The other parts of the project have their own makefiles: these targets only
# hand over to them.
#
ppcnative:
	$(MAKE) -C ppcnative

ppcnative-clean:
	$(MAKE) -C ppcnative clean

quarktex: quarktex-host quarktex-amiga

quarktex-host:
	$(MAKE) -C quarktex -f host/morphos/Makefile

quarktex-amiga:
	cd quarktex && ./build-local.sh

quarktex-clean:
	$(MAKE) -C quarktex -f host/morphos/Makefile clean
	rm -rf quarktex/build/amiga-local

clean:
	@echo "Cleaning up..."
	@echo ""
	rm -f *.a
	rm -f *.o
	rm -f softfloat/*.o
	rm -f .buildflavor
	@echo ""
	@echo "Done."

debug: 	$(LIB_MACHDEP) $(LIB_THREADDEP) $(LIB_GFXDEP) $(LIB_SOUNDDEP) $(LIB_JOYDEP) $(LIB_GUIDEP) $(LIB_OSDEP) $(LIB_KEYMAP) $(LIB_DMS) $(LIB_CAPS) $(LIB_CPUEMU) $(OBJ_MAIN)
	@echo ""
	@echo "Debug-enabled MorphOS binary sucessfully built..."
	@echo ""

morphos:
	@$(MAKE) --no-print-directory FLAVOR=generic flavor
	@$(MAKE) --no-print-directory FLAVOR=generic binary

g5:
	@$(MAKE) --no-print-directory FLAVOR=g5 flavor
	@$(MAKE) --no-print-directory FLAVOR=g5 binary

# The objects of the other build are not usable: remove them when the
# build type changes. .buildflavor holds the type the objects are for.
flavor:
	@if [ "`cat .buildflavor 2>/dev/null`" != "$(FLAVOR)" ]; then \
		echo "Build type is now $(FLAVOR): removing the old object files..."; \
		rm -f *.a *.o softfloat/*.o; \
		echo "$(FLAVOR)" > .buildflavor; \
	fi

binary: $(LIB_MACHDEP) $(LIB_THREADDEP) $(LIB_GFXDEP) $(LIB_SOUNDDEP) $(LIB_JOYDEP) $(LIB_GUIDEP) $(LIB_OSDEP) $(LIB_KEYMAP) $(LIB_DMS) $(LIB_CAPS) $(LIB_CPUEMU) $(OBJ_MAIN)
	@echo ""

	$(CC_MORPHOS) $(CFLG_MOS) -o $(BIN_MORPHOS) main.o newcpu.o memory.o events.o custom.o serial.o cia.o blitter.o autoconf.o traps.o ersatz.o keybuf.o expansion.o zfile.o cfgfile.o picasso96.o inputdevice.o gfxutil.o audio.o sinctable.o drawing.o native2amiga.o disk.o crc32.o savestate.o unzip.o uaeexe.o uaelib.o fdi2raw.o hotkeys.o ar.o driveclick.o enforcer.o misc.o missing.o readcpu.o libmachdep.a libjoydep.a libsounddep.a libgfxdep.a libguidep.a libkeymap.a libdms.a libcaps.a blitfunc.o blittable.o cpustbl.o cpudefs.o libcpuemu.a writelog.o filesys.o fsdb.o fsusage.o hardfile.o filesys_unix.o fsdb_unix.o hardfile_unix.o bsdsocket.o bsdsocket-morphos.o scsi-none.o uaenative.o uaenative-morphos.o ppcboard.o gayle.o debug.o ppc_disasm.o identify.o libthreaddep.a libosdep.a $(LFLG_MOS)
	$(STRIP_MORPHOS) $(BIN_MORPHOS)
	@echo "$(BIN_MORPHOS) ($(FLAVOR)) sucessfully built..."
	@echo ""


#OBJ_MAIN
main.o: main.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
newcpu.o: newcpu.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
memory.o: memory.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
events.o: events.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
custom.o: custom.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
serial.o: serial.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cia.o: cia.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
blitter.o: blitter.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
autoconf.o: autoconf.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
traps.o: traps.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
ersatz.o: ersatz.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
keybuf.o: keybuf.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
expansion.o: expansion.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
zfile.o: zfile.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cfgfile.o: cfgfile.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
picasso96.o: picasso96.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
inputdevice.o: inputdevice.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
gfxutil.o: gfxutil.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
audio.o: audio.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
sinctable.o: sinctable.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
drawing.o: drawing.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
native2amiga.o: native2amiga.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
disk.o: disk.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
crc32.o: crc32.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
savestate.o: savestate.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
unzip.o: unzip.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
uaeexe.o: uaeexe.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
uaelib.o: uaelib.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
fdi2raw.o: fdi2raw.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
hotkeys.o: hotkeys.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
ar.o: ar.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
driveclick.o: driveclick.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
enforcer.o: enforcer.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
misc.o: misc.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
missing.o: missing.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
readcpu.o: readcpu.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
blitfunc.o: blitfunc.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
blittable.o: blittable.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cpustbl.o: cpustbl.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cpudefs.o: cpudefs.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
writelog.o: writelog.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
filesys.o: filesys.c filesys_bootrom.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $< -o $@
fsdb.o: fsdb.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
fsusage.o: fsusage.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
hardfile.o: hardfile.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
filesys_unix.o: filesys_unix.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
fsdb_unix.o: fsdb_unix.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
hardfile_unix.o: hardfile_unix.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
bsdsocket.o: bsdsocket.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
bsdsocket-morphos.o: bsdsocket-morphos.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
ppcboard.o: ppcboard.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
gayle.o: gayle.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
uaenative.o: uaenative.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
uaenative-morphos.o: uaenative-morphos.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
scsi-none.o: scsi-none.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
debug.o: debug.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
ppc_disasm.o: ppc_disasm.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
identify.o: identify.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_CPUEMU): $(OBJ_CPUEMU)
	$(AR_MORPHOS) cru $(LIB_CPUEMU) $(OBJ_CPUEMU)
	$(RANLIB_MORPHOS) $(LIB_CPUEMU)


#OBJ_CPUEMU
cpuemu_0.o: cpuemu_0.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cpuemu_5.o: cpuemu_5.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
cpuemu_6.o: cpuemu_6.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
fpp.o: fpp.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
softfloat/softfloat.o: softfloat/softfloat.c
	$(CC_MORPHOS) -I. $(CFLG_MOS) -w -c $^ -o $@
softfloat/softfloat_fpsp.o: softfloat/softfloat_fpsp.c
	$(CC_MORPHOS) -I. $(CFLG_MOS) -w -c $^ -o $@
compstbl.o: compstbl.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
compemu_macroblocks_ppc.o: compemu_macroblocks_ppc.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
compemu_compiler_ppc.o: compemu_compiler_ppc.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
compemu_support.o: compemu_support.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_CAPS): $(OBJ_CAPS)
	$(AR_MORPHOS) cru $(LIB_CAPS) $(OBJ_CAPS)
	$(RANLIB_MORPHOS) $(LIB_CAPS)

$(OBJ_CAPS): caps.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_DMS): $(OBJ_DMS)
	$(AR_MORPHOS) cru $(LIB_DMS) $(OBJ_DMS)
	$(RANLIB_MORPHOS) $(LIB_DMS)

#OBJ_DMS

crc_csum.o: ./dms/crc_csum.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
getbits.o: ./dms/getbits.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
maketbl.o: ./dms/maketbl.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
pfile.o: ./dms/pfile.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
tables.o: ./dms/tables.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_deep.o: ./dms/u_deep.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_heavy.o: ./dms/u_heavy.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_init.o: ./dms/u_init.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_medium.o: ./dms/u_medium.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_quick.o: ./dms/u_quick.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
u_rle.o: ./dms/u_rle.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_KEYMAP): $(OBJ_KEYMAP)
	$(AR_MORPHOS) cru $(LIB_KEYMAP) $(OBJ_KEYMAP)
	$(RANLIB_MORPHOS) $(LIB_KEYMAP)

$(OBJ_KEYMAP): amiga_rawkeys.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_OSDEP): $(OBJ_OSDEP)
	$(AR_MORPHOS) cru $(LIB_OSDEP) $(OBJ_OSDEP)
	$(RANLIB_MORPHOS) $(LIB_OSDEP)

#OBJ_OSDEP
od-main.o: od-main.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
od-memory.o: od-memory.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
od-support.o: od-support.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
ami-disk.o: ami-disk.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@
blkdev-amiga.o: blkdev-amiga.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_GUIDEP): $(OBJ_GUIDEP)
	$(AR_MORPHOS) cru $(LIB_GUIDEP) $(OBJ_GUIDEP)
	$(RANLIB_MORPHOS) $(LIB_GUIDEP)

$(OBJ_GUIDEP):	morphos-gui.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_JOYDEP): $(OBJ_JOYDEP)
	$(AR_MORPHOS) cru $(LIB_JOYDEP) $(OBJ_JOYDEP)
	$(RANLIB_MORPHOS) $(LIB_JOYDEP)

$(OBJ_JOYDEP):	joystick.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_SOUNDDEP): $(OBJ_SOUNDDEP)
	$(AR_MORPHOS) cru $(LIB_SOUNDDEP) $(OBJ_SOUNDDEP)
	$(RANLIB_MORPHOS) $(LIB_SOUNDDEP)

$(OBJ_SOUNDDEP): sound.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_GFXDEP): $(OBJ_GFXDEP)
	$(AR_MORPHOS) cru $(LIB_GFXDEP) $(OBJ_GFXDEP)
	$(RANLIB_MORPHOS) $(LIB_GFXDEP)


#$OBJ_GFXDEP
morphos-win.o: morphos-win.c $(INCDIR)/morphos-overlay.h $(INCDIR)/morphos-tinygl.h $(INCDIR)/morphos-p96.h
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $< -o $@

morphos-overlay.o: morphos-overlay.c $(INCDIR)/morphos-overlay.h
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $< -o $@

morphos-tinygl.o: morphos-tinygl.c $(INCDIR)/morphos-tinygl.h
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $< -o $@

morphos-p96.o: morphos-p96.c $(INCDIR)/morphos-p96.h $(INCDIR)/picasso96.h
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $< -o $@

LEDmcc.o: LEDmcc.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_THREADDEP): $(OBJ_THREADDEP)
	$(AR_MORPHOS) cru $(LIB_THREADDEP) $(OBJ_THREADDEP)
	$(RANLIB_MORPHOS) $(LIB_THREADDEP)

$(OBJ_THREADDEP): thread.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


$(LIB_MACHDEP): $(OBJ_MACHDEP)
	$(AR_MORPHOS) cru $(LIB_MACHDEP) $(OBJ_MACHDEP)
	$(RANLIB_MORPHOS) $(LIB_MACHDEP)

$(OBJ_MACHDEP): support.c
	$(CC_MORPHOS) -I$(INCDIR) $(CPPFLG_MOS) $(CFLG_MOS) -c $^ -o $@


