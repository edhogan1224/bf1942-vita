// The original's menus, run from their own files: MemeFile 2.0 trees (menu/<name> in menu.rfa) are read, drawn as
// quads and fed the pointer and buttons. What a menu asks of the game arrives as a named function; what it shows
// comes from named values and lists the game fills. No GL. Spec: docs/formats/meme.md
#pragma once
#include <array>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "hud.h"
#include "vfs.h"

namespace obf {

// A .dif font: glyph boxes in a gray TGA, the space before and after each, kerning pairs.
struct DifFont {
    struct Glyph {
        int before = 0, width = 0, after = 0, top = 0;  // top: rows above the base line
        int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    };
    std::string texture;  // VFS path without extension
    int tex_w = 256, tex_h = 256, height = 0, ascent = 0;
    std::map<int, Glyph> glyphs;
    std::map<std::pair<int, int>, int> kern;
    float width(const std::string& s) const;  // Latin-1
};
DifFont dif_parse(const std::string& text);  // throws std::runtime_error

class Menu {
public:
    static constexpr float kW = 800, kH = 600;  // the files' own units
    enum Button { Select = 1, Cancel = 2, Back = 3, Left = 5, Up = 6, Right = 7, Down = 8, Delete = 14, Tab = 16, Enter = 18 };
    struct List {
        std::vector<std::string> rows;
        int selected = -1, top = 0, shown = 0;  // shown: rows that fit, known once drawn
        std::vector<float> stops;               // where the columns of a row with tabs start, from the left
        float dx = 0, dy = 0;                   // the rows moved by
        std::vector<std::array<float, 3>> tints;  // the rows' own text colours, if given
        void scroll(int by);
    };

    Menu(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& root = "battlefieldmenu");
    ~Menu();
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    std::function<void(const std::string&)> call;  // "Skirmish/StartSkirmish"...

    double number(const std::string& name) const;  // 0 if unknown
    std::string text(const std::string& name) const;
    std::string word(const std::string& key) const;  // the lexicon's; the key itself if it has none
    std::string level_name(const std::string& file) const;  // "Wake" -> "WAKE ISLAND"; capitals if the game has no name for it
    void set(const std::string& name, double v);
    void set(const std::string& name, const std::string& v);
    bool open(const std::string& file);  // reads a menu file ahead of its first use
    void set_item(const std::string& list, int i, const std::string& v);  // a text in a DataListData
    List& list(const std::string& name) { return lists_[name]; }

    void point(float x, float y) { px_ = x, py_ = y; }  // in menu units
    float x() const { return px_; }
    float y() const { return py_; }
    void hop(int dx, int dy);  // the pointer to the next place to act on that way
    void press(int button);
    void drag(bool held) { held_ = held; }  // Select is down: sliders follow the pointer
    void tick(float dt);                    // seconds
    void draw(std::vector<HudQuad>& out);   // in menu units
    // Places the pointer can act on, as last drawn: x, y, w, h each.
    const std::vector<std::array<float, 4>>& spots() const { return spots_; }
    // What was last drawn, for pages laid out anew over this one (the Vita's): its controls and its words, in menu units.
    struct Control {
        enum Kind { Click, Slider, Row } kind = Click;
        float x = 0, y = 0, w = 0, h = 0;
        float value = 0;   // a slider's place, 0 to 1
        float lo = 0, hi = 1, notch = 0;  // a slider's values from end to end, and its steps (0: none)
        bool lit = false;  // a chosen button or row
        std::string list;  // a row's list
        int row = -1;      // a row's place in its list
    };
    struct Words {
        std::string s;
        float x = 0, y = 0, w = 0, alpha = 1;
    };
    const std::vector<Control>& controls() const { return controls_; }
    const std::vector<Words>& words() const { return said_; }
    const DifFont& font(const std::string& name);
    static void write(const DifFont& f, const std::string& s, float x, float y, const float rgba[4], std::vector<HudQuad>& out);
    std::vector<std::string> missing;  // files, classes and pictures not found, each once

private:
    struct Obj;
    struct Ctx;
    struct Event;
    const Vfs& vfs_;
    const std::map<std::string, std::string>& words_;
    std::deque<Obj> objs_;
    std::map<std::string, Obj*> named_, files_;
    std::vector<Obj*> paths_;
    std::map<std::string, List> lists_;
    std::map<std::string, DifFont> fonts_;
    std::map<std::string, std::string> pictures_;
    std::vector<std::array<float, 4>> spots_;
    std::vector<Control> controls_;
    std::vector<Words> said_;
    Obj* root_ = nullptr;
    float px_ = -1, py_ = -1;
    bool held_ = false;
    unsigned turn_ = 0;

    Obj* file(const std::string& name);
    Obj* resolve(Obj* o);
    Obj* path_of(Obj* layer);
    double num(const Obj* o) const;
    std::string str(const Obj* o) const;
    bool truth(const Obj* o) const { return num(o) != 0; }
    Obj* value(const std::string& name);
    void assign(Obj* to, const Obj* from);
    void act(Obj* o, Event* e);
    void send(Obj* o, const Ctx& c, Event& e);    // events: what lies on top first
    void show(Obj* o, int type);                  // a show or hide event to a whole menu
    void run(Obj* o, const Ctx& c, float dt);     // clocks, pointer in and out
    void paint(Obj* o, const Ctx& c, std::vector<HudQuad>& out);
    bool matches(const Obj* ev, const Event& e, const Ctx& c) const;
    bool over(float x, float y, float w, float h) const { return px_ >= x && px_ < x + w && py_ >= y && py_ < y + h; }
    Ctx inner(const Obj* o, const Ctx& c) const;
    const std::string& picture(const std::string& p);
};

}  // namespace obf
