// A level's haze: renderer.* and game.setViewDistance of its Init.con. Spec: docs/formats/water.md
#pragma once
#include <cmath>
#include <cstdlib>
#include <string>

#include "con_script.h"

namespace obf {

struct Fog {
    float view = 1500, start = 750, end = 1500;  // metres; view: nothing is drawn beyond
    std::string color;                           // "r/g/b", empty: not set
    bool own_start = false;                      // the level gave fogStart itself
};

inline Fog level_fog(const Con& con) {
    Fog f;
    auto it = con.settings.find("fog");
    if (it == con.settings.end()) return f;
    // The view distance sets both ends, so a level's own ends count only after it, and only below it.
    for (auto& [k, a] : it->second) {
        if (a.empty()) continue;
        const float d = static_cast<float>(std::atof(a[0].c_str()));
        if (!std::isfinite(d)) continue;
        if (k == "setviewdistance" && d > 0) {
            const float near = d * 0.25f, off = near > 50 ? 50.0f : 0.0f;
            f.view = d, f.start = near - off, f.end = d - off, f.own_start = false;
        } else if (k == "fogcolorvec" || k == "setfogcolorvec") {
            f.color = a[0];
        } else if (k == "fogstart" && d < f.view && d < f.end) {
            f.start = d, f.own_start = true;
        } else if (k == "fogend" && d < f.view && d > f.start) {
            f.end = d;
        }
    }
    return f;
}

}  // namespace obf
