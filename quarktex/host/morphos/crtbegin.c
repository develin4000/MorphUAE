/*
 * The start of the library's lists of global constructors and destructors
 * (host/morphos/runtime.cpp runs them). The linker puts the .ctors and
 * .dtors of a file named crtbegin.o first and those of crtend.o last
 * (ldscripts/morphos.x), as for gcc's own crtbegin/crtend, which a library
 * without startup code does not link.
 */
typedef void (*qt_function)(void);

qt_function __qt_ctors_begin[1] __attribute__((section(".ctors"), used)) = {(qt_function) -1};
qt_function __qt_dtors_begin[1] __attribute__((section(".dtors"), used)) = {(qt_function) -1};
