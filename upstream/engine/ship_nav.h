// Walking on a ship: a grid in the ship's own space, built from its collision mesh (VehicleDef::deck), with the
// floors of every deck as levels. The infantry map cannot hold a ship: it moves, and its decks lie above each other.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace obf {

struct ShipNav {
    float cell = 0.5f, x0 = 0, z0 = 0;
    int nx = 0, nz = 0, ladders = 0;  // ladders: how many join two floors
    size_t work_bytes = 0;            // what building it took at most, beside the grid itself
    std::vector<int> first;   // per cell (x fastest), its levels in [first[c], first[c + 1])
    std::vector<float> level; // floor height of each node, ship space
    std::vector<uint8_t> exit;  // per node: 1-4 the side (+x, -x, +z, -z) open to the sea, nothing of the ship below; 0 none
    std::vector<uint8_t> tight; // per node: a wall within 0.6 m
    std::vector<std::vector<int>> links;  // per node: nodes a ladder joins it to (the foot and the top of each)
    bool empty() const { return level.empty(); }
    // The node under ship-space feet (a floor from 1.2 m below to 0.6 m above them), -1 none.
    int node_at(float x, float y, float z) const;
    // Ship-space x, y, z of the nodes from `from` to the nearest node to (gx, gz) when that lies on the ship within 3 m
    // of a floor reached from `from`, else to the exit that is best for reaching (gx, gz) off the ship. `off`: the side
    // the last node opens to, as x, z (0, 0 when it is not an exit). False if nothing is reached.
    // boxes: what stands on the decks (parked aircraft), 6 floats each, ship space: centre x, z, its length's direction
    // x, z (unit), half length, half width; no route passes within 0.4 m of one.
    bool path(int from, float gx, float gz, std::vector<float>& out, float off[2], const std::vector<float>& boxes = {}) const;
    float node_x(int n) const;
    float node_z(int n) const;
    int cell_of(int n) const;
};

// tris: 9 floats a triangle, ship space; ladders: boxes (VehicleDef::ladders) whose foot and top become linked.
ShipNav ship_nav(const std::vector<float>& tris, const std::vector<float>& ladders = {});

// A built grid kept in a file, so that the next loading need not build it (a carrier's took the Vita about 10 s).
// key: ship_nav_key() of what it was built from; a file with another key is not taken.
uint32_t ship_nav_key(const std::vector<float>& tris, const std::vector<float>& ladders);
bool ship_nav_save(const ShipNav& g, const std::string& file, uint32_t key);
bool ship_nav_load(ShipNav& g, const std::string& file, uint32_t key);

}  // namespace obf
