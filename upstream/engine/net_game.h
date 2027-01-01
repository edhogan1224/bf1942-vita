// A battle a server runs, shown by the game (GameOptions::net): the server's objects take the game's spare
// vehicles and soldiers, its flags and tickets become the game's, and the player's input goes out as the
// original's actions. What is and is not carried yet: docs/formats/network.md "The client's game".
#pragma once

#include <deque>
#include <map>
#include <set>
#include <string>

#include "game.h"
#include "net_session.h"

namespace obf::net {

// "bf1942/levels/berlin/" and "conquest.con" (SetLevel's words) as Con::load_level takes them: "berlin", "conquest".
void level_names(const std::string& level, const std::string& mode, std::string& map, std::string& game_mode);

class NetGame {
public:
    NetGame(Session& s, Game& g, const Con& con);
    ~NetGame();
    // One action for the server, from this frame's input; call 30 times a second, before Game::step. It also sets
    // the game's camera to the view the server will have of it (the server turns in steps of 0.06 degrees).
    void input(const GameInput& in);
    void sync();  // the server's world into the game; call every frame
    int asked_group = 0, asked_kit = 0;  // the last spawn request sent: the server's group from 1, the kit
    struct Counts {
        int vehicles = 0, soldiers = 0;  // of the server's, standing in the game now
        int no_spare = 0;                // the server's vehicles the game had no spare for (see `lacking`)
        int waiting = 0;                 // the server's living soldiers without a stand-in at the last look: the farthest from the player's eye
        int swaps = 0;                   // times a nearer soldier took a farther one's stand-in
        float order_gap = 0;             // tests: the farthest shown soldier less the nearest waiting one of its side, metres, the worst seen after a pass (15 or less if the nearest are shown)
        int corrections = 0;             // times the server's view differed from what was sent
        float corrected = 0;             // by how much in all, degrees
        int kill_lines = 0, wounds = 0;  // the server's kills and deaths put on the kill list; the player's own wounds marked
        int ammo_told = 0;               // times the server's count of a weapon of the player's went to the game
    } counts;
    std::map<std::string, int> lacking;  // template -> how often none was spare
    std::map<std::string, int> other;    // the server's objects of types not shown yet, by type
    std::vector<std::string> log;        // what came and went, for the tools (the newest 400 lines)
    int fit[5] = {}, fit_of = 0;         // tools: of fit_of states while turning, how many agree with the view sent 2 frames before .. 2 after
    bool correct = true;                 // tools: follow the server's view (off: only measure)
    std::vector<std::string> trace;      // tools: the first 150 states while turning: frame, the server's legs and twist, the view sent at that frame and around it
    float view_heading() const { return static_cast<float>(yaw_); }  // degrees, as sent

private:
    Session& s_;
    Game& g_;
    const Con& con_;
    struct Shown {
        int index = -1;
        bool soldier = false;
        float pos[3] = {}, quat[4] = {};
    };
    std::map<int, Shown> shown_;  // by networkable id
    std::set<int> passed_;        // ids looked at and not for showing
    std::set<int> waiting_;       // soldiers of the server's with no stand-in: looked at again twice a second
    int want_team_ = 0, want_kit_ = 0, want_group_ = -1;  // the spawn screen's choice, until the server has it
    bool team_said_ = false, line_said_ = false;
    unsigned team_given_ = 0;  // syncs_ + 1 when the server gave the team just asked for; 0: not asked, or not given yet
    bool view_set_ = false;
    unsigned seen_ = 0;  // the own states taken
    int still_ = 0;  // states in a row with the soldier at the same place
    float last_pos_[3] = {};
    bool kills_begun_ = false;
    unsigned kills_seen_ = 0;          // of World::scores_told
    int own_kit_ = -1;                 // the kit whose weapons' counts have gone to the game
    std::map<int, unsigned> arms_told_;  // weapon object id -> its updates passed on
    unsigned syncs_ = 0;
    double yaw_ = 0, pitch_ = 0;                      // degrees: the view the server has been told
    std::deque<std::pair<int32_t, double>> said_;     // the server's frame number -> yaw_ once it has taken that action
};

}  // namespace obf::net
