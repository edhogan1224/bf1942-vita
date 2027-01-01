// See net_ghosts.h. Arithmetic is kept in double and in the reference's order, so both give the same numbers.
#include "net_ghosts.h"

#include <cmath>
#include <cstring>

namespace obf::net {

namespace {

int range_bits(int lo, int hi) {  // readUnsigned(min, max): the smallest n with 2^n - 1 >= max - min + 1
    int n = 0;
    while ((1ll << n) - 1 < static_cast<long long>(hi) - lo + 1) ++n;
    return n;
}
double ufloat(BitReader& r, int n) { return r.u(n) / static_cast<double>((1ll << n) - 1); }
double sfloat(BitReader& r, int n) { return ufloat(r, n) * 2 - 1; }

void whole(GhostUpdate& u, uint32_t bit, double v) {
    GhostValue x;
    x.bit = bit, x.v[0] = v;
    u.f.push_back(x);
}
void real(GhostUpdate& u, uint32_t bit, double v) {
    GhostValue x;
    x.bit = bit, x.real = true, x.v[0] = v;
    u.f.push_back(x);
}

// Compressed vector: a 2-bit form; 0 three floats, else three signed whole numbers of 20, 16 or 12 bits (widths
// fitted from update lengths) times a scale, from the base.
bool cvec(BitReader& r, double scale, const Base& base, GhostValue& x) {
    static const int kBits[4] = {0, 20, 16, 12};
    const uint32_t mode = r.u(2);
    x.count = 3, x.real = true;
    for (int i = 0; i < 3; ++i) x.v[i] = mode ? base.v[i] + scale * r.s(kBits[mode]) : static_cast<double>(r.f32());
    return r.ok();
}
bool cvec(BitReader& r, double scale, const Base& base, GhostUpdate& u, uint32_t bit) {
    GhostValue x;
    x.bit = bit;
    if (!cvec(r, scale, base, x)) return false;
    u.f.push_back(x);
    return true;
}
void quat(BitReader& r, int n, GhostUpdate& u, uint32_t bit) {  // the sign of w, then x, y, z; w is rebuilt
    GhostValue q;
    q.bit = bit, q.count = 4, q.real = true;
    const bool neg = r.u(1) != 0;
    for (int i = 0; i < 3; ++i) q.v[i] = sfloat(r, n);
    const double w = std::sqrt(std::fmax(0.0, 1 - std::fmin(1.0, q.v[0] * q.v[0] + q.v[1] * q.v[1] + q.v[2] * q.v[2])));
    q.v[3] = neg ? -w : w;
    u.f.push_back(q);
}

}  // namespace

// A soldier's fields after its two angles, the same in an ordinary update and in the player's own state
// (BFSoldierNetworkable::setNetUpdate). Widths: the animation states are a range of the state machine's states
// (11 bits with retail bf1942's), the hit points a range 0 - the soldier's full hit points.
// shortcut: 30 hit points for every soldier (5 bits), retail bf1942's; a mod's other value would need its template.
// Checked 2026-12-31 on a recorded co-op battle (a community-patched Linux server, run locally): 62,894 soldier updates and 469 own
// states ended on their length, and the hit points fell under fire and stood at 0 for the dead.
static const int kAnimStateBits = 11, kHitPointBits = 5;
static void soldier_rest(BitReader& r, uint32_t m, GhostUpdate& u) {
    for (uint32_t bit : {0x20u, 0x40u})
        if (m & bit) whole(u, bit, r.u(kAnimStateBits));
    if (m & 0x1000) whole(u, 0x1000, r.u(16));  // two bytes: the low one the step aside, the high one forward, each -127 .. 127
    if (m & 0x80) whole(u, 0x80, r.u(kHitPointBits));
    if (m & 0x100) whole(u, 0x100, r.u(32));  // its low byte: the itemIndex of the weapon in hand
    if (m & 0x800) whole(u, 0x800, r.u(15));  // BFSoldier::setStateBits
    if (m & 0x2000) whole(u, 0x2000, r.u(1));
}

bool read_soldier(BitReader& r, const Base& base, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(14);
    whole(u, 0, r.u(1));
    if (m & 0x1 && !cvec(r, 0.001, base, u, 0x1)) return false;  // position
    if (m & 0x4) quat(r, 16, u, 0x4);                            // rotation
    if (m & 0x2 && !cvec(r, 0.001, base, u, 0x2)) return false;  // velocity
    for (uint32_t bit : {0x200u, 0x400u})
        if (m & bit && !cvec(r, 0.0001, base, u, bit)) return false;
    for (uint32_t bit : {0x8u, 0x10u})
        if (m & bit) real(u, bit, sfloat(r, 16));  // times limits from the template
    soldier_rest(r, m, u);
    return r.ok();
}

bool read_body(BitReader& r, const Base& base, int kit_bits, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(11);
    if (m & 0x2 && !cvec(r, 0.0005, base, u, 0x2)) return false;  // position
    if (m & 0x1) quat(r, 16, u, 0x1);
    static const struct {
        uint32_t bit;
        double scale;
    } kVec[] = {{0x4, 0.001}, {0x20, 0.0001}, {0x8, 0.001}, {0x40, 0.0001}, {0x100, 0.0001}, {0x200, 0.0001}};  // 0x4 velocity
    for (const auto& v : kVec)
        if (m & v.bit && !cvec(r, v.scale, base, u, v.bit)) return false;
    if (m & 0x80) whole(u, 0x80, r.u(1));
    if (m & 0x10) whole(u, 0x10, r.u(kit_bits));
    if (m & 0x400) whole(u, 0x400, r.u(2));
    return r.ok();
}

bool read_engine(BitReader& r, int gears, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(10);
    for (uint32_t bit : {0x1u, 0x2u, 0x4u})
        if (m & bit) whole(u, bit, r.u(1));
    if (m & 0x8) {
        if (gears < 0) return false;
        whole(u, 0x8, r.u(range_bits(0, gears)));
    }
    for (uint32_t bit : {0x10u, 0x20u, 0x40u})
        if (m & bit) real(u, bit, sfloat(r, 16));
    for (uint32_t bit : {0x80u, 0x100u, 0x200u})
        if (m & bit) real(u, bit, sfloat(r, 12) * 1.25);
    whole(u, 0, r.u(32));  // rises by one each update
    return r.ok();
}

bool read_bundle(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(7);
    for (int i = 0; i < 7; ++i)
        if (m >> i & 1) real(u, 1u << i, sfloat(r, 16));
    return r.ok();
}

bool read_firearm(BitReader& r, int mag_size, int magazines, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(2);
    if (m & 1) whole(u, 1, r.u(range_bits(0, mag_size + 1)));
    if (m & 2) whole(u, 2, r.u(range_bits(0, magazines + 1)));
    return r.ok();
}

bool read_spring(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    return r.u(1) == 0 && r.ok();  // set: two vectors of the "high" table, widths not known
}

bool read_control_point(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(2);
    if (m & 1) whole(u, 1, r.s(4));
    if (m & 2) whole(u, 2, r.u(1));
    return r.ok();
}

bool read_kit(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(4);
    if (m & 1) {
        GhostValue x;
        x.bit = 1, x.count = 3, x.real = true;
        for (int i = 0; i < 3; ++i) x.v[i] = r.f32();
        u.f.push_back(x);
    }
    if (m & 2) whole(u, 2, r.u(range_bits(0, 0x100)));
    if (m & 4) whole(u, 4, r.u(1));
    if (m & 8) whole(u, 8, r.u(range_bits(0, 8)));
    return r.ok();
}

bool read_projectile(BitReader& r, const Base& base, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(8);
    if (m & 0x2 && !cvec(r, 0.01, base, u, 0x2)) return false;  // position
    if (m & 0x1) quat(r, 12, u, 0x1);
    for (uint32_t bit : {0x4u, 0x8u})
        if (m & bit) whole(u, bit, r.u(1));
    if (m & 0x10 && !cvec(r, 0.01, base, u, 0x10)) return false;  // velocity
    if (m & 0x20) whole(u, 0x20, r.u(4));
    if (m & 0x40) whole(u, 0x40, r.u(8));
    if (m & 0x80) whole(u, 0x80, r.u(2));
    return r.ok();
}

bool read_player(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(24);
    const int byte = range_bits(0, 0xff);
    if (m & 0x2) whole(u, 0x2, r.u(range_bits(0, 0x7f)));  // team while choosing a spawn
    if (m & 0x4) whole(u, 0x4, r.u(1));
    for (uint32_t bit : {0x8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x200u, 0x400u})  // 0x8 deaths, 0x200 flag attacks, 0x400 teamkills
        if (m & bit) whole(u, bit, r.u(byte));
    if (m & 0x800) whole(u, 0x800, r.s(16));  // score
    for (uint32_t bit : {0x1000u, 0x4000u, 0x8000u})
        if (m & bit) whole(u, bit, r.u(1));
    if (m & 0x10000) whole(u, 0x10000, r.u(range_bits(0, 0x3ff)));  // probably ping
    if (m & 0x2000) whole(u, 0x2000, r.u(range_bits(0, 0x7f)));    // seconds to the respawn
    if (m & 0x40000) {
        GhostValue x;
        x.bit = 0x40000, x.count = 2;
        x.v[0] = r.u(range_bits(0, 0x12)), x.v[1] = r.u(1);
        u.f.push_back(x);
    }
    for (uint32_t bit : {0x80000u, 0x100000u, 0x200000u, 0x400000u, 0x800000u})  // 0x800000 kit
        if (m & bit) whole(u, bit, r.u(byte));
    whole(u, 0, r.u(1));
    return r.ok();
}

bool read_score_manager(BitReader& r, GhostUpdate& u) {
    u = GhostUpdate();
    const uint32_t m = u.mask = r.u(24);
    for (int i = 0; i < 22; ++i)  // 0-10 team 1, 11-21 team 2: +0 deaths, +6 flag attacks, +7 teamkills, +8 score, +9 tickets, +10 rounds won
        if (m >> i & 1) whole(u, static_cast<uint32_t>(i) + 1, r.s(18));
    for (int i = 22; i < 24; ++i)
        if (m >> i & 1) whole(u, static_cast<uint32_t>(i) + 1, r.s(3));
    return r.ok();
}

bool read_spawn_manager(BitReader& r, int groups, GhostUpdate& u) {
    u = GhostUpdate();
    if (groups < 1 || groups > 64) return false;
    uint64_t m = r.u(groups > 32 ? 32 : groups);
    if (groups > 32) m |= static_cast<uint64_t>(r.u(groups - 32)) << 32;
    u.mask = m;
    for (int i = 0; i < groups; ++i)
        if (m >> i & 1) {
            GhostValue x;
            x.bit = static_cast<uint32_t>(i) + 1, x.count = 4;
            x.v[0] = r.u(4), x.v[1] = r.u(1), x.v[2] = r.u(8), x.v[3] = r.u(8);
            u.f.push_back(x);
        }
    return r.ok();
}

int fit_spawn_groups(const uint8_t* d, size_t bytes, size_t at, size_t bits) {
    for (int n = 1; n <= 64; ++n) {
        BitReader r(d, bytes, at);
        GhostUpdate u;
        if (read_spawn_manager(r, n, u) && r.at() == at + bits) return n;
    }
    return 0;
}

bool read_parts(BitReader& r, const Base& base, const std::vector<Part>& parts, std::vector<GhostUpdate>& out) {
    out.clear();
    for (const Part& p : parts) {
        GhostUpdate u;
        bool good = false;
        switch (p.kind) {
            case Part::kBody: good = read_body(r, base, p.a, u); break;
            case Part::kEngine: good = read_engine(r, p.a, u); break;
            case Part::kSpring: good = read_spring(r, u); break;
            case Part::kBundle: good = read_bundle(r, u); break;
            case Part::kFirearm: good = read_firearm(r, p.a, p.b, u); break;
        }
        if (!good) return false;
        out.push_back(std::move(u));
    }
    return true;
}

const std::vector<Part>* known_parts(const char* name) {
    static const Part B7{Part::kBody, 7, 0}, B5{Part::kBody, 5, 0}, S{Part::kSpring, 0, 0}, R{Part::kBundle, 0, 0};
    static const std::vector<Part> t34 = {B7, {Part::kEngine, 5, 0}, S, S, S, S, R, R, {Part::kFirearm, 30, 1}, {Part::kFirearm, 400, 1}};
    static const std::vector<Part> hanomag = {B7, {Part::kEngine, 4, 0}, S, S, S, S, R};
    static const std::vector<Part> mg = {B5, R, R};
    static const std::vector<Part> seat = {R, R, {Part::kFirearm, 500, 1}};
    if (!std::strcmp(name, "t34-85")) return &t34;
    if (!std::strcmp(name, "hanomag")) return &hanomag;
    if (!std::strcmp(name, "stationary_mg")) return &mg;
    if (!std::strcmp(name, "vehicle_mg_seat")) return &seat;
    return nullptr;
}

bool read_control(BitReader& r, int32_t& frame, bool& flag, Base& base) {
    frame = r.s(32), flag = r.u(1) != 0;
    GhostValue x;
    if (!cvec(r, 1.0, base, x)) return false;
    for (int i = 0; i < 3; ++i) base.v[i] = x.v[i];
    return true;
}

bool read_control_soldier(BitReader& r, const Base& base, int& id, GhostUpdate& u) {
    u = GhostUpdate();
    id = static_cast<int>(r.u(16));
    r.u(1), r.u(3);  // whole or against a baseline, and which baseline: the fields are laid out the same
    const uint32_t m = u.mask = r.u(14);
    whole(u, 0, r.u(1));
    if (m & 0x1 && !cvec(r, 0.001, base, u, 0x1)) return false;
    if (m & 0x4) quat(r, 32, u, 0x4);
    if (m & 0x2 && !cvec(r, 0.001, base, u, 0x2)) return false;
    for (uint32_t bit : {0x200u, 0x400u})
        if (m & bit && !cvec(r, 0.0001, base, u, bit)) return false;
    for (uint32_t bit : {0x8u, 0x10u})
        if (m & bit) real(u, bit, sfloat(r, 16));
    soldier_rest(r, m, u);
    return r.ok();
}

}  // namespace obf::net
