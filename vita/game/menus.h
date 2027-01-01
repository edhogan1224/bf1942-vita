// The game's own main menu on the Vita: pointer by left stick, d-pad or touch; Cross chooses, Circle goes back.
#pragma once
#include <map>
#include <memory>
#include <string>

#include "audio.h"
#include "front.h"
#include "game.h"
#include "vfs.h"

struct MenuResult {
    std::string map;  // the battle to start; empty: leave the game
    int team = 2;
    bool campaign = false;
    std::string mod;  // or another game to change to: its folder in Mods/
};

// What the options pages set, for the battle.
struct Options {
    float volume = 1;                                 // 0: off
    int sound_hz = 44100;                             // Sound Quality: 11025, 22050 or 44100
    float look[3] = {1, 1, 1};                        // on foot, land and sea, air: 1 at the game's own default
    bool invert[3] = {false, false, true};
    float map_alpha = 1;
    float cross[3] = {1, 1, 0};  // the crosshair
    static Options from(const obf::Front& f);
};

// The original's page before a battle: the orders, LOAD, the bar, PLAY. stage(): what comes next runs to `percent` in
// about `seconds`; draw() as often as it can. by_itself: presses the buttons after a moment (self-test).
class LoadingScreen {
public:
    LoadingScreen(const obf::Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& level, int team, bool campaign, bool by_itself);
    ~LoadingScreen();
    bool ask_load();  // false: ABORT
    bool ask_play();
    void stage(float percent, float seconds);
    void draw();  // at most four times a second; also while textures are being read

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// The original's page after a battle; after: the campaign as it stands now, if it is one.
enum class After { Done, Replay, Next };
After run_result(const obf::Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& level, const obf::Game& game, obf::Mixer& mixer, const obf::Campaign* after, bool tour);
void run_ending(const obf::Vfs& vfs, const std::map<std::string, std::string>& words, const obf::Campaign& c);  // the war is over

// save_dir: the options and campaigns. tour 4: the lists (a finger's drag over the maps, Multiplay's pages), pictures
// menu0..3. tour 1: plays a fixed round through the pages by itself and saves pictures
// menu0.rgba...; 2: starts Omaha Beach as an Instant Battle by itself; 3: starts the campaign.
MenuResult run_menu(const obf::Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& save_dir, const std::string& mod, Options& options, int tour);
