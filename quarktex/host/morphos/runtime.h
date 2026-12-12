// Runtime support of the MorphOS host library (host/morphos/runtime.cpp).
#ifndef QUARKTEX_MORPHOS_RUNTIME_H
#define QUARKTEX_MORPHOS_RUNTIME_H

// The memory pool and dos.library; open before anything allocates, close
// when the library goes away (which frees whatever was still allocated).
bool qt_runtime_open();
void qt_runtime_close();

// The library's global constructors, once, after qt_runtime_open (they may
// allocate); qt_runtime_close runs the destructors.
void qt_run_constructors();
void qt_run_destructors();

// Appends a line to QuarkTexNGLog.txt.
void qt_log_line(const char* line);

// Logs the message and stops the calling task: for failures the host code
// has no way to report (out of memory).
void qt_fatal(const char* message) __attribute__((noreturn));

#endif
