// Force-included into every C++ file of the Vita build: POSIX pieces newlib lacks or hides.
#pragma once
#include <alloca.h>
#include <cerrno>
#include <malloc.h>
extern "C" inline int posix_memalign(void** out, size_t alignment, size_t size) {
    void* p = memalign(alignment, size);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}
