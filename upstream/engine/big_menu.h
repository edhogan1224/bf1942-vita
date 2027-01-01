// Pages laid out anew for a small touch screen (the Vita's, 960 x 544) over the original menus. The original keeps
// running unseen in its own 800 x 600 units: every press goes through it (its own rules, sounds and values), and
// what these pages show is read back from what it last drew (Menu::controls, Menu::words). Drawn with the original's
// own pictures (its buttons, their hover and chosen looks) and its own larger fonts. Focus moves with the d-pad,
// Cross presses, Circle goes back, L and R change tabs; a finger presses what it touches. Where a page names an
// area that scrolls, a finger dragged up or down in it moves the page under it, and what it touched is pressed
// only if it lifts without having dragged.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "hud.h"
#include "menu.h"

namespace obf {

class BigMenu {
public:
    static constexpr float kW = 960, kH = 544;
    enum Key : unsigned { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kCross = 16, kCircle = 32, kSquare = 64, kTriangle = 128, kL = 256, kR = 512, kStart = 1024 };
    struct Input {
        unsigned held = 0;  // Key bits
        bool touch = false;
        float tx = 0, ty = 0;  // screen pixels
    };
    struct Item {
        enum Kind { Button, Tab, Row, Slider, Toggle, Text, Picture, Panel, Heading } kind = Button;
        float x = 0, y = 0, w = 0, h = 0;  // screen pixels
        std::string text, value;           // its words; a slider's or a choice's words
        std::string art = "knapp";         // Button / Tab: menu/texture/menu/<art>_n, _mo, _mc; Picture: the texture
        bool lit = false, dim = false;     // chosen; greyed out
        float part = 0;                    // a slider's place, 0 to 1
        float u1 = 1, v1 = 1;              // Picture: how much of its texture (the original draws some in part)
        float size = 18;                   // Text: the font's pixels (8, 11, 14 or 18)
        int align = 0;                     // Text: 0 left, 1 centre, 2 right
        float rgba[4] = {1, 1, 1, 1};      // Text / Panel
        std::function<void()> act;         // Cross or a tap
        std::function<void(float)> slide;  // a slider: to this place
        std::function<void(int)> step;     // left / right on it: one step that way
        std::string id;                    // keeps the focus across pages built anew each frame
        bool first = false;                // focused when the page opens
        bool hidden = false;               // scrolled out of sight: not drawn or touched, but the d-pad reaches it
        bool focusable() const { return !dim && (act || slide || step); }
    };

    explicit BigMenu(Menu& m) : m_(m) {}
    Menu& menu() { return m_; }

    std::function<void(BigMenu&)> page;               // fills items, each frame
    std::function<void()> back, prev_tab, next_tab;  // Circle, L, R (the page sets them, or not)
    std::vector<Item> items;
    std::string focus;  // the focused item's id
    struct Area {
        float x = 0, y = 0, w = 0, h = 0;  // screen pixels
        std::function<void(float)> by;     // the finger moved up by so many pixels (down: less than 0)
    };
    std::vector<Area> areas;  // what scrolls under a finger; the page fills them with its items

    // One frame: the page built anew from what the original last drew, then the buttons and the finger.
    void update(const Input& in, float dt);
    // What is held while the page is not this one's to answer: no press or touch is taken from it when it is again.
    void swallow(const Input& in) { was_ = in.held, touched_ = in.touch; }
    void draw(std::vector<HudQuad>& out);  // in screen pixels
    bool pointer_shown() const { return false; }

    // For pages: the original's controls and words, in its units.
    const Menu::Control* control(float ox, float oy, int kind = -1) const;  // the one whose box holds that place
    std::string words_at(float ox, float oy, float ow, float oh) const;      // its words inside that box, in reading order
    void click(float ox, float oy);                                          // a press there, as a mouse would
    void slide_to(const Menu::Control& c, float part);                       // a slider dragged to that place
    void pick_row(const std::string& list, int index);                       // a list's row chosen, scrolled into reach first
    static std::string capital(std::string s);

private:
    Menu& m_;
    // The four sizes' fonts and the widths of words already measured in them: a page measured every word several times
    // in every picture, each letter two lookups (the spawn screen: 4 ms a frame on the Vita).
    const DifFont* sized_[4] = {};
    std::unordered_map<std::string, float> wide_[4];
    const DifFont& sized(size_t k);
    float wide(size_t k, const std::string& s);
    unsigned was_ = 0;
    float repeat_ = 0;
    bool touched_ = false;
    std::string held_slider_;  // the slider a finger is on
    int area_ = -1;            // the scrolling area the finger came down in
    float finger_y_ = 0;       // where it was last, and
    bool dragged_ = false;     // whether it has moved far enough to be a drag
    std::string waiting_;      // what it came down on there: pressed when it lifts, unless it dragged
    void move(int dx, int dy);
    Item* focused();
    void text(std::vector<HudQuad>& out, const std::string& s, float x, float y, float w, float size, int align, const float rgba[4], bool shrink = true);
};

}  // namespace obf
