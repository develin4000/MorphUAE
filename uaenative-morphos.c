/*
 * MorphUAE - UAE Native Interface (UNI): native libraries on MorphOS
 *
 * A UNI library is a native MorphOS library, <name>.library, whose base is
 * a struct UniMorphOSBase (uni_morphos.h). It is looked for in the
 * emulator's own drawer first (PROGDIR:Libs/), then in LIBS:.
 *
 * Kept apart from uaenative.c because the MorphOS headers and UAE's
 * sysdeps.h do not mix.
 */

#include <exec/libraries.h>
#include <exec/execbase.h>
#include <proto/exec.h>

#include <stdio.h>
#include <string.h>

#include "uni_morphos.h"

extern void write_log (const char *, ...);

void *uni_os_open (const char *name)
{
	char path[300];
	struct Library *base = NULL;
	struct UniMorphOSBase *uni;
	int i;

	/* OpenLibrary uses a copy already in memory whatever the path, so a
	 * newly installed file would be ignored: drop an unused old copy
	 * first. Its expunge refuses while it is busy (a stopped PPC task
	 * still runs its code); then it stays until MorphOS restarts. */
	snprintf (path, sizeof path, "%s.library", name);
	Forbid ();
	base = (struct Library *) FindName (&SysBase->LibList, (CONST_STRPTR) path);
	if (base && base->lib_OpenCnt == 0) {
		RemLibrary (base);
		base = (struct Library *) FindName (&SysBase->LibList, (CONST_STRPTR) path);
	} else
		base = NULL;
	Permit ();
	if (base)
		write_log ("uni: %s is in memory already (version %d.%d): a newer file is used only after MorphOS restarts\n",
			path, base->lib_Version, base->lib_Revision);
	base = NULL;

	for (i = 0; i < 2 && !base; i++) {
		snprintf (path, sizeof path, i == 0 ? "PROGDIR:Libs/%s.library" : "%s.library", name);
		base = OpenLibrary ((CONST_STRPTR) path, 0);
		write_log ("uni: %s %s\n", path, base ? "opened" : "not found");
	}
	if (!base)
		return NULL;

	uni = (struct UniMorphOSBase *) base;
	if (base->lib_PosSize < sizeof (struct UniMorphOSBase) || uni->uni_magic != UNI_MORPHOS_MAGIC
		|| uni->uni_abi != UNI_MORPHOS_ABI || !uni->uni_symbol) {
		write_log ("uni: %s is not a UNI library for MorphOS (ABI %d)\n", path, UNI_MORPHOS_ABI);
		CloseLibrary (base);
		return NULL;
	}
	return base;
}

void *uni_os_symbol (void *library, const char *name)
{
	struct UniMorphOSBase *uni = (struct UniMorphOSBase *) library;
	return library ? uni->uni_symbol (name) : NULL;
}

void uni_os_close (void *library)
{
	if (library)
		CloseLibrary ((struct Library *) library);
}
