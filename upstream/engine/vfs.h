// Virtual file system over a mod stack. Same rules as tools/con.py Vfs.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

#include "rfa.h"

namespace obf {

class Vfs {
public:
    // Mounts every archive in Mods/<mod>/init.con's addModPath list (first = highest priority).
    void mount_mod(const std::string& game_dir, const std::string& mod);
    // Later mounts override earlier ones; patches (x_001.rfa) override their base archive.
    void mount(const std::string& mod_dir);
    void add(const std::string& path, std::vector<uint8_t> data);  // in-memory file; overrides archives
    bool has(const std::string& path) const;
    std::vector<uint8_t> read(const std::string& path) const;
    static inline void (*on_read)(const std::string& path) = nullptr;  // tests: told of every file read (late reads stop the game)
    size_t size() const { return files_.size() + mem_.size(); }
    std::vector<std::string> paths(const std::string& prefix) const;  // keys starting with prefix

    const std::vector<std::string>& mods() const { return mods_; }  // the mounted folders, the base game first
    std::vector<std::string> levels() const;                        // level archives as their files are spelled, patches left out, each once

    static std::string key(std::string path);  // lower case, '/' separators

private:
    std::unordered_map<std::string, RfaEntry> files_;
    std::unordered_map<std::string, std::vector<uint8_t>> mem_;
    std::vector<std::string> mods_, levels_;
};

}  // namespace obf
