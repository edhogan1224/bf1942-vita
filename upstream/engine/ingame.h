// The original's in-battle menu (menu/ingame) around a Game: the spawn screen (team, class, spawn point), the
// scoreboard and the weapon bar, filled from the game and drawn in menu units. No GL, no keys: the frontend maps them.
#pragma once
#include <string>
#include <vector>

#include "game.h"
#include "menu.h"

namespace obf {

class Ingame {
public:
    Ingame(Menu& menu, Game& game, std::string map_name);

    bool spawning = true;   // the spawn screen is open (the battle goes on behind it)
    bool board = false;     // the scoreboard is shown
    bool large_pages = false;  // the larger layout draws the spawn page and the scoreboard over the original's, and the kill message with them
    bool leave_team = false;
    bool one_side = false;  // single player: the side was chosen in the menu

    void open();            // the spawn screen, with what the player has now
    void team_by();         // the other team
    void kit_by(int by);
    void spawn_by(int by);
    void done();            // in at the next wave; alive: back to the battle
    void suicide();
    void scroll(int by);    // the scoreboard
    void tap(float x, float y);  // a finger, in menu units: buttons, classes, tabs, spawn points on the map
    void weapon_shown(float seconds = 0.75f);
    struct Spot {
        float x, y;  // on the map, menu units (where the map was last laid out: hud())
        int group;
    };
    std::vector<Spot> spots() const;  // the spawn points the player can choose now    // the weapon bar for a moment, as when the original changes weapons

    void tick(float dt);
    void hud(HudInfo& h) const;                 // the map and spawn points behind the spawn screen
    void draw(std::vector<HudQuad>& out);       // in menu units
    std::string status() const;                 // the line above the buttons: spawn point, time to spawn
    std::string killed_by() const;              // dead: the original's local kill message, else empty
    static constexpr float kArrow = 1.0f;       // how long a wound's arrow shows (the original's file: 0.2 s)
    int team = 2, kit = 1, group = -1;          // what is chosen
    float map_left = 336;                       // the spawn screen's map, its left edge (menu units): the Vita's pages move it right

private:
    Menu& menu_;
    Game& game_;
    HudInfo map_;  // for taps
    bool ahead_ = false;  // the last wound came from ahead
    unsigned hurts_ = 0, strikes_ = 0;
    float struck_ = 0;  // the crosshair's hit marks, fading
    float arrow_ = 0;   // seconds the wound's arrow still shows
    bool arrow_on_ = false;
    void arrow();       // keeps it up for that long
    bool was_alive_ = false;
    float bar_until_ = 0, clock_ = 0;
    float waiting_ = 0;  // seconds dead with the screen shut, waiting to come back
    void fill();
    void pick_spawn();
};

}  // namespace obf
