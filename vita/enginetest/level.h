// A made-up level in the game's file formats, built in memory: every file goes through the engine's own parsers.
// No game data. Layout: 2048 m, 512 x 512 heights, 8 x 8 ground textures, a lake, five villages along a road.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "con_script.h"
#include "scene.h"
#include "terrain.h"
#include "vfs.h"

namespace testlevel {

using Bytes = std::vector<uint8_t>;
constexpr int kN = 512, kTiles = 8;
constexpr float kWorld = 2048, kCell = 4, kYScale = 0.6f, kWater = 22;

inline uint32_t hash2(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float vnoise(float x, float y) {
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
    fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
    auto v = [&](int a, int b) { return static_cast<float>(hash2(ix + a, iy + b) & 0xffff) / 65535.0f; };
    float a = v(0, 0) + (v(1, 0) - v(0, 0)) * fx, b = v(0, 1) + (v(1, 1) - v(0, 1)) * fx;
    return a + (b - a) * fy;
}
inline float road_z(float x) { return std::sin(x * 0.006f) * 120 + 1024; }

struct Writer {
    Bytes d;
    void raw(const void* p, size_t n) { d.insert(d.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); }
    template <class T> void put(T v) { raw(&v, sizeof v); }
    void u16(int v) { put(static_cast<uint16_t>(v)); }
    void u32(size_t v) { put(static_cast<uint32_t>(v)); }
    void f(float v) { put(v); }
    void name(const std::string& s) { u16(static_cast<int>(s.size()) + 1), raw(s.c_str(), s.size() + 1); }  // anim files
};

// ---- textures
inline uint16_t rgb565(float r, float g, float b) {
    auto q = [](float v, float m) { return static_cast<uint16_t>(std::clamp(v, 0.0f, 1.0f) * m + 0.5f); };
    return static_cast<uint16_t>(q(r, 31) << 11 | q(g, 63) << 5 | q(b, 31));
}
// pixel(x, y in 0-1, block x, block y, level) -> colour; holes: 1-bit alpha pattern (index 3 of three-colour blocks).
template <class F>
Bytes dds(int size, bool mips, F block) {
    Bytes d(128, 0);
    std::memcpy(&d[0], "DDS ", 4), std::memcpy(&d[84], "DXT1", 4);
    int32_t n = 0;
    for (int l = 0; (size >> l) >= 4 && (l == 0 || mips); ++l, ++n) {
        int nb = (size >> l) / 4;
        for (int j = 0; j < nb; ++j)
            for (int i = 0; i < nb; ++i) {
                uint8_t b[8];
                block((static_cast<float>(i) + 0.5f) / static_cast<float>(nb), (static_cast<float>(j) + 0.5f) / static_cast<float>(nb), i, j, l, b);
                d.insert(d.end(), b, b + 8);
            }
    }
    std::memcpy(&d[12], &size, 4), std::memcpy(&d[16], &size, 4), std::memcpy(&d[28], &n, 4);
    return d;
}
inline void shade(uint8_t* o, float r, float g, float b, uint32_t pattern, float contrast = 0.13f) {
    uint16_t c0 = rgb565(r * (1 + contrast) + 0.02f, g * (1 + contrast) + 0.02f, b * (1 + contrast) + 0.02f), c1 = rgb565(r * (1 - contrast), g * (1 - contrast), b * (1 - contrast));
    if (c0 == c1) c0 = static_cast<uint16_t>(c0 | 1), c1 = static_cast<uint16_t>(c1 & ~1);
    if (c0 < c1) std::swap(c0, c1);
    std::memcpy(o, &c0, 2), std::memcpy(o + 2, &c1, 2), std::memcpy(o + 4, &pattern, 4);
}
// type: 2 colour (BGR / BGRA), 3 gray; pixel(x, y) -> 4 bytes RGBA
template <class F>
Bytes tga(int w, int h, int bits, F pixel) {
    Bytes d(18, 0);
    d[2] = bits == 8 ? 3 : 2, d[12] = static_cast<uint8_t>(w), d[13] = static_cast<uint8_t>(w >> 8), d[14] = static_cast<uint8_t>(h), d[15] = static_cast<uint8_t>(h >> 8);
    d[16] = static_cast<uint8_t>(bits), d[17] = 0x20;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t p[4];
            pixel(x, y, p);
            if (bits == 8) d.push_back(p[3]);
            else d.insert(d.end(), {p[2], p[1], p[0]});
            if (bits == 32) d.push_back(p[3]);
        }
    return d;
}

// ---- meshes
struct Part {
    std::string name;
    int floats = 8;  // 8, or 10 with a lightmap uv
    std::vector<float> v;
    std::vector<uint16_t> ix;
    // a quad from corner o along a and b; uv 0..u, 0..t
    void quad(const float o[3], const float a[3], const float b[3], float u, float t, float lm0 = 0, float lm1 = 1) {
        float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        uint16_t base = static_cast<uint16_t>(v.size() / static_cast<size_t>(floats));
        for (int k = 0; k < 4; ++k) {
            float s = static_cast<float>(k & 1), r = static_cast<float>(k >> 1);
            for (int c = 0; c < 3; ++c) v.push_back(o[c] + a[c] * s + b[c] * r);
            for (float c : n) v.push_back(c / l);
            v.insert(v.end(), {u * s, t * (1 - r)});
            if (floats == 10) v.insert(v.end(), {lm0 + (lm1 - lm0) * s, 1 - r});
        }
        for (int k : {0, 1, 2, 2, 1, 3}) ix.push_back(static_cast<uint16_t>(base + k));
    }
    void box(float x0, float y0, float z0, float x1, float y1, float z1, float u, float t, bool top = true) {
        const float X[3] = {x1 - x0, 0, 0}, Y[3] = {0, y1 - y0, 0}, Z[3] = {0, 0, z1 - z0}, mX[3] = {x0 - x1, 0, 0}, mZ[3] = {0, 0, z0 - z1};
        const float a[3] = {x0, y0, z1}, b[3] = {x1, y0, z0}, c[3] = {x1, y0, z1}, d[3] = {x0, y0, z0}, e[3] = {x0, y1, z1};
        quad(a, X, Y, u, t, 0, 0.25f), quad(b, mX, Y, u, t, 0.25f, 0.5f), quad(c, mZ, Y, u, t, 0.5f, 0.75f), quad(d, Z, Y, u, t, 0.75f, 1);
        if (top) quad(e, X, mZ, u, t, 0, 0.1f);
    }
};
// solid: what soldiers, shots and vehicles collide with (each face both ways round), of one material.
inline Bytes sm(const std::vector<Part>& parts, const Part* solid = nullptr, int material = 3) {
    Writer w;
    w.u32(10), w.u32(0);
    float box[6] = {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
    for (auto& p : parts)
        for (size_t i = 0; i < p.v.size(); i += static_cast<size_t>(p.floats))
            for (size_t k = 0; k < 3; ++k) box[k] = std::min(box[k], p.v[i + k]), box[k + 3] = std::max(box[k + 3], p.v[i + k]);
    for (float f : box) w.f(f);
    w.d.push_back(0);
    w.u32(solid ? 1 : 0);
    if (solid) {
        const size_t f = static_cast<size_t>(solid->floats), nv = solid->v.size() / f, nt = solid->ix.size() / 3;
        w.u32(16 + nv * 16 + nt * 16), w.u32(0xEB97C2FAu), w.u32(5), w.u32(nv);
        for (size_t i = 0; i < nv; ++i) w.raw(&solid->v[i * f], 12), w.u16(material), w.u16(0);
        w.u32(nt * 2);
        for (size_t t = 0; t < nt; ++t) {
            const uint16_t *x = &solid->ix[t * 3], face[8] = {x[0], x[1], x[2], static_cast<uint16_t>(material), x[0], x[2], x[1], static_cast<uint16_t>(material)};
            w.raw(face, 16);
        }
    }
    w.u32(1), w.u32(parts.size());  // one level of detail
    for (auto& p : parts) {
        w.u32(p.name.size()), w.raw(p.name.data(), p.name.size());
        w.u32(0), w.u32(0), w.u32(0), w.u32(4), w.u32(0), w.u32(static_cast<size_t>(p.floats) * 4), w.u32(p.v.size() / static_cast<size_t>(p.floats)), w.u32(p.ix.size()), w.u32(0);
    }
    for (auto& p : parts) w.raw(p.v.data(), p.v.size() * 4), w.raw(p.ix.data(), p.ix.size() * 2);
    return w.d;
}
inline Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }
inline std::string subshader(const std::string& name, const std::string& tex, const std::string& more = "") {
    return "subshader \"" + name + "\" \"StandardMesh/Default\"\n{\n\tlighting true;\n\ttexture \"" + tex + "\";\n" + more + "}\n";
}

// A tree: a trunk (group 1) and four leaf sprites that turn to the camera (group 3).
inline Bytes tm() {
    Writer w;
    w.u32(3);
    w.d.resize(0x3c, 0);
    auto group = [&](const std::string& tex, size_t first) { w.u32(1), w.u32(first), w.u32(1), w.u32(tex.size()), w.raw(tex.data(), tex.size()); };
    group("texture/bark", 0), w.u32(0), group("texture/leaf", 24);
    Part t;
    t.box(-0.25f, 0, -0.25f, 0.25f, 4, 0.25f, 1, 4, false);
    struct V { float p[3], n[3], uv[2], c[2]; };
    std::vector<V> vs;
    for (size_t i = 0; i < t.v.size(); i += 8) vs.push_back({{t.v[i], t.v[i + 1], t.v[i + 2]}, {t.v[i + 3], t.v[i + 4], t.v[i + 5]}, {t.v[i + 6], t.v[i + 7]}, {0, 0}});
    std::vector<uint16_t> ix = t.ix;
    const float at[4][3] = {{0, 5.5f, 0}, {1.1f, 4.5f, 0.4f}, {-0.9f, 4.7f, -0.7f}, {0.2f, 4.2f, 1.0f}};
    for (auto& a : at) {
        uint16_t b = static_cast<uint16_t>(vs.size());
        for (int k = 0; k < 4; ++k) {
            float s = static_cast<float>(k & 1), r = static_cast<float>(k >> 1);
            vs.push_back({{a[0], a[1], a[2]}, {0, 1, 0}, {s, r}, {(s - 0.5f) * 4, (r - 0.5f) * 4}});
        }
        for (int k : {0, 1, 2, 2, 1, 3}) ix.push_back(static_cast<uint16_t>(b + k));
    }
    w.u32(0);  // stands in for the collision block
    w.u32(vs.size());
    for (auto& v : vs) w.raw(v.p, 12), w.raw(v.n, 12), w.u32(0x80808080), w.raw(v.uv, 8), w.raw(v.c, 8);
    w.u32(ix.size()), w.raw(ix.data(), ix.size() * 2);
    return w.d;
}

// ---- the level
constexpr float kArenaX = 1400, kArenaZ = 1110;
inline bool g_arena = false;  // the playable test: the land round the battle made gentle
inline float ground(float x, float z) {  // before quantising
    float lake = std::exp(-((x - 900) * (x - 900) + (z - 800) * (z - 800)) / (2 * 110 * 110));
    float h = 24 + 60 * vnoise(x * 0.003f, z * 0.003f) + 10 * vnoise(x * 0.0125f, z * 0.0125f) + 1.5f * vnoise(x * 0.05f, z * 0.05f) - 60 * lake;
    if (g_arena) {
        float k = std::clamp((std::hypot(x - kArenaX, z - kArenaZ) - 190) / 160, 0.0f, 1.0f), flat = 46 + 5 * vnoise(x * 0.0125f, z * 0.0125f);
        h = flat + (h - flat) * k * k * (3 - 2 * k);
    }
    return h;
}

inline void build(obf::Vfs& vfs, void (*busy)()) {
    Bytes hm;
    std::vector<float> h(kN * kN);
    for (int r = 0; r < kN; ++r)
        for (int c = 0; c < kN; ++c) {
            float v = std::max(ground(static_cast<float>(c) * kCell, static_cast<float>(r) * kCell), 0.0f);
            uint16_t q = static_cast<uint16_t>(std::min(v * 256 / kYScale, 65535.0f));
            hm.push_back(static_cast<uint8_t>(q)), hm.push_back(static_cast<uint8_t>(q >> 8));
            h[static_cast<size_t>(r * kN + c)] = v;
        }
    vfs.add("bf1942/levels/test/heightmap.raw", std::move(hm));
    auto at = [&](float x, float z) { return h[static_cast<size_t>(std::clamp(static_cast<int>(z / kCell), 0, kN - 1) * kN + std::clamp(static_cast<int>(x / kCell), 0, kN - 1))]; };
    for (int a = 0; a < kTiles; ++a)
        for (int b = 0; b < kTiles; ++b) {
            busy();
            if (a == kTiles - 1 && b == kTiles - 1) continue;  // one tile missing: drawn grey
            char name[64];
            std::snprintf(name, sizeof name, "bf1942/levels/test/textures/tx%02dx%02d.dds", a, b);
            const float size = kWorld / kTiles;
            // the tiles in column 2 have no mip levels: the loader builds them
            vfs.add(name, dds(512, a != 2, [&](float u, float v, int i, int j, int l, uint8_t* o) {
                float x = (static_cast<float>(a) + u) * size, z = (static_cast<float>(b) + v) * size;
                float slope = at(x + 4, z) - at(x - 4, z) + at(x, z + 4) - at(x, z - 4);
                float light = std::clamp(0.85f - slope * 0.06f, 0.35f, 1.15f), k = vnoise(x * 0.03f, z * 0.03f);
                bool road = std::fabs(road_z(x) - z) < 5;
                float cr = road ? 0.42f : 0.36f + 0.2f * k, cg = road ? 0.36f : 0.38f + 0.08f * k, cb = road ? 0.28f : 0.18f + 0.08f * k;
                shade(o, cr * light, cg * light, cb * light, hash2(i + a * 997, j + b * 991 + l));
            }));
        }
    vfs.add("texture/detail.dds", dds(256, true, [](float, float, int i, int j, int l, uint8_t* o) { shade(o, 0.5f, 0.48f, 0.44f, hash2(i, j + l * 77), 0.35f); }));
    vfs.add("texture/wall.dds", dds(256, true, [](float u, float v, int i, int j, int, uint8_t* o) {
        bool window = std::fabs(std::fmod(u * 4, 1.0f) - 0.5f) < 0.2f && std::fabs(v - 0.45f) < 0.18f;
        if (window) shade(o, 0.15f, 0.2f, 0.25f, 0);
        else shade(o, 0.75f, 0.68f, 0.55f, hash2(i, j));
    }));
    vfs.add("texture/roof.dds", dds(128, true, [](float, float, int i, int j, int, uint8_t* o) { shade(o, 0.55f, 0.25f, 0.18f, (j & 1) ? 0x55550000u : hash2(i, j)); }));
    vfs.add("texture/bark.dds", dds(64, true, [](float, float, int i, int j, int, uint8_t* o) { shade(o, 0.35f, 0.26f, 0.18f, hash2(i, j * 3)); }));
    vfs.add("texture/uniform.dds", dds(64, true, [](float, float v, int i, int j, int, uint8_t* o) { shade(o, v < 0.2f ? 0.75f : 0.36f, v < 0.2f ? 0.55f : 0.38f, v < 0.2f ? 0.42f : 0.2f, hash2(i, j)); }));
    vfs.add("texture/sky.dds", dds(256, true, [](float u, float v, int i, int j, int, uint8_t* o) {
        float c = std::clamp(vnoise(u * 8, v * 8) * 2 - 0.9f, 0.0f, 1.0f);
        shade(o, 0.35f + 0.5f * c, 0.55f + 0.35f * c, 0.85f + 0.1f * c, hash2(i, j), 0.01f);
    }));
    // cut-outs: a wire fence (1-bit alpha, no mips) and leaves
    vfs.add("texture/fence.dds", dds(64, false, [](float, float, int i, int j, int, uint8_t* o) {
        uint16_t c0 = rgb565(0.2f, 0.2f, 0.2f), c1 = rgb565(0.5f, 0.5f, 0.5f);
        uint32_t ix = (i % 4 == 0) ? 0xfdfdfdfdu : 0xffffffffu;  // post texels, else clear
        if (j % 4 == 0) ix = (ix & 0xffffff00u) | 0x55u;         // a wire across
        std::memcpy(o, &c0, 2), std::memcpy(o + 2, &c1, 2), std::memcpy(o + 4, &ix, 4);
    }));
    vfs.add("texture/leaf.dds", dds(128, true, [](float u, float v, int i, int j, int l, uint8_t* o) {
        uint16_t c0 = rgb565(0.14f, 0.28f, 0.08f), c1 = rgb565(0.28f, 0.45f, 0.16f);
        float r = std::hypot(u - 0.5f, v - 0.5f) + vnoise(u * 9, v * 9) * 0.2f;
        uint32_t p = hash2(i, j + l * 31), ix = r > 0.5f ? 0xffffffffu : p & (r > 0.4f ? 0xffffffffu : 0x55555555u);
        std::memcpy(o, &c0, 2), std::memcpy(o + 2, &c1, 2), std::memcpy(o + 4, &ix, 4);
    }));
    vfs.add("texture/smoke.tga", tga(64, 64, 32, [](int x, int y, uint8_t* p) {
        float r = std::hypot(static_cast<float>(x) - 31.5f, static_cast<float>(y) - 31.5f) / 32;
        p[0] = p[1] = p[2] = 200, p[3] = static_cast<uint8_t>(255 * std::clamp(1 - r, 0.0f, 1.0f) * (0.6f + 0.4f * vnoise(static_cast<float>(x) * 0.2f, static_cast<float>(y) * 0.2f)));
    }));
    vfs.add("texture/flash.tga", tga(32, 32, 32, [](int x, int y, uint8_t* p) {
        float r = std::hypot(static_cast<float>(x) - 15.5f, static_cast<float>(y) - 15.5f) / 16;
        p[0] = 255, p[1] = 200, p[2] = 80, p[3] = static_cast<uint8_t>(255 * std::clamp(1 - r, 0.0f, 1.0f));
    }));
    vfs.add("bf1942/levels/test/objectlightmaps/house.tga", tga(128, 32, 24, [](int x, int y, uint8_t* p) {  // dark to light round the house
        int v = 40 + x / 32 * 30 + (31 - y);
        p[0] = static_cast<uint8_t>(v), p[1] = static_cast<uint8_t>(v), p[2] = static_cast<uint8_t>(v + 8), p[3] = 255;
    }));
    // a 5 x 7 block font stand-in: three bars of different coverage
    vfs.add("font/test.tga", tga(32, 16, 8, [](int x, int y, uint8_t* p) { p[3] = (x / 4 + y / 4) % 2 ? 255 : 60; }));

    Part wall{"Wall", 8, {}, {}}, wall_lm{"Wall", 10, {}, {}}, roof{"Roof", 8, {}, {}}, roof_lm{"Roof", 10, {}, {}};
    for (Part* p : {&wall, &wall_lm}) p->box(-6, -2, -8, 6, 5, 8, 3, 1, false);
    for (Part* p : {&wall, &wall_lm})  // gables: a triangle each, as a folded quad
        for (float z : {-8.0f, 8.0f}) {
            const float o[3] = {-6, 5, z}, a[3] = {12, 0, 0}, b[3] = {0, 3.2f, 0};
            p->quad(o, a, b, 0.3f, 0.2f);
            size_t n = p->v.size(), f = static_cast<size_t>(p->floats);
            p->v[n - 2 * f] = p->v[n - f] = 0;  // both upper corners at the ridge
        }
    for (Part* p : {&roof, &roof_lm}) {
        const float o[3] = {-6.5f, 4.8f, 8.5f}, a[3] = {0, 0, -17}, b[3] = {6.5f, 3.5f, 0}, o2[3] = {6.5f, 4.8f, -8.5f}, a2[3] = {0, 0, 17}, b2[3] = {-6.5f, 3.5f, 0};
        p->quad(o, a, b, 6, 3, 0.5f, 0.75f), p->quad(o2, a2, b2, 6, 3, 0.75f, 1);
    }
    Part shell = wall;  // walls and roof together: what stops soldiers and shots
    for (uint16_t i : roof.ix) shell.ix.push_back(static_cast<uint16_t>(i + wall.v.size() / 8));
    shell.v.insert(shell.v.end(), roof.v.begin(), roof.v.end());
    const std::string rs = subshader("Wall", "texture/wall") + subshader("Roof", "texture/roof");
    vfs.add("standardmesh/house.sm", sm({wall, roof}, &shell)), vfs.add("standardmesh/house.rs", text(rs));
    vfs.add("standardmesh/houselm.sm", sm({wall_lm, roof_lm}, &shell)), vfs.add("standardmesh/houselm.rs", text(rs));
    Part fence{"Fence", 8, {}, {}};
    {
        const float o[3] = {-5, 0, 0}, a[3] = {10, 0, 0}, b[3] = {0, 1.6f, 0};
        fence.quad(o, a, b, 10, 1.6f);
    }
    vfs.add("standardmesh/fence.sm", sm({fence})), vfs.add("standardmesh/fence.rs", text(subshader("Fence", "texture/fence")));
    Part sky{"Sky", 8, {}, {}};
    sky.box(-50, -10, -50, 50, 50, 50, 1, 1);
    vfs.add("standardmesh/skybox.sm", sm({sky})), vfs.add("standardmesh/skybox.rs", text(subshader("Sky", "texture/sky")));
    Part flash{"Flash", 8, {}, {}};
    {
        const float o[3] = {-0.5f, -0.5f, 0}, a[3] = {1, 0, 0}, b[3] = {0, 1, 0};
        flash.quad(o, a, b, 1, 1);
    }
    vfs.add("standardmesh/flash.sm", sm({flash})), vfs.add("standardmesh/flash.rs", text(subshader("Flash", "texture/flash", "\ttransparent true;\n\tblendDest one;\n")));
    vfs.add("treemesh/tree.tm", tm());

    // A soldier stand-in: about 1,200 triangles in two halves, the upper one bending on its own bone.
    Part man{"Man", 8, {}, {}};
    for (int s = 0; s < 24; ++s) {
        float y = static_cast<float>(s) * 0.075f, r = s < 12 ? 0.22f : s < 20 ? 0.28f : 0.14f;
        for (int k = 0; k < 24; ++k) {
            float t0 = static_cast<float>(k) * 0.2617994f, t1 = t0 + 0.2617994f;
            const float o[3] = {std::cos(t0) * r, y, std::sin(t0) * r}, a[3] = {(std::cos(t1) - std::cos(t0)) * r, 0, (std::sin(t1) - std::sin(t0)) * r}, b[3] = {0, 0.075f, 0};
            man.quad(o, a, b, 0.2f, 0.04f);
            float v0 = 1 - y / 1.8f;
            for (size_t q = man.v.size() - 32; q < man.v.size(); q += 8) man.v[q + 7] = v0;
        }
    }
    Writer skn;
    const size_t nv = man.v.size() / 8;
    skn.u32(1), skn.u32(nv);
    for (size_t i = 0; i < nv; ++i) {
        const float* p = &man.v[i * 8];
        bool up = p[1] > 0.9f;
        skn.raw(p, 12), skn.d.push_back(1), skn.u16(up ? 1 : 0), skn.f(1), skn.f(p[0]), skn.f(p[1] - (up ? 0.9f : 0)), skn.f(p[2]);
    }
    skn.u16(2), skn.name("Root"), skn.name("Tip");
    vfs.add("animations/man.skn", std::move(skn.d));
    vfs.add("standardmesh/man.sm", sm({man})), vfs.add("standardmesh/man.rs", text(subshader("Man", "texture/uniform")));
    Writer ske;
    const int extra = 38;  // idle bones, so that the skeleton has 40: matching and posing bones costs what it would in a game
    ske.u32(1), ske.u32(2 + extra), ske.name("Root"), ske.u16(0xffff);
    for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f}) ske.f(f);
    ske.name("Tip"), ske.u16(0);
    for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.9f, 0.f, 0.f, 1.f, 0.f}) ske.f(f);
    for (int i = 0; i < extra; ++i) {
        ske.name("Bip01 Filler Bone " + std::to_string(i)), ske.u16(i ? i + 1 : 1);
        for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.05f, 0.f, 0.f, 1.f, 0.f}) ske.f(f);
    }
    vfs.add("animations/man.ske", std::move(ske.d));
    Writer baf;
    baf.u32(3), baf.u16(1 + extra), baf.name("Tip");
    for (int i = 0; i < extra; ++i) baf.name("Bip01 Filler Bone " + std::to_string(i));
    baf.u32(2), baf.d.push_back(10), baf.u16(16);
    auto lit = [&](int a, int b) { baf.u16(3), baf.d.push_back(2), baf.d.push_back(0), baf.u16(a), baf.u16(b); };
    auto rep = [&](int a) { baf.u16(2), baf.d.push_back(0x82), baf.d.push_back(0), baf.u16(a); };
    rep(0), rep(0), lit(-6000, 6000), lit(32212, 32212), rep(0), rep(922), rep(0);  // sways 21 degrees to either side
    for (int i = 0; i < extra; ++i) baf.u16(14), rep(0), rep(0), rep(0), rep(32212), rep(0), rep(50), rep(0);
    vfs.add("animations/sway.baf", std::move(baf.d));
}

inline obf::TerrainInfo terrain() {
    return obf::parse_terrain_con("GeometryTemplate.worldSize 2048\nGeometryTemplate.yScale 0.6\nGeometryTemplate.waterLevel 22\n"
                                  "GeometryTemplate.file bf1942/levels/test/heightmap\nGeometryTemplate.texBaseName bf1942/levels/test/textures/tx\n"
                                  "GeometryTemplate.detailTexName texture/detail\n");
}

inline void settings(obf::Con& con) {
    obf::Con::Scope s;
    con.execute("GeometryTemplate.create StandardMesh skybox\nGeometryTemplate.file skybox\n", s);
    auto set = [&](const char* sub, const char* key, const char* v) { con.settings[sub].push_back({key, {v}}); };
    set("sky", "sunlightdirectionvec", "-0.5/0.7/-0.4");
    set("game", "setviewdistance", "950");
    set("fog", "setviewdistance", "950"), set("fog", "fogcolorvec", "0.66/0.73/0.80"), set("fog", "fogstart", "350"), set("fog", "fogend", "900");
    con.settings["animationstatemachine"].push_back({"createstate", {"ub_sway"}});
    con.settings["animationstatemachine"].push_back({"addanimation", {"animations/sway.baf", "0.04"}});
}

constexpr int kHouses = 250, kFences = 100, kTrees = 400, kMen = 64;  // in this order; one more man: the first-person one
inline std::vector<obf::DrawItem> scene(const obf::Heightmap& hm) {
    std::vector<obf::DrawItem> out;
    auto height = [&](float x, float z) { return hm.height(std::clamp(static_cast<int>(z / kCell + 0.5f), 0, kN - 1), std::clamp(static_cast<int>(x / kCell + 0.5f), 0, kN - 1)); };
    auto add = [&](const std::string& mesh, float x, float z, float yaw, float sink = 0) {
        obf::DrawItem d;
        d.mesh = mesh, d.world = obf::translate(x, height(x, z) - sink, z) * obf::rotation_ypr(yaw, 0, 0);
        out.push_back(d);
    };
    auto r = [](int i, int k, int span) { return static_cast<float>(hash2(i, k) % static_cast<uint32_t>(span)); };
    for (int i = 0; i < kHouses; ++i) {
        float x = 350 + static_cast<float>(i % 5) * 330 + r(i, 1, 260) - 130, side = i & 5 ? 14.0f : -14.0f, z = road_z(x) + (r(i, 2, 130) + std::fabs(side)) * (side > 0 ? 1 : -1);
        add(i & 1 ? "standardmesh/houselm.sm" : "standardmesh/house.sm", x, z, r(i, 3, 4) * 40);
        if (i & 1) out.back().lightmap = "bf1942/levels/test/objectlightmaps/house.tga";
    }
    for (int i = 0; i < kFences; ++i) {
        float x = 300 + static_cast<float>(i) * 12, z = road_z(x) + 9, dz = std::cos(x * 0.006f) * 0.72f;
        add("standardmesh/fence.sm", x, z, -std::atan(dz) * 57.29578f, 0.2f);
    }
    for (int i = 0; i < kTrees; ++i) {
        float x = 250 + r(i, 4, 1500), z = road_z(x) + (12 + r(i, 5, 300)) * (i & 1 ? 1.0f : -1.0f);
        add("treemesh/tree.tm", x, z, r(i, 6, 360), 0.2f);
    }
    for (int i = 0; i <= kMen; ++i) {
        add("standardmesh/man.sm", 500, 1024, 0);
        out.back().skin = "animations/man.skn", out.back().skeleton = "animations/man.ske", out.back().states = {"ub_sway"};
    }
    return out;
}

}  // namespace testlevel
