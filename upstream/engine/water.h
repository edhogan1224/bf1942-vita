// The sea: Water.* settings of a level, the colour of its surface and the parts of it a camera can see.
// Spec and what the original does: docs/formats/water.md
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "con_script.h"
#include "terrain.h"

namespace obf {

struct Water {
    static constexpr int kGrid = 17;         // points per side of a cell
    static constexpr float kCell = 256, kStep = 16;  // metres; texture coordinates count steps
    struct Layer {
        std::string texture;
        float tile = 1, scroll = 0, dir[2] = {0, 0};  // repeats per step; repeats per second, along dir
        void offset(double seconds, float out[2]) const;  // of the texture coordinates, less whole repeats
    };
    Layer layer[2], normal;
    float shallow[3] = {1, 1, 1}, deep[3] = {0.3f, 0.3f, 0.3f};
    float alpha_depth = 1.7f, shallow_alpha = 0, color_depth = 5;  // metres; 0-1; metres
    bool specular = false;
    float specular_color[3] = {1, 1, 1};
    float light[3] = {0, 1, 0};  // towards the sun, its height already scaled by the streak factor; length 1
    float level = 0;  // 0: the level has no water

    Water() = default;
    Water(const Con& con, const TerrainInfo& info);
    // Colour and opacity (r, g, b, a) of the surface this far above the ground; negative: below it.
    void color(float depth, uint8_t out[4]) const;

    // The kGrid x kGrid colours, rows along x, of cell (x, z); the sea repeats beyond the edges of the world. Empty: all
    // of the cell is land.
    std::vector<uint8_t> cell(const Heightmap& hm, float world_size, int x, int z) const;
};

}  // namespace obf
