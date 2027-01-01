// AI navigation: level-0 path-finding maps (<Map>/Pathfinding/<name>level0map.raw) and A* on a coarse grid.
// Spec: docs/formats/pathfinding.md; reference: tools/pathfinding.py
#pragma once
#include <cstdint>
#include <vector>

namespace obf {

struct NavGrid {
    static constexpr uint16_t many = 65535;  // areas from this number on share it: whether they connect is not known
    int n = 0;                   // cells per side
    float cell = 1;              // metres per cell
    std::vector<bool> blocked;   // n * n bits, row = z, column = x (ocean levels have 2048 x 2048 cells)
    std::vector<uint16_t> area;  // connected free cells share a number from 1, 0 = blocked (nav_coarse); empty: not known
    std::vector<bool> edge, verge;  // nav_coarse: free cells beside a blocked one, and those beside these
    bool at(int x, int z) const { return x < 0 || z < 0 || x >= n || z >= n || blocked[static_cast<size_t>(z) * n + x]; }
};

// Level-0 map -> one cell per map cell (world_size / cells metres). Throws std::runtime_error on bad data.
NavGrid nav_parse(const std::vector<uint8_t>& data, float world_size);
// Coarser grid: a cell is blocked when at least half (half = false: more than half) of its factor x factor source
// cells are; at least half keeps a one-cell wall closed at factor 2.
NavGrid nav_coarse(const NavGrid& g, int factor, bool half = true);
// A body r metres to each side of the line from a to b (metres) meets no blocked cell (sampled every 0.2 m).
bool nav_clear(const NavGrid& g, float ax, float az, float bx, float bz, float r);
// Path from a to b (x, z in metres) through free cells: A* with 8 neighbours (no corner cutting), then shortened to
// the waypoints a straight walk cannot skip. Empty if no path; the start and goal snap to the nearest free cell.
// Keeps off walls where there is room (edge, verge). bad: places to go round if at all possible (parked and stuck
// vehicles, where it got stuck before). taste: not 0, the way wanders up to a third from the shortest, each number its own.
struct NavBad {
    float x, z, r;
};
std::vector<float> nav_path(const NavGrid& g, float ax, float az, float bx, float bz, int max_expand = 200000, const std::vector<NavBad>& bad = {},
                            unsigned taste = 0, float clearance = 0, int tables = 0);  // clearance: metres to each side the straightened legs keep free
// tables: which of the two kept sets of search tables to use. One thread at a time per set: the background planner has 0,
// a search made at once on the game thread while that planner may be running takes 1.

}  // namespace obf
