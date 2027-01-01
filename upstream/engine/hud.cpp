#include "hud.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

#include "vfs.h"

namespace obf {

std::map<std::string, std::string> lexicon_parse(const std::vector<uint8_t>& data, int lang) {
    std::map<std::string, std::string> out;
    if (data.size() < 8) return out;
    auto u32 = [&](size_t at) { return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 | uint32_t(data[at + 2]) << 16 | uint32_t(data[at + 3]) << 24; };
    uint32_t records = u32(0), per = u32(4);
    size_t at = 8;
    auto next = [&](std::string& s) {  // one zero-terminated UTF-16LE string as Latin-1; false at the end of the data
        s.clear();
        for (; at + 1 < data.size(); at += 2) {
            unsigned c = data[at] | unsigned(data[at + 1]) << 8;
            if (!c) return at += 2, true;
            s += c < 256 ? static_cast<char>(c) : '?';
        }
        return false;
    };
    std::vector<std::string> rec(per);
    for (uint32_t r = 0; r < records && per > 1; ++r) {
        for (auto& s : rec)
            if (!next(s)) return out;
        if (r > 0 && static_cast<size_t>(lang) + 1 < per) out[rec[0]] = rec[static_cast<size_t>(lang) + 1];
    }
    return out;
}

std::map<std::string, std::string> lexicon_load(const Vfs& vfs, int lang) {
    std::map<std::string, std::string> out;
    for (const std::string& dir : vfs.mods()) {
        std::vector<uint8_t> d;
        if (FILE* f = std::fopen((dir + "/lexiconAll.dat").c_str(), "rb")) {
            static uint8_t part[32768];
            for (size_t n; (n = std::fread(part, 1, sizeof part, f)) > 0;) d.insert(d.end(), part, part + n);
            std::fclose(f);
        }
        for (auto& [k, t] : lexicon_parse(d, lang))
            if (!t.empty() || !out.count(k)) out[k] = t;
    }
    return out;
}

Font font_parse(const std::string& text) {
    Font f;
    std::istringstream in(text);
    std::string line;
    bool header = true;
    int glyphs = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (header) {
            if (line.rfind("---", 0) == 0) {
                header = false;
                continue;
            }
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            k.erase(std::remove(k.begin(), k.end(), ' '), k.end());
            v.erase(0, v.find_first_not_of(' '));
            int n = std::atoi(v.c_str());
            if (k == "Texture") f.texture = v;
            else if (k == "TextureWidth") f.tex_w = n;
            else if (k == "TextureHeight") f.tex_h = n;
            else if (k == "Height") f.height = n;
            else if (k == "BetweenWidth") f.between = n;
            else if (k == "SpaceWidth") f.space = n;
            continue;
        }
        if (line.size() < 2) continue;
        // "<char> x0 y x1": the first byte is the character (a space too)
        std::istringstream ls(line.substr(1));
        Glyph g;
        if (!(ls >> g.x0 >> g.y >> g.x1)) continue;
        if (g.x0 < 0 || g.y < 0 || g.x1 >= f.tex_w || g.y + f.height > f.tex_h) continue;
        f.glyphs[static_cast<unsigned char>(line[0])] = g, ++glyphs;
    }
    if (header || f.height <= 0 || f.tex_w <= 0 || f.tex_h <= 0 || !glyphs) throw std::runtime_error("font: no header or glyphs");
    for (char& c : f.texture) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return f;
}

namespace {
float advance(const Font& f, unsigned char c) {
    const Glyph& g = f.glyphs[c];
    // shortcut: SpaceWidth 1 reads as one texel; spaces get a third of the height until the original is measured
    if (c == ' ') return static_cast<float>(std::max(f.space, f.height / 3) + f.between);
    return g.x1 >= g.x0 ? static_cast<float>(g.x1 - g.x0 + 1 + f.between) : 0.0f;
}
}  // namespace

float text_width(const Font& f, const std::string& s, float scale) {
    float w = 0;
    for (unsigned char c : s) w += advance(f, c);
    return w * scale;
}

void hud_text(const Font& f, const std::string& s, float x, float y, float scale, const float rgba[4], std::vector<HudQuad>& out) {
    for (unsigned char c : s) {
        const Glyph& g = f.glyphs[c];
        if (c != ' ' && g.x1 >= g.x0) {
            float gw = static_cast<float>(g.x1 - g.x0 + 1);
            float tw = static_cast<float>(f.tex_w), th = static_cast<float>(f.tex_h);
            out.push_back({x, y, gw * scale, static_cast<float>(f.height) * scale, static_cast<float>(g.x0) / tw, static_cast<float>(g.y) / th,
                           static_cast<float>(g.x1 + 1) / tw, static_cast<float>(g.y + f.height) / th, {rgba[0], rgba[1], rgba[2], rgba[3]}});
        }
        x += advance(f, c) * scale;
    }
}

HudInfo::Place HudInfo::touched(float x, float y) const {
    auto in = [&](float x0, float y0, float x1, float y1) { return x >= x0 && x < x1 && y >= y0 && y < y1; };
    if (world > 0 && in(617, 28, 800, 206)) return Minimap;
    if (in(617, 0, 800, 28)) return Board;
    if (in(0, 480, 120, 600)) return Health;
    if (!vehicle.empty()) return in(130, 400, 350, 600) ? Vehicle : Nothing;
    if (in(680, 480, 800, 600)) return Ammunition;
    return in(205, 515, 680, 600) ? Weapons : Nothing;
}

std::vector<HudQuad> hud_layout(const Font& f, const HudInfo& in, int w, int h) {
    std::vector<HudQuad> q;
    if (!in.on) return q;
    const float s = std::max(1.0f, std::round(static_cast<float>(h) / 480.0f)), W = static_cast<float>(w), H = static_cast<float>(h);
    const float white[4] = {1, 1, 1, 0.9f}, shade[4] = {0, 0, 0, 0.45f}, ally[4] = {0.55f, 0.75f, 1, 1}, axis[4] = {1, 0.55f, 0.45f, 1};
    auto solid = [&](float x, float y, float bw, float bh, const float c[4]) { q.push_back({x, y, bw, bh, -1, 0, 0, 0, {c[0], c[1], c[2], c[3]}}); };
    auto text = [&](const std::string& t, float x, float y, const float c[4]) { hud_text(f, t, x, y, s, c, q); };
    const float lh = static_cast<float>(f.height + 2) * s;

    // crosshair: four ticks around the centre
    float cx = std::round(W / 2), cy = std::round(H / 2), t = 2 * s, len = 6 * s, gap = 4 * s;
    const float cross[4] = {in.cross[0], in.cross[1], in.cross[2], 0.9f};
    if (!in.bare && !in.map_big && !in.no_cross)
        solid(cx - gap - len, cy - t / 2, len, t, cross), solid(cx + gap, cy - t / 2, len, t, cross),
        solid(cx - t / 2, cy - gap - len, t, len, cross), solid(cx - t / 2, cy + gap, t, len, cross);

    // The original's layout is made for 800 x 600 and stretched to the screen on each axis: these spots and sizes are
    // measured on maintainer captures at 1920 x 1080 (x 2.4, y 1.8), El Alamein; menu/InGame (a MemeFile) holds them.
    const float sx = W / 800, sy = H / 600;
    // A panel drawn k times larger about (from), which lands on (to)
    float k = 1, fx = 0, fy0 = 0, tx = 0, ty = 0;
    auto at = [&](float from_x, float from_y, float to_x, float to_y, float scale) { k = scale, fx = from_x, fy0 = from_y, tx = to_x, ty = to_y; };
    auto X = [&](float x) { return (tx + (x - fx) * k) * sx; };
    auto Y = [&](float y) { return (ty + (y - fy0) * k) * sy; };
    auto V = [&](float x, float y, float bw, float bh, const std::string& t, float u0, float v0, float u1, float v1, const float* c = nullptr) {
        const float one[4] = {1, 1, 1, 1};
        if (!c) c = one;
        q.push_back({X(x), Y(y), bw * k * sx, bh * k * sy, u0, v0, u1, v1, {c[0], c[1], c[2], c[3]}, t, 0});
    };
    auto vsolid = [&](float x, float y, float bw, float bh, const float c[4]) { solid(X(x), Y(y), bw * k * sx, bh * k * sy, c); };
    auto vtext = [&](const std::string& t, float x, float y, float height, const float c[4], bool right = false) {
        float sc = std::max(1.0f, std::round(height * k * sy / static_cast<float>(std::max(1, f.height))));  // a pixel font: whole scales
        hud_text(f, t, X(x) - (right ? text_width(f, t, sc) : 0.0f), Y(y), sc, c, q);
    };
    if (!in.scope.empty()) V(0, 0, 800, 600, in.scope, 0, 0, 1, 1);
    const float frame[4] = {0.08f, 0.08f, 0.08f, 0.8f}, panel[4] = {0.18f, 0.18f, 0.18f, 0.7f};

    // tickets, above the minimap: allies left (blue), an empty box, axis right (red), each with its flag
    vsolid(621, 5.5f, 66, 20.5f, panel), vsolid(691, 5.5f, 34, 20.5f, panel), vsolid(727, 5.5f, 67, 20.5f, panel);
    for (int k = 0; k < 2; ++k) {  // k 0: team 2 (allies) on the left
        int team = k == 0 ? 2 : 1;
        float bx = k == 0 ? 621 : 727;
        if (!in.flag_tex[team - 1].empty()) V(bx + 4, 9, 18, 13, in.flag_tex[team - 1], 0, 0, 1, 1);
        vtext(std::to_string(in.tickets[team - 1]), bx + 62, 8.5f, 13, team == 2 ? ally : axis, true);
    }

    // health bar (64 x 64 texels at 47.5, 525; the bar is columns 0-21, rows 2-61, filled from the bottom)
    float by = H - 10 * s - lh;
    if (in.bare) {
    } else if (!in.health_empty.empty()) {
        const float top = 2 + (1 - static_cast<float>(std::clamp(in.hp, 0, 100)) / 100) * 59;
        if (in.pad) at(47.5f, 589, 14, 594, HudInfo::kPanel);
        V(47.5f, 525, 64, 64, in.health_empty, 0, 0, 1, 1);
        V(47.5f, 525 + top, 22, 64 - top, in.health_full, 0, top / 64, 22.0f / 64, 1);
        if (in.pad) vtext(std::to_string(std::max(0, in.hp)), 73, 543, 14, in.hp > 35 ? white : axis);
        at(0, 0, 0, 0, 1);
        by = 525 * sy - 2 * s;
    } else {
        solid(10 * s, by, 104 * s, lh, shade);
        solid(12 * s, by + 2 * s, static_cast<float>(std::clamp(in.hp, 0, 100)) * s, lh - 4 * s, in.hp > 25 ? ally : axis);
        text(std::to_string(std::max(0, in.hp)), 120 * s, by + s, white);
    }
    // ammunition: the soldier panel (64 x 64 at 691, 527), the weapon's magazine at setAmomBarPosX from the panel and
    // its bottom setAmomBarPosY above the screen's, filled from the bottom; rounds at the top right, magazines in the tab
    if (in.bare) {
    } else if (!in.ammo_empty.empty() && in.rounds >= 0) {
        const float px = 691, py = 527, mx = px + in.ammo_x, my = 600 + in.ammo_y - 64;
        float rows = std::clamp(in.ammo_rows, 0.0f, 64.0f) * (in.mag > 0 ? std::clamp(static_cast<float>(in.rounds) / static_cast<float>(in.mag), 0.0f, 1.0f) : 1.0f);
        if (in.pad) at(px + 64, 591, 792, 594, HudInfo::kPanel);
        V(px, py, 64, 64, "menu/texture/ingame/ammobar_soldier_panel_64x64", 0, 0, 1, 1);
        V(mx, my, 32, 64, in.ammo_empty, 0, 0, 1, 1);
        if (!in.reloading) V(mx, my + 64 - rows, 32, rows, in.ammo_full, 0, (64 - rows) / 64, 1, 1);
        vtext(std::to_string(in.rounds), px + 38, 530, 12, in.rounds == 0 && in.spare == 0 && !in.reloading ? axis : white, true);
        vtext(std::to_string(in.spare), px + 56, 575, 10, white, true);
        at(0, 0, 0, 0, 1);
    } else if (!in.weapon.empty() && in.vehicle_icon.empty()) {
        std::string wl = in.weapon;
        if (in.rounds >= 0) wl += "  " + std::to_string(in.rounds) + " / " + std::to_string(in.spare) + (in.reloading ? "  RELOADING" : "");
        text(wl, 10 * s, by - lh, in.rounds == 0 && in.spare == 0 && !in.reloading ? axis : white);
    }
    if (in.charge >= 0 && !in.bare) {  // shortcut: the original's strength bar beside the ammunition, here under the crosshair
        const float gold[4] = {1, 0.85f, 0.2f, 0.95f};
        vsolid(359, 329, 82, 8, shade);
        vsolid(360, 330, 80 * std::clamp(in.charge, 0.0f, 1.0f), 6, gold);
    }
    if (!in.vehicle_icon.empty()) {
        // vehicle: its green health bar (32 x 64 at 174, 525.5), its picture (128 x 128 at 199, 450) with the seat's
        // dot at setVehicleIconPos, and per weapon (primary at 550, secondary at 670; one icon: the right slot) a
        // small reload / heat bar, the ammunition bar filled by rounds / magSize and a panel with the weapon's icon
        // and its rounds at the top left
        const float rows = 64 * in.vehicle_frac;
        if (in.pad) at(174, 589.5f, 140, 594, HudInfo::kVehicle);
        V(174, 525.5f, 32, 64, "menu/texture/ingame/vehicle_healthbar_empty_32x64", 0, 0, 1, 1);
        V(174, 525.5f + 64 - rows, 32, rows, "menu/texture/ingame/vehicle_healthbar_full_32x64", 0, (64 - rows) / 64, 1, 1);
        V(199, 450, 128, 128, in.vehicle_icon, 0, 0, 1, 1);
        const float dot[4] = {0.2f, 0.45f, 1, 1};
        if (in.seat_x >= 0) V(199 + in.seat_x - 3, 450 + in.seat_y - 3, 6, 6, "menu/texture/minimap/map_dot", 0, 0, 1, 1, dot);
        size_t n = in.vehicle_weapons.size();
        if (in.pad) at(774, 589.5f, 792, 594, HudInfo::kVehicle);
        for (size_t i = 0; i < n; ++i) {
            const HudInfo::VehicleWeapon& vw = in.vehicle_weapons[i];
            float x = (n == 1 || i == 1) ? 670 : 550;
            // reload bar: green and segmented in the capture (the vehicle health bar's art, shrunk); heat: the empty heat bar
            if (vw.bar == 1) V(x, 547, 24.4f, 41, "menu/texture/ingame/vehicle_healthbar_full_32x64", 0, 0, 1, 1);
            else if (vw.bar == 2) V(x, 545, 32, 64, "menu/texture/ingame/heatbar_empty_32x64", 0, 0, 1, 1);
            const float fill = 64 * std::clamp(vw.frac, 0.0f, 1.0f);
            V(x + 19, 525.5f, 32, 64, "menu/texture/ingame/ammobar_empty_32x64", 0, 0, 1, 1);
            V(x + 19, 525.5f + 64 - fill, 32, fill, "menu/texture/ingame/ammobar_full_32x64", 0, (64 - fill) / 64, 1, 1);
            V(x + 40, 525.5f, 64, 64, "menu/texture/ingame/ammobar_vehicle_panel_64x64", 0, 0, 1, 1);
            V(x + 40, 525.5f, 64, 64, vw.icon, 0, 0, 1, 1);
            if (vw.rounds >= 0) vtext(std::to_string(vw.rounds), x + 44, 528.5f, 12, vw.rounds == 0 ? axis : white);
        }
        at(0, 0, 0, 0, 1);
    } else if (in.vehicle_hp >= 0) {
        std::string v = in.vehicle + "  " + std::to_string(in.vehicle_hp);
        text(v, W - 10 * s - text_width(f, v, s), in.ammo_empty.empty() ? by : 527 * sy - lh, white);
    }

    // minimap, top right (173 x 171 at 621, 32), north up, 2 x 200 m around the player (shortcut: span estimated from
    // the grid lines in a capture; zoom levels not read), the level's 8 x 8 grid, markers
    if (in.world > 0) {
        const bool big = in.map_big;
        const float mx = big ? in.map_left : 621, my = big ? HudInfo::kMapTop : 32, mw = big ? HudInfo::kMapW : 173, mh = big ? HudInfo::kMapH : 171, r = big ? in.world / 2 : in.map_range;
        const float cx = big ? in.world / 2 : in.map_x, cz = big ? in.world / 2 : in.map_z;
        const float shade_map[4] = {1, 1, 1, in.map_alpha};
        vsolid(mx - 1.5f, my - 1.5f, mw + 3, mh + 3, frame);
        V(mx, my, mw, mh, "@minimap", (cx - r) / in.world, (cz + r) / in.world, (cx + r) / in.world, (cz - r) / in.world, shade_map);
        const float grid[4] = {1, 1, 1, 0.35f}, cell = in.world / 8;
        for (int k = 1; k < 8; ++k) {
            float gx = (static_cast<float>(k) * cell - cx + r) / (2 * r), gz = (cz + r - static_cast<float>(k) * cell) / (2 * r);
            if (gx > 0 && gx < 1) vsolid(mx + gx * mw, my, 0.5f, mh, grid);
            if (gz > 0 && gz < 1) vsolid(mx, my + gz * mh, mw, 0.6f, grid);
        }
        for (const MapIcon& ic : in.icons) {
            float ix = mx + (ic.x - cx + r) / (2 * r) * mw, iy = my + (cz + r - ic.z) / (2 * r) * mh, sz = ic.size * (big ? 0.8f : 0.5f);
            if (ix < mx || iy < my || ix > mx + mw || iy > my + mh) continue;
            q.push_back({(ix - sz / 2) * sx, (iy - sz / 2) * sy, sz * sx, sz * sy, 0, 0, 1, 1, {ic.rgba[0], ic.rgba[1], ic.rgba[2], ic.rgba[3]}, ic.tex, ic.yaw});
        }
        if (big)
            for (const HudInfo::Spot& s : in.spots) {  // shortcut: our colours; the circle is the game's
                const float px = in.map_u(s.x) * sx, py = in.map_v(s.z) * sy, d = s.chosen ? 46.0f : 34.0f;
                if (s.chosen) q.push_back({px - d / 2, py - d / 2, d, d, 0, 0, 1, 1, {1, 0.85f, 0.2f, 1}, "menu/texture/minimap/minimap_icon_ring_32x32"});
                q.push_back({px - 17, py - 17, 34, 34, 0, 0, 1, 1, {1, 1, 1, s.chosen ? 1.0f : 0.6f}, "menu/texture/minimap/minimap_icon_ring_32x32"});
            }
    }

    // kill / capture feed, top left below where the original's radio bar sits, newest at the bottom
    float fy = (in.pad && !in.radio_bar && in.radio_open < 0 ? 8.0f : in.pad ? 112.0f : 40.0f) * sy;
    for (const std::string& m : in.feed) text(m, 6 * sx, fy, white), fy += lh;

    // radio bar, top left: 64 x 32-texel buttons (frame and icon) with the key written on them, labels below; key
    // slots measured on the captures. Closed: the categories. Open: its category above its slot, its messages below,
    // labels on two alternating lines (shortcut: all drawn lit; the original greys some, rule unread).
    if (in.radio_bar || in.radio_open >= 0) {
        float slot[8] = {31, 96, 160, 225, 331, 396, 461, 526};
        for (int i = 0; in.pad && i < 8; ++i) slot[i] = 4 + static_cast<float>(i) * HudInfo::kRadioStep;
        const float bw = in.pad ? HudInfo::kRadioW : 64;
        const float pick[4] = {1, 0.85f, 0.3f, 0.75f};
        const float bh = in.pad ? HudInfo::kRadioH : 27, label_h = in.pad ? 9.0f : 6.5f, key_h = 8;
        auto button = [&](int k, float y, const HudInfo::RadioButton& b, float label_y, bool key) {
            if (b.icon.empty()) return;
            if (key && k == in.radio_pick) vsolid(slot[k] + 1, y - 1, bw - 2, bh + 2, pick);
            V(slot[k], y, bw, bh, b.icon, 0, 0, 1, 1);
            if (key && !in.pad) vtext("F" + std::to_string(k + 1), slot[k] + 5, y + 4.5f, key_h, white);
            float sc = std::max(1.0f, std::round(label_h * sy / static_cast<float>(std::max(1, f.height))));
            if (!b.label.empty()) hud_text(f, b.label, (slot[k] + bw / 2 - 1) * sx - text_width(f, b.label, sc) / 2, label_y * sy, sc, white, q);
        };
        if (in.radio_open < 0) {
            for (size_t k = 0; k < in.radio_row.size() && k < 8; ++k) button(static_cast<int>(k), 4.4f, in.radio_row[k], in.pad ? 45.0f : 30.0f, true);
        } else {
            int c = std::clamp(in.radio_open, 0, 7);
            button(c, 3.3f, {"menu/texture/radio/icon_f" + std::to_string(c + 1), ""}, 0, false);
            for (size_t k = 0; k < in.radio_row.size() && k < 8; ++k)
                button(static_cast<int>(k), in.pad ? 46.0f : 29.0f, in.radio_row[k], in.pad ? (k % 2 ? 98.0f : 86.0f) : k % 2 ? 67.0f : 56.0f, true);
        }
    }

    if (in.winner) {
        std::string m = in.winner < 0 ? "DRAW" : in.winner == in.team ? "VICTORY" : "DEFEAT";
        hud_text(f, m, W / 2 - text_width(f, m, 2 * s) / 2, H / 3, 2 * s, white, q);
    }
    return q;
}

}  // namespace obf
