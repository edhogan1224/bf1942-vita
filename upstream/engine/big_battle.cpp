#include "big_battle.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include "ingame.h"

namespace obf {

namespace {
using It = BigMenu::Item;
const float kPanel[4] = {0.05f, 0.05f, 0.04f, 0.78f}, kInk[4] = {0.86f, 0.86f, 0.78f, 1};
const char* const kFonts[] = {"trebuchet ms18.dif", "trebuchet ms14.dif", "trebuchet ms11.dif", "trebuchet ms8.dif"};
const float kSizes[] = {18, 14, 11, 8};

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
It words(float x, float y, float w, const std::string& s, float size, int align = 0) {
    It t;
    t.kind = It::Text, t.x = x, t.y = y, t.w = w, t.text = s, t.size = size, t.align = align;
    std::copy_n(kInk, 4, t.rgba);
    return t;
}
It picture(const HudQuad& q, float x, float y, float w, float h) {
    It p;
    p.kind = It::Picture, p.x = x, p.y = y, p.w = w, p.h = h, p.art = q.tex, p.u1 = q.u1, p.v1 = q.v1, p.rgba[3] = q.rgba[3];
    return p;
}
}  // namespace

void pause_page(BigMenu& b, const std::string& title, const std::vector<PauseRow>& rows) {
    It dim = panel(0, 0, BigMenu::kW, BigMenu::kH);
    dim.rgba[0] = dim.rgba[1] = dim.rgba[2] = 0, dim.rgba[3] = 0.55f;
    b.items.push_back(dim);
    const float h = 46, top = std::max(8.0f, (BigMenu::kH - (40 + h * static_cast<float>(rows.size()) + 12)) / 2);
    b.items.push_back(panel(220, top, 520, 40 + h * static_cast<float>(rows.size()) + 12));
    It head = heading(220, top, 520, title);
    head.h = 34, head.size = 18;
    b.items.push_back(head);
    for (size_t i = 0; i < rows.size(); ++i) {
        It r;
        r.kind = It::Row, r.x = 232, r.y = top + 46 + h * static_cast<float>(i), r.w = 496, r.h = h - 4;
        r.text = rows[i].text, r.value = rows[i].step ? "<  " + rows[i].value + "  >" : rows[i].value;
        r.act = rows[i].act, r.step = rows[i].step, r.id = "pause" + std::to_string(i), r.first = i == 0;
        if (!r.act && !r.step) r.act = [] {};
        b.items.push_back(std::move(r));
    }
}

const HudQuad* BigBattle::shown(const std::string& part) const {
    if (drawn_)
        for (const HudQuad& q : *drawn_)
            if (q.tex.find(part) != std::string::npos && q.rgba[3] > 0.3f) return &q;
    return nullptr;
}

// Words in lines as wide as the room, in the size asked for or the next smaller one that fits the room's height.
// Returns where the words end.
float BigBattle::wrap(const std::string& s, float x, float y, float w, float h, float size) {
    std::vector<std::string> paragraphs;
    {
        std::string p;
        for (const char c : s) {
            if (c == '\r') continue;
            if (c == '\n') paragraphs.push_back(p), p.clear();
            else p += c;
        }
        paragraphs.push_back(p);
    }
    size_t k = 0;
    while (k < 3 && kSizes[k] > size) ++k;
    for (;; ++k) {
        const DifFont& f = b_.menu().font(kFonts[k]);
        const float line = kSizes[k] + 4;
        std::vector<std::string> lines;
        for (const std::string& p : paragraphs) {
            std::istringstream in(p);
            std::string word, now;
            bool any = false;
            while (in >> word) {
                const std::string with = now.empty() ? word : now + " " + word;
                if (!now.empty() && f.width(with) > w) lines.push_back(now), now = word;
                else now = with;
                any = true;
            }
            lines.push_back(any ? now : "");
        }
        while (!lines.empty() && lines.back().empty()) lines.pop_back();
        if (k < 3 && static_cast<float>(lines.size()) * line > h) continue;
        float at = y;
        for (const std::string& l : lines) {
            if (at + line > y + h + 2) break;
            if (!l.empty()) b_.items.push_back(words(x, at, w, l, kSizes[k]));
            at += line;
        }
        return at;
    }
}

// The original's words (and its small pictures, the icons over columns) inside a box, line by line, set again in a
// larger size: each line a row of its own, each word as far across as it was. spread: a line of two (a name and its
// number) gets its number at the right edge.
float BigBattle::table(float ox, float oy, float ow, float oh, float x, float y, float w, float row, float size, bool spread) {
    struct Bit {
        float x, y;
        std::string s;           // words
        const HudQuad* q = nullptr;  // or a picture
    };
    std::vector<Bit> bits;
    for (const Menu::Words& t : b_.menu().words())
        if (t.alpha > 0.3f && t.x >= ox && t.x < ox + ow && t.y >= oy && t.y < oy + oh &&
            std::none_of(bits.begin(), bits.end(), [&](const Bit& b) { return b.s == t.s && std::fabs(b.x - t.x) < 2 && std::fabs(b.y - t.y) < 2; }))
            bits.push_back({t.x, t.y + 4, t.s});
    if (drawn_)
        for (const HudQuad& q : *drawn_)
            if (!q.tex.empty() && q.tex.rfind("font", 0) != 0 && q.w <= 24 && q.h <= 24 && q.x >= ox && q.x < ox + ow && q.y >= oy && q.y < oy + oh && q.rgba[3] > 0.3f)
                bits.push_back({q.x, q.y + q.h / 2, "", &q});
    std::sort(bits.begin(), bits.end(), [](const Bit& a, const Bit& b) { return a.y < b.y; });
    std::vector<std::vector<Bit>> lines;
    for (const Bit& b : bits) {
        if (lines.empty() || b.y - lines.back()[0].y > 4) lines.emplace_back();
        lines.back().push_back(b);
    }
    const float sx = w / ow;
    for (auto& l : lines) {
        std::sort(l.begin(), l.end(), [](const Bit& a, const Bit& b) { return a.x < b.x; });
        const bool two = spread && l.size() == 2 && !l[0].q && !l[1].q;
        for (size_t i = 0; i < l.size(); ++i) {
            const Bit& b = l[i];
            const float at = x + (b.x - ox) * sx, next = i + 1 < l.size() ? x + (l[i + 1].x - ox) * sx : x + w;
            if (b.q) b_.items.push_back(picture(*b.q, at, y + (row - 18) / 2, 23, 18));
            else if (two && i == 1) b_.items.push_back(words(x, y + (row - size) / 2 - 2, w - 8, b.s, size, 2));
            else b_.items.push_back(words(at, y + (row - size) / 2 - 2, (two ? x + w * 0.75f : next) - at - 6, b.s, size));
        }
        y += row;
    }
    return y;
}

// The original's buttons with words between two heights: side by side, larger, at the right of the room given.
void BigBattle::buttons(float oy0, float oy1, float x, float y, float w, float h, int first) {
    std::vector<const Menu::Control*> found;
    for (const Menu::Control& c : b_.menu().controls())
        if (c.kind == Menu::Control::Click && c.y >= oy0 && c.y < oy1 && c.w > 60 &&
            std::none_of(found.begin(), found.end(), [&](const Menu::Control* f) { return std::fabs(f->x - c.x) < 8; }) && !b_.words_at(c.x, c.y, c.w, c.h).empty())
            found.push_back(&c);
    std::sort(found.begin(), found.end(), [](const Menu::Control* a, const Menu::Control* b) { return a->x < b->x; });
    if (found.empty()) return;
    const float n = static_cast<float>(found.size()), bw = std::min(230.0f, (w - 8 * (n - 1)) / n);
    float at = x + w - (bw * n + 8 * (n - 1));
    for (size_t i = 0; i < found.size(); ++i) {
        const Menu::Control& c = *found[i];
        It it;
        it.kind = It::Button, it.x = at, it.y = y, it.w = bw, it.h = h;
        it.text = b_.words_at(c.x, c.y, c.w, c.h), it.id = "b" + it.text, it.art = "knapp3";
        if (drawn_)  // the original's own button: red for the ones that leave (Abort)
            for (const HudQuad& q : *drawn_)
                if (q.tex.find("menu/texture/menu/knapp") != std::string::npos && std::fabs(q.x - c.x) < 6 && std::fabs(q.y - c.y) < 6) {
                    std::string a = q.tex.substr(q.tex.rfind('/') + 1);
                    it.art = a.substr(0, a.rfind('_'));
                }
        it.first = static_cast<int>(i) == (first < 0 ? static_cast<int>(found.size()) - 1 : first);
        const float cx = c.x + c.w / 2, cy = c.y + c.h / 2;
        it.act = [this, cx, cy] { b_.click(cx, cy); };
        b_.items.push_back(std::move(it));
        at += bw + 8;
    }
}

// The briefing: the map's picture, the briefing, the objectives; then LOAD, the bar while the level loads, and PLAY.
void BigBattle::briefing() {
    Menu& m = b_.menu();
    const float W = BigMenu::kW;
    const HudQuad* map = shown("/menu/briefing");
    const std::string told = m.text("Briefing/BriefingText");
    if (!map && told.empty()) {  // a single battle: the level's picture and the bar
        if (const HudQuad* p = shown("loadpicture"); p) b_.items.push_back(picture(*p, 0, 0, W, 470));
    } else {
        b_.items.push_back(panel(8, 8, 470, 372)), b_.items.push_back(heading(8, 8, 470, b_.words_at(30, 55, 300, 16)));
        if (map) {  // the original shows the top left 360 x 360 of its 512 x 512 picture (its panel's window)
            It p = picture(*map, 76, 40, 334, 334);
            p.u1 = p.v1 = 360.0f / 512;
            b_.items.push_back(std::move(p));
        }
        b_.items.push_back(panel(486, 8, 466, 372)), b_.items.push_back(heading(486, 8, 466, b_.words_at(405, 55, 300, 16)));
        wrap(told, 498, 44, 444, 330, 14);
        b_.items.push_back(panel(8, 388, 470, 148)), b_.items.push_back(heading(8, 388, 470, b_.words_at(30, 456, 300, 16)));
        wrap(m.text("Briefing/ObjectivesText"), 20, 424, 448, 108, 14);
    }
    b_.items.push_back(panel(486, 388, 466, 148)), b_.items.push_back(heading(486, 388, 466, b_.words_at(405, 456, 380, 16)));
    const size_t before = b_.items.size();
    if (m.number("Load/LoadState") != 1) buttons(495, 530, 498, 466, 442, 52);
    if (b_.items.size() == before) {  // loading: the original's bar, larger, and how far
        const float part = std::clamp(static_cast<float>(m.number("Load/LoadPercent")) / 100, 0.0f, 1.0f);
        It track = panel(500, 470, 438, 30);
        track.rgba[0] = track.rgba[1] = track.rgba[2] = 0.15f, track.rgba[3] = 1;
        b_.items.push_back(track);
        It fill = panel(502, 472, 434 * part, 26);  // the original's khaki
        fill.rgba[0] = 0.49f, fill.rgba[1] = 0.54f, fill.rgba[2] = 0.29f, fill.rgba[3] = 1;
        if (part > 0) b_.items.push_back(fill);
        b_.items.push_back(words(500, 432, 438, std::to_string(static_cast<int>(part * 100)) + " %", 18, 1));
    }
    if (const It* go = [&]() -> const It* {
            for (size_t i = before; i < b_.items.size(); ++i)
                if (b_.items[i].kind == It::Button && b_.items[i].art.find("ext") != std::string::npos) return &b_.items[i];
            return nullptr;
        }()) {
        auto leave = go->act;
        b_.back = [leave] { leave(); };  // Circle: Abort, as the original's Escape
    }
}

// After a battle: the result, the tickets, the campaign's state, the best three; the player's statistics beside them.
void BigBattle::result() {
    const float W = BigMenu::kW;
    b_.items.push_back(panel(8, 8, 470, 474));
    b_.items.push_back(words(8, 16, 470, b_.words_at(162, 10, 512, 30), 18, 1));
    float y = table(162, 40, 512, 24, 20, 46, 446, 28, 18);
    if (const HudQuad* track = shown("debriefing/statusbar"); track && shown("debriefing/statusbar_full")) {  // the campaign's state
        const HudQuad* full = shown("debriefing/statusbar_full");
        b_.items.push_back(words(20, y + 8, 220, b_.words_at(162, 195, 230, 20), 14));
        b_.items.push_back(picture(*track, 250, y + 6, 210, 24));
        b_.items.push_back(picture(*full, 250, y + 6, 210 * full->w / std::max(1.0f, track->w), 24));
        y += 40;
    }
    b_.items.push_back(heading(8, y + 4, 470, ""));
    table(162, 214, 512, 90, 20, y + 4, 446, 30, 14);
    b_.items.push_back(panel(486, 8, 466, 474));
    b_.items.push_back(heading(486, 8, 466, ""));
    table(162, 308, 512, 220, 498, 8, 442, 30, 14, true);
    buttons(530, 590, 8, 490, W - 16, 48, -1);
}

// The campaign's end: its picture behind, its words larger, DONE.
void BigBattle::ending() {
    Menu& m = b_.menu();
    buttons(530, 590, 365, 482, 230, 50);
    const std::string told = m.text("Debriefing/DebriefingText");
    if (b_.words_at(162, 60, 512, 130).empty()) {  // its first page: the heading alone
        b_.items.push_back(panel(160, 180, 640, 120));
        b_.items.push_back(words(160, 228, 640, b_.words_at(0, 0, 800, 520), 18, 1));
        return;
    }
    // then the campaign's own words, its final state, the player's line and statistics
    b_.items.push_back(panel(96, 8, 768, 466));
    b_.items.push_back(words(96, 16, 768, b_.words_at(162, 10, 512, 30), 18, 1));
    float y = wrap(told, 116, 46, 728, 150, 14) + 6;
    if (const HudQuad* track = shown("debriefing/statusbar"); track && shown("debriefing/statusbar_full")) {
        const HudQuad* full = shown("debriefing/statusbar_full");
        b_.items.push_back(words(116, y + 4, 300, b_.words_at(162, 195, 230, 20), 14));
        b_.items.push_back(picture(*track, 430, y + 2, 260, 22));
        b_.items.push_back(picture(*full, 430, y + 2, 260 * full->w / std::max(1.0f, track->w), 22));
        y += 34;
    }
    y = table(162, 214, 512, 90, 116, y, 728, 26, 14);
    table(162, 310, 512, 200, 116, y + 8, 728, 24, 14, true);
}

// The spawn screen: the two sides, the five classes large on the left, the map with its spawn points on the right,
// the buttons under them. Up and down: the classes; left and right: the spawn points; L and R: the side.
void BigBattle::spawn() {
    Ingame& f = *field_;
    f.map_left = kMapLeft;
    const Menu::Control* tab[2] = {b_.control(80, 40), b_.control(187, 40)};
    b_.items.push_back(panel(6, 34, 480, 454));  // under the game's radio bar
    for (int t = 0; t < 2; ++t) {
        It it;
        it.kind = It::Tab, it.x = 12 + 236 * static_cast<float>(t), it.y = 40, it.w = 232, it.h = 38;
        it.text = b_.words_at(t ? 140 : 30, 30, t ? 95 : 100, 20), it.lit = f.team == t + 1, it.id = "team" + std::to_string(t);
        it.dim = f.one_side && !it.lit;
        if (!tab[t] && it.text.empty()) continue;
        it.act = [&f, t] {
            if (f.team != t + 1) f.team_by();
        };
        b_.items.push_back(std::move(it));
    }
    int k = 0;
    for (const Menu::Control& c : b_.menu().controls()) {
        if (c.kind != Menu::Control::Click || c.x > 60 || c.w < 150 || c.h < 50 || k >= 5) continue;
        const float y = 84 + 80 * static_cast<float>(k);
        It row;
        row.kind = It::Row, row.x = 12, row.y = y, row.w = 468, row.h = 76, row.id = "kit" + std::to_string(k), row.lit = f.kit == k, row.first = row.lit;
        row.text = b_.words_at(36, c.y - 16, 100, 14);
        row.value = b_.words_at(100, c.y - 16, 130, 14) + "  " + b_.words_at(150, c.y + 10, 80, 30);
        const float cx = c.x + c.w / 2, cy = c.y + c.h / 2;
        // the class follows the d-pad, as Up and Down chose it before; Cross (or a second touch) on the chosen one: in
        const int kit = k;
        row.act = [&f, kit, cx, cy] {
            if (f.kit == kit) f.done();
            else f.tap(cx, cy);
        };
        if (b_.focus == row.id && f.kit != k) f.tap(cx, cy);
        row.step = [&f](int by) { f.spawn_by(by); };
        b_.items.push_back(std::move(row));
        if (drawn_)
            for (const HudQuad& q : *drawn_)
                if (q.tex.find("/kits/icon_") != std::string::npos && q.y >= c.y - 20 && q.y < c.y + c.h && q.rgba[3] > 0.3f) {
                    b_.items.push_back(picture(q, 140, y + 12, 70, 52));
                    break;
                }
        ++k;
    }
    b_.prev_tab = b_.next_tab = [&f] { f.team_by(); };
    // Each spawn point on the map: a place to touch (larger than its circle), reached by the d-pad too. The map is the
    // HUD's, drawn under the page; the frame shows the focus, the HUD's circle which point is chosen.
    for (const Ingame::Spot& s : f.spots()) {
        It p;
        p.kind = It::Row, p.w = p.h = 44, p.x = s.x * BigMenu::kW / 800 - 22, p.y = s.y * BigMenu::kH / 600 - 22;
        p.id = "spot" + std::to_string(s.group);
        const int group = s.group;
        p.act = [&f, group] {  // as the classes: the first press chooses it, a second one (or Cross on the chosen one) is in
            if (f.group == group) f.done();
            else f.group = group;
        };
        p.step = [&f](int by) { f.spawn_by(by); };
        b_.items.push_back(std::move(p));
    }
    // The original's local kill message (who killed the player, with what): its own text lies under this page.
    f.large_pages = true;
    if (const std::string by = f.killed_by(); !by.empty()) b_.items.push_back(words(12, 486, 330, by, 14));
    b_.items.push_back(words(12, 506, 330, f.status(), 14));
    buttons(540, 600, 340, 494, 612, 44);
    for (It& it : b_.items)  // Circle: CLOSE, the first button
        if (it.kind == It::Button && it.act) {
            auto a = it.act;
            b_.back = [a] { a(); };
            break;
        }
}

// The scoreboard: each side's panel, its rows larger. The rows scroll with up and down, as before.
void BigBattle::board() {
    for (int s = 0; s < 2; ++s) {
        const float x = 8 + 476 * static_cast<float>(s);
        b_.items.push_back(panel(x, 34, 468, 452));
        table(400 * static_cast<float>(s), 30, 400, 22, x + 8, 36, 452, 30, 18);
        const float end = table(400 * static_cast<float>(s), 52, 400, 400, x + 8, 68, 452, 22, 14);
        table(400 * static_cast<float>(s), 460, 400, 40, x + 8, std::max(end + 8, 430.0f), 452, 24, 14);
    }
    buttons(540, 600, 8, 494, BigMenu::kW - 16, 44);
    b_.back = [this] { field_->board = false; };
}

void BigBattle::build(const std::vector<HudQuad>& original) {
    drawn_ = &original;
    laid_out = true;
    b_.back = b_.prev_tab = b_.next_tab = nullptr;
    if (field_) {
        if (field_->board) return board();
        if (field_->spawning) return spawn();
        field_->map_left = kMapLeft;
        laid_out = false;  // the battle itself: the HUD's own
        return;
    }
    const int debrief = static_cast<int>(b_.menu().number("ShowDebriefing"));
    if (debrief == 1) result();
    else if (debrief == 3) ending();
    else briefing();
    if (!b_.back)  // Circle: the first button (DONE), as the original's Escape
        for (const It& it : b_.items)
            if (it.kind == It::Button && it.act) {
                auto a = it.act;
                b_.back = [a] { a(); };
                break;
            }
}

}  // namespace obf
