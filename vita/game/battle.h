// The made-up battle: two teams, three flags along a road, guns, jeeps, supplies, sounds, a font and the bots' maps,
// written as the game's own scripts and files so that the real engine runs it. No game data.
#pragma once
#include "hud.h"
#include "soldier.h"

namespace battle {

// ---- text: the classic 5 x 7 dot font, doubled and smoothed
inline const uint8_t kDots[95][5] = {
    {0, 0, 0, 0, 0}, {0, 0, 0x5F, 0, 0}, {0, 7, 0, 7, 0}, {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 8, 0x64, 0x62}, {0x36, 0x49, 0x56, 0x20, 0x50}, {0, 8, 7, 3, 0},
    {0, 0x1C, 0x22, 0x41, 0}, {0, 0x41, 0x22, 0x1C, 0}, {0x2A, 0x1C, 0x7F, 0x1C, 0x2A}, {8, 8, 0x3E, 8, 8}, {0, 0x80, 0x70, 0x30, 0}, {8, 8, 8, 8, 8}, {0, 0, 0x60, 0x60, 0}, {0x20, 0x10, 8, 4, 2},
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0, 0x42, 0x7F, 0x40, 0}, {0x72, 0x49, 0x49, 0x49, 0x46}, {0x21, 0x41, 0x49, 0x4D, 0x33}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x31}, {0x41, 0x21, 0x11, 9, 7},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x46, 0x49, 0x49, 0x29, 0x1E}, {0, 0, 0x14, 0, 0}, {0, 0x40, 0x34, 0, 0}, {0, 8, 0x14, 0x22, 0x41}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0, 0x41, 0x22, 0x14, 8}, {2, 1, 0x59, 9, 6},
    {0x3E, 0x41, 0x5D, 0x59, 0x4E}, {0x7C, 0x12, 0x11, 0x12, 0x7C}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 9, 9, 9, 1}, {0x3E, 0x41, 0x41, 0x51, 0x73},
    {0x7F, 8, 8, 8, 0x7F}, {0, 0x41, 0x7F, 0x41, 0}, {0x20, 0x40, 0x41, 0x3F, 1}, {0x7F, 8, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 2, 0x1C, 2, 0x7F}, {0x7F, 4, 8, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 9, 9, 9, 6}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 9, 0x19, 0x29, 0x46}, {0x26, 0x49, 0x49, 0x49, 0x32}, {3, 1, 0x7F, 1, 3}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F},
    {0x63, 0x14, 8, 0x14, 0x63}, {3, 4, 0x78, 4, 3}, {0x61, 0x59, 0x49, 0x4D, 0x43}, {0, 0x7F, 0x41, 0x41, 0x41}, {2, 4, 8, 0x10, 0x20}, {0, 0x41, 0x41, 0x41, 0x7F}, {4, 2, 1, 2, 4}, {0x40, 0x40, 0x40, 0x40, 0x40},
    {0, 3, 7, 8, 0}, {0x20, 0x54, 0x54, 0x78, 0x40}, {0x7F, 0x28, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x28}, {0x38, 0x44, 0x44, 0x28, 0x7F}, {0x38, 0x54, 0x54, 0x54, 0x18}, {0, 8, 0x7E, 9, 2}, {0x18, 0xA4, 0xA4, 0x9C, 0x78},
    {0x7F, 8, 4, 4, 0x78}, {0, 0x44, 0x7D, 0x40, 0}, {0x20, 0x40, 0x40, 0x3D, 0}, {0x7F, 0x10, 0x28, 0x44, 0}, {0, 0x41, 0x7F, 0x40, 0}, {0x7C, 4, 0x78, 4, 0x78}, {0x7C, 8, 4, 4, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},
    {0xFC, 0x18, 0x24, 0x24, 0x18}, {0x18, 0x24, 0x24, 0x18, 0xFC}, {0x7C, 8, 4, 4, 8}, {0x48, 0x54, 0x54, 0x54, 0x24}, {4, 4, 0x3F, 0x44, 0x24}, {0x3C, 0x40, 0x40, 0x20, 0x7C}, {0x1C, 0x20, 0x40, 0x20, 0x1C}, {0x3C, 0x40, 0x30, 0x40, 0x3C},
    {0x44, 0x28, 0x10, 0x28, 0x44}, {0x4C, 0x90, 0x90, 0x90, 0x7C}, {0x44, 0x64, 0x54, 0x4C, 0x44}, {0, 8, 0x36, 0x41, 0}, {0, 0, 0x77, 0, 0}, {0, 0x41, 0x36, 8, 0}, {2, 1, 2, 4, 2}};

inline obf::Font font(obf::Vfs& vfs) {
    constexpr int W = 256, H = 128, cw = 12, ch = 18, per = W / cw;
    std::vector<uint8_t> a(W * H, 0);
    std::string txt = "Texture = font/battle.tga\nTextureWidth = 256\nTextureHeight = 128\nHeight = 16\nBetweenWidth = 2\nSpaceWidth = 6\n---\n";
    for (int c = 1; c < 95; ++c) {
        auto dot = [&](int x, int y) { return x >= 0 && x < 5 && y >= 0 && y < 8 && (kDots[c][x] >> y & 1); };
        const int ox = c % per * cw, oy = c / per * ch;
        int lo = 5, hi = -1;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 5; ++x) {
                if (dot(x, y)) lo = std::min(lo, x), hi = std::max(hi, x);
                for (int k = 0; k < 4; ++k) {  // Scale2x: corners cut where two neighbours meet
                    const int sx = k & 1 ? 1 : -1, sy = k & 2 ? 1 : -1;
                    const bool h = dot(x + sx, y), v = dot(x, y + sy);
                    const bool on = h == v && dot(x - sx, y) != h && dot(x, y - sy) != v ? h : dot(x, y);
                    a[static_cast<size_t>((oy + y * 2 + (k >> 1)) * W + ox + x * 2 + (k & 1))] = on ? 255 : 0;
                }
            }
        if (hi < lo) continue;
        char line[64];
        std::snprintf(line, sizeof line, "%c %d %d %d\n", c + 32, ox + lo * 2, oy, ox + hi * 2 + 1);
        txt += line;
    }
    vfs.add("font/battle.tga", testlevel::tga(W, H, 8, [&](int x, int y, uint8_t* p) { p[3] = a[static_cast<size_t>(y * W + x)]; }));
    return obf::font_parse(txt);
}

// ---- sounds, worked out from noise and sines
constexpr int kRate = 22050;
struct Noise {
    uint32_t s = 22222;
    float low = 0;
    float white() { return s = s * 196314165u + 907633515u, static_cast<float>(static_cast<int32_t>(s)) / 2147483648.0f; }
    float soft(float k) { return low += (white() - low) * k; }  // k near 0: a rumble
};
template <class F>
void wav(obf::Vfs& vfs, const std::string& name, float seconds, F f) {
    const size_t n = static_cast<size_t>(seconds * kRate);
    std::vector<float> v(n);
    float top = 1e-6f;
    for (size_t i = 0; i < n; ++i) v[i] = f(static_cast<float>(i) / kRate), top = std::max(top, std::fabs(v[i]));
    Writer w;
    w.raw("RIFF", 4), w.u32(36 + n * 2), w.raw("WAVEfmt ", 8), w.u32(16), w.u16(1), w.u16(1), w.u32(kRate), w.u32(kRate * 2), w.u16(2), w.u16(16), w.raw("data", 4), w.u32(n * 2);
    for (float x : v) w.put(static_cast<int16_t>(x / top * 30000));
    vfs.add("sound/44khz/" + name + ".wav", std::move(w.d));
}
inline std::string load(const std::string& name, const char* more = "") { return "load @ROOT/Sound/@RTD/" + name + ".wav\n" + more + "\n"; }

inline void sounds(obf::Vfs& vfs) {
    Noise n;
    auto bang = [&](float t, float decay, float body, float k) { return n.soft(k) * std::exp(-t * decay) + 0.5f * std::sin(6.2831853f * body * t * std::exp(-t * 6)) * std::exp(-t * decay * 0.7f) + 0.35f * n.white() * std::exp(-t * 90); };
    wav(vfs, "rifle", 0.7f, [&](float t) { return bang(t, 11, 130, 0.35f); });
    wav(vfs, "pistol", 0.35f, [&](float t) { return bang(t, 22, 210, 0.55f); });
    wav(vfs, "rocket", 1.2f, [&](float t) { return bang(t, 7, 90, 0.2f) + 0.8f * n.soft(0.25f) * std::exp(-t * 2.5f); });
    wav(vfs, "smg", 0.4f, [&](float t) { return bang(std::fmod(t, 0.1f), 45, 180, 0.5f); });      // 10 rounds a second, loops
    wav(vfs, "mg", 0.5f, [&](float t) { return bang(std::fmod(t, 0.125f), 28, 110, 0.35f); });    // 8 rounds a second, loops
    wav(vfs, "blast", 2.0f, [&](float t) { return n.soft(0.12f) * std::exp(-t * 2.2f) * 2 + 0.7f * std::sin(6.2831853f * 55 * t * std::exp(-t * 2)) * std::exp(-t * 4); });
    auto click = [&](float t, float at, float f) { return t < at ? 0.0f : (std::sin(6.2831853f * f * (t - at)) + 0.7f * n.white()) * std::exp(-(t - at) * 70); };
    wav(vfs, "reload", 1.3f, [&](float t) { return click(t, 0.05f, 900) + click(t, 0.12f, 600) + click(t, 0.75f, 700) + click(t, 1.05f, 1200) + click(t, 1.15f, 800); });
    wav(vfs, "throw", 0.3f, [&](float t) { return n.soft(0.3f) * std::sin(std::min(1.0f, t / 0.3f) * 3.1416f); });
    for (int k = 0; k < 2; ++k)
        wav(vfs, k ? "step2" : "step1", 0.18f, [&](float t) { return (n.soft(k ? 0.22f : 0.16f) + 0.3f * n.soft(0.05f)) * std::exp(-t * 28) * std::min(1.0f, t * 300); });
    wav(vfs, "land", 0.3f, [&](float t) { return n.soft(0.1f) * std::exp(-t * 16) + 0.4f * std::sin(6.2831853f * 70 * t) * std::exp(-t * 20); });
    auto voice = [&](float t, float f, float len) { const float p = std::fmod(t * f, 1.0f); return (2 * p - 1 + 0.3f * n.white()) * std::sin(std::min(1.0f, t / len) * 3.1416f); };
    wav(vfs, "hurt", 0.28f, [&](float t) { return voice(t, 190 - 220 * t, 0.28f); });
    wav(vfs, "die", 0.8f, [&](float t) { return voice(t, 170 - 110 * t, 0.8f); });
    wav(vfs, "motor", 1.0f, [&](float t) {  // 25 firings, a whole number of every part: loops without a click
        const float a = 6.2831853f * t;
        return std::sin(a * 50) + 0.6f * std::sin(a * 100 + 0.5f) + 0.5f * std::sin(a * 25) + 0.3f * std::sin(a * 150 + 1) + 0.15f * std::sin(a * 325);
    });
    auto tune = [&](const char* name, std::vector<float> notes) {
        wav(vfs, name, static_cast<float>(notes.size()) * 0.16f + 0.15f, [&, notes](float t) {
            const size_t k = std::min(notes.size() - 1, static_cast<size_t>(t / 0.16f));
            const float at = t - static_cast<float>(k) * 0.16f;
            return (std::sin(6.2831853f * notes[k] * t) + 0.3f * std::sin(6.2831853f * 2 * notes[k] * t)) * std::exp(-at * 5) * std::min(1.0f, at * 200);
        });
    };
    tune("gain", {523, 659, 784}), tune("lose", {523, 440, 349}), tune("warn", {880, 880}), tune("beep", {700});

    auto script = [&](const std::string& path, const std::string& t) { vfs.add(path, testlevel::text(t)); };
    auto one = [&](const std::string& name, const std::string& shot, const char* dist) { script("objects/weapons/" + name + ".ssc", "newPatch\n" + load(shot, dist) + "newPatch\n" + load("reload", "minDistance 2")); };
    auto loop = [&](const std::string& name, const std::string& shot, const char* dist) { script("objects/weapons/" + name + ".ssc", "newPatch\nnewPatch\n" + load("reload", "minDistance 2") + "newPatch\nnewPatch\nnewPatch\nnewPatch\n" + load(shot, dist)); };
    one("rifle", "rifle", "minDistance 10"), one("pistol", "pistol", "minDistance 7"), one("rocket", "rocket", "minDistance 12"), one("throw", "throw", "minDistance 2");
    loop("smg", "smg", "loop\nstop FinishSample\nminDistance 8"), loop("mg", "mg", "loop\nstop FinishSample\nminDistance 12");
    script("objects/effects/blast.ssc", "newPatch\n" + load("blast", "minDistance 20"));
    script("objects/vehicles/motor.ssc", load("motor", "loop\nminDistance 5\nvolume 0.5\nbeginEffect\ncontrolDestination Pitch\ncontrolSource Default\nenvelope Ramp\nparam 0\nparam 1\nparam 0.6\nparam 0.9\nendEffect"));
    const std::string s = "objects/soldiers/common/sounds/", steps = "newPatch\n" + load("step1", "minDistance 2") + load("step2", "minDistance 2");
    for (const char* f : {"soldierrun", "soldierwalk", "soldiercrouchmove", "soldiercrawlmove", "soldierstop"}) script(s + f + ".ssc", steps + steps + steps + steps);
    for (const char* f : {"soldierjumpland", "soldiertocrawl", "soldierstandup", "soldiertocrouch", "soldierfromcrouch"}) script(s + f + ".ssc", "newPatch\n" + load("land", "minDistance 2\nvolume 0.7"));
    script(s + "soldierhitdamage.ssc", "newPatch\n" + load("hurt", "minDistance 4")), script(s + "soldierkilled.ssc", "newPatch\n" + load("die", "minDistance 5"));
    script("bf1942/game/gameplay.ssc", "newPatch\n" + load("gain", "stereo") + "newPatch\n" + load("lose", "stereo") + "newPatch\n" + load("warn", "stereo") + "newPatch\n" + load("warn", "stereo") + "newPatch\n" + load("beep", "stereo") + "newPatch\n" + load("beep", "stereo"));
}

// ---- the battlefield
struct Flag { const char* name; float x, z; int team; bool locked; };
struct Site {
    std::vector<Flag> flags;
    std::vector<obf::DrawItem> far;  // scenery round the battle, not placed by scripts
    float jeep[2][2];                // one jeep of each team
};
inline float height(const obf::Heightmap& hm, float x, float z) {  // between the samples, as the physics sees it
    const float u = std::clamp(x / testlevel::kCell, 0.0f, 510.0f), v = std::clamp(z / testlevel::kCell, 0.0f, 510.0f);
    const int c = static_cast<int>(u), r = static_cast<int>(v);
    const float fu = u - static_cast<float>(c), fv = v - static_cast<float>(r);
    return (hm.height(r, c) * (1 - fu) + hm.height(r, c + 1) * fu) * (1 - fv) + (hm.height(r + 1, c) * (1 - fu) + hm.height(r + 1, c + 1) * fu) * fv;
}

// Boxes of the guns point ahead (+z); the renderer turns held meshes half round, so they are stored turned.
struct Gunsmith {
    Part steel{"Steel", 8, {}, {}}, wood{"Wood", 8, {}, {}};
    void box(Part& p, float x, float y0, float y1, float z0, float z1) { p.box(-x, y0, -z1, x, y1, -z0, 0.5f, 1), under(p, x, y0, z0, z1); }
    void under(Part& p, float x, float y, float z0, float z1) {
        const float o[3] = {-x, y, -z1}, a[3] = {2 * x, 0, 0}, b[3] = {0, 0, z1 - z0};
        p.quad(o, a, b, 0.5f, 1);
    }
    void add(obf::Vfs& vfs, const std::string& name) {
        std::vector<Part> ps = {steel};
        if (!wood.ix.empty()) ps.push_back(wood);
        vfs.add("standardmesh/" + name + ".sm", testlevel::sm(ps));
        vfs.add("standardmesh/" + name + ".rs", testlevel::text(testlevel::subshader("Steel", "texture/steel") + testlevel::subshader("Wood", "texture/stock")));
    }
};

inline void meshes(obf::Vfs& vfs) {
    using testlevel::dds, testlevel::shade, testlevel::hash2, testlevel::subshader, testlevel::text, testlevel::sm;
    vfs.add("texture/steel.dds", dds(32, true, [](float, float, int i, int j, int, uint8_t* o) { shade(o, 0.17f, 0.18f, 0.2f, hash2(i, j), 0.2f); }));
    vfs.add("texture/stock.dds", dds(32, true, [](float, float, int i, int, int, uint8_t* o) { shade(o, 0.40f, 0.25f, 0.13f, (i & 1) ? 0x55555555u : 0u); }));
    vfs.add("texture/olive.dds", dds(64, true, [](float, float, int i, int j, int, uint8_t* o) { shade(o, 0.33f, 0.36f, 0.2f, hash2(i, j), 0.06f); }));
    vfs.add("texture/tyre.dds", dds(32, true, [](float u, float, int i, int j, int, uint8_t* o) { const float k = u < 0.5f ? 0.1f : 0.16f; shade(o, k, k, k, hash2(i, j)); }));
    vfs.add("texture/sack.dds", dds(64, true, [](float u, float v, int i, int j, int, uint8_t* o) {
        const int row = static_cast<int>(v * 4);
        const bool seam = std::fmod(v * 4, 1.0f) < 0.2f || std::fmod(u * 4 + static_cast<float>(row & 1) * 0.5f, 1.0f) < 0.12f;
        const float k = seam ? 0.55f : 1;
        shade(o, 0.6f * k, 0.52f * k, 0.36f * k, hash2(i, j));
    }));
    vfs.add("texture/crate.dds", dds(64, true, [](float u, float v, int i, int j, int, uint8_t* o) {
        const bool edge = u < 0.13f || u > 0.87f || v < 0.13f || v > 0.87f, red = std::fabs(u - 0.5f) < 0.1f || std::fabs(v - 0.5f) < 0.1f;
        if (!edge && red) shade(o, 0.8f, 0.75f, 0.6f, hash2(i, j));
        else shade(o, edge ? 0.3f : 0.42f, edge ? 0.22f : 0.33f, edge ? 0.12f : 0.2f, hash2(i, j));
    }));
    struct C { const char* n; float r, g, b; };
    for (const C& c : {C{"red", 0.75f, 0.12f, 0.1f}, C{"blue", 0.12f, 0.25f, 0.75f}, C{"grey", 0.75f, 0.75f, 0.72f}}) {
        auto stripe = [c](float v, float k) { return std::array<float, 3>{v > 0.4f && v < 0.6f ? 0.9f : c.r * k, v > 0.4f && v < 0.6f ? 0.9f : c.g * k, v > 0.4f && v < 0.6f ? 0.88f : c.b * k}; };
        vfs.add(std::string("texture/flag_") + c.n + ".dds", dds(64, true, [=](float u, float v, int i, int j, int, uint8_t* o) { auto q = stripe(v, 0.85f + 0.15f * std::sin(u * 12)); shade(o, q[0], q[1], q[2], hash2(i, j), 0.04f); }));
        vfs.add(std::string("menu/texture/minimap/flag_") + c.n + ".tga", testlevel::tga(16, 16, 32, [=](int x, int y, uint8_t* p) {
            auto q = stripe((static_cast<float>(y) - 2) / 12, 1);
            const bool in = y >= 2 && y < 14, rim = in && (y == 2 || y == 13 || x == 0 || x == 15);
            for (size_t k = 0; k < 3; ++k) p[k] = rim ? 20 : static_cast<uint8_t>(q[k] * 255);
            p[3] = in ? 255 : 0;
        }));
        Part cloth{"Cloth", 8, {}, {}};
        for (int k = 0; k < 4; ++k) {  // waves
            const float x = 0.06f + 0.4f * static_cast<float>(k), z0 = 0.09f * std::sin(static_cast<float>(k) * 1.7f), z1 = 0.09f * std::sin(static_cast<float>(k + 1) * 1.7f);
            for (int back = 0; back < 2; ++back) {
                const float o[3] = {back ? x + 0.4f : x, 4.6f, back ? z1 : z0}, a[3] = {back ? -0.4f : 0.4f, 0, back ? z0 - z1 : z1 - z0}, b[3] = {0, 1.1f, 0};
                cloth.quad(o, a, b, 0.25f, 1);
                for (size_t q = cloth.v.size() - 32; q < cloth.v.size(); q += 8) cloth.v[q + 6] = (back ? 0.25f - cloth.v[q + 6] : cloth.v[q + 6]) + 0.25f * static_cast<float>(k);
            }
        }
        vfs.add(std::string("standardmesh/cloth_") + c.n + ".sm", sm({cloth})), vfs.add(std::string("standardmesh/cloth_") + c.n + ".rs", text(subshader("Cloth", std::string("texture/flag_") + c.n)));
    }
    auto icon = [&](const char* name, auto inside) {
        vfs.add(std::string("menu/texture/minimap/") + name + ".tga", testlevel::tga(16, 16, 32, [=](int x, int y, uint8_t* p) { p[0] = p[1] = p[2] = 255, p[3] = inside(static_cast<float>(x) - 7.5f, static_cast<float>(y) - 7.5f) ? 255 : 0; }));
    };
    icon("map_circle", [](float x, float y) { const float r = std::hypot(x, y); return r < 7 && r > 4; });
    icon("map_dot", [](float x, float y) { return std::hypot(x, y) < 5; });
    icon("minimap_icon_soldier_16x16", [](float x, float y) { return std::fabs(x) < (y + 7) * 0.45f && y < 5; });  // points ahead

    Part pole{"Pole", 8, {}, {}}, foot{"Foot", 8, {}, {}};
    pole.box(-0.05f, 0, -0.05f, 0.05f, 5.9f, 0.05f, 1, 8), foot.box(-0.6f, -0.5f, -0.6f, 0.6f, 0.15f, 0.6f, 1, 1);
    vfs.add("standardmesh/flagpole.sm", sm({pole, foot}, &pole)), vfs.add("standardmesh/flagpole.rs", text(subshader("Pole", "texture/steel") + subshader("Foot", "texture/wall")));
    Part sacks{"Sacks", 8, {}, {}};
    sacks.box(-2, -0.5f, -0.4f, 2, 1.0f, 0.4f, 4, 1.5f);
    vfs.add("standardmesh/sandbags.sm", sm({sacks}, &sacks, 4)), vfs.add("standardmesh/sandbags.rs", text(subshader("Sacks", "texture/sack")));
    Part crate{"Crate", 8, {}, {}};
    crate.box(-0.6f, -0.2f, -0.6f, 0.6f, 1.0f, 0.6f, 1, 1);
    vfs.add("standardmesh/crate.sm", sm({crate}, &crate, 4)), vfs.add("standardmesh/crate.rs", text(subshader("Crate", "texture/crate")));

    {  // guns, the grip at the origin
        Gunsmith g;
        g.box(g.steel, 0.018f, -0.02f, 0.05f, -0.06f, 0.2f), g.box(g.steel, 0.009f, 0.02f, 0.04f, 0.2f, 0.66f), g.box(g.steel, 0.004f, 0.04f, 0.065f, 0.62f, 0.64f), g.box(g.steel, 0.006f, 0.05f, 0.07f, 0.0f, 0.03f);
        g.box(g.wood, 0.02f, -0.09f, 0.03f, -0.34f, -0.05f), g.box(g.wood, 0.02f, -0.02f, 0.03f, 0.2f, 0.46f);
        g.add(vfs, "rifle");
    }
    {
        Gunsmith g;
        g.box(g.steel, 0.022f, -0.01f, 0.055f, -0.1f, 0.24f), g.box(g.steel, 0.011f, 0.012f, 0.036f, 0.24f, 0.44f), g.box(g.steel, 0.012f, -0.2f, -0.01f, 0.12f, 0.16f), g.box(g.steel, 0.01f, -0.06f, 0.03f, -0.3f, -0.1f), g.box(g.steel, 0.005f, 0.036f, 0.06f, 0.4f, 0.42f);
        g.add(vfs, "smg");
    }
    {
        Gunsmith g;
        g.box(g.steel, 0.026f, -0.03f, 0.06f, -0.08f, 0.3f), g.box(g.steel, 0.016f, 0.0f, 0.04f, 0.3f, 0.72f), g.box(g.steel, 0.045f, -0.15f, -0.03f, 0.08f, 0.2f);
        g.box(g.wood, 0.022f, -0.09f, 0.03f, -0.32f, -0.08f);
        g.add(vfs, "machinegun");
    }
    {
        Gunsmith g;
        g.box(g.steel, 0.045f, 0.03f, 0.12f, -0.5f, 0.75f), g.box(g.steel, 0.06f, 0.015f, 0.135f, 0.7f, 0.76f), g.box(g.wood, 0.015f, -0.07f, 0.03f, -0.02f, 0.03f), g.box(g.wood, 0.015f, -0.07f, 0.03f, 0.18f, 0.22f);
        g.add(vfs, "launcher");
    }
    {
        Gunsmith g;
        g.box(g.steel, 0.014f, 0.01f, 0.045f, -0.05f, 0.14f), g.box(g.wood, 0.013f, -0.08f, 0.01f, -0.045f, 0.0f);
        g.add(vfs, "pistol");
    }
    {
        Gunsmith g;
        g.box(g.steel, 0.032f, -0.04f, 0.045f, 0.0f, 0.065f), g.box(g.steel, 0.012f, 0.045f, 0.065f, 0.02f, 0.045f);
        g.add(vfs, "grenade");
    }
    {
        Gunsmith g;
        g.box(g.wood, 0.11f, -0.08f, 0.08f, 0.0f, 0.1f), g.box(g.steel, 0.03f, 0.08f, 0.1f, 0.03f, 0.07f);
        g.add(vfs, "medkit");
    }
    // the jeep, its nose along +z
    Part hull{"Hull", 8, {}, {}}, trim{"Trim", 8, {}, {}}, solid{"Solid", 8, {}, {}};
    hull.box(-0.75f, 0.45f, -1.55f, 0.75f, 0.62f, 1.65f, 2, 0.3f), hull.box(-0.72f, 0.62f, 0.6f, 0.72f, 1.02f, 1.65f, 1, 0.4f);
    hull.box(-0.75f, 0.62f, -1.55f, -0.68f, 0.95f, 0.6f, 1, 0.3f), hull.box(0.68f, 0.62f, -1.55f, 0.75f, 0.95f, 0.6f, 1, 0.3f), hull.box(-0.75f, 0.62f, -1.6f, 0.75f, 0.95f, -1.53f, 1, 0.3f);
    hull.box(-0.95f, 0.8f, 0.75f, -0.7f, 0.86f, 1.6f, 1, 0.1f), hull.box(0.7f, 0.8f, 0.75f, 0.95f, 0.86f, 1.6f, 1, 0.1f);
    trim.box(-0.7f, 1.0f, 0.58f, 0.7f, 1.06f, 0.62f, 1, 1), trim.box(-0.7f, 1.06f, 0.56f, -0.65f, 1.5f, 0.6f, 1, 1), trim.box(0.65f, 1.06f, 0.56f, 0.7f, 1.5f, 0.6f, 1, 1), trim.box(-0.7f, 1.46f, 0.56f, 0.7f, 1.5f, 0.6f, 1, 1);
    trim.box(-0.6f, 0.62f, -0.5f, -0.1f, 0.82f, -0.05f, 1, 1), trim.box(0.1f, 0.62f, -0.5f, 0.6f, 0.82f, -0.05f, 1, 1), trim.box(-0.6f, 0.82f, -0.55f, 0.6f, 1.15f, -0.47f, 1, 1);
    trim.box(-0.04f, 0.62f, -1.04f, 0.04f, 1.55f, -0.96f, 1, 1), trim.box(-0.45f, 0.75f, 1.64f, 0.45f, 0.95f, 1.67f, 1, 1);
    solid.box(-0.75f, 0.45f, -1.6f, 0.75f, 1.0f, 1.65f, 1, 1);
    vfs.add("standardmesh/jeep.sm", sm({hull, trim}, &solid, 45)), vfs.add("standardmesh/jeep.rs", text(subshader("Hull", "texture/olive") + subshader("Trim", "texture/steel")));
    Part wheel{"Wheel", 8, {}, {}};
    for (int k = 0; k < 12; ++k) {
        const float t0 = static_cast<float>(k) * 0.5235988f, t1 = t0 + 0.5235988f, r = 0.38f;
        const float y0 = r * std::cos(t0), z0 = r * std::sin(t0), y1 = r * std::cos(t1), z1 = r * std::sin(t1);
        const float o[3] = {-0.1f, y0, z0}, a[3] = {0.2f, 0, 0}, b[3] = {0, y1 - y0, z1 - z0};
        wheel.quad(o, a, b, 0.4f, 1);
        for (float x : {-0.1f, 0.1f}) {  // sides: a folded quad to the hub
            const float c[3] = {x, 0, 0}, e[3] = {0, x > 0 ? y0 : y1, x > 0 ? z0 : z1}, f[3] = {0, x > 0 ? y1 : y0, x > 0 ? z1 : z0};
            wheel.quad(c, e, f, 1, 1);
            const size_t n = wheel.v.size();
            for (size_t q = 0; q < 3; ++q) wheel.v[n - 8 + q] = (wheel.v[n - 24 + q] + wheel.v[n - 16 + q]) / 2;
        }
    }
    vfs.add("standardmesh/jeepwheel.sm", sm({wheel})), vfs.add("standardmesh/jeepwheel.rs", text(subshader("Wheel", "texture/tyre")));
    Part mg{"Gun", 8, {}, {}};
    mg.box(-0.05f, -0.05f, -0.35f, 0.05f, 0.07f, 0.35f, 1, 1), mg.box(-0.02f, 0.0f, 0.35f, 0.02f, 0.04f, 1.0f, 1, 1), mg.box(0.05f, -0.1f, 0.0f, 0.2f, 0.06f, 0.2f, 1, 1);
    vfs.add("standardmesh/jeepgun.sm", sm({mg})), vfs.add("standardmesh/jeepgun.rs", text(subshader("Gun", "texture/steel")));
}

inline const std::vector<Gun> kGuns = {{"Rifle", Long}, {"SubMachineGun", Long}, {"MachineGun", Long}, {"RocketLauncher", Shoulder}, {"Pistol", Short}, {"Grenade", Throw}, {"MedKit", Throw}};

inline std::string templates() {
    std::string s;
    auto geo = [&](const char* name) { s += std::string("GeometryTemplate.create StandardMesh ") + name + "\nGeometryTemplate.file " + name + "\n"; };
    for (const char* g : {"rifle", "smg", "machinegun", "launcher", "pistol", "grenade", "medkit", "jeep", "jeepwheel", "jeepgun", "house", "houselm", "fence", "flagpole", "sandbags", "crate"}) geo(g);
    s += "GeometryTemplate.create TreeMesh tree\nGeometryTemplate.file tree\n";
    for (const char* g : {"house", "houselm", "fence", "flagpole", "sandbags", "tree"}) s += std::string("ObjectTemplate.create SimpleObject ") + g + "\nObjectTemplate.geometry " + g + "\n";
    // effects
    auto particle = [&](const char* name, const char* tex, const char* body) { s += std::string("ObjectTemplate.create SpriteParticle ") + name + "\nObjectTemplate.texture " + tex + "\n" + body; };
    particle("p_flash", "flash", "ObjectTemplate.timeToLive CRD_NONE/0.05/0/0\nObjectTemplate.size CRD_UNIFORM/0.25/0.45/0\nObjectTemplate.initRotation CRD_UNIFORM/0/360/0\nObjectTemplate.destBlendMode BMOne\n");
    particle("p_dust", "smoke", "ObjectTemplate.timeToLive CRD_UNIFORM/0.4/0.8/0\nObjectTemplate.size CRD_UNIFORM/0.2/0.4/0\nObjectTemplate.sizeOverTime 0/1|100/3.5\nObjectTemplate.gravityModifier CRD_NONE/0.2/0/0\nObjectTemplate.colorRGBAOverTime 0/150/130/100/190|100/150/130/100/0\n");
    particle("p_blood", "smoke", "ObjectTemplate.timeToLive CRD_NONE/0.35/0/0\nObjectTemplate.size CRD_NONE/0.15/0/0\nObjectTemplate.sizeOverTime 0/1|100/3\nObjectTemplate.colorRGBAOverTime 0/130/30/25/200|100/110/30/25/0\n");
    particle("p_fire", "flash", "ObjectTemplate.timeToLive CRD_UNIFORM/0.25/0.6/0\nObjectTemplate.size CRD_UNIFORM/1.2/2.6/0\nObjectTemplate.sizeOverTime 0/0.5|100/2\nObjectTemplate.destBlendMode BMOne\nObjectTemplate.alphaOverTime 0/1|100/0\n");
    particle("p_smoke", "smoke", "ObjectTemplate.timeToLive CRD_UNIFORM/1.5/3/0\nObjectTemplate.size CRD_UNIFORM/1/2/0\nObjectTemplate.sizeOverTime 0/0.7|100/3\nObjectTemplate.gravityModifier CRD_NONE/-0.08/0/0\nObjectTemplate.drag CRD_NONE/1/0/0\nObjectTemplate.colorRGBAOverTime 0/70/65/60/200|100/110/105/100/0\n");
    auto emitter = [&](const char* name, const char* part, const char* ttl, const char* rate, float side, float up) {
        char b[700];
        std::snprintf(b, sizeof b, "ObjectTemplate.create Emitter %s\nObjectTemplate.template %s\nObjectTemplate.timeToLive CRD_NONE/%s/0/0\nObjectTemplate.intensity CRD_NONE/%s/0/0\n"
                      "ObjectTemplate.positionalSpeedInRight CRD_UNIFORM/0/%g/1\nObjectTemplate.positionalSpeedInUp CRD_UNIFORM/0/%g/1\nObjectTemplate.positionalSpeedInDof CRD_UNIFORM/%g/%g/0\n",
                      name, part, ttl, rate, static_cast<double>(side), static_cast<double>(side), static_cast<double>(up * 0.3f), static_cast<double>(up));
        s += b;
    };
    emitter("em_flash", "p_flash", "0.03", "40", 0, 0), emitter("em_dust", "p_dust", "0.06", "60", 0.8f, 2.5f), emitter("em_blood", "p_blood", "0.05", "50", 0.6f, 0.8f);
    emitter("em_fire", "p_fire", "0.12", "90", 4, 5), emitter("em_smoke", "p_smoke", "0.3", "35", 3, 4), emitter("em_trail", "p_smoke", "-1", "5", 0.2f, 1.5f);
    s += "ObjectTemplate.create EffectBundle e_MuzzFlash\nObjectTemplate.addTemplate em_flash\nObjectTemplate.create EffectBundle e_Dust\nObjectTemplate.addTemplate em_dust\n"
         "ObjectTemplate.create EffectBundle e_Blood\nObjectTemplate.addTemplate em_blood\nObjectTemplate.create EffectBundle e_Blast\nObjectTemplate.loadSoundScript ../effects/blast.ssc\nObjectTemplate.addTemplate em_fire\nObjectTemplate.addTemplate em_smoke\n"
         "ObjectTemplate.create EffectBundle e_Burning\nObjectTemplate.addTemplate em_trail\n";
    // projectiles
    auto bullet = [&](const char* name, int mat) { s += std::string("ObjectTemplate.create Projectile ") + name + "\nObjectTemplate.material " + std::to_string(mat) + "\nObjectTemplate.timeToLive CRD_NONE/2/0/0\nObjectTemplate.dieAfterColl 1\nObjectTemplate.hasCollisionEffect 1\n"; };
    bullet("RifleBullet", 100), bullet("LightBullet", 101), bullet("HeavyBullet", 102);
    s += "ObjectTemplate.create Projectile Rocket\nObjectTemplate.material 103\nObjectTemplate.material2 104\nObjectTemplate.radius 6\nObjectTemplate.timeToLive CRD_NONE/6/0/0\nObjectTemplate.dieAfterColl 1\nObjectTemplate.hasCollisionEffect 1\nObjectTemplate.endEffectTemplate e_Blast\n"
         "ObjectTemplate.create Projectile HandGrenade\nObjectTemplate.material 105\nObjectTemplate.material2 104\nObjectTemplate.radius 8\nObjectTemplate.timeToLive CRD_NONE/3/0/0\nObjectTemplate.dieAfterColl 0\nObjectTemplate.hasCollisionEffect 0\nObjectTemplate.endEffectTemplate e_Blast\n";
    // weapons
    auto gun = [&](const char* name, const char* mesh, const char* proj, float speed, float rate, int mag, int mags, float reload, bool once, int ammo, const char* sound, const char* dev, const char* muzzle) {
        char b[1200];
        std::snprintf(b, sizeof b, "ObjectTemplate.create HandFireArms %s\nObjectTemplate.createSkeleton animations/gun.ske\nObjectTemplate.useSkeletonPartAsMain Base\nObjectTemplate.geometry %s\nObjectTemplate.projectileTemplate %s\n"
                      "ObjectTemplate.velocity %g\nObjectTemplate.roundOfFire %g\nObjectTemplate.magSize %d\nObjectTemplate.numOfMag %d\nObjectTemplate.reloadTime %g\nObjectTemplate.fireOnce %d\nObjectTemplate.ammoType %d\nObjectTemplate.loadSoundScript %s.ssc\n%s",
                      name, mesh, proj, static_cast<double>(speed), static_cast<double>(rate), mag, mags, static_cast<double>(reload), once ? 1 : 0, ammo, sound, dev);
        s += b;
        if (*muzzle) s += std::string("ObjectTemplate.addTemplate e_MuzzFlash\nObjectTemplate.setPosition ") + muzzle + "\n";
    };
    const char *steady = "ObjectTemplate.setFireDev 1.2 0.6 0.04\nObjectTemplate.setMinDev 0.15\nObjectTemplate.setDevMod 1 0.8 0.6\nObjectTemplate.setSpeedDev 1.5 0.2 0.2 0.1\nObjectTemplate.setMiscDev 3 0.5 0.1\n",
               *loose = "ObjectTemplate.setFireDev 2.5 0.35 0.06\nObjectTemplate.setMinDev 0.6\nObjectTemplate.setDevMod 1 0.8 0.6\nObjectTemplate.setSpeedDev 1.2 0.2 0.2 0.1\nObjectTemplate.setMiscDev 3 0.5 0.1\n";
    gun("Rifle", "rifle", "RifleBullet", 600, 2, 8, 8, 2, true, 1, "rifle", steady, "0/0.03/-0.68");
    gun("SubMachineGun", "smg", "LightBullet", 400, 10, 30, 6, 2.2f, false, 2, "smg", loose, "0/0.024/-0.46");
    gun("MachineGun", "machinegun", "RifleBullet", 600, 8, 60, 5, 3.5f, false, 1, "mg", loose, "0/0.02/-0.74");
    gun("RocketLauncher", "launcher", "Rocket", 80, 0.5f, 1, 7, 3, true, 3, "rocket", "ObjectTemplate.setMinDev 0.3\n", "0/0.075/-0.8");
    gun("Pistol", "pistol", "LightBullet", 300, 5, 8, 4, 1.5f, true, 4, "pistol", steady, "0/0.03/-0.16");
    gun("Grenade", "grenade", "HandGrenade", 20, 1, 1, 4, 1, true, 5, "throw", "", "");
    s += "ObjectTemplate.create HandFireArms MedKit\nObjectTemplate.createSkeleton animations/gun.ske\nObjectTemplate.useSkeletonPartAsMain Base\nObjectTemplate.geometry medkit\nObjectTemplate.magType 1\nObjectTemplate.magSize 100\nObjectTemplate.numOfMag 1\nObjectTemplate.roundOfFire 5\n";
    const char* kits[5][4] = {{"Rifle", "Pistol", "Grenade", ""}, {"MachineGun", "Pistol", "Grenade", ""}, {"RocketLauncher", "Pistol", "Grenade", ""}, {"SubMachineGun", "Pistol", "Grenade", "MedKit"}, {"SubMachineGun", "Pistol", "Grenade", ""}};
    for (int t = 1; t <= 2; ++t) {
        const std::string side = t == 1 ? "red" : "blue", Side = t == 1 ? "Red" : "Blue", tn = std::to_string(t);
        for (int k = 0; k < 5; ++k) {
            const std::string kit = Side + "Kit" + std::to_string(k);
            s += "ObjectTemplate.create Kit " + kit + "\n";
            for (const char* w : kits[k])
                if (*w) s += std::string("ObjectTemplate.addTemplate ") + w + "\n";
            s += "game.setKit " + tn + " " + std::to_string(k) + " " + kit + "\n";
        }
        s += "GeometryTemplate.create AnimatedMesh " + side + "man\nGeometryTemplate.file " + side + "man\nGeometryTemplate.setSkin animations/man2.skn\n";
        s += "GeometryTemplate.create AnimatedMesh " + side + "arms\nGeometryTemplate.file " + side + "arms\nGeometryTemplate.setSkin animations/arms2.skn\n";
        for (const char* b : {"", "1p"})
            s += std::string("ObjectTemplate.create AnimatedBundle ") + b + Side + "Body\nObjectTemplate.createSkeleton animations/man2.ske\nObjectTemplate.setAnimationState 0 lb_stand\nObjectTemplate.setAnimationState 1 ub_standaim\nObjectTemplate.geometry " + side + (*b ? "arms" : "man") + "\n";
        s += "ObjectTemplate.create Soldier " + Side + "Soldier\nObjectTemplate.hitPoints 30\nObjectTemplate.mass 100\nObjectTemplate.setMinimapIcon Minimap/flag_" + side + ".tga\nObjectTemplate.addTemplate " + Side + "Body\nObjectTemplate.addTemplate 1p" + Side + "Body\n";
        s += "game.setTeamSkin " + tn + " " + Side + "Soldier\n";
        s += "ObjectTemplate.create ObjectSpawner JeepSpawner" + tn + "\nObjectTemplate.setObjectTemplate " + tn + " Jeep\nObjectTemplate.MinSpawnDelay 15\nObjectTemplate.MaxSpawnDelay 25\n";
    }
    s += "game.setNumberOfTickets 1 120\ngame.setNumberOfTickets 2 120\ngame.setTicketLostPerMin 1 10\ngame.setTicketLostPerMin 2 10\n";
    // what hurts what: attackers 100-105, ground 0, walls 3-4, head 40, chest 41, limbs 42, jeep 45
    auto mat = [&](int id, float damage) { s += "MaterialManager.material " + std::to_string(id) + "\nMaterialManager.materialAttGroup " + std::to_string(id) + "\nMaterialManager.materialDefGroup " + std::to_string(id) + "\nMaterialManager.materialDamage " + std::to_string(damage) + "\n"; };
    for (int m : {0, 3, 4, 40, 41, 42, 45}) mat(m, 0);
    mat(100, 11), mat(101, 7), mat(102, 12), mat(103, 45), mat(104, 34), mat(105, 0);
    auto hit = [&](int a, int d, float mod, const char* fx) { s += "MaterialManager.attGroup " + std::to_string(a) + "\nMaterialManager.defGroup " + std::to_string(d) + "\nMaterialManager.damageMod " + std::to_string(mod) + "\n" + (*fx ? std::string("MaterialManager.setEffectTemplate ") + fx + "\n" : ""); };
    for (int a : {100, 101, 102}) {
        for (int d : {0, 3, 4}) hit(a, d, 0, "e_Dust");
        hit(a, 40, 3, "e_Blood"), hit(a, 41, 1, "e_Blood"), hit(a, 42, 0.6f, "e_Blood"), hit(a, 45, a == 102 ? 0.25f : 0.1f, "e_Dust");
    }
    for (int a : {103, 104}) hit(a, 40, 1, ""), hit(a, 41, 1, ""), hit(a, 42, 1, ""), hit(a, 45, 1, "");
    // supplies
    s += "ObjectTemplate.create SupplyDepot Supplies\nObjectTemplate.radius 4\nObjectTemplate.workOnSoldiers 1\nObjectTemplate.workOnVehicles 1\nObjectTemplate.setHealth 100 3\n";
    for (int t = 1; t <= 5; ++t) s += "ObjectTemplate.addAmmoType " + std::to_string(t) + " 100 " + (t == 3 || t == 5 ? "0.3" : "8") + "\n";
    s += "ObjectTemplate.create SimpleObject AmmoCrate\nObjectTemplate.geometry crate\nObjectTemplate.addTemplate Supplies\n";
    // the jeep: driver, and a machine gun on a post
    auto seat = [&](const char* name, const char* flags) { s += std::string("ObjectTemplate.create SeatObject ") + name + "\nObjectTemplate.seatFlags " + flags + "\n"; };
    seat("JeepDriverSeat", "c_SeatShowFullBodySoldier"), seat("JeepGunnerSeat", "c_SeatShowStandingSoldier");
    for (const char* w : {"Front", "Rear"}) s += std::string("ObjectTemplate.create Spring Jeep") + w + "Spring\nObjectTemplate.geometry jeepwheel\nObjectTemplate.setStrength 25\nObjectTemplate.setDamping 5\n";
    s += "ObjectTemplate.create RotationalBundle JeepSteering\nObjectTemplate.setMinRotation -28/0/0\nObjectTemplate.setMaxRotation 28/0/0\nObjectTemplate.setMaxSpeed 120/0/0\nObjectTemplate.setAcceleration 1/0/0\nObjectTemplate.setInputToYaw c_PIYaw\nObjectTemplate.setAutomaticReset 1\nObjectTemplate.addTemplate JeepFrontSpring\n"
         "ObjectTemplate.create Engine JeepEngine\nObjectTemplate.setEngineType c_ETCar\nObjectTemplate.setTorque 10.5\nObjectTemplate.setDifferential 7\nObjectTemplate.loadSoundScript ../vehicles/motor.ssc\n"
         "ObjectTemplate.addTemplate JeepSteering\nObjectTemplate.setPosition -0.72/0.38/1.15\nObjectTemplate.addTemplate JeepSteering\nObjectTemplate.setPosition 0.72/0.38/1.15\n"
         "ObjectTemplate.addTemplate JeepRearSpring\nObjectTemplate.setPosition -0.72/0.38/-1.05\nObjectTemplate.addTemplate JeepRearSpring\nObjectTemplate.setPosition 0.72/0.38/-1.05\n"
         "ObjectTemplate.create FireArms JeepGun\nObjectTemplate.geometry jeepgun\nObjectTemplate.projectileTemplate HeavyBullet\nObjectTemplate.velocity 600\nObjectTemplate.roundOfFire 8\nObjectTemplate.magSize 200\nObjectTemplate.numOfMag 1\nObjectTemplate.reloadTime 4\nObjectTemplate.ammoType 1\nObjectTemplate.loadSoundScript mg.ssc\nObjectTemplate.setFireDev 1.5 0.2 0.06\nObjectTemplate.setMinDev 0.4\nObjectTemplate.addTemplate e_MuzzFlash\nObjectTemplate.setPosition 0/0.02/1.05\n"
         "ObjectTemplate.create RotationalBundle JeepGunPitch\nObjectTemplate.setMinRotation 0/-35/0\nObjectTemplate.setMaxRotation 0/15/0\nObjectTemplate.setMaxSpeed 0/70/0\nObjectTemplate.setAcceleration 0/1/0\nObjectTemplate.setInputToPitch c_PIMouseLookY\nObjectTemplate.addTemplate JeepGun\n"
         "ObjectTemplate.create RotationalBundle JeepGunYaw\nObjectTemplate.setMaxSpeed 140/0/0\nObjectTemplate.setAcceleration 1/0/0\nObjectTemplate.setInputToYaw c_PIMouseLookX\nObjectTemplate.addTemplate JeepGunPitch\nObjectTemplate.addTemplate JeepGunnerSeat\nObjectTemplate.setPosition 0/-1.0/-0.55\n"
         "ObjectTemplate.create PlayerControlObject JeepGunner\nObjectTemplate.setSoldierExitLocation 1.9/0.2/-0.8\nObjectTemplate.addTemplate JeepGunYaw\n"
         "ObjectTemplate.create PlayerControlObject Jeep\nObjectTemplate.geometry jeep\nObjectTemplate.mass 2500\nObjectTemplate.drag 1.5\nObjectTemplate.hitPoints 50\nObjectTemplate.maxHitPoints 50\nObjectTemplate.material 45\nObjectTemplate.setSoldierExitLocation -1.9/0.2/0\n"
         "ObjectTemplate.addArmorEffect 25 e_Burning 0/1.1/1.1\nObjectTemplate.addArmorEffect 0 e_Blast 0/1/0\n"
         "ObjectTemplate.addTemplate JeepEngine\nObjectTemplate.addTemplate JeepDriverSeat\nObjectTemplate.setPosition -0.35/0.75/-0.28\nObjectTemplate.addTemplate JeepGunner\nObjectTemplate.setPosition 0/1.62/-1.0\n";
    return s;
}

struct Place { const char* what; float along, side, yaw; };  // metres along the road from the middle, to its side
inline const Place kPlaces[] = {
    // the middle village
    {"houselm", -26, 17, 90}, {"house", 22, 18, 0}, {"houselm", 4, -22, 90}, {"house", -38, -16, 0}, {"houselm", 42, -20, 20}, {"house", -8, 36, 0}, {"houselm", 48, 24, 90},
    {"sandbags", -12, 4, 80}, {"sandbags", 13, -5, 95}, {"sandbags", -2, 10, 10}, {"sandbags", 3, -11, 5}, {"AmmoCrate", 9, 9, 15},
    // on the way
    {"sandbags", -62, 3, 85}, {"sandbags", -78, -9, 100}, {"sandbags", 66, -3, 85}, {"sandbags", 84, 8, 75}, {"house", -72, 22, 0}, {"houselm", 74, -24, 0}, {"sandbags", -58, -24, 60}, {"sandbags", 60, 22, 110}, {"sandbags", 38, 4, 90}, {"sandbags", -40, 5, 90},
    // the bases
    {"houselm", -136, 20, 0}, {"house", -118, -22, 90}, {"house", 134, 22, 0}, {"houselm", 116, -20, 90}, {"sandbags", -108, 6, 90}, {"sandbags", -108, -8, 90}, {"sandbags", 108, 6, 90}, {"sandbags", 108, -8, 90}, {"AmmoCrate", -126, -8, 0}, {"AmmoCrate", 126, -9, 0}};

inline Bytes path_map(int tiles_log2, const std::vector<uint8_t>& blocked) {
    Writer w;
    const size_t tiles = size_t(1) << tiles_log2, n = tiles * 32;
    w.u32(static_cast<size_t>(tiles_log2)), w.u32(static_cast<size_t>(tiles_log2)), w.u32(5);
    for (int i = 0; i < 5; ++i) w.u32(0);
    for (size_t tz = 0; tz < tiles; ++tz)
        for (size_t tx = 0; tx < tiles; ++tx) {
            uint32_t row[32] = {}, any = 0;
            for (size_t z = 0; z < 32; ++z)
                for (size_t x = 0; x < 32; ++x)
                    if (blocked[(tz * 32 + z) * n + tx * 32 + x]) row[z] |= 1u << x, any = 1;
            w.u32(any ? 0xFFFFFFFFu : 0);
            if (any) w.raw(row, sizeof row);
        }
    return w.d;
}

inline Site build(obf::Vfs& vfs, obf::Con& con, const obf::Heightmap& hm) {
    using testlevel::kArenaX, testlevel::road_z;
    con.level_dir = "bf1942/levels/test", con.mode = "conquest";
    meshes(vfs), sounds(vfs), soldiers(vfs, con, kGuns);
    Site site;
    site.flags = {{"Red base", kArenaX - 130, road_z(kArenaX - 130), 1, true}, {"Village", kArenaX, road_z(kArenaX), 0, false}, {"Blue base", kArenaX + 130, road_z(kArenaX + 130), 2, true}};
    std::string s = templates();
    char b[400];
    auto place = [&](const std::string& what, float x, float z, float yaw, float sink, const char* more = "") {
        std::snprintf(b, sizeof b, "Object.create %s\nObject.absolutePosition %.2f/%.2f/%.2f\nObject.rotation %.1f/0/0\n%s", what.c_str(), static_cast<double>(x), static_cast<double>(height(hm, x, z) - sink), static_cast<double>(z), static_cast<double>(yaw), more);
        s += b;
    };
    struct Block { float x, z, yaw, hx, hz; };
    std::vector<Block> solid;
    auto obstacle = [&](const std::string& what, float x, float z, float yaw) {
        if (what == "house" || what == "houselm") solid.push_back({x, z, yaw, 6, 8});
        else if (what == "sandbags") solid.push_back({x, z, yaw, 2, 0.4f});
        else if (what == "AmmoCrate") solid.push_back({x, z, yaw, 0.6f, 0.6f});
    };
    auto road = [&](float along, float side, float& x, float& z) {  // beside the road
        const float x0 = kArenaX + along, dz = std::cos(x0 * 0.006f) * 0.72f, l = std::sqrt(1 + dz * dz);
        x = x0 - dz / l * side, z = road_z(x0) + side / l;
        return -std::atan(dz) * 57.29578f;  // the road's heading, as a turn of things built along x
    };
    for (const Place& p : kPlaces) {
        float x, z;
        const float yaw = road(p.along, p.side, x, z) + p.yaw;
        place(p.what, x, z, yaw, 0.1f), obstacle(p.what, x, z, yaw);
    }
    for (int i = 0; i < 70; ++i) {  // trees off the road
        const float along = static_cast<float>(testlevel::hash2(i, 41) % 340) - 170, side = (27 + static_cast<float>(testlevel::hash2(i, 42) % 70)) * (i & 1 ? 1.0f : -1.0f);
        float x, z;
        road(along, side, x, z);
        bool free = true;
        for (const Block& k : solid) free = free && std::hypot(x - k.x, z - k.z) > 13;
        if (free) place("tree", x, z, static_cast<float>(i * 47 % 360), 0.2f);
    }
    for (size_t f = 0; f < site.flags.size(); ++f) {
        const Flag& fl = site.flags[f];
        const std::string n = std::to_string(f + 1);
        s += "ObjectTemplate.create ControlPoint Flag" + n + "\nObjectTemplate.setControlPointName " + std::string(f == 0 ? "RedBase" : f == 1 ? "Village" : "BlueBase") + "\nObjectTemplate.radius 12\nObjectTemplate.team " + std::to_string(fl.team) +
             "\nObjectTemplate.spawnGroupId " + n + "\nObjectTemplate.timeToGetControl 8\nObjectTemplate.timeToLoseControl 8\nObjectTemplate.unableToChangeTeam " + (fl.locked ? "1" : "0") + "\nObjectTemplate.areaValue 100\n";
        place("Flag" + n, fl.x, fl.z, 0, 0), place("flagpole", fl.x, fl.z, 0, 0);
        s += "ObjectTemplate.create SpawnPoint Spawn" + n + "\nObjectTemplate.setGroup " + n + "\n";
        const float centre = fl.x - kArenaX;
        const int count = f == 1 ? 6 : 12;
        for (int i = 0; i < count; ++i) {
            float x, z;
            const float a = static_cast<float>(i) * 2.399963f + 1, r = 4 + static_cast<float>(i) * (f == 1 ? 0.8f : 0.55f);
            road(centre + (f == 0 ? -4.0f : f == 2 ? 4.0f : 0.0f) + r * std::cos(a), r * 0.8f * std::sin(a), x, z);
            place("Spawn" + n, x, z, f == 2 ? -90.0f : 90.0f, -0.2f);
        }
        if (f == 1) continue;
        for (int k = 0; k < 2; ++k) {  // two jeeps a base, on the road, heading for the village
            float x, z;
            const float out = f == 0 ? 1.0f : -1.0f, yaw = road(centre + out * (14 + static_cast<float>(k) * 7), 2.5f - 5 * static_cast<float>(k), x, z) + (f == 0 ? 90.0f : -90.0f);
            place(f == 0 ? "JeepSpawner1" : "JeepSpawner2", x, z, yaw, -0.3f, f == 0 ? "Object.setTeam 1\n" : "Object.setTeam 2\n");
            if (k == 0) site.jeep[f / 2][0] = x, site.jeep[f / 2][1] = z;
        }
    }
    obf::Con::Scope scope;
    con.execute(s, scope, "objects/weapons");
    // Scenery further out comes from the renderer's test level; its soldiers stay away.
    for (obf::DrawItem& d : testlevel::scene(hm)) {
        const float x = d.world.m[12], z = d.world.m[14];
        if (!d.skin.empty() || std::hypot(x - kArenaX, z - road_z(kArenaX)) < 195) continue;
        if (d.mesh.find("house") != std::string::npos) solid.push_back({x, z, std::atan2(d.world.m[8], d.world.m[10]) * 57.29578f, 6, 8});
        site.far.push_back(std::move(d));
    }
    // Where bots can walk (2 m cells) and drive (4 m): not through obstacles, nor in deep water.
    for (int drive = 0; drive < 2; ++drive) {
        const int n = drive ? 512 : 1024;
        const float cell = testlevel::kWorld / static_cast<float>(n), margin = drive ? 1.8f : 0.6f;
        std::vector<uint8_t> blocked(static_cast<size_t>(n) * static_cast<size_t>(n));
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                if (hm.height(std::min(z * 512 / n, 511), std::min(x * 512 / n, 511)) < testlevel::kWater - (drive ? 0.3f : 1.0f)) blocked[static_cast<size_t>(z) * static_cast<size_t>(n) + static_cast<size_t>(x)] = 1;
        for (const Block& k : solid) {
            const float r = std::hypot(k.hx, k.hz) + margin, c = std::cos(k.yaw / 57.29578f), q = std::sin(k.yaw / 57.29578f);
            for (int z = std::max(0, static_cast<int>((k.z - r) / cell)); z <= std::min(n - 1, static_cast<int>((k.z + r) / cell)); ++z)
                for (int x = std::max(0, static_cast<int>((k.x - r) / cell)); x <= std::min(n - 1, static_cast<int>((k.x + r) / cell)); ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) * cell - k.x, dz = (static_cast<float>(z) + 0.5f) * cell - k.z;
                    if (std::fabs(dx * c - dz * q) < k.hx + margin && std::fabs(dx * q + dz * c) < k.hz + margin) blocked[static_cast<size_t>(z) * static_cast<size_t>(n) + static_cast<size_t>(x)] = 1;
                }
        }
        vfs.add(drive ? "bf1942/levels/test/pathfinding/tank0level0map.raw" : "bf1942/levels/test/pathfinding/infantry0level0map.raw", path_map(drive ? 4 : 5, blocked));
    }
    return site;
}

}  // namespace battle
