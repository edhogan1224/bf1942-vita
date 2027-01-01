// The single-player campaign: which battle comes next, the score, how it ends, the saved progress. One per side.
// Spec: docs/formats/campaign.md
#pragma once
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "vfs.h"

namespace obf {

// What the player did in a battle, for the result and campaign pages.
struct Tally {
    enum Kind { Tank, Plane, Support, Stationary, Carrier, Destroyer, Battleship, Submarine, kKinds };
    int fired = 0, hits = 0, score = 0, kills = 0, deaths = 0;
    std::array<int, kKinds> destroyed{};
    int all_destroyed() const;
    void add(const Tally& t);
};

// The rules of one single-player battle, from the menus' four-step settings (1 easy .. 4 impossible).
struct SingleGame {
    float skill = 0.5f;              // of the bots, 0 .. 1
    float own = 1, enemy = 1;        // weights of the two sides' numbers
    int death_tickets = 1;           // what each death of the player costs
    int percent = 100;               // of the level's own number of soldiers
    static SingleGame from(int ai_skill, int bot_ratio, int lives, int percent);
    int players(int level_players) const;  // both sides, the player included
};

struct Campaign {
    struct Battle {
        bool played = false;
        int grade = 0;  // 1 minor, 2 major, 3 total; below 0: lost; 0: a draw
        Tally tally;
    };
    std::vector<std::string> order;  // bf1942/game/campaignmaplist.con
    std::vector<Battle> battles;     // one for each of the order
    std::array<int, 5> settings{2, 2, 2, 3, 100};  // AI skill, ratio, lives, difficulty, percentage of bots
    int team = 2, mission = 0, score = 2;
    int ending = 0;  // 0 not over; 1-3 Allied total, major, minor victory, 4-6 Axis's; 7-9 Allied total, major, minor defeat, 10-12 Axis's
    bool saved = false;

    static std::vector<std::string> read_order(const Vfs& vfs);
    static Campaign load(const Vfs& vfs, const std::string& dir, int team);  // a new one if none is saved
    bool save(const std::string& dir);
    static void erase(const std::string& dir, int team);

    const std::string& map() const { return order.at(static_cast<size_t>(mission)); }
    bool over() const { return ending != 0; }
    void fought(int grade, const Tally& t);  // the battle's result: the score, then the next mission or the end
    int percent() const;                     // the status bar, 0 .. 100
    Tally total() const;
    std::string ending_key() const;          // DEBRIEFING_ALLIED_TOTAL_VICTORY, ...
};

std::string result_key(int grade);  // DEBRIEFING_MINOR_VICTORY, ...

}  // namespace obf
