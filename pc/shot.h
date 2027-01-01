// Draws menu and HUD quads into a picture, without a graphics card.
#pragma once
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "dds.h"
#include "hud.h"
#include "vfs.h"

using namespace obf;

// quads in a frame of fw x fh units; font: the texture of quads without one
inline void save(const Vfs& vfs, const std::vector<HudQuad>& quads, const std::string& path, float fw = 800, float fh = 600, const std::string& font = "") {
    const int W = 960, H = 544;
    const float sx = W / fw, sy = H / fh;
    std::vector<float> px(static_cast<size_t>(W) * H * 3, 0.0f);
    static std::map<std::string, Image> cache;
    for (const HudQuad& q : quads) {
        auto [it, fresh] = cache.try_emplace(q.tex.empty() && q.u0 >= 0 ? font : q.tex);
        const std::string name = it->first[0] == '@' ? "" : it->first;
        if (fresh && !name.empty()) it->second = vfs.has(name + ".dds") ? dds_decode(vfs.read(name + ".dds")) : tga_decode(vfs.read(name + ".tga"));
        const Image& im = it->second;
        const float x0 = q.x * sx, y0 = q.y * sy, w = q.w * sx, h = q.h * sy;
        const float ca = std::cos(q.angle), sa = std::sin(q.angle), mx = x0 + w / 2, my = y0 + h / 2;
        const float bw = std::fabs(w * ca) + std::fabs(h * sa), bh = std::fabs(w * sa) + std::fabs(h * ca);
        for (int py = std::max(0, static_cast<int>(std::ceil(my - bh / 2 - 0.5f))); py < H && static_cast<float>(py) + 0.5f < my + bh / 2; ++py)
            for (int px_ = std::max(0, static_cast<int>(std::ceil(mx - bw / 2 - 0.5f))); px_ < W && static_cast<float>(px_) + 0.5f < mx + bw / 2; ++px_) {
                const float ox = static_cast<float>(px_) + 0.5f - mx, oy = static_cast<float>(py) + 0.5f - my;
                const float x = ox * ca + oy * sa + mx - 0.5f, y = oy * ca - ox * sa + my - 0.5f;
                if (q.angle != 0 && (x + 0.5f < x0 || x + 0.5f > x0 + w || y + 0.5f < y0 || y + 0.5f > y0 + h)) continue;
                float c[4] = {1, 1, 1, 1};
                if (im.w && q.u0 >= 0) {
                    const float u = (q.u0 + (q.u1 - q.u0) * (x + 0.5f - x0) / w) * static_cast<float>(im.w) - 0.5f, v = (q.v0 + (q.v1 - q.v0) * (y + 0.5f - y0) / h) * static_cast<float>(im.h) - 0.5f;
                    const int u0 = static_cast<int>(std::floor(u)), v0 = static_cast<int>(std::floor(v));
                    const float fu = u - static_cast<float>(u0), fv = v - static_cast<float>(v0);
                    for (int k = 0; k < 4; ++k) {
                        auto at = [&](int i, int j) { return static_cast<float>(im.rgba[(static_cast<size_t>(std::clamp(v0 + j, 0, im.h - 1)) * im.w + std::clamp(u0 + i, 0, im.w - 1)) * 4 + k]) / 255; };
                        c[k] = (at(0, 0) * (1 - fu) + at(1, 0) * fu) * (1 - fv) + (at(0, 1) * (1 - fu) + at(1, 1) * fu) * fv;
                    }
                    if (q.mask) c[0] = c[1] = c[2] = 1;
                }
                float* p = &px[(static_cast<size_t>(py) * W + static_cast<size_t>(px_)) * 3];
                const float a = std::clamp(c[3] * q.rgba[3], 0.0f, 1.0f);
                for (int k = 0; k < 3; ++k) p[k] = p[k] * (1 - a) + std::clamp(c[k] * q.rgba[k], 0.0f, 1.0f) * a;
            }
    }
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << W << " " << H << "\n255\n";
    for (float v : px) f.put(static_cast<char>(static_cast<int>(v * 255 + 0.5f)));
}

