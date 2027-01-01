// How light it is on the ground: the level's baked shadow (textures/lightmapshadowbits.lsb), which the original lays over
// whatever stands in it. Spec: docs/formats/terrain.md
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <vector>

namespace obf {

struct GroundLight {
    int n = 0;                  // samples per side
    float step = 1;             // metres between them
    std::vector<uint8_t> grid;  // row = z, column = x: 255 in the sun, in the shade the brightness of the ground's colour

    // colour(x, z): the colour tile's brightness there, 0 to 255, or -1 without a tile; x and z from 0 to 1.
    void load(const std::vector<uint8_t>& file, float world, int side, const std::function<float(float, float)>& colour) {
        struct Patch {
            uint32_t w, h;
            std::vector<size_t> rows;  // where each row's runs begin
        };
        std::vector<Patch> patches;
        auto u32 = [&](size_t at) {
            if (at + 4 > file.size()) throw std::runtime_error("shadow bits: truncated");
            uint32_t v;
            std::memcpy(&v, &file[at], 4);
            return v;
        };
        for (size_t at = 0; at + 8 <= file.size();) {
            Patch p{u32(at), u32(at + 4), {}};
            if (!p.w || !p.h || p.w > 8191 || p.h > 8191) throw std::runtime_error("shadow bits: bad size");
            const size_t counts = at + 8;
            at = counts + static_cast<size_t>(p.h) * 4;
            for (uint32_t r = 0; r < p.h; ++r) {
                const uint32_t runs = u32(counts + static_cast<size_t>(r) * 4);  // less one
                if (runs > p.w) throw std::runtime_error("shadow bits: bad row");
                p.rows.push_back(at), at += (static_cast<size_t>(runs) + 1) * 2;
            }
            if (at > file.size()) throw std::runtime_error("shadow bits: truncated");
            patches.push_back(std::move(p));
        }
        const int np = static_cast<int>(std::lround(std::sqrt(static_cast<double>(patches.size()))));
        if (np < 1 || static_cast<size_t>(np) * static_cast<size_t>(np) != patches.size()) throw std::runtime_error("shadow bits: not a square of tiles");
        n = side, step = world / static_cast<float>(side);
        grid.assign(static_cast<size_t>(n) * static_cast<size_t>(n), 255);
        for (int z = 0; z < n; ++z) {
            const float fz = (static_cast<float>(z) + 0.5f) / static_cast<float>(n) * static_cast<float>(np);
            for (int px = 0; px < np; ++px) {
                const int pz = std::min(static_cast<int>(fz), np - 1);
                const Patch& p = patches[static_cast<size_t>(pz * np + px)];
                size_t at = p.rows[std::min(static_cast<uint32_t>((fz - static_cast<float>(pz)) * static_cast<float>(p.h)), p.h - 1)];
                uint32_t end = 0;
                uint16_t run = 0;
                auto next = [&] { if (at + 2 <= file.size()) std::memcpy(&run, &file[at], 2), at += 2, end += run & 0x1FFF; else end = p.w; };
                next();
                for (int x = px * n / np; x < (px + 1) * n / np; ++x) {
                    const float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(n) * static_cast<float>(np) - static_cast<float>(px);
                    const uint32_t t = static_cast<uint32_t>(fx * static_cast<float>(p.w));
                    while (end <= t && end < p.w) next();
                    if (!(run & 0x2000)) continue;
                    const float c = colour((static_cast<float>(x) + 0.5f) / static_cast<float>(n), (static_cast<float>(z) + 0.5f) / static_cast<float>(n));
                    if (c >= 0) grid[static_cast<size_t>(z) * static_cast<size_t>(n) + static_cast<size_t>(x)] = static_cast<uint8_t>(std::min(c, 255.0f));
                }
            }
        }
    }

    // 0 to 255 between the four nearest samples; outside the world the sun shines.
    float at(float x, float z) const {
        if (!n) return 255;
        const float fx = x / step - 0.5f, fz = z / step - 0.5f;
        if (!(fx >= 0 && fz >= 0 && fx < static_cast<float>(n - 1) && fz < static_cast<float>(n - 1))) return 255;
        const int i = static_cast<int>(fx), j = static_cast<int>(fz);
        const float a = fx - static_cast<float>(i), b = fz - static_cast<float>(j);
        const uint8_t* g = &grid[static_cast<size_t>(j) * static_cast<size_t>(n) + static_cast<size_t>(i)];
        return (static_cast<float>(g[0]) * (1 - a) + static_cast<float>(g[1]) * a) * (1 - b) + (static_cast<float>(g[n]) * (1 - a) + static_cast<float>(g[n + 1]) * a) * b;
    }
};

}  // namespace obf
