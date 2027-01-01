// Vita build: the renderer's OpenGL comes from vitaGL instead of libepoxy.
#pragma once
#include <cstring>
#include <vitaGL.h>
inline bool epoxy_has_gl_extension(const char* name) {
    const char* all = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    return all && std::strstr(all, name) != nullptr;
}
