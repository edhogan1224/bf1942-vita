// CON script interpreter. Spec: docs/formats/con.md; reference: tools/con.py (same model and rules).
#pragma once
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "vfs.h"

namespace obf {

struct ConObject {
    std::string type, name;  // templates: create <type> <name>; instances: name = template
    std::vector<std::pair<std::string, std::vector<std::string>>> props;  // method lower-cased
    bool deleted = false;
    std::string dir;  // folder of the script that created it (relative paths such as loadSoundScript)
};

class Con {
public:
    using Scope = std::unordered_map<std::string, std::string>;
    explicit Con(const Vfs& vfs) : vfs_(vfs) {}

    // Engine-side loading (docs/formats/con.md "What the engine loads by itself").
    void load_game();  // bf1942/game/init.con + every objects/** folder
    void load_level(const std::string& level, const std::string& mode = "conquest");

    void run(const std::string& target, const std::vector<std::string>& args = {}, const std::string& cur_dir = "");
    void execute(const std::string& text, Scope& scope, const std::string& cur_dir = "");
    std::string resolve(const std::string& target, const std::string& cur_dir) const;  // "" if missing

    // subsystem -> lower name -> template; node-based map, so references stay valid.
    std::unordered_map<std::string, std::unordered_map<std::string, ConObject>> templates;
    std::deque<ConObject> instances;  // deque: stable references while appending
    // Commands with no active object (renderer.*, textureManager.*): subsystem -> [(method, args)].
    std::unordered_map<std::string, std::vector<std::pair<std::string, std::vector<std::string>>>> settings;
    std::map<std::string, int> unknown, missing;
    // The object templates in the order this loader first created them (lower case).
    std::vector<std::string> numbered;
    // The numbers a server names templates by (CreateObject and the like): the original counts them up from 1 as
    // they are created (ObjectTemplateManager::createTemplate), and its Game::load runs the level's Init.con before
    // objects/, so the level's own first templates come first. server_templates()[n] is template n's name ("" for 0).
    // Checked on a 1.61 server, Berlin: soldier 1741, T34-85 2949, the four control points 3587 to 3590.
    const std::vector<std::string>& server_templates() const;
    int number_of(const std::string& name) const;  // -1: no such template
    // Creates of a name that was there already: "name type: first folder -> type folder". The original refuses
    // them (the first stays, and the lines that follow change nothing); so does this loader.
    std::vector<std::string> recreated;
    std::string level_dir, mode;  // mode: the game mode load_level ran (lower case)

private:
    void command(const std::string& name, const std::vector<std::string>& args);
    bool test(const std::vector<std::string>& tok, const Scope& scope);
    const Vfs& vfs_;
    std::unordered_map<std::string, ConObject*> active_;
    size_t init_from_ = 0, init_to_ = 0;  // the part of `numbered` the level's Init.con made
    bool in_init_ = false;
    mutable std::vector<std::string> server_;
    mutable std::unordered_map<std::string, int> numbers_;
    mutable size_t server_of_ = static_cast<size_t>(-1);  // what `numbered` held when server_ was made
    int depth_ = 0;                  // run/include nesting; cycles in mod scripts would otherwise overflow the stack
    std::vector<std::string> args_;  // arguments of the script running now
    std::string dir_;                // folder of the script running now
};

std::string lower(std::string s);

}  // namespace obf
