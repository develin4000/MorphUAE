// std::string's code, instantiated here: libstdc++'s own copy
// (string-inst.o) is built with exceptions and would pull in its exception
// runtime and libnix's stdio, neither of which a library without startup
// code can have. With exceptions off its failures go to runtime.cpp's
// std::__throw_* functions. The linker takes these definitions, so it never
// looks for libstdc++'s.
#include <string>

template class std::basic_string<char>;
