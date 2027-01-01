// The game behind the menus: the functions they call, the lists and values they show, the options kept on disk.
// Spec: docs/formats/meme.md (Functions)
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "campaign.h"
#include "menu.h"

namespace obf {

struct Level {
    std::string file, name;  // archive name; name shown
    std::string thumbnail;   // as the menus name pictures
};

// The game and its expansions, as the Custom Game page lists them: each folder of Mods/ with an init.con.
struct CustomGame {
    std::string folder, name, version, info, url;
};
std::vector<CustomGame> custom_games(const std::string& game_dir);

namespace net {
class Browser;
}
// A server as the Multiplay pages list it.
struct ServerLine {
    std::string address;  // four numbers with dots
    int port = 14567, query_port = 23000;
    std::string name, map, mode, mod;
    int players = 0, most = 0, ping = -1;  // ping: ms, -1 not known
    bool password = false, answered = false;
};

class Front {
public:
    // save_dir: where options.cfg lives; mod: the folder of the game now running
    Front(Menu& menu, const Vfs& vfs, const std::string& game_dir, const std::string& save_dir, const std::string& mod = "bf1942");
    ~Front();

    std::function<void(const std::string& item)> sound;  // Highlight, Ok, Check, UnCheck
    std::function<void(const std::string& line)> log;
    std::vector<Level> levels;
    std::string start;    // a battle was asked for: its level
    bool start_campaign = false;  // it is the campaign's
    Campaign campaign;    // the chosen side's
    bool quit = false;
    std::vector<CustomGame> games;
    std::string activate;  // another game was asked for: its folder

    // The Multiplay pages. Internet: the servers of <save_dir>/servers.txt (a line each: address[:game port] [query
    // port]), each asked what it plays; the master server's list is not read yet. Local: whoever on the local network
    // answers a broadcast. tick() once a frame carries the questions and answers.
    const std::vector<ServerLine>& servers(bool lan) const { return lines_[lan ? 1 : 0]; }
    bool asking(bool lan) const { return asking_[lan ? 1 : 0]; }
    void tick(uint32_t now_ms);
    bool online_open = false;  // JOIN on those pages does something (not in this release: see FIDELITY.md)
    std::string join;          // a server was asked for: "address port"

    double option(const std::string& name) const;  // a menu value, e.g. "Options/Sound/MasterVolume"
    SingleGame rules(bool of_campaign) const;       // from the pages' settings
    Campaign current() const;                       // the campaign, a new one with the page's settings
    void save() const;

private:
    Menu& m_;
    const Vfs& vfs_;
    std::string file_, dir_, mod_;
    std::unique_ptr<net::Browser> browse_[2];  // internet, local
    std::vector<ServerLine> lines_[2];
    bool asking_[2] = {false, false};
    std::string said_[2];
    uint32_t now_ = 0;
    void ask(bool lan);
    void load();
    void controls();
    void pick(const std::string& list, const std::string& map);
    void show_campaign();
    void show_battle();
    void show_game();
    void call(const std::string& f);
};

}  // namespace obf
