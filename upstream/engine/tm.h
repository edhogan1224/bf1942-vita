// Tree meshes (.tm v3). Spec: docs/formats/tm.md; reference: tools/tm.py
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "mat.h"
#include "sm.h"

namespace obf {

struct TmPart {
    uint32_t first, count;  // index range: count * (24, 3, 24) indices for groups 1, 2, 3 (1 and 3: kTmViews copies of count triangles)
    std::string texture;
};

struct TmMesh {
    std::vector<TmPart> groups[3];  // 1: geometry blocks, 2: triangles, 3: camera-facing sprite blocks
    std::vector<float> vertices;    // 10 floats each: pos, normal, uv, sprite corner offset (colour dropped)
    std::vector<uint16_t> indices;
    float box[6] = {};              // min, max: frames the billboard
    CollisionMesh collision;        // the file's own collision block (as a .sm's); empty when it has none
};

constexpr uint32_t kTmIndicesPer[3] = {24, 3, 24};
constexpr int kTmViews = 8;  // directions a leaf or sprite block is sorted for, and pictures side by side in a billboard

// Where a camera at (x, z) stands around a tree placed by `world`, in views: [0, 8), 0 at the tree's +z, on towards +x. Copy
// floor(v) of a block is the one sorted for it; the billboard's picture k is the tree seen from k + 1/2.
float tm_view(const Mat4& world, float x, float z);

TmMesh tm_parse(const std::vector<uint8_t>& data);  // throws std::runtime_error

}  // namespace obf
