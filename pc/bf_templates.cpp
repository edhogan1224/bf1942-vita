// The object templates' numbers, as a server gives them: bf_templates <BF1942_DIR> <mod> <level|-> <mode> [number or name]...
// Without numbers or names: all of them, one a line.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "con_script.h"
#include "vfs.h"

using namespace obf;

int main(int argc, char** argv) {
    if (argc < 5) return std::fprintf(stderr, "usage: bf_templates <BF1942_DIR> <mod> <level|-> <mode> [number or name]...\n"), 1;
    Vfs vfs;
    vfs.mount_mod(argv[1], argv[2]);
    Con con(vfs);
    con.load_game();
    const size_t game = con.numbered.size();
    if (std::string(argv[3]) != "-") con.run("bf1942/game/materialmanagersettings.con"), con.run("animations/animationstates.con"), con.load_level(argv[3], argv[4]);
    std::fprintf(stderr, "%zu templates from objects/, %zu with the level; %zu creates of a name already there\n", game, con.numbered.size(), con.recreated.size());
    if (std::getenv("AGAIN"))
        for (auto& r : con.recreated) std::fprintf(stderr, "  again: %s\n", r.c_str());
    const std::vector<std::string>& all = con.server_templates();
    auto line = [&](int n) {
        const ConObject& o = con.templates.at("objecttemplate").at(all[static_cast<size_t>(n)]);
        std::printf("%d %s %s %s\n", n, o.name.c_str(), o.type.c_str(), o.dir.c_str());
    };
    if (argc == 5)
        for (size_t i = 1; i < all.size(); ++i) line(static_cast<int>(i));
    for (int i = 5; i < argc; ++i) {
        char* end = nullptr;
        const long n = std::strtol(argv[i], &end, 10);
        if (!*end && n >= 1 && n < static_cast<long>(all.size())) line(static_cast<int>(n));
        else if (con.number_of(argv[i]) >= 0) line(con.number_of(argv[i]));
        else std::printf("%s: none\n", argv[i]);
    }
    return 0;
}
