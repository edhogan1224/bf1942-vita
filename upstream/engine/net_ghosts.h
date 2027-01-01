// Object ("ghost") updates of the original's protocol: what a kind-1 ghost entry carries, by the object's kind.
// Layouts and what is known of each field: docs/formats/network.md "Ghost updates" and tools/bfnet.py, the
// reference these readers are checked against. A reader gives the fields in the order sent, each under the mask
// bit that announced it (0 for a field that is always there).
#pragma once

#include <cstdint>
#include <vector>

#include "net.h"

namespace obf::net {

struct GhostValue {
    uint32_t bit = 0;
    int count = 1;     // 1, 3 (a vector) or 4 (a quaternion x, y, z, w)
    bool real = false;  // false: whole numbers
    double v[4] = {};
};

struct GhostUpdate {
    uint64_t mask = 0;  // 64 only for the spawn manager, one bit a spawn group
    std::vector<GhostValue> f;
    const GhostValue* find(uint32_t bit) const {
        for (const GhostValue& x : f)
            if (x.bit == bit) return &x;
        return nullptr;
    }
};

// The stream's compression vector: zero at the start of a ghost section, the player's position once the control
// object state has been read.
struct Base {
    double v[3] = {};
};

// Each returns false when a field of unknown width is met or the bits run out. `r` then stands somewhere inside.
// A soldier: 0x1 position, 0x4 rotation, 0x2 velocity, 0x8 and 0x10 its two angles, 0x20 and 0x40 animation states,
// 0x1000 its movement input, 0x80 hit points, 0x100 the weapon in hand (itemIndex), 0x800 state bits (bits 10 - 12
// set while it fires), 0x2000 a flag of its kit.
bool read_soldier(BitReader& r, const Base& base, GhostUpdate& u);
bool read_body(BitReader& r, const Base& base, int kit_bits, GhostUpdate& u);  // a vehicle's body; kit_bits: 7 tanks, 5 fixed guns
bool read_engine(BitReader& r, int gears, GhostUpdate& u);                     // gears < 0: not known (a set gear then fails)
bool read_bundle(BitReader& r, GhostUpdate& u);                                // a turning part: turret, gun, wheels
// 0x1 the rounds in the magazine + 1, 0x2 the magazines (the one in the weapon too) + 1 (FireArmsNetworkable::setNetUpdate
// takes one off each). Checked 2026-12-31: a DP read 48 and 4 at the spawn (magSize 47, numOfMag 3), then 47, 46, 45 firing.
bool read_firearm(BitReader& r, int mag_size, int magazines, GhostUpdate& u);
bool read_spring(BitReader& r, GhostUpdate& u);
bool read_control_point(BitReader& r, GhostUpdate& u);
bool read_kit(BitReader& r, GhostUpdate& u);
bool read_projectile(BitReader& r, const Base& base, GhostUpdate& u);
bool read_player(BitReader& r, GhostUpdate& u);
bool read_score_manager(BitReader& r, GhostUpdate& u);  // values under bit numbers 1..24 (bit index + 1)
bool read_spawn_manager(BitReader& r, int groups, GhostUpdate& u);  // per set group: its index + 1 as bit, team, active, x / 8, z / 8
int fit_spawn_groups(const uint8_t* d, size_t bytes, size_t at, size_t bits);  // the group count that makes an update end at its length; 0: none

// A whole object as its parts in order (network.md "Descriptor contents").
struct Part {
    enum Kind : uint8_t { kBody, kEngine, kSpring, kBundle, kFirearm } kind;
    int a = 0, b = 0;  // body: kit bits; engine: gears; firearm: magazine size, magazines
};
bool read_parts(BitReader& r, const Base& base, const std::vector<Part>& parts, std::vector<GhostUpdate>& out);
// The four objects whose parts were worked out by hand on Berlin: "t34-85", "hanomag", "stationary_mg",
// "vehicle_mg_seat". nullptr: not one of them. shortcut: built by hand; from the templates once the server's
// template numbering is known.
const std::vector<Part>* known_parts(const char* name);

// The player's own object's state at the head of a ghost section: a frame number, a flag, the position (which
// becomes the base). False if the position's form is not known.
bool read_control(BitReader& r, int32_t& frame, bool& flag, Base& base);
// What follows the position when the player's own object is a soldier (GhostManager::readControlObjectState, then
// BFSoldierNetworkable::setNetUpdate in its own-object form): the networkable's id, a flag and a 3-bit baseline
// number, then a soldier's update whose rotation has 32 bits a part; a living soldier's has every field (mask
// 0x3FFF) and ends on the state's length. False: a field did not fit. The free camera's state (before a soldier
// exists and after its death) reads too, as nonsense: the caller tells them apart by the id.
bool read_control_soldier(BitReader& r, const Base& base, int& id, GhostUpdate& u);

}  // namespace obf::net
