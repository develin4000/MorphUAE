// The parts of the UAE Native Interface (include/uni_common.h in WinUAE and
// FS-UAE) that the host library uses.
#ifndef QUARKTEX_UNI_H
#define QUARKTEX_UNI_H

#include <cstdint>

#ifdef _WIN32
#define QT_EXPORT extern "C" __declspec(dllexport)
#define QT_EXPORT_VARIABLE extern "C" __declspec(dllexport)
#else
// MorphOS: the library looks its functions up by name itself
// (host/morphos/library.c, uni_morphos.h).
#ifndef __cdecl
#define __cdecl
#endif
#define QT_EXPORT extern "C"
#define QT_EXPORT_VARIABLE extern "C"
#endif

// Registers passed by uaenative.library call_function.
struct uni {
	int32_t d1, d2, d3, d4, d5, d6, d7;
	int32_t a1, a2, a3, a4, a5;
	int32_t a7;
};

// Set by the emulator after it has loaded the library.
typedef void* (__cdecl *uni_resolve_function)(uint32_t ptr);
QT_EXPORT_VARIABLE uni_resolve_function uni_resolve;

// Host pointer for an Amiga address.
template <typename T> inline T* amiga(int32_t address) {
	return static_cast<T*>(uni_resolve(static_cast<uint32_t>(address)));
}

#endif
