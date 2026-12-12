// What the host code needs from a C and C++ runtime, for a MorphOS library
// without startup code (host/morphos/library.c): memory from one
// semaphore-protected pool, operator new and delete, global constructors
// and destructors, the few functions libstdc++'s headers call when
// exceptions are off, and the log file.
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>
#include "runtime.h"

namespace {
	APTR pool = 0;
	// The log's name once found (PROGDIR: or T:), 0 before the first line
	// or when neither could be written.
	const char* logName = 0;
	bool logTried = false;
	struct SignalSemaphore logLock;
	bool logLockReady = false;
	bool constructed = false;
}

// The lists between host/morphos/crtbegin.c's and crtend.c's markers, as
// gcc's own crtbegin/crtend have them: constructors run from the last to
// the first, destructors from the first to the last.
typedef void (*qt_function)(void);
extern "C" qt_function __qt_ctors_begin[], __qt_ctors_end[], __qt_dtors_begin[], __qt_dtors_end[];

void qt_run_constructors() {
	if (constructed || !pool) return;
	constructed = true;
	for (qt_function* f = __qt_ctors_end - 1; f > __qt_ctors_begin; --f) (*f)();
}

void qt_run_destructors() {
	if (!constructed) return;
	constructed = false;
	for (qt_function* f = __qt_dtors_begin + 1; f < __qt_dtors_end; ++f) (*f)();
}

struct DosLibrary* DOSBase = 0;

bool qt_runtime_open() {
	if (!pool) pool = CreatePool(MEMF_ANY | MEMF_SEM_PROTECTED, 65536, 16384);
	if (!DOSBase) DOSBase = reinterpret_cast<struct DosLibrary*>(OpenLibrary("dos.library", 36));
	if (!logLockReady) {
		InitSemaphore(&logLock);
		logLockReady = true;
	}
	return pool && DOSBase;
}

void qt_runtime_close() {
	qt_run_destructors();
	logName = 0;
	logTried = false;
	if (DOSBase) CloseLibrary(reinterpret_cast<struct Library*>(DOSBase));
	DOSBase = 0;
	// Everything allocated from the pool goes with it.
	if (pool) DeletePool(pool);
	pool = 0;
}

// The log goes next to the emulator (PROGDIR:, as WinUAE writes it into its
// own directory), else to T:. New on the first line after the library is
// loaded; each line is then appended and the file closed again. The library
// stays in memory after the emulator quits (until MorphOS expunges it), so a
// file kept open would stay locked and its length on disk out of date.
void qt_log_line(const char* line) {
	BPTR file = 0;
	if (!DOSBase || !logLockReady) return;
	ObtainSemaphore(&logLock);
	if (!logTried) {
		logTried = true;
		if ((file = Open("PROGDIR:QuarkTexNGLog.txt", MODE_NEWFILE))) logName = "PROGDIR:QuarkTexNGLog.txt";
		else if ((file = Open("T:QuarkTexNGLog.txt", MODE_NEWFILE))) logName = "T:QuarkTexNGLog.txt";
	} else if (logName && (file = Open(logName, MODE_READWRITE))) {
		Seek(file, 0, OFFSET_END);
	}
	if (file) {
		FPuts(file, line);
		FPutC(file, '\n');
		Close(file);
	}
	ReleaseSemaphore(&logLock);
}

extern "C" {
	void* malloc(size_t size) {
		return pool ? AllocVecPooled(pool, size ? size : 1) : 0;
	}

	void free(void* p) {
		if (p && pool) FreeVecPooled(pool, p);
	}

	void* calloc(size_t count, size_t size) {
		size_t bytes = count * size;
		if (size && bytes / size != count) return 0;
		void* p = malloc(bytes);
		if (p) memset(p, 0, bytes);
		return p;
	}

	// AllocVecPooled keeps the size before the block (as AllocVec does).
	void* realloc(void* p, size_t size) {
		if (!p) return malloc(size);
		if (!size) {
			free(p);
			return 0;
		}
		size_t old = reinterpret_cast<const ULONG*>(p)[-1] - sizeof(ULONG);
		void* q = malloc(size);
		if (q) {
			memcpy(q, p, old < size ? old : size);
			free(p);
		}
		return q;
	}

	// MorphOS environment variables (SetEnv), e.g. QUARKTEX_CHECK_ERRORS.
	// The value stays valid until the next call.
	char* getenv(const char* name) {
		static char value[256];
		if (!DOSBase || GetVar(name, value, sizeof(value), GVF_GLOBAL_ONLY) < 0) return 0;
		return value;
	}

	// Called for a pure virtual function or by a destructor list nobody runs.
	void __cxa_pure_virtual() {
		qt_fatal("pure virtual function called");
	}

	void* __dso_handle = 0;
}

// A library allocation that fails: there is no exception to throw, and the
// host code does not check every allocation. Stop this task rather than
// write through a null pointer into memory the system may own.
void qt_fatal(const char* message) {
	qt_log_line("Fatal: ");
	qt_log_line(message);
	Wait(0);
	for (;;) {}
}

void* operator new(std::size_t size) {
	void* p = malloc(size);
	if (!p) qt_fatal("out of memory");
	return p;
}

void* operator new[](std::size_t size) {
	return operator new(size);
}

void operator delete(void* p) noexcept {
	free(p);
}

void operator delete[](void* p) noexcept {
	free(p);
}

void operator delete(void* p, std::size_t) noexcept {
	free(p);
}

void operator delete[](void* p, std::size_t) noexcept {
	free(p);
}

// libstdc++'s containers call these on impossible sizes and bad indices.
namespace std {
	void __throw_length_error(const char* message) { qt_fatal(message); for (;;) {} }
	void __throw_bad_alloc() { qt_fatal("bad_alloc"); for (;;) {} }
	void __throw_bad_array_new_length() { qt_fatal("bad_array_new_length"); for (;;) {} }
	void __throw_logic_error(const char* message) { qt_fatal(message); for (;;) {} }
	void __throw_out_of_range(const char* message) { qt_fatal(message); for (;;) {} }
	void __throw_out_of_range_fmt(const char* message, ...) { qt_fatal(message); for (;;) {} }
}
