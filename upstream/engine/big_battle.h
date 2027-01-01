// The Vita's larger pages around a battle, as BigFront is for the front end: the briefing and loading page, the result
// page and the campaign's ending (menu/loadmenu), and the spawn screen and the scoreboard (menu/ingame). The original's
// own words, pictures and actions, laid out with larger type and larger places to touch, and the face buttons.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "big_menu.h"

namespace obf {

class Ingame;

// The port's own pause menu (its rows are made in vita/game/main.cpp, not read from the game), in the same large
// style: a row each, the focused one framed, a value with < > when left and right change it.
struct PauseRow {
    std::string text, value;
    std::function<void()> act;
    std::function<void(int)> step;
};
void pause_page(BigMenu& b, const std::string& title, const std::vector<PauseRow>& rows);

class BigBattle {
public:
    BigBattle(BigMenu& big, Ingame* field = nullptr) : b_(big), field_(field) {}
    void build(const std::vector<HudQuad>& original);  // the page builder: what the original drew this frame
    bool laid_out = false;
    static constexpr float kMapLeft = 410;  // the spawn screen's map on the right (menu units), the classes beside it

private:
    BigMenu& b_;
    Ingame* field_;
    const std::vector<HudQuad>* drawn_ = nullptr;
    const HudQuad* shown(const std::string& part) const;  // the first picture drawn whose texture has that in its name
    float wrap(const std::string& s, float x, float y, float w, float h, float size);
    float table(float ox, float oy, float ow, float oh, float x, float y, float w, float row, float size, bool spread = false);
    void buttons(float oy0, float oy1, float x, float y, float w, float h, int first = -1);
    void briefing();
    void result();
    void ending();
    void spawn();
    void board();
};

}  // namespace obf
