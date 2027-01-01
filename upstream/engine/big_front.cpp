#include "big_front.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

namespace obf {

namespace {
using It = BigMenu::Item;
const float kPanel[4] = {0.05f, 0.05f, 0.04f, 0.72f}, kInk[4] = {0.86f, 0.86f, 0.78f, 1};
constexpr float kPageTop = 110, kPageBottom = 520;  // the original's page lies between these (its units)

It panel(float x, float y, float w, float h) {
    It p;
    p.kind = It::Panel, p.x = x, p.y = y, p.w = w, p.h = h;
    std::copy_n(kPanel, 4, p.rgba);
    return p;
}
It heading(float x, float y, float w, const std::string& s) {
    It h;
    h.kind = It::Heading, h.x = x, h.y = y, h.w = w, h.h = 28, h.text = s, h.size = 14;
    return h;
}
It words(float x, float y, float w, const std::string& s, float size, int align) {
    It t;
    t.kind = It::Text, t.x = x, t.y = y, t.w = w, t.text = s, t.size = size, t.align = align;
    std::copy_n(kInk, 4, t.rgba);
    return t;
}
// A slider's press: one of its own steps; one without steps, one whole number if its values are few (the original
// names only those: AI skills 1 to 4), else a twentieth of its way.
std::function<void(int)> stepper(BigMenu& b, const Menu::Control& k) {
    return [&b, k](int by) {
        const float span = k.hi - k.lo;
        if (std::fabs(span) < 1e-6f) return;
        const float unit = k.notch > 0 ? k.notch : std::fabs(span) <= 10 ? 1 : std::fabs(span) / 20;
        const float now = k.lo + k.value * span, to = std::round(now / unit) * unit + static_cast<float>(by) * unit * (span > 0 ? 1 : -1);
        b.slide_to(k, (to - k.lo) / span);
    };
}
}  // namespace

BigFront::BigFront(BigMenu& big, Front& front) : b_(big), f_(front) {}

// The original's rows of buttons at the top: buttons of the plain size with words, by their height on the screen.
// The row with the most of them is the main row; Quit (on the right, near the top) joins it.
std::vector<std::vector<BigFront::Tab>> BigFront::rows() const {
    std::vector<Tab> all;
    for (const Menu::Control& c : b_.menu().controls()) {
        if (c.kind != Menu::Control::Click || c.y >= kPageTop || c.w < 90 || c.w > 120 || c.h < 18) continue;
        const float ox = c.x + c.w / 2, oy = c.y + c.h / 2;
        auto same = std::find_if(all.begin(), all.end(), [&](const Tab& t) { return std::fabs(t.ox - ox) < 8 && std::fabs(t.oy - oy) < 8; });
        if (same != all.end()) {
            same->lit = same->lit || c.lit;
            continue;
        }
        if (const std::string w = b_.words_at(c.x, c.y, c.w, c.h); !w.empty()) all.push_back({ox, oy, w, c.lit});
    }
    std::vector<std::vector<Tab>> out;
    std::sort(all.begin(), all.end(), [](const Tab& a, const Tab& b) { return a.oy < b.oy; });
    for (const Tab& t : all) {
        if (t.ox > 660) continue;  // Quit and the running game's name: Quit joins the main row below
        if (out.empty() || std::fabs(out.back().back().oy - t.oy) > 8) out.emplace_back();
        out.back().push_back(t);
    }
    auto main = std::max_element(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.size() < b.size(); });
    if (main == out.end() || main->size() < 5) return {};
    std::vector<std::vector<Tab>> sorted{*main};
    for (auto r = main + 1; r != out.end(); ++r) sorted.push_back(*r);
    for (const Tab& t : all)
        if (t.ox > 660 && t.oy < 50) sorted[0].push_back(t);
    for (auto& r : sorted) std::sort(r.begin(), r.end(), [](const Tab& a, const Tab& b) { return a.ox < b.ox; });
    return sorted;
}

std::string BigFront::shown_picture(const std::string& part) const {
    if (drawn_)
        for (const HudQuad& q : *drawn_)
            if (q.tex.find(part) != std::string::npos && q.rgba[3] > 0.5f) return q.tex;
    return "";
}

bool BigFront::filled(float x, float y, float w, float h) const {
    if (!drawn_) return false;
    for (const HudQuad& q : *drawn_) {
        if (!q.tex.empty() || q.u0 >= 0 || q.rgba[3] < 0.5f || q.rgba[0] + q.rgba[1] + q.rgba[2] < 0.9f || q.rgba[1] - q.rgba[2] < 0.12f || q.w > 300) continue;
        const float ix = std::min(x + w, q.x + q.w) - std::max(x, q.x), iy = std::min(y + h, q.y + q.h) - std::max(y, q.y);
        if (ix > 0 && iy > 0 && ix * iy > 0.25f * std::min(w * h, q.w * q.h) && q.w < w * 1.6f + 4) return true;
    }
    return false;
}

// The rows of buttons, larger: each main button as wide as its words in the 18 pixel font, the room left shared
// out. Under Multiplay, Create Game and Rent Server are greyed out (no server is hosted from here, and there is no
// web page to go to). L and R: the main buttons in turn.
float BigFront::bar(const std::vector<std::vector<Tab>>& rows, int main) {
    const DifFont& font = b_.menu().font("trebuchet ms18.dif");
    float y = 6;
    for (size_t r = 0; r < rows.size(); ++r) {
        const std::vector<Tab>& tabs = rows[r];
        const float h = r ? 40 : 44;
        std::vector<float> wide;
        float used = 6 * static_cast<float>(tabs.size() - 1);
        for (const Tab& t : tabs) wide.push_back(std::max(font.width(t.words) + 16, r ? 180.0f : 0.0f)), used += wide.back();
        const float more = r ? 0 : std::max(0.0f, (BigMenu::kW - 24 - used) / static_cast<float>(tabs.size()));
        float x = 12;
        for (size_t i = 0; i < tabs.size(); ++i) {
            const Tab& t = tabs[i];
            It it;
            it.kind = It::Tab, it.x = x, it.y = y, it.w = wide[i] + more, it.h = h;
            it.text = t.words, it.lit = t.lit, it.id = (r ? "row" + std::to_string(r) + "." : "main") + std::to_string(i);
            it.art = t.ox > 660 ? "knappext" : "knapp";
            it.dim = r == 1 && main == 1 && i >= 2;  // Create Game, Rent Server
            const float ox = t.ox, oy = t.oy;
            it.act = [this, ox, oy] { b_.click(ox, oy); };
            x += it.w + 6;
            b_.items.push_back(std::move(it));
        }
        y += h + 6;
    }
    const std::vector<Tab> tabs = rows[0];
    int lit = -1;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].lit) lit = static_cast<int>(i);
    auto turn = [this, tabs, lit](int by) {
        const int n = static_cast<int>(tabs.size());
        for (int k = 1, i = lit < 0 ? 0 : lit; k < n; ++k) {
            i = (i + by + n) % n;
            if (tabs[static_cast<size_t>(i)].ox <= 660) return b_.click(tabs[static_cast<size_t>(i)].ox, tabs[static_cast<size_t>(i)].oy);
        }
    };
    b_.prev_tab = [turn] { turn(-1); }, b_.next_tab = [turn] { turn(1); };
    b_.back = [this] { b_.focus = "main0"; };
    return y + 2;
}

// The original's buttons under its page (Start, Activate...), on the right at the bottom.
float BigFront::bottom_buttons() {
    std::vector<const Menu::Control*> found;
    for (const Menu::Control& c : b_.menu().controls())
        if (c.kind == Menu::Control::Click && c.y >= kPageBottom && c.y < 580 && c.w > 60 && c.h >= 18 &&
            std::none_of(found.begin(), found.end(), [&](const Menu::Control* f) { return std::fabs(f->x - c.x) < 8; }) && !b_.words_at(c.x, c.y, c.w, c.h).empty())
            found.push_back(&c);
    if (found.empty()) return BigMenu::kH - 8;
    std::sort(found.begin(), found.end(), [](const Menu::Control* a, const Menu::Control* b) { return a->x < b->x; });
    float x = BigMenu::kW - 12 - 236 * static_cast<float>(found.size()) + 6;
    for (const Menu::Control* f : found) {
        const Menu::Control& c = *f;
        It b;
        b.kind = It::Button, b.art = "knapp3", b.x = x, b.y = BigMenu::kH - 46, b.w = 230, b.h = 40;
        b.text = b_.words_at(c.x, c.y, c.w, c.h), b.id = "bottom" + b.text;
        const float ox = c.x + c.w / 2, oy = c.y + c.h / 2;
        b.act = [this, ox, oy] { b_.click(ox, oy); };
        b_.items.push_back(std::move(b));
        x += 236;
    }
    return BigMenu::kH - 52;
}

// One of the original's sliders as a row: its words above, the original's own words for its value beside it.
void BigFront::slider(const std::string& id, float x, float y, float w, float ox, float oy) {
    const Menu::Control* c = b_.control(ox, oy, Menu::Control::Slider);
    if (!c) return;
    It it;
    it.kind = It::Slider, it.x = x, it.y = y, it.w = w, it.h = 50, it.id = id;
    it.text = b_.words_at(38, c->y - 4, c->x - 40, 16);
    it.value = b_.words_at(c->x + c->w + 4, c->y - 6, 100, 20);
    it.part = c->value;
    const Menu::Control k = *c;
    it.slide = [this, k](float part) { b_.slide_to(k, part); };
    it.step = stepper(b_, k);
    b_.items.push_back(std::move(it));
}

void BigFront::instant_battle(float top) {
    Menu& m = b_.menu();
    const float bottom = BigMenu::kH - 12, h = bottom - top;
    // Left: the difficulty and the rules
    b_.items.push_back(panel(12, top, 468, h));
    b_.items.push_back(heading(12, top, 468, b_.words_at(30, 128, 200, 14)));
    const int level = static_cast<int>(m.number("Skirmish/SkirmishDifficultyLevel"));  // 1 custom ... 4 hard
    for (int i = 0; i < 4; ++i) {
        const float oy = 153 + 16.7f * static_cast<float>(i);
        It d;
        d.kind = It::Button, d.x = 18 + static_cast<float>(i) * 115, d.y = top + 34, d.w = 111, d.h = 40;
        d.text = b_.words_at(31, oy, 146, 14), d.lit = level == i + 1, d.id = "level" + std::to_string(i);
        d.act = [this, oy] { b_.click(60, oy + 7); };
        b_.items.push_back(std::move(d));
    }
    b_.items.push_back(words(18, top + 80, 456, b_.words_at(194, 150, 150, 40), 18, 1));
    const float gap = std::min(52.0f, (h - 104 - 38) / 5);
    slider("ai", 18, top + 104, 456, 210, 248);
    slider("tickets", 18, top + 104 + gap, 456, 210, 278);
    slider("ratio", 18, top + 104 + 2 * gap, 456, 210, 308);
    b_.items.push_back(heading(12, top + 104 + 3 * gap + 4, 468, b_.words_at(30, 338, 200, 14)));
    slider("bots", 18, top + 104 + 3 * gap + 36, 456, 210, 378);
    slider("cpu", 18, top + 104 + 4 * gap + 36, 456, 210, 403);

    // Right: the level's picture, the team, the levels, Start
    b_.items.push_back(panel(490, top, 458, h));
    if (const std::string t = shown_picture("/menu/thumbnail"); !t.empty()) {
        It p;
        p.kind = It::Picture, p.x = 498, p.y = top + 8, p.w = 200, p.h = 149, p.art = t;
        b_.items.push_back(std::move(p));
    }
    b_.items.push_back(heading(706, top + 8, 234, b_.words_at(590, 240, 100, 14)));
    const int team = static_cast<int>(m.number("Campaign/Team"));
    for (int i = 0; i < 2; ++i) {
        const float oy = 265 + 19.0f * static_cast<float>(i);
        It t;
        t.kind = It::Row, t.x = 706, t.y = top + 42 + 46 * static_cast<float>(i), t.w = 234, t.h = 42;
        t.text = b_.words_at(591, oy, 169, 14), t.lit = team == i + 1, t.id = "team" + std::to_string(i);
        t.act = [this, oy] { b_.click(620, oy + 7); };
        b_.items.push_back(std::move(t));
    }
    b_.items.push_back(heading(498, top + 166, 442, b_.words_at(390, 240, 100, 14)));
    Menu::List& l = m.list("Skirmish/SkirmishLevelsList");
    const int rows = std::max(2, static_cast<int>((bottom - 48 - (top + 196)) / 37));
    const int n = static_cast<int>(l.rows.size());
    // The list comes to the chosen level when another is chosen, and to the focus when the d-pad moves it onto a row out
    // of sight; not every frame, or the arrows and a finger could not move it away (they did nothing: the user, 2027-01-01).
    if (l.selected != level_seen_) {
        if (l.selected >= 0 && (l.selected < level_top_ || l.selected >= level_top_ + rows)) level_top_ = l.selected - rows / 2;
        level_seen_ = l.selected;
    }
    if (b_.focus != focus_seen_ && b_.focus.rfind("map", 0) == 0) {
        const int i = std::atoi(b_.focus.c_str() + 3);
        level_top_ = std::min(level_top_, i), level_top_ = std::max(level_top_, i - rows + 1);
    }
    level_top_ = std::clamp(level_top_, 0, std::max(0, n - rows));
    for (int i = 0; i < n; ++i) {  // every row: those out of sight are hidden, and the d-pad reaches them
        It row;
        row.kind = It::Row, row.x = 498, row.y = top + 196 + 37 * static_cast<float>(i - level_top_), row.w = 386, row.h = 36;
        row.hidden = i < level_top_ || i >= level_top_ + rows;
        row.text = l.rows[static_cast<size_t>(i)], row.lit = i == l.selected, row.id = "map" + std::to_string(i);
        row.act = [this, i] { b_.pick_row("Skirmish/SkirmishLevelsList", i); };
        b_.items.push_back(std::move(row));
    }
    BigMenu::Area drag;
    drag.x = 498, drag.y = top + 196, drag.w = 386, drag.h = 37 * static_cast<float>(rows);
    drag.by = [this, n, rows](float dy) {  // a finger's drag: a row for every row's height
        list_drag_ += dy;
        const int by = static_cast<int>(list_drag_ / 37), to = std::clamp(level_top_ + by, 0, std::max(0, n - rows));
        list_drag_ = to == level_top_ + by ? list_drag_ - 37 * static_cast<float>(by) : 0;  // at an end nothing is owed
        level_top_ = to;
    };
    b_.areas.push_back(std::move(drag));
    const float span = 37 * static_cast<float>(rows) - 4;
    for (int k = 0; k < 2; ++k) {  // the original's scroll arrows, larger
        It a;
        a.kind = It::Button, a.art = "knapp", a.x = 890, a.y = top + 196 + (k ? span / 2 + 2 : 0), a.w = 50, a.h = span / 2 - 2, a.id = k ? "down" : "up";
        a.value = k ? "menu/texture/menu/buttons/menu_scrollpilner_16x8" : "menu/texture/menu/buttons/menu_scrollpilupp_16x8";
        a.act = [this, k, n, rows] { level_top_ = std::clamp(level_top_ + (k ? rows - 1 : 1 - rows), 0, std::max(0, n - rows)); };
        b_.items.push_back(std::move(a));
    }
    It go;
    go.kind = It::Button, go.art = "knapp3", go.x = 706, go.y = bottom - 44, go.w = 234, go.h = 38, go.id = "start";
    go.text = b_.words_at(670, 535, 109, 25);
    go.act = [this] { b_.click(724, 547); };
    b_.items.push_back(std::move(go));
}

// Any other page, read as a form. Its controls and words are taken in lines (by their height), the lines in columns
// (the original's panels, left to right), and each line becomes a large row: a heading, words, a slider, ticked
// boxes, buttons side by side, or a list's rows (the whole list, not only the rows the original has room for).
void BigFront::form(float top, float bottom) {
    Menu& m = b_.menu();
    struct Bit {
        float x, y, w, h;
        const Menu::Control* c = nullptr;  // else words, or a picture ("@" and its name)
        std::string s;                     // its words (a control's: those inside it)
        bool box = false, arrow = false;   // a box to tick; an arrow (a picture of one, no words)
        bool back = false;                 // an arrow pointing left (the original's "pilV": vänster)
        int panel = -1;                    // the original's panel it lies in
    };
    // The original's panels: the large pictures its pages are drawn on (not the backdrop, a level's picture, a button)
    std::vector<std::array<float, 4>> panels;
    if (drawn_)
        for (const HudQuad& q : *drawn_)
            if (!q.tex.empty() && q.rgba[3] > 0.5f && q.w >= 120 && q.h >= 60 && q.y >= 100 && q.tex.find("background") == std::string::npos &&
                q.tex.find("thumbnail") == std::string::npos && q.tex.find("knapp") == std::string::npos && q.tex.rfind("font/", 0) != 0)
                panels.push_back({q.x, q.y, q.w, q.h});
    // A panel's picture is larger than the panel (its texture's size, see-through at the right and the bottom) and
    // is placed by its top left corner: of those that hold a place, the one whose corner is nearest.
    auto panel_of = [&](float x, float y) {
        int best = -1;
        float near = 1e9f;
        for (size_t i = 0; i < panels.size(); ++i) {
            const auto& p = panels[i];
            if (x >= p[0] && x < p[0] + p[2] && y >= p[1] && y < p[1] + p[3] && (x - p[0]) + (y - p[1]) < near) near = (x - p[0]) + (y - p[1]), best = static_cast<int>(i);
        }
        return best;
    };
    std::vector<Bit> bits;
    std::vector<const Menu::Control*> taken;
    for (const Menu::Control& c : m.controls()) {
        if (c.y < kPageTop || c.y >= kPageBottom) continue;
        if (std::any_of(taken.begin(), taken.end(), [&](const Menu::Control* t) { return std::fabs(t->x - c.x) < 3 && std::fabs(t->y - c.y) < 3; })) continue;
        taken.push_back(&c);
        Bit b{c.x, c.y, c.w, c.h, &c, c.kind == Menu::Control::Click ? b_.words_at(c.x - 1, c.y - 1, c.w + 2, c.h + 2) : ""};
        if (c.kind == Menu::Control::Click && b.s.empty()) {
            b.box = c.w >= 10 && c.w <= 20 && c.h >= 10 && c.h <= 20;
            if (drawn_)
                for (const HudQuad& q : *drawn_)
                    if (q.tex.find("pil") != std::string::npos && q.x < c.x + c.w && q.x + q.w > c.x && q.y < c.y + c.h && q.y + q.h > c.y) b.arrow = true, b.box = false, b.back = q.tex.find("pilv") != std::string::npos || q.tex.find("pilV") != std::string::npos;
            // a list's own scroll arrows: not needed, the whole list is shown
            if (b.arrow && std::any_of(m.controls().begin(), m.controls().end(), [&](const Menu::Control& r) {
                    return r.kind == Menu::Control::Row && c.x >= r.x + r.w - 4 && c.x < r.x + r.w + 30 && c.y > r.y - 40 && c.y < r.y + 200; }))
                continue;
            if (!b.box && !b.arrow) continue;  // an empty place to click (a second key's box): nothing to show
        }
        bits.push_back(std::move(b));
    }
    std::set<std::pair<int, int>> said;
    for (const Menu::Words& w : m.words()) {
        if (w.alpha < 0.9f || w.y < kPageTop - 4 || w.y >= kPageBottom || !said.insert({static_cast<int>(w.x), static_cast<int>(w.y)}).second) continue;
        const bool inside = std::any_of(bits.begin(), bits.end(), [&](const Bit& b) { return b.c && w.x + 1 >= b.x - 1 && w.x < b.x + b.w + 1 && w.y + 1 >= b.y - 1 && w.y < b.y + b.h + 1; });
        const bool in_list = std::any_of(m.controls().begin(), m.controls().end(), [&](const Menu::Control& c) { return c.kind == Menu::Control::Row && w.x + 1 >= c.x && w.x < c.x + c.w && w.y + 1 >= c.y - 1 && w.y < c.y + c.h; });
        if (!inside && !in_list) bits.push_back({w.x, w.y, w.w, 10, nullptr, w.s});
    }
    if (drawn_)
        for (const HudQuad& q : *drawn_)  // the level's picture
            if (q.tex.find("/menu/thumbnail") != std::string::npos && q.y >= kPageTop && q.rgba[3] > 0.5f) bits.push_back({q.x, q.y, q.w, q.h, nullptr, "@" + q.tex});
    for (Bit& b : bits) b.panel = panel_of(b.x + 2, b.y + b.h / 2);
    // lines, by the middle of each thing
    std::sort(bits.begin(), bits.end(), [](const Bit& a, const Bit& b) { return a.y + a.h / 2 < b.y + b.h / 2; });
    std::vector<std::vector<Bit>> lines;
    for (const Bit& b : bits) {
        const float mid = b.y + b.h / 2;
        const bool pic = b.s.rfind("@", 0) == 0;
        auto line = std::find_if(lines.begin(), lines.end(), [&](const std::vector<Bit>& l) {
            if (pic || l[0].s.rfind("@", 0) == 0) return false;
            const float lm = l[0].y + l[0].h / 2;
            // the same line: the same height, and near what is on it already (not a panel beside it)
            return std::fabs(lm - mid) < 6 && l[0].panel == b.panel;
        });
        if (line == lines.end()) lines.push_back({b});
        else line->push_back(b);
    }
    for (auto& l : lines) std::sort(l.begin(), l.end(), [](const Bit& a, const Bit& b) { return a.x < b.x; });
    // the panels in reading order: left to right, then top to bottom; the lines in each from the top
    auto rank = [&](int p) { return p < 0 ? std::array<float, 2>{-1, -1} : std::array<float, 2>{std::floor(panels[static_cast<size_t>(p)][0] / 40), panels[static_cast<size_t>(p)][1]}; };
    std::stable_sort(lines.begin(), lines.end(), [&](const auto& a, const auto& b) {
        const auto ra = rank(a[0].panel), rb = rank(b[0].panel);
        return ra != rb ? ra < rb : a[0].y + a[0].h / 2 < b[0].y + b[0].h / 2;
    });

    // The rows, from y 0, then scrolled
    const float x0 = 12, w = BigMenu::kW - 24 - 58;
    std::vector<It> page;
    float y = 8;
    std::set<std::string> lists_done;
    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (const std::string& p : v) s += (s.empty() ? "" : " ") + p;
        return s;
    };
    for (size_t li = 0; li < lines.size(); ++li) {
        const std::vector<Bit>& l = lines[li];
        const std::string id = "f" + std::to_string(li) + ".";
        std::vector<std::string> left;  // words before the first control
        const Bit* first_control = nullptr;
        for (const Bit& b : l) {
            if (b.c) {
                first_control = &b;
                break;
            }
            if (b.s.rfind("@", 0) != 0) left.push_back(b.s);
        }
        auto after = [&](const Bit& from) {  // the words after a control, up to the next one
            std::vector<std::string> s;
            bool on = false;
            for (const Bit& b : l) {
                if (&b == &from) on = true;
                else if (on && b.c) break;
                else if (on) s.push_back(b.s);
            }
            return join(s);
        };
        if (l.size() == 1 && l[0].s.rfind("@", 0) == 0) {  // a picture
            It p;
            p.kind = It::Picture, p.x = x0 + 8, p.y = y, p.w = 240, p.h = 180, p.art = l[0].s.substr(1);
            page.push_back(std::move(p)), y += 188;
            continue;
        }
        if (!first_control) {  // words alone: a heading (on the original's heading bar) or words
            const std::string s = join(left);
            const bool head = drawn_ && std::any_of(drawn_->begin(), drawn_->end(), [&](const HudQuad& q) {
                return q.tex.empty() && q.u0 < 0 && q.rgba[3] > 0.5f && q.rgba[0] > 0.4f && q.rgba[0] - q.rgba[2] > 0.15f && q.w > 60 &&
                       l[0].x >= q.x - 2 && l[0].x < q.x + q.w && l[0].y + 4 >= q.y && l[0].y + 4 < q.y + q.h;
            });
            const bool title = s.find(':') == std::string::npos && s.find_first_of("0123456789%") == std::string::npos;
            if (head || title) page.push_back(heading(x0, y + 4, w, s)), y += 36;
            else page.push_back(words(x0 + 12, y + 4, w - 24, s, 18, 0)), y += 30;
            continue;
        }
        if (first_control->c->kind == Menu::Control::Row) {  // a list: all its rows
            const std::string name = first_control->c->list;
            if (!lists_done.insert(name).second) continue;
            const Menu::List& list = m.list(name);
            for (int i = 0; i < static_cast<int>(list.rows.size()); ++i) {
                std::string s = list.rows[static_cast<size_t>(i)], rest;
                if (const size_t tab = s.find('\t'); tab != std::string::npos) rest = s.substr(tab + 1), s.resize(tab);
                std::replace(rest.begin(), rest.end(), '\t', ' ');
                It r;
                r.kind = It::Row, r.x = x0, r.y = y, r.w = w, r.h = 38, r.text = s, r.value = rest, r.lit = i == list.selected;
                r.id = id + name + std::to_string(i);
                r.act = [this, name, i] { b_.pick_row(name, i); };
                page.push_back(std::move(r)), y += 40;
            }
            continue;
        }
        std::vector<const Bit*> buttons, boxes, sliders, arrows;
        for (const Bit& b : l) {
            if (!b.c) continue;
            if (b.c->kind == Menu::Control::Slider) sliders.push_back(&b);
            else if (b.box) boxes.push_back(&b);
            else if (b.arrow) arrows.push_back(&b);
            else buttons.push_back(&b);
        }
        for (const Bit* s : sliders) {
            It it;
            it.kind = It::Slider, it.x = x0, it.y = y, it.w = w, it.h = 50, it.id = id + "s" + std::to_string(static_cast<int>(s->x));
            const std::string right = after(*s);
            it.text = left.empty() ? right : join(left), it.value = left.empty() ? "" : right;
            it.part = s->c->value;
            const Menu::Control k = *s->c;
            it.slide = [this, k](float part) { b_.slide_to(k, part); };
            it.step = stepper(b_, k);
            page.push_back(std::move(it)), y += 54;
            left.clear();
        }
        for (const Bit* b : boxes) {
            It it;
            it.kind = It::Toggle, it.x = x0, it.y = y, it.w = w, it.h = 40, it.id = id + "b" + std::to_string(static_cast<int>(b->x));
            const std::string right = after(*b);
            // A choice of several boxes may run over two lines of the original's page ("QUALITY: 11 KHZ, 22 KHZ" then
            // "44 KHZ" alone): a box with no label of its own, whose words end as the last labelled box's did, takes that label.
            const std::string tail = right.substr(right.rfind(' ') == std::string::npos ? 0 : right.rfind(' ') + 1);
            std::string label = join(left);
            if (!label.empty()) box_label_ = label, box_tail_ = tail;
            else if (!tail.empty() && tail == box_tail_) label = box_label_;
            it.text = label, it.text += (it.text.empty() || right.empty() ? "" : " ") + right;
            it.lit = filled(b->x + 2, b->y + 2, b->w - 4, b->h - 4);
            const float ox = b->x + b->w / 2, oy = b->y + b->h / 2;
            it.act = [this, ox, oy] { b_.click(ox, oy); };
            page.push_back(std::move(it)), y += 44;
        }
        if (!buttons.empty()) {
            if (left.empty() && buttons.size() >= 2) {  // tabs (the controls' Common, Infantry...)
                const float bw = std::min(220.0f, (w - 6 * static_cast<float>(buttons.size() - 1)) / static_cast<float>(buttons.size()));
                for (size_t i = 0; i < buttons.size(); ++i) {
                    const Bit& b = *buttons[i];
                    It it;
                    it.kind = It::Tab, it.x = x0 + static_cast<float>(i) * (bw + 6), it.y = y, it.w = bw, it.h = 40, it.text = b.s;
                    it.lit = b.c->lit || filled(b.x, b.y, b.w, b.h), it.id = id + "t" + b.s;
                    const float ox = b.x + b.w / 2, oy = b.y + b.h / 2;
                    it.act = [this, ox, oy] { b_.click(ox, oy); };
                    page.push_back(std::move(it));
                }
                y += 46;
            } else if (left.empty()) {  // a row of its own (a choice: a difficulty, a team)
                const Bit& b = *buttons[0];
                It it;
                it.kind = It::Row, it.x = x0, it.y = y, it.w = w, it.h = 38, it.text = b.s, it.lit = b.c->lit || filled(b.x, b.y, b.w, b.h);
                it.id = id + "r" + b.s;
                const float ox = b.x + b.w / 2, oy = b.y + b.h / 2;
                it.act = [this, ox, oy] { b_.click(ox, oy); };
                page.push_back(std::move(it)), y += 40;
            } else {  // words and what they are set to (a key, a name): shown, not changed here
                std::vector<std::string> v;
                for (const Bit* b : buttons) v.push_back(b->s);
                std::string all;
                for (const std::string& s : v) all += (all.empty() ? "" : ",  ") + s;
                It it;
                it.kind = It::Row, it.x = x0, it.y = y, it.w = w, it.h = 38, it.text = join(left), it.value = all;
                it.id = id + "v";
                it.act = [] {};
                page.push_back(std::move(it)), y += 40;
            }
        }
        for (const Bit* a : arrows) {  // the original's page arrows: a button with the line's words
            It it;
            it.kind = It::Button, it.x = x0 + w / 2 - 160, it.y = y + 2, it.w = 320, it.h = 40, it.id = id + "a" + std::to_string(static_cast<int>(a->x));
            std::vector<std::string> all;  // the line's words, those before the arrow and after it
            for (const Bit& b : l)
                if (!b.c && b.s.rfind("@", 0) != 0) all.push_back(b.s);
            it.text = a->back ? "<  " + join(all) : join(all) + "  >";
            const float ox = a->x + a->w / 2, oy = a->y + a->h / 2;
            it.act = [this, ox, oy] { b_.click(ox, oy); };
            page.push_back(std::move(it)), y += 48;
        }
    }
    if (page.empty()) return;
    const float room = bottom - top;
    b_.items.push_back(panel(12, top, BigMenu::kW - 24, room));
    // the focus gone from the page (its next page came in): to the same kind of thing on the new one, an arrow if it
    // was on an arrow, else the first thing
    if (b_.focus.rfind("f", 0) == 0 && std::none_of(page.begin(), page.end(), [&](const It& it) { return it.id == b_.focus; })) {
        const bool arrow = b_.focus.find(".a") != std::string::npos;
        auto to = std::find_if(page.begin(), page.end(), [&](const It& it) { return it.focusable() && (!arrow || it.id.find(".a") != std::string::npos); });
        if (to == page.end()) to = std::find_if(page.begin(), page.end(), [](const It& it) { return it.focusable(); });
        if (to != page.end()) b_.focus = to->id;
    }
    for (const It& it : page)  // scrolled so that the focus is in sight, when it has moved (a finger or the arrows scroll away from it)
        if (it.id == b_.focus && b_.focus != focus_seen_) {
            if (it.y - scroll_ < 4) scroll_ = it.y - 4;
            if (it.y + it.h - scroll_ > room - 4) scroll_ = it.y + it.h - room + 4;
        }
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, y - room + 8));
    for (It it : page) {
        it.y += top - scroll_;
        it.hidden = it.y < top + 2 || it.y + it.h > bottom - 2;
        if (it.hidden && !it.focusable()) continue;
        b_.items.push_back(std::move(it));
    }
    if (y > room) {  // more than fits: a finger drags it, and there are arrows to scroll by, as the level list has
        BigMenu::Area drag;
        drag.x = 12, drag.y = top, drag.w = BigMenu::kW - 24 - 58, drag.h = room;
        drag.by = [this](float dy) { scroll_ += dy; };
        b_.areas.push_back(std::move(drag));
        const float half = room / 2 - 12;
        for (int k = 0; k < 2; ++k) {
            It a;
            a.kind = It::Button, a.art = "knapp", a.x = BigMenu::kW - 12 - 52, a.y = top + 8 + (k ? half + 8 : 0), a.w = 46, a.h = half, a.id = k ? "fdown" : "fup";
            a.value = k ? "menu/texture/menu/buttons/menu_scrollpilner_16x8" : "menu/texture/menu/buttons/menu_scrollpilupp_16x8";
            a.act = [this, k, room] { scroll_ += (k ? 1 : -1) * room * 0.75f; };
            b_.items.push_back(std::move(a));
        }
    }
}

// The credits: the original's own lines as they roll, larger and twice as far apart.
void BigFront::credits(float top) {
    const float bottom = BigMenu::kH - 12;
    b_.items.push_back(panel(12, top, BigMenu::kW - 24, bottom - top));
    // the original's page from its top, a third further apart, so the larger words fit
    for (const Menu::Words& w : b_.menu().words()) {
        if (w.alpha < 0.3f) continue;
        const float y = top + 8 + (w.y - kPageTop) * 1.8f;
        if (y < top + 6 || y > bottom - 22) continue;
        It t = words(12, y, BigMenu::kW - 24, w.s, 14, 1);
        t.rgba[3] = std::min(1.0f, w.alpha * 2);
        b_.items.push_back(std::move(t));
    }
}

// The original's question over its page (Quit?): its words and its two buttons, larger, in the middle.
bool BigFront::dialog() {
    std::vector<const Menu::Control*> answers;
    for (const Menu::Control& c : b_.menu().controls())
        if (c.kind == Menu::Control::Click && c.w > 55 && c.w < 75 && c.h >= 17 && c.h <= 22 && c.y > 200 && c.y < 400 &&
            std::none_of(answers.begin(), answers.end(), [&](const Menu::Control* a) { return std::fabs(a->x - c.x) < 4; }) && !b_.words_at(c.x, c.y, c.w, c.h).empty())
            answers.push_back(&c);
    if (answers.size() != 2) return false;
    std::sort(answers.begin(), answers.end(), [](const Menu::Control* a, const Menu::Control* b) { return a->x < b->x; });
    const float y0 = answers[0]->y, x0 = answers[0]->x - 40, x1 = answers[1]->x + answers[1]->w + 40;
    It dim = panel(0, 0, BigMenu::kW, BigMenu::kH);
    dim.rgba[0] = dim.rgba[1] = dim.rgba[2] = 0, dim.rgba[3] = 0.6f;
    b_.items.push_back(dim);
    b_.items.push_back(panel(180, 150, 600, 230));
    b_.items.push_back(heading(180, 150, 600, b_.words_at(x0, y0 - 80, 120, 22)));
    b_.items.push_back(words(200, 210, 560, b_.words_at(x0, y0 - 52, x1 - x0, 40), 18, 1));
    for (size_t i = 0; i < 2; ++i) {
        const Menu::Control& c = *answers[i];
        It b;
        b.kind = It::Button, b.art = "knapp3", b.x = i ? 530 : 200, b.y = 300, b.w = 230, b.h = 50;
        b.text = b_.words_at(c.x, c.y, c.w, c.h), b.id = "answer" + std::to_string(i);
        const float ox = c.x + c.w / 2, oy = c.y + c.h / 2;
        b.act = [this, ox, oy] { b_.click(ox, oy); };
        b_.items.push_back(std::move(b));
    }
    const float nx = answers[1]->x + answers[1]->w / 2, ny = answers[1]->y + answers[1]->h / 2;
    b_.back = [this, nx, ny] { b_.click(nx, ny); };  // Circle: the second answer (No)
    if (b_.focus.rfind("answer", 0) != 0) b_.focus = "answer1";
    return true;
}

// The Multiplay pages, Internet (sub 0) and Local (1): the servers that answered, each a row with the original's
// columns; Refresh and Update as the original has them; Join. Joining is not open in this release (Front::online_open),
// and a band across the page says so (ours, the user's words, 2027-01-01).
void BigFront::multiplay(float top, int sub) {
    Menu& m = b_.menu();
    const float bottom = BigMenu::kH - 12, h = bottom - top;
    const bool lan = sub == 1, listed = sub == 0 || sub == 1;
    b_.items.push_back(panel(12, top, 936, h));
    if (listed) {
        b_.items.push_back(heading(12, top, 936, b_.words_at(30, 128, 200, 14)));
        // the original's headings over its columns (they lie a little apart on the two pages)
        const float kAt[5] = {24, 470, 566, 640, 776}, kWide[5] = {436, 86, 64, 126, 108};
        const float kFrom[5] = {30, 225, 298, 350, 445}, kSpan[5] = {180, 70, 40, 90, 60};
        for (int c = 0; c < 5; ++c) b_.items.push_back(words(kAt[c], top + 36, kWide[c], b_.words_at(kFrom[c], 153, kSpan[c], 14), 14, 0));
        const char* const name = lan ? "Join/Lan/LanServerList" : "Join/Internet/InternetServerList";
        Menu::List& l = m.list(name);
        const std::vector<ServerLine>& lines = f_.servers(lan);
        const int rows = std::max(2, static_cast<int>((bottom - 52 - (top + 60)) / 37)), n = static_cast<int>(lines.size());
        if (b_.focus != focus_seen_ && b_.focus.rfind("server", 0) == 0) {
            const int i = std::atoi(b_.focus.c_str() + 6);
            server_top_ = std::min(server_top_, i), server_top_ = std::max(server_top_, i - rows + 1);
        }
        server_top_ = std::clamp(server_top_, 0, std::max(0, n - rows));
        for (int i = 0; i < n; ++i) {
            const ServerLine& s = lines[static_cast<size_t>(i)];
            It row;
            row.kind = It::Row, row.x = 18, row.y = top + 60 + 37 * static_cast<float>(i - server_top_), row.w = 866, row.h = 36;
            row.hidden = i < server_top_ || i >= server_top_ + rows;
            row.lit = i == l.selected, row.id = "server" + std::to_string(i);
            row.act = [&l, i] { l.selected = i; };
            const float y = row.y + 9;
            const bool hidden = row.hidden;
            b_.items.push_back(std::move(row));
            if (hidden) continue;
            const std::string cells[5] = {s.name, s.answered ? std::to_string(s.players) + " / " + std::to_string(s.most) : "-", s.ping >= 0 ? std::to_string(s.ping) : "-", BigMenu::capital(s.mode),
                                          m.level_name(s.map)};
            for (int c = 0; c < 5; ++c) b_.items.push_back(words(kAt[c], y, kWide[c], cells[c], 18, 0));
        }
        const float span = 37 * static_cast<float>(rows) - 4;
        for (int k = 0; k < 2; ++k) {  // the original's scroll arrows, larger
            It a;
            a.kind = It::Button, a.art = "knapp", a.x = 890, a.y = top + 60 + (k ? span / 2 + 2 : 0), a.w = 50, a.h = span / 2 - 2, a.id = k ? "sdown" : "sup";
            a.value = k ? "menu/texture/menu/buttons/menu_scrollpilner_16x8" : "menu/texture/menu/buttons/menu_scrollpilupp_16x8";
            a.dim = n <= rows;
            a.act = [this, k, rows] { server_top_ += k ? rows - 1 : 1 - rows; };
            b_.items.push_back(std::move(a));
        }
        BigMenu::Area drag;
        drag.x = 18, drag.y = top + 60, drag.w = 866, drag.h = 37 * static_cast<float>(rows);
        drag.by = [this, n, rows](float dy) {
            list_drag_ += dy;
            const int by = static_cast<int>(list_drag_ / 37), to = std::clamp(server_top_ + by, 0, std::max(0, n - rows));
            list_drag_ = to == server_top_ + by ? list_drag_ - 37 * static_cast<float>(by) : 0;
            server_top_ = to;
        };
        b_.areas.push_back(std::move(drag));
        // under the list: how many answered and play, as the original counts them; its buttons
        int answered = 0, players = 0;
        for (const ServerLine& s : lines) answered += s.answered, players += s.players;
        b_.items.push_back(words(24, bottom - 34, 380, std::to_string(answered) + " / " + std::to_string(n) + "     " + std::to_string(players) + " " + b_.words_at(lan ? 320 : 300, 476, 90, 14) + (f_.asking(lan) ? " ..." : ""), 14, 0));
        float x = 412;
        for (int k = lan ? 1 : 0; k < 2; ++k) {  // Refresh (Internet only), Update
            const float ox = lan ? 293 : k ? 185 : 77, oy = 98;
            It go;
            go.kind = It::Button, go.x = x, go.y = bottom - 44, go.w = 150, go.h = 38, go.id = k ? "update" : "refresh", go.first = k == 1;
            go.text = b_.words_at(ox - 40, oy - 8, 80, 14);
            go.act = [this, ox, oy] { b_.click(ox, oy); };
            b_.items.push_back(std::move(go));
            x += 156;
        }
        It join;
        join.kind = It::Button, join.art = "knapp3", join.x = 750, join.y = bottom - 44, join.w = 190, join.h = 38, join.id = "join";
        join.text = b_.words_at(670, 535, 109, 25);
        join.dim = !f_.online_open || l.selected < 0;
        join.act = [this] { b_.click(724, 547); };
        b_.items.push_back(std::move(join));
    }
    if (!f_.online_open) {  // the band
        static const float kBand[4] = {0.02f, 0.02f, 0.02f, 0.86f};
        const float y = top + h / 2 - 50;
        It band = panel(110, y, 740, 76);
        std::copy_n(kBand, 4, band.rgba);
        b_.items.push_back(std::move(band));
        b_.items.push_back(words(120, y + 14, 720, "THIS FEATURE IS STILL IN PROGRESS", 18, 1));
        b_.items.push_back(words(120, y + 44, 720, "Servers can be listed here. Joining one is not open yet.", 14, 1));
    }
}

// Words for the player before anything else, with OK.
void BigFront::told() {
    const float h = 110 + 24 * static_cast<float>(notice.size()), y = (BigMenu::kH - h) / 2;
    b_.items.push_back(panel(110, y, 740, h));
    for (size_t i = 0; i < notice.size(); ++i) b_.items.push_back(words(130, y + 20 + 24 * static_cast<float>(i), 700, notice[i], i ? 14 : 18, 1));
    It ok;
    ok.kind = It::Button, ok.x = 405, ok.y = y + h - 60, ok.w = 150, ok.h = 40, ok.id = "told", ok.first = true;
    ok.text = "OK";
    ok.act = [this] { notice.clear(); };
    b_.items.push_back(std::move(ok));
    b_.back = [this] { notice.clear(); };
}

void BigFront::build(const std::vector<HudQuad>& original) {
    lay(original);
    focus_seen_ = b_.focus;
}

void BigFront::lay(const std::vector<HudQuad>& original) {
    drawn_ = &original;
    laid_out = false;
    if (dialog()) return void(laid_out = true);
    const auto r = rows();
    if (r.empty()) return;  // the main buttons not on screen (still coming in)
    laid_out = true;
    if (!notice.empty()) return told();
    int main = -1, sub = -1;  // which page: the chosen main button, and the chosen one under it
    for (size_t i = 0; i < r[0].size(); ++i)
        if (r[0][i].lit) main = static_cast<int>(i);
    if (r.size() > 1)
        for (size_t i = 0; i < r[1].size(); ++i)
            if (r[1][i].lit) sub = static_cast<int>(i);
    // Multiplay's own third row (Refresh, filters, Add Server) is not laid out as a row: what is of it is on the page
    const float top = bar(main == 1 && r.size() > 2 ? std::vector<std::vector<Tab>>(r.begin(), r.begin() + 2) : r, main);
    const std::string page = std::to_string(main) + "." + std::to_string(sub);
    if (page != page_) scroll_ = 0, server_top_ = 0, list_drag_ = 0, page_ = page;
    if (main == 1) return multiplay(top, sub);
    if (main == 0 && sub == 1) return instant_battle(top);
    if (main == 5) return credits(top);
    const size_t before = b_.items.size();
    const float bottom = bottom_buttons();
    if (main == 3 && b_.items.size() == before + 2) b_.items.back().dim = true;  // Visit Web Page: no web here
    form(top, bottom - 4);
}

}  // namespace obf
