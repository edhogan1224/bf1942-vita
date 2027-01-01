#include "big_menu.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace obf {

namespace {

// The buttons' pictures are 128 x 128 with the button itself in their top left corner (as the original draws them).
constexpr float kArtW = 107.0f / 128, kArtH = 24.0f / 128;
const float kDark[4] = {0.06f, 0.06f, 0.04f, 1}, kLight[4] = {0.86f, 0.86f, 0.78f, 1}, kGrey[4] = {0.55f, 0.55f, 0.55f, 1};
const float kKhaki[4] = {0.49f, 0.54f, 0.29f, 1}, kHead[4] = {0.52f, 0.49f, 0.30f, 1};  // the original's chosen row and heading bar

HudQuad solid(float x, float y, float w, float h, const float rgba[4], float alpha = 1) {
    HudQuad q{};
    q.x = x, q.y = y, q.w = w, q.h = h, q.u0 = -1, q.u1 = q.v1 = 1;
    std::copy_n(rgba, 4, q.rgba), q.rgba[3] *= alpha;
    return q;
}

HudQuad picture(float x, float y, float w, float h, const std::string& tex, float u1 = 1, float v1 = 1, float alpha = 1) {
    HudQuad q{};
    q.x = x, q.y = y, q.w = w, q.h = h, q.u0 = 0, q.v0 = 0, q.u1 = u1, q.v1 = v1, q.tex = tex;
    q.rgba[0] = q.rgba[1] = q.rgba[2] = 1, q.rgba[3] = alpha;
    return q;
}

void frame(std::vector<HudQuad>& out, float x, float y, float w, float h, const float rgba[4], float t = 2) {
    out.push_back(solid(x, y, w, t, rgba)), out.push_back(solid(x, y + h - t, w, t, rgba));
    out.push_back(solid(x, y + t, t, h - 2 * t, rgba)), out.push_back(solid(x + w - t, y + t, t, h - 2 * t, rgba));
}

}  // namespace

std::string BigMenu::capital(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

const Menu::Control* BigMenu::control(float ox, float oy, int kind) const {
    for (const Menu::Control& c : m_.controls())
        if ((kind < 0 || c.kind == kind) && ox >= c.x && ox < c.x + c.w && oy >= c.y && oy < c.y + c.h) return &c;
    return nullptr;
}

std::string BigMenu::words_at(float ox, float oy, float ow, float oh) const {
    // words whose middle lies inside (not those beside that only reach in), each once (a page fading in draws its
    // words in several layers)
    std::vector<const Menu::Words*> in;
    for (const Menu::Words& w : m_.words()) {
        const float mx = w.x + w.w / 2;
        if (w.alpha > 0.9f && mx >= ox && mx < ox + ow && w.y + 1 >= oy && w.y < oy + oh &&
            std::none_of(in.begin(), in.end(), [&](const Menu::Words* o) { return o->s == w.s && std::fabs(o->x - w.x) < 2 && std::fabs(o->y - w.y) < 2; }))
            in.push_back(&w);
    }
    std::stable_sort(in.begin(), in.end(), [](const Menu::Words* a, const Menu::Words* b) { return std::fabs(a->y - b->y) > 3 ? a->y < b->y : a->x < b->x; });
    std::string s;
    for (const Menu::Words* w : in) {
        if (!s.empty() && s.back() != ' ' && w->s != "%") s += ' ';
        s += w->s;
    }
    return s;
}

void BigMenu::click(float ox, float oy) {
    const float x = m_.x(), y = m_.y();
    m_.point(ox, oy), m_.tick(0.001f), m_.press(Menu::Select), m_.point(x, y);
}

void BigMenu::slide_to(const Menu::Control& c, float part) {
    const float x = m_.x(), y = m_.y();
    m_.point(c.x + std::clamp(part, 0.0f, 1.0f) * c.w, c.y + c.h / 2), m_.drag(true), m_.tick(0.001f), m_.drag(false), m_.point(x, y);
}

void BigMenu::pick_row(const std::string& list, int index) {
    Menu::List& l = m_.list(list);
    if (index < 0 || index >= static_cast<int>(l.rows.size())) return;
    const Menu::Control* first = nullptr;  // the row now at the top of the list, as last drawn
    for (const Menu::Control& c : m_.controls())
        if (c.kind == Menu::Control::Row && c.list == list && (!first || c.y < first->y)) first = &c;
    if (!first) return;
    l.top = index, l.scroll(0);  // in reach (as near the top as the list goes)
    click(first->x + 4, first->y + first->h * (static_cast<float>(index - l.top) + 0.5f));
}

BigMenu::Item* BigMenu::focused() {
    for (Item& i : items)
        if (i.id == focus && i.focusable()) return &i;
    return nullptr;
}

void BigMenu::move(int dx, int dy) {
    Item* f = focused();
    if (!f) return;
    const float fx = f->x + f->w / 2, fy = f->y + f->h / 2;
    float best = 1e9f;
    const Item* to = nullptr;
    for (const Item& i : items) {
        if (&i == f || !i.focusable()) continue;
        const float x = i.x + i.w / 2, y = i.y + i.h / 2, along = (x - fx) * static_cast<float>(dx) + (y - fy) * static_cast<float>(dy);
        // edges, not middles, for the side distance: a wide row and a narrow button beside it line up
        const float gap = dx ? std::max(0.0f, std::max(i.y - (f->y + f->h), f->y - (i.y + i.h))) : std::max(0.0f, std::max(i.x - (f->x + f->w), f->x - (i.x + i.w)));
        if (along < 4) continue;
        if (const float d = along + gap * 4; d < best) best = d, to = &i;
    }
    if (to) focus = to->id;
}

void BigMenu::update(const Input& in, float dt) {
    items.clear(), areas.clear(), back = prev_tab = next_tab = nullptr;
    if (page) page(*this);
    for (size_t k = 0; k < items.size(); ++k)
        if (items[k].id.empty()) items[k].id = "#" + std::to_string(k) + items[k].text;
    if (!focused()) {  // the page's first choice, else its first item that does something
        focus.clear();
        for (const Item& i : items)
            if (i.focusable() && (i.first || focus.empty())) focus = i.id;
    }
    const unsigned pressed = in.held & ~was_, pads = in.held & (kUp | kDown | kLeft | kRight);
    was_ = in.held;
    repeat_ = pads ? repeat_ + dt : 0;
    unsigned go = pressed & pads;
    if (repeat_ > 0.4f) go |= pads, repeat_ -= 0.1f;  // held: again and again
    if (Item* f = focused(); f && f->step && (go & (kLeft | kRight))) f->step(go & kRight ? 1 : -1), go &= ~(kLeft | kRight);
    if (go & (kLeft | kRight | kUp | kDown)) move((go & kRight ? 1 : 0) - (go & kLeft ? 1 : 0), go & (kLeft | kRight) ? 0 : (go & kDown ? 1 : 0) - (go & kUp ? 1 : 0));
    if (pressed & kCross)
        if (Item* f = focused(); f && f->act) f->act();
    if ((pressed & kCircle) && back) back();
    if ((pressed & kL) && prev_tab) prev_tab();
    if ((pressed & kR) && next_tab) next_tab();
    // A finger: what it lands on is focused and pressed; on a slider it drags.
    if (in.touch) {
        Item* hit = nullptr;
        if (!touched_) {
            for (Item& i : items)
                if (i.focusable() && !i.hidden && in.tx >= i.x - 4 && in.tx < i.x + i.w + 4 && in.ty >= i.y - 4 && in.ty < i.y + i.h + 4) hit = &i;  // the last drawn is on top
            area_ = -1, dragged_ = false, finger_y_ = in.ty, waiting_.clear();
            for (size_t k = 0; k < areas.size(); ++k)
                if (areas[k].by && in.tx >= areas[k].x && in.tx < areas[k].x + areas[k].w && in.ty >= areas[k].y && in.ty < areas[k].y + areas[k].h) area_ = static_cast<int>(k);
            if (hit && hit->slide) area_ = -1;  // a slider is dragged sideways: the page stays
            if (hit && area_ >= 0) waiting_ = hit->id;
            else if (hit) {
                focus = hit->id, held_slider_ = hit->slide ? hit->id : "";
                if (!hit->slide && hit->act) hit->act();
            }
        } else if (area_ >= 0 && area_ < static_cast<int>(areas.size())) {
            if (!dragged_ && std::fabs(in.ty - finger_y_) > 12) dragged_ = true, finger_y_ = in.ty, waiting_.clear();
            if (dragged_) areas[static_cast<size_t>(area_)].by(finger_y_ - in.ty), finger_y_ = in.ty;
        }
        if (!held_slider_.empty())
            for (Item& i : items)
                if (i.id == held_slider_ && i.slide) i.slide(std::clamp((in.tx - i.x) / std::max(i.w, 1.0f), 0.0f, 1.0f));
    } else {
        if (touched_ && !waiting_.empty() && !dragged_)  // lifted where it came down: a press
            for (Item& i : items)
                if (i.id == waiting_ && i.focusable() && !i.hidden) {
                    focus = i.id;
                    if (i.act) i.act();
                    break;
                }
        held_slider_.clear(), waiting_.clear(), area_ = -1, dragged_ = false;
    }
    touched_ = in.touch;
}

const DifFont& BigMenu::sized(size_t k) {
    static const char* const kNames[] = {"trebuchet ms18.dif", "trebuchet ms14.dif", "trebuchet ms11.dif", "trebuchet ms8.dif"};
    if (!sized_[k]) sized_[k] = &m_.font(kNames[k]);  // Menu keeps its fonts where they are
    return *sized_[k];
}

float BigMenu::wide(size_t k, const std::string& s) {
    auto& known = wide_[k];
    if (auto it = known.find(s); it != known.end()) return it->second;
    if (known.size() > 1024) known.clear();  // counters and clocks make new words all the time
    return known[s] = sized(k).width(s);
}

void BigMenu::text(std::vector<HudQuad>& out, const std::string& s, float x, float y, float w, float size, int align, const float rgba[4], bool shrink) {
    // the size asked for, or the game's next smaller one until it fits
    static const float kSizes[] = {18, 14, 11, 8};
    size_t k = 0;
    while (k < 3 && kSizes[k] > size) ++k;
    while (shrink && k < 3 && w > 0 && wide(k, s) > w) ++k;
    const DifFont& f = sized(k);
    y += (std::min(size, 18.0f) - kSizes[k]) * 0.5f;  // a smaller one stays on the same middle line
    const float width = wide(k, s);
    Menu::write(f, s, std::floor(align == 1 ? x + (w - width) / 2 : align == 2 ? x + w - width : x), std::floor(y), rgba, out);
}

void BigMenu::draw(std::vector<HudQuad>& out) {
    const Item* f = focused();
    // Every button's words in one size: the game's largest font in which all of them fit.
    float buttons = 18;
    for (size_t k = 0; k < 4; ++k) {
        buttons = k == 0 ? 18.0f : k == 1 ? 14.0f : k == 2 ? 11.0f : 8.0f;
        bool fits = true;
        for (const Item& i : items)
            if ((i.kind == Item::Button || i.kind == Item::Tab) && wide(k, i.text) > i.w - 12) fits = false;
        if (fits) break;
    }
    for (const Item& i : items) {
        if (i.hidden) continue;
        const bool on = &i == f;
        const float mid = i.y + i.h / 2 - 9;  // the 18 pixel font's line, in the middle
        switch (i.kind) {
            case Item::Panel:
                out.push_back(solid(i.x, i.y, i.w, i.h, i.rgba));
                frame(out, i.x, i.y, i.w, i.h, kGrey);
                break;
            case Item::Heading:
                out.push_back(solid(i.x, i.y, i.w, i.h, kHead));
                text(out, i.text, i.x + 10, i.y + i.h / 2 - (i.size >= 18 ? 9 : 7), i.w - 20, i.size, i.align, kDark);
                break;
            case Item::Picture: out.push_back(picture(i.x, i.y, i.w, i.h, i.art, i.u1, i.v1, i.rgba[3])); break;
            case Item::Text: text(out, i.text, i.x, i.y, i.w, i.size, i.align, i.rgba); break;
            case Item::Button:
            case Item::Tab: {
                const std::string base = "menu/texture/menu/" + i.art;
                // the original: chosen _mc (only the plain button has one), the pointer over it _mo, else _n
                const std::string tex = i.lit && i.art == "knapp" ? base + "_mc" : on ? base + "_mo" : base + "_n";
                out.push_back(picture(i.x, i.y, i.w, i.h, tex, kArtW, kArtH));
                if (i.lit && i.art != "knapp") frame(out, i.x + 2, i.y + 2, i.w - 4, i.h - 4, kKhaki);
                if (!i.value.empty())  // a picture on it (the original's arrows), its own size times two
                    out.push_back(picture(i.x + i.w / 2 - 16, i.y + i.h / 2 - 8, 32, 16, i.value));
                if (i.dim) out.push_back(solid(i.x, i.y, i.w, i.h, kDark, 0.6f));
                text(out, i.text, i.x + 6, mid, i.w - 12, buttons, 1, i.lit && i.art == "knapp" ? kDark : kLight, false);
                break;
            }
            case Item::Row:
                if (i.lit) out.push_back(solid(i.x, i.y, i.w, i.h, kKhaki));
                if (on) frame(out, i.x, i.y, i.w, i.h, kLight);
                text(out, i.text, i.x + 12, mid, i.w - 24, 18, 0, kLight);
                if (!i.value.empty()) text(out, i.value, i.x + 12, mid, i.w - 24, 18, 2, kLight);
                break;
            case Item::Toggle: {
                if (on) frame(out, i.x, i.y, i.w, i.h, kLight);
                text(out, i.text, i.x + 12, mid, i.w - 70, 18, 0, kLight);
                const float b = i.h - 14, bx = i.x + i.w - b - 12, by = i.y + 7;
                out.push_back(solid(bx, by, b, b, kGrey)), out.push_back(solid(bx + 2, by + 2, b - 4, b - 4, kDark));
                if (i.lit) out.push_back(solid(bx + 6, by + 6, b - 12, b - 12, kKhaki));
                break;
            }
            case Item::Slider: {
                // the original's slider, larger: its words above, a long track below, the value's words beside it
                if (on) frame(out, i.x, i.y, i.w, i.h, kLight);
                text(out, i.text, i.x + 12, i.y + 4, i.w - 24, 14, 0, kLight);
                const float tx = i.x + 12, tw = i.w * 0.66f, ty = i.y + i.h - 20;
                out.push_back(solid(tx, ty, tw, 12, kGrey)), out.push_back(solid(tx + 2, ty + 2, tw - 4, 8, kDark));
                const float knob = tx + std::clamp(i.part, 0.0f, 1.0f) * (tw - 16);
                out.push_back(solid(knob, ty - 7, 16, 26, kLight));
                text(out, i.value, tx + tw + 10, i.y + i.h - 26, i.x + i.w - (tx + tw + 10) - 12, 18, 2, kLight);
                break;
            }
        }
    }
}

}  // namespace obf
