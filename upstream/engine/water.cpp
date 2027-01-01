#include "water.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "scene.h"  // parse_vec3

namespace obf {

namespace {
float number(const std::string& s, float or_else) {
    char* end;
    const float v = std::strtof(s.c_str(), &end);
    return end == s.c_str() || !std::isfinite(v) ? or_else : v;
}
}  // namespace

void Water::Layer::offset(double seconds, float out[2]) const {
    for (int k = 0; k < 2; ++k) {
        const double o = seconds * static_cast<double>(scroll) * static_cast<double>(dir[k]);
        out[k] = static_cast<float>(o - std::floor(o));
    }
}

Water::Water(const Con& con, const TerrainInfo& info) : level(info.water_level) {
    float streak = 1;
    layer[0].dir[0] = layer[1].dir[1] = normal.dir[0] = 1;  // the original's defaults
    auto it = con.settings.find("water");
    if (it == con.settings.end()) return;
    for (auto& [k, a] : it->second) {
        if (a.empty()) continue;
        auto vec = [&](float* to) {  // one number alone stands for all three
            if (a[0].find('/') == std::string::npos) std::fill_n(to, 3, number(a[0], 0));
            else parse_vec3(a[0], to);
        };
        auto dir = [&](Layer& l) {
            float v[3];
            parse_vec3(a[0], v);
            const float n = std::sqrt(v[0] * v[0] + v[1] * v[1]);
            for (int i = 0; i < 2; ++i) l.dir[i] = n > 0 ? v[i] / n : 0;
        };
        if (k == "texlayer1") layer[0].texture = a[0];
        else if (k == "texlayer2") layer[1].texture = a[0];
        else if (k == "normalmap") normal.texture = a[0];
        else if (k == "tilelayer1") layer[0].tile = number(a[0], 1);
        else if (k == "tilelayer2") layer[1].tile = number(a[0], 1);
        else if (k == "tilenormalmap") normal.tile = number(a[0], 1);
        else if (k == "scrolllayer1") layer[0].scroll = number(a[0], 0);
        else if (k == "scrolllayer2") layer[1].scroll = number(a[0], 0);
        else if (k == "scrollnormalmap") normal.scroll = number(a[0], 0);
        else if (k == "scrolldirection1") dir(layer[0]);
        else if (k == "scrolldirection2") dir(layer[1]);
        else if (k == "scrolldirectionnormalmap") dir(normal);
        else if (k == "color" || k == "shallowcolor") vec(shallow);
        else if (k == "deepcolor") vec(deep);
        else if (k == "wateralphadepth") alpha_depth = number(a[0], alpha_depth);
        else if (k == "watershallowalpha") shallow_alpha = number(a[0], 0);
        else if (k == "watercolordepth") color_depth = number(a[0], color_depth);
        else if (k == "specularenable") specular = number(a[0], 0) != 0;
        else if (k == "specularcolor") vec(specular_color);
        else if (k == "lightdirection") parse_vec3(a[0], light);
        else if (k == "specularstreakfactor") streak = number(a[0], 1);
    }
    light[1] *= streak;
    const float n = std::sqrt(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
    if (n > 0 && std::isfinite(n)) for (float& v : light) v /= n;
    else light[0] = light[2] = 0, light[1] = 1;
}

void Water::color(float depth, uint8_t out[4]) const {
    auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    const float t = depth <= 0 ? 0 : color_depth > 0 ? std::min(depth / color_depth, 1.0f) : 1.0f;
    for (int k = 0; k < 3; ++k) out[k] = byte(shallow[k] + (deep[k] - shallow[k]) * t);
    out[3] = byte(depth < 0 ? shallow_alpha : alpha_depth > 0 ? depth / alpha_depth : 1.0f);
}

std::vector<uint8_t> Water::cell(const Heightmap& hm, float world_size, int x, int z) const {
    std::vector<uint8_t> out(static_cast<size_t>(kGrid) * kGrid * 4);
    bool wet = false;
    auto sample = [&](int cell, int i) {
        const int s = static_cast<int>(std::lround((static_cast<float>(cell) * kCell + static_cast<float>(i) * kStep) / world_size * static_cast<float>(hm.n)));
        return ((s % hm.n) + hm.n) % hm.n;
    };
    for (int j = 0; j < kGrid; ++j)
        for (int i = 0; i < kGrid; ++i) {
            const float depth = level - hm.height(sample(z, j), sample(x, i));
            wet |= depth >= 0;
            color(depth, &out[(static_cast<size_t>(j) * kGrid + static_cast<size_t>(i)) * 4]);
        }
    if (!wet) out.clear();
    return out;
}

}  // namespace obf
