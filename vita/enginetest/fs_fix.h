// std::filesystem::remove_all fails on the Vita ("Directory not empty"). Only upstream's test uses it: give the test
// one that closes each folder before deleting it. Not used by the engine.
#pragma once
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include <filesystem>
#include <vector>

namespace std::filesystem {
inline uintmax_t vita_remove_all(const path& p) {
    if (!exists(p)) return 0;
    if (!is_directory(p)) return sceIoRemove(p.c_str()) >= 0;
    vector<path> inside;
    for (auto& e : directory_iterator(p)) inside.push_back(e.path());
    uintmax_t n = 0;
    for (auto& e : inside) n += vita_remove_all(e);
    return n + (sceIoRmdir(p.c_str()) >= 0);
}
}  // namespace std::filesystem
#define remove_all vita_remove_all
