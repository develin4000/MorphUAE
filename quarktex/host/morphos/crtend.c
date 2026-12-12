/* The end of the lists of global constructors and destructors
 * (host/morphos/crtbegin.c). */
typedef void (*qt_function)(void);

qt_function __qt_ctors_end[1] __attribute__((section(".ctors"), used)) = {0};
qt_function __qt_dtors_end[1] __attribute__((section(".dtors"), used)) = {0};
