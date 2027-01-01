// The console's C library does not know %zu (it prints "zu" and leaves the value for the next %s, which crashes).
// size_t is 32 bits here, so every printf is sent through this and prints it as %u. Linked with --wrap=printf.
#include <cstdarg>
#include <cstdio>

extern "C" int __wrap_printf(const char* fmt, ...) {
    char f[1024];
    size_t n = 0;
    for (const char* p = fmt; *p && n + 1 < sizeof f; ++p)
        if (!(*p == 'z' && p > fmt && p[-1] == '%')) f[n++] = *p;
    f[n] = 0;
    va_list ap;
    va_start(ap, fmt);
    const int r = std::vfprintf(stdout, f, ap);
    va_end(ap);
    return r;
}
