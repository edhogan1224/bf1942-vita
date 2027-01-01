#include "physics.h"
#include "lock.h"
#include "tm.h"

#include <mutex>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <tuple>
#include <set>
#include <stdexcept>
#include <utility>

namespace obf {

using namespace JPH;

namespace {

constexpr float kStep = 1.0f / 30.0f;  // the original's rate
constexpr float kStill = 0.2f;  // m/s: an anchored ship bobs at 0.06-0.13 for ever, and what stands on it with it
constexpr float kSweep = 5.0f;  // m/s: 8 cm a step, less than any hull is thick
// kSoft: static objects that stop soldiers and not vehicles (the original's Obstacle objects, barbed wire: its tank path
// maps leave them open, its infantry maps do not). kSoldier: no body has it, the layer soldiers' movement asks with.
// kShip: a big ship's columns, which carry it and meet the terrain, static objects and vehicles; kDeck: the same ship as
// its own collision mesh, moved with it, which soldiers, shots and sight meet (see VehicleDef::deck). kInner: the
// bodies that stand for soldiers in the broad phase (shots hit them), which must not meet a ship's columns: inside its
// rooms they would push it away.
constexpr ObjectLayer kStatic = 0, kMoving = 1, kSoft = 2, kSoldier = 3, kShip = 4, kDeck = 5, kInner = 6;

struct BpLayers final : BroadPhaseLayerInterface {
    uint GetNumBroadPhaseLayers() const override { return 2; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return BroadPhaseLayer(static_cast<uint8>(l == kMoving || l == kShip || l == kDeck || l == kInner ? 1 : 0)); }
};
struct ObjVsBp final : ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return a == kMoving || a == kSoldier || a == kShip || a == kInner || b.GetValue() == 1; }
};
struct ObjPair final : ObjectLayerPairFilter {
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        if (a == kSoft || b == kSoft) return a == kSoldier || b == kSoldier;
        if (a == kDeck || b == kDeck) return (a == kDeck ? b : a) == kSoldier;
        if (a == kShip || b == kShip) {
            const ObjectLayer o = a == kShip ? b : a;
            return o == kStatic || o == kShip || o == kMoving;
        }
        return a == kMoving || b == kMoving || a == kSoldier || b == kSoldier || a == kInner || b == kInner;
    }
};
struct NotSoft final : ObjectLayerFilter {  // wheels roll through what vehicles pass; bullets and sight pass it too
    bool ShouldCollide(ObjectLayer l) const override { return l != kSoft && l != kShip; }
};
// Read once at start, not at first use: forces() runs on the frontend's worker threads, and two of them reaching a
// first-use value together stopped the Vita in the wait for it (Berlin, Bocage, Gazala, 2026-12-24).
const bool old_flight = std::getenv("OLD_FLIGHT") != nullptr;  // A/B: the earlier placeholder model
const bool old_sub = std::getenv("OLD_SUB") != nullptr;
// A/B: static meshes with the files' own winding, as they were until 2026-12-29. Jolt's moving bodies meet a triangle
// only from the side it is wound counter-clockwise for, and the game's files wind theirs clockwise seen from outside
// (measured: of 36 000 m2 of level faces with nothing over them in the base game's buildings, all). So vehicles went
// through walls, rubble and roofs from outside and were held from inside. Soldiers, wheels, shots and sight meet both sides.
const bool old_winding = std::getenv("OLD_WINDING") != nullptr;
struct NotShip final : ObjectLayerFilter {  // grenades: everything a soldier meets, a ship as its decks
    bool ShouldCollide(ObjectLayer l) const override { return l != kShip; }
};

void jolt_init() {
    static std::once_flag once;
    std::call_once(once, [] {  // process-wide, never torn down
        RegisterDefaultAllocator();
        Factory::sInstance = new Factory();
        RegisterTypes();
    });
}

void xform(const Mat4& m, float x, float y, float z, float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = m.m[i] * x + m.m[4 + i] * y + m.m[8 + i] * z + m.m[12 + i];
}

const ConObject* find(const Con& con, const std::string& name) {
    auto s = con.templates.find("objecttemplate");
    if (s == con.templates.end()) return nullptr;
    auto t = s->second.find(lower(name));
    return t == s->second.end() ? nullptr : &t->second;
}

float num(const std::vector<std::string>& a, size_t i = 0) {
    float v = i < a.size() ? static_cast<float>(std::atof(a[i].c_str())) : 0.0f;
    return std::isfinite(v) ? v : 0.0f;
}

struct Walker {
    const Con& con;
    VehicleDef& def;
    std::vector<std::string> owner;  // spring template of each wheel
    std::set<std::string> gear;      // running gear: a moving bundle holding springs, and everything below it
    int visits = 0;
    std::map<std::string, int> seen;  // visits by name: joint keys, counted as scene.cpp's build_object does
    bool seated = false;              // some SeatObject or EntryPoint (the coastal gun has only the latter): something to man

    static JointDef::Input input(const std::string& s) {
        std::string in = lower(s);
        return in == "c_pipitch" ? JointDef::Pitch : in == "c_piroll" ? JointDef::Roll : in == "c_piyaw" ? JointDef::Yaw
             : in == "c_pithrottle" ? JointDef::Throttle : in == "c_pimouselookx" ? JointDef::LookX
             : in == "c_pimouselooky" ? JointDef::LookY
             // As numbers (the stationary guns: setInputToYaw 4, setInputToPitch 5), in the order of the names
             // c_PIYaw 0, c_PIPitch 1, c_PIRoll 2, c_PIThrottle 3, c_PIMouseLookX 4, c_PIMouseLookY 5 (order assumed).
             : in == "0" ? JointDef::Yaw : in == "1" ? JointDef::Pitch : in == "2" ? JointDef::Roll : in == "3" ? JointDef::Throttle
             : in == "4" ? JointDef::LookX : in == "5" ? JointDef::LookY : JointDef::None;
    }

    void wing(const ConObject& t, const Mat4& world) {
        WingDef w;
        float off[3] = {}, mn[3] = {}, mx[3] = {}, speed[3] = {}, acc[3] = {};
        for (auto& [k, a] : t.props) {
            if (a.empty()) continue;
            if (k == "setwinglift") w.lift = w.wing_lift = num(a);
            else if (k == "setflaplift") w.flap = w.flap_lift = num(a);
            else if (k == "setregulatetolift") w.regulate = num(a), w.regulated = true;
            else if (k == "setpitchoffset") w.pitch_offset = num(a);
            else if (k == "setwingtoregulatorratio") w.to_regulator = num(a);
            else if (k == "setautomaticreset") w.reset = num(a) != 0;
            else if (k == "rememberexcessinput") w.excess = num(a) != 0;
            else if (k == "setpositionoffset") parse_vec3(a[0], off);
            else if (k == "setminrotation") parse_vec3(a[0], mn);
            else if (k == "setmaxrotation") parse_vec3(a[0], mx);
            else if (k == "setmaxspeed") parse_vec3(a[0], speed);
            else if (k == "setacceleration") parse_vec3(a[0], acc);
            else if (k == "setinputtopitch") {
                std::string in = lower(a[0]);
                w.input = in == "c_pipitch" ? 1 : in == "c_piroll" ? 2 : in == "c_piyaw" ? 3 : 0;
            }
        }
        float range = std::max(std::fabs(mn[1]), std::fabs(mx[1]));
        if (range > 0 && speed[1] > 0) w.rate = speed[1] / range;
        if (acc[1] < 0) w.sign = -1;
        w.range = range;
        bool has_speed = false, has_acc = false;  // the original's defaults otherwise: 1 deg/s, 0.1
        for (auto& [k, a] : t.props) has_speed = has_speed || k == "setmaxspeed", has_acc = has_acc || k == "setacceleration";
        w.mn = mn[1], w.mx = mx[1], w.speed = has_speed ? speed[1] : 1.0f, w.acc = has_acc ? acc[1] : 0.1f;
        for (int i = 0; i < 3; ++i) {  // rest axes, vehicle space
            const float* c[3] = {world.m, world.m + 4, world.m + 8};
            float* o[3] = {w.ax, w.ay, w.az};
            for (int r = 0; r < 3; ++r) {
                const float l = std::sqrt(c[r][0] * c[r][0] + c[r][1] * c[r][1] + c[r][2] * c[r][2]);
                if (l > 1e-6f && std::isfinite(l)) o[r][i] = c[r][i] / l;
            }
        }
        xform(world, 0, 0, 0, w.pos);
        for (int i = 0; i < 3; ++i) w.pos[i] += off[i];  // offset in vehicle axes: main wings use it to act at the centre
        // Normal without its forward part: sweep + dihedral tilt it ~0.5 deg back, which would act as built-in incidence
        // (excess lift ahead of the centre: a hands-off Mustang loops slowly).
        float n[3] = {world.m[4], world.m[5], 0.0f}, l = std::sqrt(n[0] * n[0] + n[1] * n[1]);
        if (std::isfinite(l) && l > 1e-6f)
            for (int i = 0; i < 3; ++i) w.normal[i] = n[i] / l;
        def.wings.push_back(w);
    }

    void walk(const std::string& name, const Mat4& world, int depth, WheelDef ctx, bool in_gear = false, bool prop = false, int seat = 0) {
        const ConObject* t = find(con, name);
        if (!t || depth > 16 || ++visits > 10000) return;
        std::string type = lower(t->type);
        // Crew positions: the root PlayerControlObject is seat 0; each one nested in it starts a seat (gunners, passengers).
        if (type == "playercontrolobject") {
            SeatDef sd;
            sd.name = lower(name);
            if (depth == 0 || def.seats.empty()) seat = 0, def.seats.assign(1, sd);
            else seat = static_cast<int>(def.seats.size()), def.seats.push_back(sd);
        }
        if (type == "entrypoint") seated = true;
        if (type == "playercontrolobject")
            for (auto& [k, a] : t->props)
                if (k == "setsoldierexitlocation" && !a.empty()) parse_vec3(a[0], def.seats[static_cast<size_t>(seat)].exit);
        if (type == "seatobject" && static_cast<size_t>(seat) < def.seats.size()) {
            seated = true;
            SeatDef& sd = def.seats[static_cast<size_t>(seat)];
            xform(world, 0, 0, 0, sd.pos);
            sd.at = world;
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                std::string v = lower(a[0]);
                if (k == "seatflags" && v == "c_seatshowfullbodysoldier") sd.show = 1;
                else if (k == "seatflags" && (v == "c_seatshowhalfbodysoldier" || v == "c_seathalfbodysoldier")) sd.show = 2;
                else if (k == "seatflags" && v == "c_seatshowstandingsoldier") sd.show = 3;
                else if (k == "seatanimationlowerbody") sd.lower = v;
                else if (k == "seatanimationupperbody") sd.upper = v;
            }
        }
        if (type == "firearms" && static_cast<size_t>(seat) < def.seats.size()) {
            SeatDef& sd = def.seats[static_cast<size_t>(seat)];
            WeaponDef wd = weapon_def(con, name);
            if (wd.alt && sd.alt.name.empty()) sd.alt = wd;
            else if (!wd.alt && sd.weapon.name.empty()) sd.weapon = wd;
        }
        std::pair<std::string, int> key{lower(name), seen[lower(name)]++};
        if (prop) def.joints[key].propeller = true;
        if (type == "spring") def.joints[key].wheel = static_cast<int>(def.wheels.size());
        if (type == "wing") def.joints[key].wing = static_cast<int>(def.wings.size());
        if (type == "rotationalbundle") {
            JointDef j;
            float acc[3] = {};
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                if (k == "setinputtoyaw") j.input[0] = input(a[0]);
                else if (k == "setinputtopitch") j.input[1] = input(a[0]);
                else if (k == "setinputtoroll") j.input[2] = input(a[0]);
                else if (k == "setminrotation") parse_vec3(a[0], j.mn);
                else if (k == "setmaxrotation") parse_vec3(a[0], j.mx);
                else if (k == "setmaxspeed") parse_vec3(a[0], j.speed);
                else if (k == "setacceleration") parse_vec3(a[0], acc);
                else if (k == "setautomaticreset") j.reset = num(a) != 0;
            }
            for (int i = 0; i < 3; ++i) j.sign[i] = acc[i] < 0 ? -1.0f : 1.0f;
            j.seat = seat;
            if (j.input[0] || j.input[1] || j.input[2]) def.joints[key] = j;
        }
        bool yaw_input = false;
        float yaw_sign = 1;
        // Engine kinds: c_ETCar / c_ETTank drive wheels; c_ETPlane / c_ETShip push the hull (propellers). Amphibians
        // (Elco, LVT, Schwimmwagen) carry both kinds.
        std::string etype;
        for (auto& [k, a] : t->props)
            if (type == "engine" && k == "setenginetype" && !a.empty()) etype = lower(a[0]);
        bool propeller = etype == "c_etplane" || etype == "c_etship";
        if (etype == "c_etplane") def.plane = true;
        if (etype == "c_etship") def.ship = true;
        if (type == "engine" && !propeller) ctx.driven = true;  // aircraft wheels roll freely
        if (propeller) {  // multi-engine aircraft and ships: thrust adds up
            float tq = 0;
            for (auto& [k, a] : t->props)
                if (!a.empty() && k == "settorque") tq = num(a);
            // shortcut: thrust = sum of setTorque / 4 m/s^2, differential ignored. Single-engine fighters say 15 x 5,
            // twins 2 x 7.5 x 2.1, the B-17 4 x 2.6 x 1.9: summed torque matches the fighters' (B-17 a bit lower), the product does not.
            def.thrust += tq / 4.0f;
        }
        if (etype == "c_etplane") {  // the original's engine (flight_spec.md 5.2): defaults where the template is silent
            PlaneEngineDef e;
            float mn[3] = {}, mx[3] = {}, sp[3] = {1, 1, 1}, ac[3] = {0.1f, 0.1f, 0.1f};
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                if (k == "settorque") e.torque = num(a);
                else if (k == "setdifferential") e.differential = num(a);
                else if (k == "setnopropellereffectatspeed") e.no_prop = num(a);
                else if (k == "setminrotation") parse_vec3(a[0], mn);
                else if (k == "setmaxrotation") parse_vec3(a[0], mx);
                else if (k == "setmaxspeed") parse_vec3(a[0], sp);
                else if (k == "setacceleration") parse_vec3(a[0], ac);
                else if (k == "setautomaticreset") e.reset = num(a) != 0;
            }
            e.mn = mn[2], e.mx = mx[2], e.speed = sp[2], e.acc = ac[2];
            xform(world, 0, 0, 0, e.pos);
            const float l = std::sqrt(world.m[8] * world.m[8] + world.m[9] * world.m[9] + world.m[10] * world.m[10]);
            if (l > 1e-6f && std::isfinite(l))
                for (int i = 0; i < 3; ++i) e.fwd[i] = world.m[8 + i] / l;
            def.plane_engines.push_back(e);
        }
        if (type == "wing") wing(*t, world);
        if (type == "firearms" && def.weapon.name.empty()) {
            if (WeaponDef wd = weapon_def(con, name); !wd.alt) def.weapon = wd;
        }
        if (type == "floatingbundle") {
            FloatDef f;
            xform(world, 0, 0, 0, f.pos);
            for (auto& [k, a] : t->props)
                if (!a.empty() && k == "sethullheight") f.height = num(a);
                else if (!a.empty() && k == "setfloatmaxlift") f.lift = num(a);
                else if (!a.empty() && k == "setfloatminlift") f.min_lift = num(a);
            bool by_pitch = false;
            float mx[3] = {}, sp[3] = {};
            for (auto& [k, a] : t->props)
                if (a.empty()) continue;
                else if (k == "setinputtopitch") by_pitch = lower(a[0]) == "c_pipitch";
                else if (k == "setmaxrotation") parse_vec3(a[0], mx);
                else if (k == "setmaxspeed") parse_vec3(a[0], sp);
            if (by_pitch && mx[1] > 0 && sp[1] > 0) f.dive_max = mx[1], f.dive_speed = sp[1];
            if (f.height > 0) def.floats.push_back(f);
        }
        float max_yaw = 0, rate = 0;
        for (auto& [k, a] : t->props) {
            if (a.empty()) continue;
            if (depth == 0 && k == "mass") def.mass = num(a);
            if (depth == 0 && k == "drag") def.drag = num(a);
            if (depth == 0 && k == "inertiamodifier") parse_vec3(a[0], def.inertia_mod);
            if (depth == 0 && k == "setsoldierexitlocation") parse_vec3(a[0], def.exit);
            if (depth == 0 && k == "hitpoints") def.hitpoints = num(a);
            if (depth == 0 && k == "speedmod") def.speed_mod = num(a);
            if (depth == 0 && k == "anglemod") def.angle_mod = num(a);
            if (depth == 0 && k == "submarinedata" && a.size() >= 7)
                for (size_t i = 0; i < 7; ++i) def.sub_data[i] = static_cast<float>(std::atof(a[i].c_str()));
            if (depth == 0 && k == "damagemod") def.damage_mod = num(a);
            if (depth == 0 && k == "explosionforcemod") def.blast_force_mod = num(a);
            if (depth == 0 && k == "explosionforcemax") def.blast_force_max = num(a);
            if (depth == 0 && k == "material") def.material = std::atoi(a[0].c_str());
            if (type == "engine" && !propeller && k == "settorque") def.torque = num(a);
            if (type == "engine" && !propeller && k == "setdifferential") def.differential = num(a);
            if (type == "engine" && !propeller && k == "setnumberofgears") def.gears = std::clamp(std::atoi(a[0].c_str()), 1, 5);
            if (type == "engine" && !propeller && k == "setgearup") def.gear_up = num(a);
            if (type == "engine" && !propeller && k == "setgeardown") def.gear_down = num(a);
            if ((type == "rotationalbundle" || type == "engine") && k == "setinputtoyaw" && lower(a[0]) == "c_piyaw") yaw_input = true;
            if (type == "engine" && k == "setenginetype" && lower(a[0]) == "c_ettank") def.tracked = true;
            if (k == "setmaxrotation" || k == "setmaxspeed") {
                float v[3];
                parse_vec3(a[0], v);
                (k == "setmaxrotation" ? max_yaw : rate) = std::fabs(v[0]);
            }
            if (k == "setacceleration") {  // its sign is the bundle's direction (RotationalBundle::calculateAndClipAngle): tail wheels say -
                float v[3];
                parse_vec3(a[0], v);
                yaw_sign = v[0] < 0 ? -1.0f : 1.0f;
            }
            if (type == "spring" && k == "setstrength") ctx.strength = num(a);
            if (type == "spring" && k == "setdamping") ctx.damping = num(a);
        }
        if (yaw_input && type == "engine") def.turn_rate = max_yaw > 0 ? rate / max_yaw : 4;
        else if (yaw_input) ctx.steer_deg = max_yaw * yaw_sign, ctx.steer_rate = rate;
        if (type == "spring") {
            WheelDef w = ctx;
            xform(world, 0, 0, 0, w.pos);
            owner.push_back(lower(name));
            def.wheels.push_back(w);
        }
        struct Child {
            std::string name;
            float pos[3] = {}, rot[3] = {};
        };
        std::vector<Child> children;
        for (auto& [k, a] : t->props) {
            if (a.empty()) continue;
            if (k == "addtemplate") children.push_back({a[0]});
            else if (k == "setposition" && !children.empty()) parse_vec3(a[0], children.back().pos);
            else if (k == "setrotation" && !children.empty()) parse_vec3(a[0], children.back().rot);
        }
        if (type == "lodobject" && children.size() > 1) children.resize(1);  // as scene.cpp: first detail level
        for (auto& c : children) {
            const ConObject* ct = find(con, c.name);
            // Only moving bundles (tracks, wheel hubs, engine); aircraft hang gear springs off the main body.
            if (ct && lower(ct->type) == "spring" && (type == "animatedbundle" || type == "rotationalbundle" || type == "engine")) in_gear = true;
        }
        if (in_gear) gear.insert(lower(name));
        for (auto& c : children) {
            const ConObject* ct = find(con, c.name);
            std::string ctype = ct ? lower(ct->type) : "";
            // Propellers: the meshes hanging straight off an aircraft engine (gear legs are LandingGear, not these).
            bool child_prop = etype == "c_etplane" && (ctype == "lodobject" || ctype == "simpleobject");
            walk(c.name, world * translate(c.pos[0], c.pos[1], c.pos[2]) * rotation_ypr(c.rot[0], c.rot[1], c.rot[2]), depth + 1, ctx,
                 in_gear, child_prop, seat);
        }
    }
};

// A big concave part (a carrier: deck, island and mast in one mesh) as 8 m columns, each a convex hull of the
// triangles' surface sampled every metre, overlapping its neighbours by 1 m so there are no gaps. Deck columns stay
// flat at deck height; one hull would cover the deck with the island's top.
void columns(const std::vector<CollisionMesh>& meshes, const Mat4& world, VehicleDef& def) {
    const float cell = 8, margin = 1, step = 1;
    std::map<std::pair<int, int>, std::vector<float>> cols;
    auto add = [&](const float* q) {  // into its column and the neighbours within the margin
        int x0 = static_cast<int>(std::floor((q[0] - margin) / cell)), x1 = static_cast<int>(std::floor((q[0] + margin) / cell));
        int z0 = static_cast<int>(std::floor((q[2] - margin) / cell)), z1 = static_cast<int>(std::floor((q[2] + margin) / cell));
        for (int cx = x0; cx <= x1; ++cx)
            for (int cz = z0; cz <= z1; ++cz) cols[{cx, cz}].insert(cols[{cx, cz}].end(), q, q + 3);
    };
    for (const CollisionMesh& c : meshes) {
        size_t nv = c.vertices.size() / 3;
        for (size_t f = 0; f + 2 < c.faces.size(); f += 3) {
            if (c.faces[f] >= nv || c.faces[f + 1] >= nv || c.faces[f + 2] >= nv) continue;
            float t[3][3];
            for (int k = 0; k < 3; ++k) {
                const float* v = &c.vertices[static_cast<size_t>(c.faces[f + static_cast<size_t>(k)]) * 3];
                xform(world, v[0], v[1], v[2], t[k]);
            }
            float e = 0;
            for (int k = 0; k < 3; ++k)
                e = std::max(e, std::hypot(t[k][0] - t[(k + 1) % 3][0], t[k][1] - t[(k + 1) % 3][1], t[k][2] - t[(k + 1) % 3][2]));
            if (!std::isfinite(e)) continue;
            int n = std::clamp(static_cast<int>(std::ceil(e / step)), 1, 200);
            for (int i = 0; i <= n; ++i)
                for (int j = 0; i + j <= n; ++j) {
                    float a = static_cast<float>(i) / static_cast<float>(n), b = static_cast<float>(j) / static_cast<float>(n), q[3];
                    for (int k = 0; k < 3; ++k) q[k] = t[0][k] + a * (t[1][k] - t[0][k]) + b * (t[2][k] - t[0][k]);
                    add(q);
                }
        }
    }
    for (auto& [key, pts] : cols)
        if (pts.size() >= 12) def.hull.insert(def.hull.end(), pts.begin(), pts.end()), def.hull_split.push_back(def.hull.size());
}

}  // namespace

WeaponDef weapon_def(const Con& con, const std::string& name) {
    WeaponDef wd;
    const ConObject* t = find(con, name);
    if (!t) return wd;
    std::string proj;
    bool muzzle_next = false;  // the last addTemplate was the muzzle effect: its setPosition follows
    for (auto& [k, a] : t->props) {
        if (a.empty()) continue;
        if (k == "projectiletemplate") proj = a[0];
        else if (k == "velocity") wd.velocity = num(a);
        else if (k == "roundoffire" && num(a) > 0) wd.interval = 1.0f / std::min(num(a), 50.0f);  // rounds per second
        else if (k == "magsize") wd.mag_size = std::max(0, std::atoi(a[0].c_str()));
        else if (k == "numofmag") wd.mags = std::max(0, std::atoi(a[0].c_str()));
        else if (k == "reloadtime") wd.reload = std::clamp(num(a), 0.0f, 30.0f);
        else if (k == "allowreloadonemptycliponly") wd.empty_only = std::atoi(a[0].c_str()) != 0;
        else if (k == "ejectcliptime") wd.eject = std::clamp(num(a), 0.0f, 5.0f);
        else if (k == "fireonce") wd.fire_once = std::atoi(a[0].c_str()) != 0;
        else if (k == "changeweaponwhennoammo") wd.change_empty = std::atoi(a[0].c_str()) != 0;
        else if (k == "cantselectwhennoammo") wd.no_select_empty = std::atoi(a[0].c_str()) != 0;
        else if (k == "ammotype") wd.ammo_type = std::atoi(a[0].c_str());
        else if (k == "magtype") wd.heals = std::atoi(a[0].c_str()) == 1;
        else if (k == "aitemplate") wd.ai = lower(a[0]);
        else if (k == "setinputfire") wd.alt = lower(a[0]) == "c_pialtfire";
        else if (k == "firedelay") wd.fire_delay = std::clamp(num(a), 0.0f, 5.0f);
        else if (k == "hideduringfiretime") wd.hide = num(a);
        else if (k == "velocitydependentonheat") wd.charged = std::atoi(a[0].c_str()) != 0;
        else if (k == "heataddwhenfire") wd.heat_add = num(a);
        else if (k == "rotationalspeed") wd.spin = num(a);
        else if (k == "settracertemplate" && a.size() > 1) {  // <template> CRD_NONE/<every so many rounds>/0/0
            const size_t s = a[1].find('/');
            if (s != std::string::npos) wd.tracer = std::max(1, std::atoi(a[1].c_str() + s + 1));
        }
        else if (k == "setfiredev") for (size_t i = 0; i < 3; ++i) wd.fire_dev[i] = num(a, i);
        else if (k == "setmindev") wd.min_dev = num(a);
        else if (k == "setdevmod") for (size_t i = 0; i < 3; ++i) wd.dev_mod[i] = num(a, i) > 0 ? num(a, i) : 1.0f;
        else if (k == "setspeeddev") for (size_t i = 0; i < 4; ++i) wd.speed_dev[i] = num(a, i);
        else if (k == "setturndev") for (size_t i = 0; i < 4; ++i) wd.turn_dev[i] = num(a, i);
        else if (k == "setmiscdev") for (size_t i = 0; i < 3; ++i) wd.misc_dev[i] = num(a, i);
        else if (k == "addtemplate") {  // its EffectBundle child: the muzzle flash (e_MuzzGun)
            muzzle_next = false;
            if (const ConObject* c = find(con, a[0]); wd.muzzle.empty() && c && lower(c->type) == "effectbundle" && lower(a[0]).find("muzz") != std::string::npos)
                wd.muzzle = lower(a[0]), muzzle_next = true;
        } else if (k == "setposition" && muzzle_next) parse_vec3(a[0], wd.muzzle_pos);
    }
    if (wd.heals) return wd.name = lower(name), wd;  // a medic pack: no projectile
    const ConObject* p = proj.empty() ? nullptr : find(con, proj);
    if (!p || !(wd.velocity > 0 || (wd.alt && wd.velocity == 0))) return WeaponDef{};  // bombs fall from rest
    wd.name = lower(name);
    wd.projectile = lower(proj);
    bool die_after = true, collision_effect = true;
    for (auto& [k, a] : p->props) {
        if (a.empty()) continue;
        if (k == "material") wd.material = std::atoi(a[0].c_str());
        else if (k == "material2") wd.material2 = std::atoi(a[0].c_str());
        else if (k == "radius") wd.radius = std::clamp(num(a), 0.0f, 100.0f);
        else if (k == "dieaftercoll") die_after = std::atoi(a[0].c_str()) != 0;
        else if (k == "forceonexplosion") wd.blast_force = num(a);
        else if (k == "ymodonexplosion") wd.blast_ymod = num(a);
        else if (k == "hascollisioneffect") collision_effect = std::atoi(a[0].c_str()) != 0;
        else if (k == "explodenearenemydistance") wd.near = std::clamp(num(a), 0.0f, 100.0f);
        else if (k == "gravitymodifier") wd.gravity = num(a);
        else if (k == "invisible") wd.unseen = std::atoi(a[0].c_str()) != 0;
        else if (k == "geometry") wd.shape = lower(a[0]);
        else if (k == "addtemplate" && wd.trail.empty() && lower(a[0]).rfind("e_", 0) == 0) wd.trail = lower(a[0]);
        else if (k == "endeffecttemplate") wd.end_effect = lower(a[0]);
        else if (k == "timetolive") {  // CRD_NONE/<seconds>/...
            auto s = a[0].find('/');
            if (s != std::string::npos) wd.ttl = std::clamp(static_cast<float>(std::atof(a[0].c_str() + s + 1)), 0.02f, 360.0f);
        }
    }
    // Grenades, mines and packs (no collision effect) bounce and rest until their fuse; bombs (dieAfterColl 0 too) burst on contact.
    wd.bounce = !die_after && !collision_effect;
    return wd;
}

VehicleDef vehicle_def(const Con& con, const Vfs& vfs, const std::string& name) {
    VehicleDef def;
    Walker w{con, def, {}, {}, 0, {}};
    w.walk(name, Mat4::identity(), 0, WheelDef{});
    std::map<std::string, int> skipped;
    std::map<std::string, SmMesh> cache;
    std::vector<float> boxes;
    float belly = 1e9f;
    bool big = false;  // some part became columns
    for (const DrawItem& item : build_object(con, vfs, name, Mat4::identity(), skipped)) {
        if (item.mesh.size() < 3 || item.mesh.compare(item.mesh.size() - 3, 3, ".sm") != 0) continue;
        auto it = cache.find(item.mesh);
        if (it == cache.end()) it = cache.emplace(item.mesh, sm_parse(vfs.read(item.mesh))).first;
        const SmMesh& m = it->second;
        if (const ConObject* lt = find(con, item.owner)) {  // a ladder part: its box
            bool ladder = false;
            for (auto& [k, a] : lt->props) ladder = ladder || (k == "addtocollisiongroup" && !a.empty() && lower(a[0]) == "c_cgladders");
            const std::vector<float>* pts = !m.collision.empty() ? &m.collision.back().vertices : nullptr;
            if (ladder && pts && pts->size() >= 3) {
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, p[3];
                for (size_t v = 0; v + 2 < pts->size(); v += 3) {
                    xform(item.world, (*pts)[v], (*pts)[v + 1], (*pts)[v + 2], p);
                    for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
                }
                if (std::isfinite(lo[0]) && hi[1] - lo[1] > 0.5f) def.ladders.insert(def.ladders.end(), {lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]});
            }
        }
        // Armour: the last collision block (meshes with two carry the per-face armour materials in the second; unverified),
        // every part including wheels and tracks. shortcut: drawn at rest; turrets turning do not move their armour.
        if (!m.collision.empty()) {
            const CollisionMesh& cm = m.collision.back();
            size_t nv = cm.vertices.size() / 3;
            for (size_t f = 0; f + 2 < cm.faces.size(); f += 3) {
                if (cm.faces[f] >= nv || cm.faces[f + 1] >= nv || cm.faces[f + 2] >= nv) continue;
                float tri[9];
                for (int k = 0; k < 3; ++k) {
                    const float* v = &cm.vertices[static_cast<size_t>(cm.faces[f + static_cast<size_t>(k)]) * 3];
                    xform(item.world, v[0], v[1], v[2], tri + 3 * k);
                }
                def.armor.insert(def.armor.end(), tri, tri + 9);
                def.armor_material.push_back(f / 3 < cm.material.size() ? cm.material[f / 3] : def.material);
            }
        }
        if (std::find(w.owner.begin(), w.owner.end(), item.owner) != w.owner.end()) {  // wheel radius from mesh height
            float r = (m.bbox[4] - m.bbox[1]) / 2;
            if (!m.collision.empty() && !m.collision[0].vertices.empty()) {  // its first block: the points that touch the ground
                float low = 0;
                for (size_t k = 1; k < m.collision[0].vertices.size(); k += 3) low = std::min(low, m.collision[0].vertices[k]);
                if (low < -0.05f) r = -low;
            }
            if (std::isfinite(r) && r > 0.05f && r < 5)
                for (size_t i = 0; i < def.wheels.size(); ++i)
                    if (w.owner[i] == item.owner) def.wheels[i].radius = r;
            continue;
        }
        // Tracks and rollers are drawn but not part of the hull: the springs carry the vehicle.
        // (Tank track meshes reach the wheel bottoms; in the hull they scrape the ground.)
        if (w.gear.count(item.owner)) continue;
        float p[3];
        size_t before = def.hull.size();
        // Two blocks: the first is the shape that moves over the ground, with a higher belly than the detailed one shots
        // meet (Sherman -0.52 and -0.84 m; the settled tracks are at -0.91).
        if (m.collision.size() > 1 && m.collision[0].vertices.size() >= 12)
            for (size_t v = 0; v + 2 < m.collision[0].vertices.size(); v += 3) {
                xform(item.world, m.collision[0].vertices[v], m.collision[0].vertices[v + 1], m.collision[0].vertices[v + 2], p);
                if (std::isfinite(p[1])) belly = std::min(belly, p[1]);
            }
        for (auto& c : m.collision)
            for (size_t v = 0; v + 2 < c.vertices.size(); v += 3) {
                xform(item.world, c.vertices[v], c.vertices[v + 1], c.vertices[v + 2], p);
                if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) def.hull.insert(def.hull.end(), p, p + 3);
            }
        if (def.hull.size() > before) {
            float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
            for (size_t i = before; i < def.hull.size(); i += 3)
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], def.hull[i + 2 * k]), hi[k] = std::max(hi[k], def.hull[i + 2 * k]);
            if (std::max(hi[0] - lo[0], hi[1] - lo[1]) > 20) {  // big part: columns instead of one convex hull
                def.hull.resize(before);
                columns(m.collision, item.world, def);
                big = true;
            } else {
                def.hull_split.push_back(def.hull.size());
            }
        }
        for (int i = 0; i < 8; ++i) {  // fallback if no part has a collision block (cockpits, guns often have none)
            xform(item.world, m.bbox[i & 1 ? 3 : 0], m.bbox[i & 2 ? 4 : 1], m.bbox[i & 4 ? 5 : 2], p);
            boxes.insert(boxes.end(), p, p + 3);
        }
    }
    if (boxes.size() >= 3) {  // the parts' box at rest: the original takes its geometry's (flight_spec.md 2.4; ours: all parts)
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i + 2 < boxes.size(); i += 3)
            for (int k = 0; k < 3; ++k)
                if (std::isfinite(boxes[i + static_cast<size_t>(k)])) lo[k] = std::min(lo[k], boxes[i + static_cast<size_t>(k)]), hi[k] = std::max(hi[k], boxes[i + static_cast<size_t>(k)]);
        for (int k = 0; k < 3; ++k)
            if (hi[k] > lo[k]) def.box[k] = hi[k] - lo[k];
    }
    // An aircraft stands on its wheels: hull points under the plane through its three wheels' undersides are lifted onto
    // it. (The SBD's, Spitfire's and Val's collision reaches 0.1 to 0.2 m under the small tail wheel: the tail dragged on
    // the ground, the wheel never touched and so never steered. shortcut: whether the original's springs reach farther
    // down than their model position, which would do the same, is unread.)
    if (static const bool keep = std::getenv("HULL_UNDER_WHEELS") != nullptr; def.plane && !keep) {
        std::vector<Vec3> under;
        for (const WheelDef& w : def.wheels)
            if (w.strength > 0) under.push_back(Vec3(w.pos[0], w.pos[1] - w.radius, w.pos[2]));
        if (under.size() == 3) {
            Vec3 n = (under[1] - under[0]).Cross(under[2] - under[0]);
            if (n.GetY() < 0) n = -n;
            if (n.Length() > 1e-4f && n.Normalized().GetY() > 0.5f) {
                n = n.Normalized();
                for (size_t i = 0; i + 2 < def.hull.size(); i += 3) {
                    const Vec3 p(def.hull[i], def.hull[i + 1], def.hull[i + 2]);
                    const float h = n.Dot(p - under[0]) - 0.05f;
                    if (h < 0) def.hull[i] -= n.GetX() * h, def.hull[i + 1] -= n.GetY() * h, def.hull[i + 2] -= n.GetZ() * h;
                }
            }
        }
    }
    if (def.hull.empty()) {
        def.hull_split.clear();
        for (size_t i = 0; i + 2 < boxes.size(); i += 3)
            if (std::isfinite(boxes[i]) && std::isfinite(boxes[i + 1]) && std::isfinite(boxes[i + 2])) def.hull.insert(def.hull.end(), &boxes[i], &boxes[i] + 3);
    }
    if (belly < 1e8f && def.torque > 0 && !def.plane && !def.ship)
        for (size_t i = 1; i < def.hull.size(); i += 3) def.hull[i] = std::max(def.hull[i], belly);
    if (def.hull.size() < 12) throw std::runtime_error("vehicle " + name + ": no hull geometry");
    // A ship's columns fill its decks and rooms to the keel (Coral Sea's carriers have no engine: big, not aircraft, is enough): soldiers spawned inside (Iwo Jima's troop ship) were pushed
    // out into the sea. Its parts' collision blocks, as the armour has them, are what everything but the water meets.
    static const bool deck_env = !std::getenv("SHIP_DECK") || std::atoi(std::getenv("SHIP_DECK")) != 0;  // SHIP_DECK=0: solid columns, for measuring
    if (deck_env && !def.plane && big) def.deck = def.armor, def.deck_material = def.armor_material;
    if (!(def.mass > 0)) def.mass = 1000;
    def.fixed = def.wheels.empty() && def.wings.empty() && def.floats.empty() && w.seated;
    return def;
}

struct Physics::Impl {
    std::map<const VehicleDef*, RefConst<Shape>> hull_shapes;  // see add_vehicle
    BpLayers bp;
    ObjVsBp ovb;
    ObjPair pair;
#ifdef __vita__
    // Vita port: sized for 381 MiB of RAM; a step that needs more takes it from the heap (slower, not fatal).
    static constexpr uint kMaxBodies = 8192, kMaxPairs = 8192, kMaxContacts = 4096;
    TempAllocatorImplWithMallocFallback temp{8 * 1024 * 1024};
#else
    static constexpr uint kMaxBodies = 65536, kMaxPairs = 65536, kMaxContacts = 16384;
    TempAllocatorImpl temp{32 * 1024 * 1024};
#endif
    struct Lane {  // working memory of one soldier at a time; as many as threads step them
        std::atomic_flag busy = ATOMIC_FLAG_INIT;
        TempAllocatorImplWithMallocFallback temp{256 * 1024};
    };
    std::array<Lane, 4> lanes;
    // Without Physics::jobs: on the caller's thread.
    JobSystemSingleThreaded jobs{cMaxPhysicsJobs};
    PhysicsSystem sys;
    std::map<std::string, RefConst<Shape>> meshes;
    struct Vehicle {
        VehicleDef def;
        BodyID id;
        BodyID deck;  // invalid unless the ship has a deck mesh (kDeck), kept where the hull is
        float throttle = 0, steer = 0, pitch = 0, roll = 0, prop_angle = 0;
        float dive = 0;  // a submarine's dive control (FloatDef::dive_max)
        std::vector<std::array<float, 2>> looks;  // per seat: c_PIMouseLookX / Y
        std::vector<float> wheel_steer, deflection;  // deflection: aircraft, the wing's bundle angle in degrees
        std::vector<float> wing_rate, wing_excess, wing_reg;  // aircraft: bundle rate, excess input, regulator output (next pitch input)
        struct Prop { float angle = 0, rate = 0, rpm = 0, fb = 0; };
        std::vector<Prop> props;  // aircraft engines
        std::vector<float> wheel_spin, wheel_offset;  // degrees; metres along the spring from the model position
        std::map<std::pair<std::string, int>, int> joint_index;  // into the next two
        std::vector<JointDef> joints;
        std::vector<std::array<float, 3>> angle;  // generic joints, degrees
        int still = 0;  // steps at rest, untouched
        bool parked = false, sweep = false, gone = false;
        bool wet = false;  // centre of mass under the water level (water impacts on entering)
        float rpm = 0, load = 0, gas = 0, turn = 0;  // engine: share of full revs, what the wheels ask of it; pedal and track steering as they follow the input
        int gear = 1;
        std::vector<char> holds;  // per wheel: gripping, not sliding
        Vec3 size = Vec3::sReplicate(2);  // its box, for drag
        bool on_wheels = false;  // some wheel touched the ground in the last step
        int off_wheels = 1000;   // steps since one did
        int pass = -1;           // passes through this vehicle
        float pass_for = 0;      // for so many seconds more
        RVec3 trail[2] = {RVec3::sZero(), RVec3::sZero()}, anchor = RVec3::sZero(), freed_at = RVec3::sZero();  // where it came from, every 3 m
        int trails = 0;
        float jammed = 0, freeing = 0;  // s: driven without moving; left of passing through what holds it
        Quat freed_rot = Quat::sIdentity();  // how it stood where the passing began
        mutable bool turned_back = false;    // passing through, it met a face of material 99: back to where it began (set by the contact listener, under its lock)
        mutable bool in_deadly = false;      // this step its hull was in a face of material 99 (set by the contact listener, under its lock)
        float deadly_for = 0;                // s: for how long without a break
    };
    std::vector<Vehicle> vehicles;
    struct Soldier {
        Ref<CharacterVirtual> ch;
        Vec3 want = Vec3::sZero();
        Vec3 push = Vec3::sZero();  // character_push: added to the velocity once
        Vec3 air = Vec3::sZero();   // character_air: acceleration while off the ground
        float drag = 0.01f;         // character_air: drag / mass x area
        bool jump = false, active = true;
        int posture = 0;
        float chute = 0;    // parachute drag per mass; 0 closed
        float fall = 0;     // downward speed last step in the air
        float landing = 0;  // downward speed at the last touch-down
        Vec3 air_v = Vec3::sZero();  // velocity last step in the air
        float since_placed = 10;     // seconds since place_character: not run over by the vehicle it has just left
        float land_speed = 0, land_cos = 1, land_drop = 0;  // the last touch-down, see landing_info
        bool land_water = false;
        float last_y = 0;            // height of the last footing (ground, water, ladder)
        bool has_y = false;
        unsigned jumps = 0, landings = 0;  // counts, for sounds: jumps taken, touch-downs above 3 m/s
        bool swimming = false;  // head held at the surface
        int idle = 0;    // steps spent standing still on ground that does not move
        int ladder = 0;  // on a ladder: 1 climbing up, -1 down, 2 holding on; 0 off
        // Soldiers standing in one another (several came in at one spawn point in the same wave): they pass through each
        // other and slide apart, see Physics::step.
        std::vector<BodyID> through;
        Vec3 apart = Vec3::sZero();
    };
    std::vector<Soldier> soldiers;
    struct Ladder {
        float lo[3], hi[3];  // world box of its collision mesh
    };
    std::vector<Ladder> ladders;
    void soldier(Soldier& s, TempAllocator& temp, float every);  // every: steps since its last turn
    std::vector<int> turn;  // scratch: who moves in this step
    std::vector<float> soldier_at;  // scratch: where each stands
    unsigned ticks = 0;
    bool rest(Vehicle& v);
    struct Shot {
        Vec3 p, v;
        int material, material2, ignore, ignore_character;
        float ttl;
        int tag;
        float radius;
        bool bounce;
        float gravity;  // gravityModifier
        int id;
        bool resting = false;
    };
    int next_shot = 1;
    std::vector<Shot> shots;
    std::vector<Physics::Hit> hits;
    void projectiles();
    int armor(const Vehicle& v, RVec3 from, Vec3 dir) const;
    float acc = 0, water = -1e9f;
    std::vector<Physics::Crash> crashes;
    std::map<int, RefConst<PhysicsMaterial>> ref_materials;     // one Jolt material per MaterialManager id
    std::map<const PhysicsMaterial*, int> material_ids;         // and back
    // Hull contacts of a vehicle (body user data: index + 1) with a static body, as they begin. Called inside
    // PhysicsSystem::Update, before the solver: the velocity is the one it hit with. Possibly on several
    // threads at once (Physics::jobs), hence the lock.
    // shortcut: none while a wheel touches the ground (our hulls scrape the terrain where the original's ride clear).
    struct Contacts final : ContactListener {
        obf::Lock lock;
        std::vector<Physics::Crash>* out = nullptr;
        const std::vector<Vehicle>* vehicles = nullptr;
        const std::map<const PhysicsMaterial*, int>* ids = nullptr;
        // A vehicle being freed (Impl::unjam) passes through static objects, never the terrain.
        void let_go(const Body& a, const Body& b, ContactSettings& s) const {
            if (const uint64 ua = a.GetUserData(), ub = b.GetUserData(); ua > 0 && ub > 0 && ua <= vehicles->size() && ub <= vehicles->size()) {
                // a guided rocket leaving its launcher passes through it
                const Vehicle &va = (*vehicles)[ua - 1], &vb = (*vehicles)[ub - 1];
                if ((va.pass_for > 0 && va.pass == static_cast<int>(ub) - 1) || (vb.pass_for > 0 && vb.pass == static_cast<int>(ua) - 1)) s.mIsSensor = true;
            }
            const bool av = a.GetUserData() > 0 && a.IsDynamic(), bv = b.GetUserData() > 0 && b.IsDynamic();
            if (av == bv) return;
            const size_t vi = static_cast<size_t>((av ? a : b).GetUserData() - 1);
            const Body& other = av ? b : a;
            if (vi < vehicles->size() && (*vehicles)[vi].freeing > 0 && other.IsStatic() && other.GetShape()->GetSubType() != EShapeSubType::HeightField) s.mIsSensor = true;
        }
        // A hull in a face of material 99, this step. What the original destroys is what touches such a face, and its
        // test gives what is met first: the faces lie behind others (3 to 5 cm inside the walls of some houses and of
        // Kbely's hangar posts, under floors and rubble). A hull rammed into a wall at 6 m/s is 20 cm in it for a step
        // here and then pushed out over a few; one that has got inside stays in the face. So Physics::Impl::forces
        // reports the touch once it has lasted half a second.
        void deadly_touch(const Body& a, const Body& b, const ContactManifold& m) {
            const bool av = a.GetUserData() > 0 && a.IsDynamic(), bv = b.GetUserData() > 0 && b.IsDynamic();
            if (av == bv || !(av ? b : a).IsStatic() || m.mPenetrationDepth < 0.001f) return;
            const size_t vi = static_cast<size_t>((av ? a : b).GetUserData() - 1);
            const auto mat = ids->find((av ? b : a).GetShape()->GetMaterial(av ? m.mSubShapeID2 : m.mSubShapeID1));
            if (vi >= vehicles->size() || mat == ids->end() || mat->second != 99) return;
            std::lock_guard<obf::Lock> g(lock);
            // Ours meets ours: a jammed vehicle passing through what holds it (unjam) must not get into the sealed
            // part of a building that way: the face turns it back.
            if ((*vehicles)[vi].freeing > 0) (*vehicles)[vi].turned_back = true;
            else (*vehicles)[vi].in_deadly = true;
        }
        void OnContactPersisted(const Body& a, const Body& b, const ContactManifold& m, ContactSettings& s) override {
            let_go(a, b, s);
            deadly_touch(a, b, m);
        }
        void OnContactAdded(const Body& a, const Body& b, const ContactManifold& m, ContactSettings& s) override {
            let_go(a, b, s);
            deadly_touch(a, b, m);
            bool av = a.GetUserData() > 0 && a.IsDynamic(), bv = b.GetUserData() > 0 && b.IsDynamic();
            if (av && bv) {  // vehicle against vehicle: each takes its own damage from the same contact
                const int ia = static_cast<int>(a.GetUserData() - 1), ib = static_cast<int>(b.GetUserData() - 1);
                if (ia == ib || static_cast<size_t>(std::max(ia, ib)) >= vehicles->size()) return;
                // Standing or rolling on a ship's deck is not a collision with the ship (aircraft parked on a carrier
                // lost 45 points settling on it), as hulls on wheels are none with the ground.
                {
                    const Vehicle &va = (*vehicles)[static_cast<size_t>(ia)], &vb = (*vehicles)[static_cast<size_t>(ib)];
                    // (also for half a second after the last wheel left it: an aircraft bouncing along its take-off run)
                    if ((!va.def.floats.empty() && vb.off_wheels < 15) || (!vb.def.floats.empty() && va.off_wheels < 15)) return;
                }
                const RVec3 p = m.mRelativeContactPointsOn1.empty() ? m.mBaseOffset : m.GetWorldSpaceContactPointOn1(0);
                const Vec3 rel = a.GetPointVelocity(p) - b.GetPointVelocity(p);
                const float sp = rel.Length();
                if (sp < 1) return;
                Physics::Crash c;
                c.vehicle = ia, c.other = ib, c.speed = sp, c.cos = std::min(1.0f, std::fabs(rel.Dot(m.mWorldSpaceNormal)) / sp);
                for (int i = 0; i < 3; ++i) c.pos[i] = static_cast<float>(p[static_cast<uint>(i)]);
                std::lock_guard<obf::Lock> g(lock);
                out->push_back(c);
                std::swap(c.vehicle, c.other);
                out->push_back(c);
                return;
            }
            if (av == bv || !(av ? b : a).IsStatic()) return;
            const Body& veh = av ? a : b;
            size_t vi = static_cast<size_t>(veh.GetUserData() - 1);
            const Body& met = av ? b : a;
            const auto mat = ids->find(met.GetShape()->GetMaterial(av ? m.mSubShapeID2 : m.mSubShapeID1));
            if (mat != ids->end() && mat->second == 99) return;  // no impact: see deadly_touch
            if (vi < vehicles->size() && (*vehicles)[vi].on_wheels) return;  // standing on its wheels the hull's touches do not count
            Vec3 v = veh.GetLinearVelocity();
            float sp = v.Length();
            if (sp < 1e-3f) return;
            Physics::Crash c;
            c.vehicle = static_cast<int>(veh.GetUserData() - 1), c.speed = sp, c.cos = std::fabs(v.Dot(m.mWorldSpaceNormal)) / sp;
            RVec3 p = m.mRelativeContactPointsOn1.empty() ? m.mBaseOffset : m.GetWorldSpaceContactPointOn1(0);
            for (int i = 0; i < 3; ++i) c.pos[i] = static_cast<float>(p[static_cast<uint>(i)]);
            if (mat != ids->end()) c.material = mat->second;
            c.depth = m.mPenetrationDepth;
            {  // the manifold's normal leads from body 1 to body 2
                const RVec3 on = m.mRelativeContactPointsOn1.empty() ? m.mBaseOffset : av ? m.GetWorldSpaceContactPointOn2(0) : m.GetWorldSpaceContactPointOn1(0);
                const Vec3 n = av ? -m.mWorldSpaceNormal : m.mWorldSpaceNormal;
                for (int i = 0; i < 3; ++i) c.face[i] = static_cast<float>(on[static_cast<uint>(i)]), c.normal[i] = n[static_cast<uint>(i)];
            }
            std::lock_guard<obf::Lock> g(lock);
            out->push_back(c);
        }
    } contacts;

    // Soldiers do not push what weighs over 3 t: their weight alone kept ships at anchor in the simulation.
    struct Steps final : CharacterContactListener {
        const std::vector<Vehicle>* vehicles = nullptr;
        void judge(const CharacterContact& c, CharacterContactSettings& s) const {
            if (c.mUserData > 0 && c.mUserData <= vehicles->size() && (*vehicles)[static_cast<size_t>(c.mUserData - 1)].def.mass > 3000) s.mCanReceiveImpulses = false;
        }
        struct Met {
            const CharacterVirtual* who;
            int vehicle;
            float speed, cos;
        };
        obf::Lock lock;
        std::vector<Met> met;
        // Material 99 (SimpleObject::handleCollision: what touches it is destroyed): the soldiers that met such a face.
        const PhysicsSystem* sys = nullptr;
        const PhysicsMaterial* deadly = nullptr;  // the Jolt material of id 99, once a mesh has one
        struct Doomed {
            const CharacterVirtual* ch;
            RVec3 at;  // where on the face
            Vec3 n;    // the way from it to the soldier
        };
        std::vector<Doomed> doomed;
        // Only a real touch counts (distance 0 or less): these faces lie inside closed parts of buildings, some a few
        // centimetres under a floor, and a soldier standing on that floor "nearly touches" them all the time.
        void touch(const CharacterVirtual* ch, const CharacterContact& c) {
            if (c.mUserData != 0 || !deadly || !sys || c.mDistance > 0) return;
            BodyLockRead body(sys->GetBodyLockInterfaceNoLock(), c.mBodyB);
            if (!body.Succeeded() || body.GetBody().GetShape()->GetMaterial(c.mSubShapeIDB) != deadly) return;
            std::lock_guard<obf::Lock> g(lock);
            if (doomed.size() < 256) doomed.push_back({ch, c.mPosition, c.mSurfaceNormal});
        }
        void OnContactAdded(const CharacterVirtual* ch, const CharacterContact& c, CharacterContactSettings& s) override {
            judge(c, s), touch(ch, c);
            if (c.mUserData == 0 || c.mUserData > vehicles->size()) return;
            const Vec3 vs = ch->GetLinearVelocity(), rel = c.mLinearVelocity - vs;
            const float v = rel.Length();
            if (v < 8) return;  // the original: under 8 m/s a soldier takes nothing from an object
            const Vec3 dir = rel / v;
            Met e{ch, static_cast<int>(c.mUserData - 1), std::fabs(c.mLinearVelocity.Dot(dir)) + std::max(0.0f, std::fabs(vs.Dot(dir)) - 8.0f),
                  std::min(1.0f, std::fabs(dir.Dot(c.mContactNormal)))};
            std::lock_guard<obf::Lock> g(lock);
            met.push_back(e);
        }
        void OnContactPersisted(const CharacterVirtual* ch, const CharacterContact& c, CharacterContactSettings& s) override { judge(c, s), touch(ch, c); }
    } steps;

    void forces(Vehicle& v);
    void unjam(Vehicle& v, RVec3 at, Vec3 ahead);
    void deadly(Vehicle& v);
    std::atomic<int> shielded{0};     // touches of a face of material 99 that lay behind another face
    std::atomic<int> turned_back{0};  // vehicles sent back by a face of material 99 while passing through what held them
    bool animate(Vehicle& v);  // whether a part moved
    void flight(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang);  // aircraft, the original's model
    void wings(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang, RVec3 com);
    bool floats(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang, RVec3 com);
};

// Jolt's allocator hooks must exist before Impl's members (TempAllocator) are built.
Physics::Physics(const Heightmap& hm, float world_size, float water_level) : p_((jolt_init(), std::make_unique<Impl>())) {
    p_->water = water_level;
    p_->sys.Init(Impl::kMaxBodies, 0, Impl::kMaxPairs, Impl::kMaxContacts, p_->bp, p_->ovb, p_->pair);
    p_->sys.SetGravity(Vec3(0, -kGravity, 0));
    p_->contacts.out = &p_->crashes, p_->contacts.vehicles = &p_->vehicles, p_->contacts.ids = &p_->material_ids;
    p_->sys.SetContactListener(&p_->contacts);
    p_->steps.vehicles = &p_->vehicles, p_->steps.sys = &p_->sys;
    if (hm.n < 4) return;
    // Jolt wants an even sample count: repeat the last row and column if needed.
    uint32 n = static_cast<uint32>(hm.n + (hm.n & 1));
    std::vector<float> s(static_cast<size_t>(n) * n);
    for (uint32 r = 0; r < n; ++r)
        for (uint32 c = 0; c < n; ++c)
            s[r * n + c] = hm.height(std::min<int>(static_cast<int>(r), hm.n - 1), std::min<int>(static_cast<int>(c), hm.n - 1));
    float cell = world_size / static_cast<float>(hm.n);
    HeightFieldShapeSettings hs(s.data(), Vec3::sZero(), Vec3(cell, 1, cell), n);  // sample [z][x], as Heightmap
    auto res = hs.Create();
    if (res.HasError()) throw std::runtime_error(std::string("terrain collision: ") + res.GetError().c_str());
    p_->sys.GetBodyInterface().CreateAndAddBody(BodyCreationSettings(res.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, kStatic),
                                                EActivation::DontActivate);
}

Physics::~Physics() = default;

void Physics::add_static(const std::string& key, const CollisionMesh& mesh, const Mat4& world, bool soft) {
    auto it = p_->meshes.find(key);
    if (it == p_->meshes.end()) {
        RefConst<Shape> shape;
        VertexList verts;
        IndexedTriangleList tris;
        size_t nv = mesh.vertices.size() / 3;
        for (size_t v = 0; v < nv; ++v) verts.push_back(Float3(mesh.vertices[v * 3], mesh.vertices[v * 3 + 1], mesh.vertices[v * 3 + 2]));
        // Face materials (MaterialManager ids) as Jolt materials, for collision damage; a mesh holds at most 32.
        PhysicsMaterialList mats;
        std::map<int, uint32> slot;
        for (uint16_t m : mesh.material)
            if (!slot.count(m) && slot.size() < 32) {
                auto& rm = p_->ref_materials[m];
                if (!rm) rm = new PhysicsMaterial(), p_->material_ids[rm.GetPtr()] = m;
                if (m == 99) p_->steps.deadly = rm.GetPtr();
                slot[m] = static_cast<uint32>(mats.size()), mats.push_back(rm);
            }
        for (size_t f = 0; f + 2 < mesh.faces.size(); f += 3)  // file data: drop faces with out-of-range indices
            if (mesh.faces[f] < nv && mesh.faces[f + 1] < nv && mesh.faces[f + 2] < nv) {
                auto m = f / 3 < mesh.material.size() ? slot.find(mesh.material[f / 3]) : slot.end();
                tris.push_back(IndexedTriangle(mesh.faces[f], mesh.faces[f + (old_winding ? 1 : 2)], mesh.faces[f + (old_winding ? 2 : 1)], m != slot.end() ? m->second : 0));
            }
        if (!tris.empty()) {
            MeshShapeSettings ms(std::move(verts), std::move(tris), std::move(mats));
            auto res = ms.Create();
            if (!res.HasError()) shape = res.Get();
        }
        it = p_->meshes.emplace(key, shape).first;
    }
    if (!it->second) return;
    // world = T * R * S: column lengths are the scale, a mirrored basis flips x.
    Vec3 col[3];
    float s[3];
    for (int i = 0; i < 3; ++i) {
        col[i] = Vec3(world.m[i * 4], world.m[i * 4 + 1], world.m[i * 4 + 2]);
        s[i] = col[i].Length();
        if (!(s[i] > 1e-6f) || !std::isfinite(s[i])) return;
        col[i] /= s[i];
    }
    if (col[0].Cross(col[1]).Dot(col[2]) < 0) col[0] = -col[0], s[0] = -s[0];
    Quat rot = Mat44(Vec4(col[0], 0), Vec4(col[1], 0), Vec4(col[2], 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
    RefConst<Shape> shape = it->second;
    if (std::fabs(s[0] - 1) + std::fabs(s[1] - 1) + std::fabs(s[2] - 1) > 1e-4f) shape = new ScaledShape(shape, Vec3(s[0], s[1], s[2]));
    p_->sys.GetBodyInterface().CreateAndAddBody(
        BodyCreationSettings(shape, RVec3(world.m[12], world.m[13], world.m[14]), rot, EMotionType::Static, soft ? kSoft : kStatic), EActivation::DontActivate);
}

size_t Physics::add_scene(const std::vector<DrawItem>& items, const Vfs& vfs, const std::set<std::string>& ladders, const std::set<std::string>& soft,
                          std::map<std::string, CollisionMesh>* keep) {
    size_t before = p_->sys.GetNumBodies();
    std::map<std::string, CollisionMesh> cache;
    for (const DrawItem& item : items) {
        // shortcut: animated meshes and spawner vehicles get no collision (vehicles are not static;
        // as static bodies a vehicle driven from its spawn point starts inside one and is pushed under the terrain).
        // Trees (.tm) collide with their file's own collision block (trunk and boughs), where they have one.
        if (std::getenv("SKIN_LIST") && !item.spawned && !item.skin.empty()) {
            size_t faces = 0, blocks = 0;
            try {
                SmMesh m = sm_parse(vfs.read(item.mesh));
                blocks = m.collision.size();
                for (auto& c : m.collision) faces += c.faces.size() / 3;
            } catch (const std::exception&) {
            }
            std::printf("  skinned level object: %s (%s): %zu collision blocks, %zu faces\n", item.owner.c_str(), item.mesh.c_str(), blocks, faces);
        }
        if (item.spawned || item.again || !item.skin.empty() || item.mesh.size() < 3) continue;
        const bool tree = item.mesh.compare(item.mesh.size() - 3, 3, ".tm") == 0;
        if (!tree && item.mesh.compare(item.mesh.size() - 3, 3, ".sm") != 0) continue;
        auto it = cache.find(item.mesh);
        if (it == cache.end()) {
            CollisionMesh c;
            try {
                if (tree) {
                    c = tm_parse(vfs.read(item.mesh)).collision;
                    if (std::getenv("TREE_LIST") && !c.vertices.empty()) {
                        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                        for (size_t i = 0; i + 2 < c.vertices.size(); i += 3)
                            for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c.vertices[i + k]), hi[k] = std::max(hi[k], c.vertices[i + k]);
                        std::set<int> mats(c.material.begin(), c.material.end());
                        std::string ms;
                        for (int q : mats) ms += " " + std::to_string(q);
                        std::printf("  tree %s: %zu faces, box %.1f x %.1f x %.1f from %.1f up, materials%s\n", item.mesh.c_str(), c.faces.size() / 3, hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], lo[1], ms.c_str());
                    }
                } else {
                    SmMesh m = sm_parse(vfs.read(item.mesh));
                    if (!m.collision.empty()) c = std::move(m.collision.back());  // with two blocks the second is the detailed one that stops movement (references.md: RefractorForge, in-game test)
                }
            } catch (const std::exception&) {
            }
            it = cache.emplace(item.mesh, std::move(c)).first;
        }
        if (!it->second.faces.empty()) add_static(item.mesh, it->second, item.world, soft.count(item.owner) > 0);
        if (!it->second.vertices.empty() && ladders.count(item.owner)) {  // its world box
            Impl::Ladder l{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            const float* m = item.world.m;
            const auto& v = it->second.vertices;
            for (size_t i = 0; i + 2 < v.size(); i += 3)
                for (int k = 0; k < 3; ++k) {
                    float w = m[k] * v[i] + m[4 + k] * v[i + 1] + m[8 + k] * v[i + 2] + m[12 + k];
                    l.lo[k] = std::min(l.lo[k], w), l.hi[k] = std::max(l.hi[k], w);
                }
            add_ladder(l.lo, l.hi);
        }
    }
    p_->sys.OptimizeBroadPhase();
    if (keep) keep->merge(cache);
    return p_->sys.GetNumBodies() - before;
}

void Physics::drop_hull(VehicleDef& def) {
    if (!p_->hull_shapes.count(&def) || def.hull.empty()) return;
    for (size_t i = 2; i < def.hull.size(); i += 3) def.half_len = std::max(def.half_len, std::fabs(def.hull[i])), def.half_wid = std::max(def.half_wid, std::fabs(def.hull[i - 2]));
    std::vector<float>().swap(def.hull);
}

int Physics::add_vehicle(const VehicleDef& def, const Mat4& world) {
    auto hull = [&](size_t from, size_t to) -> RefConst<Shape> {
        Array<Vec3> pts;
        for (size_t i = from; i + 2 < to && i + 2 < def.hull.size(); i += 3) pts.push_back(Vec3(def.hull[i], def.hull[i + 1], def.hull[i + 2]));
        if (pts.size() < 4) return nullptr;
        ConvexHullShapeSettings hs(pts, 0.05f);
        auto res = hs.Create();
        return res.HasError() ? nullptr : res.Get();
    };
    // One convex hull per part (flat or tiny parts that fail are dropped); a single hull if that leaves nothing.
    // A definition whose points the caller has dropped (drop_hull) since an earlier call: that call's shape, which
    // vehicles may share. The points of Midway's ships were 34.6 MiB kept for the next of each kind to come in.
    RefConst<Shape> shape;
    if (def.hull.empty())
        if (auto kept = p_->hull_shapes.find(&def); kept != p_->hull_shapes.end()) shape = kept->second;
    if (!shape && def.hull_split.size() > 1) {
        StaticCompoundShapeSettings cs;
        size_t from = 0;
        for (size_t to : def.hull_split) {
            if (RefConst<Shape> part = hull(from, to)) cs.AddShape(Vec3::sZero(), Quat::sIdentity(), part);
            from = to;
        }
        if (!cs.mSubShapes.empty()) {
            auto res = cs.Create();
            if (!res.HasError()) shape = res.Get();
        }
    }
    // Triangles as a mesh shape: a ship's deck, a fixed gun's whole collision (as it had as scenery).
    auto mesh = [&](const std::vector<float>& tri, const std::vector<int>& mat) -> RefConst<Shape> {
        VertexList verts;
        IndexedTriangleList tris;
        PhysicsMaterialList mats;
        std::map<int, uint32> slot;
        for (size_t t = 0; t + 8 < tri.size(); t += 9) {
            const int m = t / 9 < mat.size() ? mat[t / 9] : def.material;
            if (!slot.count(m) && slot.size() < 32) {
                auto& rm = p_->ref_materials[m];
                if (!rm) rm = new PhysicsMaterial(), p_->material_ids[rm.GetPtr()] = m;
                if (m == 99) p_->steps.deadly = rm.GetPtr();
                slot[m] = static_cast<uint32>(mats.size()), mats.push_back(rm);
            }
            const uint32 b = static_cast<uint32>(verts.size());
            for (size_t k = 0; k < 3; ++k) verts.push_back(Float3(tri[t + 3 * k], tri[t + 3 * k + 1], tri[t + 3 * k + 2]));
            auto s = slot.find(m);
            tris.push_back(IndexedTriangle(b, b + 1, b + 2, s != slot.end() ? s->second : 0));
        }
        if (tris.empty()) return nullptr;
        MeshShapeSettings ms(std::move(verts), std::move(tris), std::move(mats));
        ms.Sanitize();
        auto res = ms.Create();
        return res.HasError() ? nullptr : res.Get();
    };
    if (def.fixed && !def.hull.empty()) shape = mesh(def.armor, def.armor_material);
    if (!shape) shape = hull(0, def.hull.size());
    if (!shape) throw std::runtime_error("vehicle hull: no convex hull");
    if (!def.hull.empty()) p_->hull_shapes[&def] = shape;
    // shortcut: centre of mass lowered to wheel-centre height (arcade stability; the hull's volume centre rolls a
    // Willys in ordinary turns). Revisit when the original's rollover behaviour is measured.
    float wy = 0;
    int carrying = 0;
    for (auto& w : def.wheels)
        if (w.strength > 0) wy += w.pos[1], ++carrying;
    // Aircraft: centre of mass at the model origin, where setPositionOffset puts the main wings' lift.
    Vec3 com_off = def.fixed ? Vec3::sZero() : def.plane ? -shape->GetCenterOfMass()
                             : Vec3(0, carrying > 0 ? wy / static_cast<float>(carrying) - shape->GetCenterOfMass().GetY() : 0.0f, 0);
    // Submarines: the original's bodies turn about the model's origin, around which the floats are laid out; with the
    // hull volume's centre instead the Gato lay 13.5 degrees down by the bow. Its height stays the volume's.
    // shortcut: the other ships keep the volume's centre (with the origin Omaha's landing craft turned worse for the
    // bots: 220 s held up of 551 against 104 of 430).
    if (!def.fixed && !def.plane && carrying == 0 && std::any_of(def.floats.begin(), def.floats.end(), [](const FloatDef& f) { return f.dive_max > 0; }))
        com_off = Vec3(-shape->GetCenterOfMass().GetX(), 0, -shape->GetCenterOfMass().GetZ());
    if (!com_off.IsNearZero()) {
        OffsetCenterOfMassShapeSettings off(com_off, shape);
        auto r2 = off.Create();
        if (!r2.HasError()) shape = r2.Get();
    }
    Vec3 c0(world.m[0], world.m[1], world.m[2]), c1(world.m[4], world.m[5], world.m[6]), c2(world.m[8], world.m[9], world.m[10]);
    Quat rot = Mat44(Vec4(c0.Normalized(), 0), Vec4(c1.Normalized(), 0), Vec4(c2.Normalized(), 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
    const bool decked = def.deck.size() >= 9;
    BodyCreationSettings bs(shape, RVec3(world.m[12], world.m[13], world.m[14]), rot, def.fixed ? EMotionType::Kinematic : EMotionType::Dynamic, decked ? kShip : kMoving);
    bs.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
    bs.mMassPropertiesOverride.mMass = def.mass;
    const Vec3 box = shape->GetLocalBounds().GetSize();
    if (!def.plane && std::any_of(def.wheels.begin(), def.wheels.end(), [](const WheelDef& w) { return w.driven; })) {
        // getGeometryInertia: a third of the squares of the box's sides, four times a solid block's: it resists tipping
        const Vec3 q = box * box * (def.mass / 3);
        bs.mOverrideMassProperties = EOverrideMassProperties::MassAndInertiaProvided;
        bs.mMassPropertiesOverride.mInertia = Mat44::sScale(Vec3(q.GetY() + q.GetZ(), q.GetX() + q.GetZ(), q.GetX() + q.GetY()));
    }
    bs.mLinearDamping = 0;  // drag is ours
    bs.mAngularDamping = def.plane && !std::getenv("OLD_FLIGHT") ? 0.0f : 0.5f;  // aircraft: the original's rotational drag (flight())
    bs.mAllowSleeping = false;
    bs.mUserData = p_->vehicles.size() + 1;  // for the contact listener
    // Fast, thin hulls (aircraft) must not tunnel through the terrain: step() turns the swept test on above kSweep. It
    // casts every hull of the compound, and one flat hull makes Jolt sweep at any speed: a destroyer (57 hulls) at anchor
    // paid for it each step. Ships never need it: long, deep hulls.
    Impl::Vehicle v;
    v.def = def, v.size = box;
    if (def.fixed) bs.mOverrideMassProperties = EOverrideMassProperties::CalculateMassAndInertia;  // kinematic: mass unused
    v.id = p_->sys.GetBodyInterface().CreateAndAddBody(bs, def.fixed ? EActivation::DontActivate : EActivation::Activate);
    v.parked = def.fixed;
    if (decked) {  // its collision mesh as a kinematic body, put where the hull is after every step
        if (RefConst<Shape> ds_shape = mesh(def.deck, def.deck_material)) {
            BodyCreationSettings ds(ds_shape, bs.mPosition, rot, EMotionType::Kinematic, kDeck);
            ds.mUserData = bs.mUserData;
            ds.mAllowSleeping = true;
            v.deck = p_->sys.GetBodyInterface().CreateAndAddBody(ds, EActivation::DontActivate);
        }
    }
    for (const auto& [key, j] : def.joints) v.joint_index[key] = static_cast<int>(v.joints.size()), v.joints.push_back(j);
    v.angle.assign(v.joints.size(), {0, 0, 0});
    std::vector<float>().swap(v.def.hull);  // in the shape now; a carrier's is 7 MB
    std::vector<float>().swap(v.def.deck), std::vector<int>().swap(v.def.deck_material);
    v.wheel_steer.assign(def.wheels.size(), 0.0f);
    v.deflection.assign(def.wings.size(), 0.0f);
    v.wing_rate.assign(def.wings.size(), 0.0f), v.wing_excess.assign(def.wings.size(), 0.0f), v.wing_reg.assign(def.wings.size(), 0.0f);
    v.props.assign(def.plane_engines.size(), {});
    v.wheel_spin.assign(def.wheels.size(), 0.0f);
    v.wheel_offset.assign(def.wheels.size(), 0.0f);
    v.holds.assign(def.wheels.size(), 0);
    p_->vehicles.push_back(std::move(v));
    return static_cast<int>(p_->vehicles.size() - 1);
}

void Physics::reset_vehicle(int vehicle, const Mat4& world) {
    Impl::Vehicle& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    Vec3 c0(world.m[0], world.m[1], world.m[2]), c1(world.m[4], world.m[5], world.m[6]), c2(world.m[8], world.m[9], world.m[10]);
    Quat rot = Mat44(Vec4(c0.Normalized(), 0), Vec4(c1.Normalized(), 0), Vec4(c2.Normalized(), 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
    BodyInterface& bi = p_->sys.GetBodyInterface();
    if (std::exchange(v.gone, false)) {
        bi.AddBody(v.id, EActivation::Activate);
        if (!v.deck.IsInvalid()) bi.AddBody(v.deck, EActivation::DontActivate);
    }
    bi.SetPositionAndRotation(v.id, RVec3(world.m[12], world.m[13], world.m[14]), rot, EActivation::Activate);
    if (!v.deck.IsInvalid()) bi.SetPositionAndRotation(v.deck, RVec3(world.m[12], world.m[13], world.m[14]), rot, EActivation::DontActivate), bi.SetLinearAndAngularVelocity(v.deck, Vec3::sZero(), Vec3::sZero());
    bi.SetLinearAndAngularVelocity(v.id, Vec3::sZero(), Vec3::sZero());
    v.throttle = v.steer = v.pitch = v.roll = 0;
    for (auto& l : v.looks) l = {0, 0};
    std::fill(v.wheel_steer.begin(), v.wheel_steer.end(), 0.0f), std::fill(v.deflection.begin(), v.deflection.end(), 0.0f);
    std::fill(v.wing_rate.begin(), v.wing_rate.end(), 0.0f), std::fill(v.wing_excess.begin(), v.wing_excess.end(), 0.0f), std::fill(v.wing_reg.begin(), v.wing_reg.end(), 0.0f);
    for (auto& pr : v.props) pr = {};
    std::fill(v.wheel_offset.begin(), v.wheel_offset.end(), 0.0f), std::fill(v.angle.begin(), v.angle.end(), std::array<float, 3>{}), v.wet = false;
    v.trails = 0, v.jammed = v.freeing = 0;
    v.parked = false, v.still = 0, v.rpm = v.load = v.gas = v.turn = 0, v.gear = 1;
}

void Physics::remove_vehicle(int vehicle) {
    Impl::Vehicle& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    if (std::exchange(v.gone, true)) return;
    p_->sys.GetBodyInterface().RemoveBody(v.id), v.parked = true;
    if (!v.deck.IsInvalid()) p_->sys.GetBodyInterface().RemoveBody(v.deck);
}

void Physics::drive(int vehicle, float throttle, float yaw, float pitch, float roll) {
    auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    v.throttle = std::clamp(throttle, -1.0f, 1.0f), v.steer = std::clamp(yaw, -1.0f, 1.0f);
    v.pitch = std::clamp(pitch, -1.0f, 1.0f), v.roll = std::clamp(roll, -1.0f, 1.0f);
}

float Physics::engine_throttle(int vehicle) const {
    const auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    if (v.props.empty() || v.def.plane_engines.empty() || v.def.plane_engines[0].mx == 0) return v.throttle;
    return v.props[0].angle / v.def.plane_engines[0].mx;
}

void Physics::pass_through(int vehicle, int other, float seconds) {
    auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    v.pass = other, v.pass_for = seconds;
}

void Physics::push(int vehicle, const float at[3], const float dv[3]) {
    auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    if (v.gone || v.def.fixed) return;
    BodyInterface& bi = p_->sys.GetBodyInterface();
    if (!bi.IsAdded(v.id) || bi.GetMotionType(v.id) != EMotionType::Dynamic) return;
    float inv = 0;
    {
        BodyLockRead body(p_->sys.GetBodyLockInterface(), v.id);
        if (body.Succeeded()) inv = body.GetBody().GetMotionProperties()->GetInverseMass();
    }
    if (inv <= 0) return;
    v.parked = false, v.still = 0;
    bi.AddImpulse(v.id, Vec3(dv[0], dv[1], dv[2]) / inv, RVec3(at[0], at[1], at[2]));  // wakes the body
}

void Physics::set_velocity(int vehicle, float x, float y, float z) {
    p_->sys.GetBodyInterface().SetLinearVelocity(p_->vehicles.at(static_cast<size_t>(vehicle)).id, Vec3(x, y, z));
}

// Our Refractor parts. Units of the template values are unverified (docs/formats/vehicles.md):
// strength and damping are read per unit of the mass each wheel carries (s^-2, s^-1), which puts a Willys
// (25, 5) at 0.8 Hz, damping ratio 0.5, resting where the model places its wheels.
// Ours: a solid hull slides into the hollow models (a watchtower's foot, under a roof's edge) and is held from both sides.
// Driven back the way it came for 0.7 s without moving, it passes through objects for at most 4 m or 2.5 s.
void Physics::Impl::unjam(Vehicle& v, RVec3 at, Vec3 ahead) {
    if (!v.trails || Vec3(at - v.trail[0]).LengthSq() > 9) v.trail[1] = v.trail[0], v.trail[0] = at, v.trails = std::min(v.trails + 1, 2);
    if (v.turned_back) {  // see the contact listener: back to where the passing began, standing
        v.turned_back = false, v.freeing = 0, v.jammed = 0, v.anchor = v.freed_at, ++turned_back;
        BodyInterface& bi = sys.GetBodyInterface();
        bi.SetPositionAndRotation(v.id, v.freed_at, v.freed_rot, EActivation::Activate);
        bi.SetLinearAndAngularVelocity(v.id, Vec3::sZero(), Vec3::sZero());
        return;
    }
    const bool driven = std::fabs(v.throttle) > 0.5f;
    if (!driven || Vec3(at - v.anchor).LengthSq() > 0.16f) v.anchor = at, v.jammed = 0;
    else v.jammed += kStep;
    if (v.freeing > 0) {
        v.freeing = !driven || Vec3(at - v.freed_at).LengthSq() > 16 ? 0 : v.freeing - kStep;
        return;
    }
    if (v.jammed < 0.7f) return;
    for (int i = 0; i < v.trails; ++i) {
        Vec3 back = Vec3(v.trail[i] - at);
        back.SetY(0);
        if (back.LengthSq() < 1) continue;
        if (back.Normalized().Dot(ahead) * v.throttle > 0.4f) v.freeing = 2.5f, v.freed_at = at, v.freed_rot = sys.GetBodyInterface().GetRotation(v.id), v.jammed = 0;
        return;
    }
}

// In a face of material 99 for half a second: reported as a touch of it (see Contacts::deadly_touch). Every vehicle,
// every step, also one at rest.
void Physics::Impl::deadly(Vehicle& v) {
    BodyInterface& bi = sys.GetBodyInterface();
    std::lock_guard<obf::Lock> g(contacts.lock);
    // (a hull come to rest is no longer told of its contacts: asleep it stays in what it lay in)
    v.deadly_for = v.in_deadly || (v.deadly_for > 0 && !bi.IsActive(v.id)) ? v.deadly_for + kStep : 0;
    v.in_deadly = false;
    if (v.deadly_for < 0.5f) return;
    const RVec3 com = bi.GetCenterOfMassPosition(v.id);
    Physics::Crash c;
    c.vehicle = static_cast<int>(&v - vehicles.data()), c.speed = bi.GetLinearVelocity(v.id).Length(), c.cos = 1, c.material = 99, c.depth = 0.01f;
    for (int i = 0; i < 3; ++i) c.pos[i] = c.face[i] = static_cast<float>(com[static_cast<uint>(i)]);
    crashes.push_back(c);
    v.deadly_for = 0;
}

void Physics::Impl::forces(Vehicle& v) {
    BodyInterface& bi = sys.GetBodyInterface();
    const VehicleDef& d = v.def;
    RMat44 T = bi.GetWorldTransform(v.id);
    Vec3 up = T.GetAxisY(), lin = bi.GetLinearVelocity(v.id), ang = bi.GetAngularVelocity(v.id);
    RVec3 com = bi.GetCenterOfMassPosition(v.id);
    int contacts = 0;
    // Wheels, as the Mac client's PhysicsSpring / PhysicsEngine::updatePhysics, Engine::handleUpdate and
    // ResponsePhysics::addFriction (read from the decompilation; docs/formats/vehicles.md). Its ticks are 30 a second:
    // speed differences are per tick, so a step of ours takes the same acceleration.
    const float kTick = 30.0f, kSpring = kGravity * 0.101833f;
    const bool land = d.torque > 0 && std::any_of(d.wheels.begin(), d.wheels.end(), [](const WheelDef& w) { return w.driven; });
    float ratio = 0, torque = 1;
    bool braking = false;
    if (land) unjam(v, com, T.GetAxisZ());
    // Engine, gearbox and grip work in two halves of a step on the speed the first half leads to: they were tuned against
    // each other at 60 a second, and at 30 many-wheeled vehicles hunt between gears. The wheels' rays are cast once.
    constexpr int kHalves = 2;
    const float h = kStep / kHalves;
    auto engine = [&] {
        if (!land) return;
        const float ramp = 10 * h, turn = std::max(d.turn_rate, 0.5f) * h;
        v.gas += std::clamp(v.throttle - v.gas, -ramp, ramp), v.turn += std::clamp(v.steer - v.turn, -turn, turn);
        const float per_tick = h * kTick;
        v.rpm = std::clamp(v.rpm + 0.05f * per_tick * (v.gas - v.load - 0.5f * v.rpm), -1.0f, 1.2f);
        if (v.throttle == 0 && std::fabs(v.rpm) < 0.02f) v.rpm = 0;
        if (v.rpm > d.gear_up && v.gear < d.gears) ++v.gear;
        else if (v.rpm < d.gear_down && v.gear > 1) --v.gear;
        braking = (v.throttle < -0.1f && v.rpm > 0) || (v.throttle > 0.1f && v.rpm < 0);
        static constexpr std::pair<float, float> kGear[] = {{0.2f, 3.5f}, {0.4f, 2.2f}, {0.6f, 1.5f}, {0.8f, 1.1f}, {1.0f, 0.94f}};
        static constexpr std::pair<float, float> kTorque[] = {{0, 0.7f}, {0.1f, 0.8f}, {0.3f, 0.9f}, {0.6f, 1.0f}, {0.85f, 0.85f}, {1.0f, 0.7f}};
        auto curve = [](const auto& c, float x) {
            for (size_t i = 1; i < std::size(c); ++i)
                if (x <= c[i].first) return c[i - 1].second + (c[i].second - c[i - 1].second) * std::max(0.0f, x - c[i - 1].first) / (c[i].first - c[i - 1].first);
            return c[std::size(c) - 1].second;
        };
        ratio = d.differential * 3.5f / curve(kGear, static_cast<float>(v.gear) / static_cast<float>(d.gears));
        torque = d.torque * curve(kTorque, std::min(1.0f, std::fabs(v.rpm)));
    };
    struct Touch {
        size_t wheel;
        RVec3 p;
        Vec3 n;
        float x;
    };
    std::array<Touch, 24> touch;
    IgnoreSingleBodyFilter self(v.id);
    RayCastSettings rs;
    rs.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);  // collision mesh winding is unverified
    for (size_t i = 0; i < d.wheels.size(); ++i) {
        const WheelDef& w = d.wheels[i];
        // Drawing: wheels roll with the ground; unloaded (dummy) rollers with the hull's forward speed.
        v.wheel_spin[i] = std::fmod(v.wheel_spin[i] + lin.Dot(T.GetAxisZ()) / w.radius * kStep * 57.29578f, 360.0f);
        if (w.strength <= 0) continue;
        float target = v.steer * w.steer_deg, step = w.steer_rate > 0 ? w.steer_rate * kStep : 1e9f;
        v.wheel_steer[i] += std::clamp(target - v.wheel_steer[i], -step, step);
        // The wheel sits at its model position until the ground pushes it up. The ray starts above it, so a wheel
        // pressed deep into a bank still finds the surface.
        const float above = 0.6f, len = above + w.radius;
        RRayCast ray{T * Vec3(w.pos[0], w.pos[1] + above, w.pos[2]), -up * len};
        ClosestHitCollisionCollector<CastRayCollector> hit;
        const NotSoft not_soft;
        sys.GetNarrowPhaseQuery().CastRay(ray, rs, hit, {}, not_soft, self);
        v.wheel_offset[i] = 0;
        if (!hit.HadHit() || contacts == static_cast<int>(touch.size())) continue;
        const float x = len - hit.mHit.mFraction * len;
        v.wheel_offset[i] = std::min(x, 0.4f);
        if (x <= 0) continue;
        RVec3 p = ray.GetPointOnRay(hit.mHit.mFraction);
        Vec3 n = up;
        {
            BodyLockRead lock(sys.GetBodyLockInterface(), hit.mHit.mBodyID);
            if (lock.Succeeded()) n = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mHit.mSubShapeID2, p);
        }
        if (n.Dot(up) < 0) n = -n;
        touch[static_cast<size_t>(contacts++)] = {i, p, n, x};
    }
    constexpr float kT = 0.8f;  // ours (the user's wish): the original's 1.5 stopped a tank on a light touch of the stick
    const float share = d.mass / static_cast<float>(std::max(contacts, 1));  // the original averages the wheels' grip
    Vec3 lin_h = lin, ang_h = ang, force = Vec3::sZero(), twist = Vec3::sZero();
    std::array<float, 24> sunk{};
    Mat44 inverse = Mat44::sZero();
    if (contacts)
        if (BodyLockRead lock(sys.GetBodyLockInterface(), v.id); lock.Succeeded()) inverse = lock.GetBody().GetInverseInertia();
    for (int half = 0; half < kHalves; ++half) {
        engine();
        Vec3 f_h = Vec3::sZero(), t_h = Vec3::sZero();
        auto push = [&](Vec3 f, RVec3 at) { f_h += f, t_h += Vec3(at - com).Cross(f); };
        float load = 0, hard = 0;
        int loads = 0;
        for (int k = 0; k < contacts; ++k) {
            const Touch& c = touch[static_cast<size_t>(k)];
            const WheelDef& w = d.wheels[c.wheel];
            const Vec3 arm(c.p - com), vp = lin_h + ang_h.Cross(arm);
            // Every spring accelerates the whole vehicle: strength x 1.5 a second squared per metre, damping a second.
            push(c.n * std::max(0.0f, d.mass * (w.strength * kSpring * (c.x - sunk[static_cast<size_t>(k)]) - w.damping * vp.Dot(up))), c.p);
            sunk[static_cast<size_t>(k)] += vp.Dot(up) * h;
            const float a = v.wheel_steer[c.wheel] * 3.14159265f / 180.0f;
            Vec3 f = T.Multiply3x3(Vec3(std::sin(a), 0, std::cos(a)));
            f -= c.n * f.Dot(c.n);
            if (f.LengthSq() < 1e-6f) continue;
            f = f.Normalized();
            // What the wheel slides by this tick, gravity's pull down the slope included
            Vec3 slip = vp + Vec3(0, -kGravity / kTick, 0);
            slip -= c.n * slip.Dot(c.n);
            Vec3 want = -slip;
            if (land && w.driven) {
                float rpm = v.rpm;
                if (d.tracked) rpm = std::clamp(rpm * (1 + (w.pos[0] < 0 ? kT : -kT) * v.turn), -1.0f, v.turn == 0 ? 1.2f : 1.0f);  // one track faster, the other slower
                want += f * (braking ? 0.0f : ratio * rpm);
            } else {
                want += f * slip.Dot(f);  // rolls freely
                if (d.plane && v.throttle == 0) want -= f * (0.3f / kTick * vp.Dot(f));  // aircraft roll out gently: hard brakes nose a tail-dragger over
            }
            // Grip 1.5 x 9.82 m/s^2 sliding, 2.25 x holding, less on slopes. shortcut: materialFriction (0.5 to 1.1) not applied.
            const float lie = std::max(0.0f, c.n.GetY()) * 9.82f / kTick, l = want.Length();
            char& holds = v.holds[c.wheel];
            if (l > (holds ? 2.25f : 1.5f) * lie) holds = false, want *= 1.5f * lie / std::max(l, 1e-6f);
            else holds = true;
            push(want * (kTick * share), c.p);
            if (land && w.driven) {
                const float one = want.Dot(f) * ratio / torque;
                if (d.tracked) hard = v.rpm >= 0 ? std::max(hard, one) : std::min(hard, one), load += one, ++loads;
                else load += std::clamp(one, -1.0f, 1.0f), ++loads;
            }
        }
        v.load = loads ? load / static_cast<float>(loads) * 0.99f : load;
        // The original's tank engine feels its hardest wheel alone. Ours (the user's wish) leans to the average under gas
        // while steering, so that a bend does not stop the tank; coasting and driving straight stay the original's.
        if (d.tracked) v.load = hard + (v.load - hard) * (v.gas == 0 ? 0.0f : std::min(1.0f, std::fabs(v.turn) * 5));
        force += f_h / kHalves, twist += t_h / kHalves;
        lin_h += (f_h / d.mass + Vec3(0, contacts ? -kGravity : 0, 0)) * h, ang_h += inverse.Multiply3x3(t_h) * h;
    }
    bi.AddForce(v.id, force), bi.AddTorque(v.id, twist);
    v.on_wheels = contacts > 0;
    v.off_wheels = contacts > 0 ? 0 : std::min(v.off_wheels + 1, 1000);
    v.pass_for = std::max(0.0f, v.pass_for - kStep);
    bool wet = floats(v, T, lin, ang, com);
    if (d.plane && !d.plane_engines.empty() && !old_flight) {  // the original's flight model: wings, engines and drag
        flight(v, T, lin, ang);
        return;
    }
    wings(v, T, lin, ang, com);
    // Propellers push along the body at the centre; a ship's only while it floats. Ships reverse at half power.
    float th = d.ship && !d.plane ? (v.throttle < 0 ? 0.5f * v.throttle : v.throttle) : std::max(0.0f, v.throttle);
    if (d.plane || (d.ship && wet)) bi.AddForce(v.id, T.GetAxisZ() * (th * d.thrust * d.mass));
    const float sp = lin.Length();
    if (land && !wet) {  // PhysicsNode::updatePositionalDragAdvanced: pi / 4 x the two sides of the box, axis by axis
        const Vec3 l = T.Multiply3x3Transposed(lin), a(v.size.GetY() * v.size.GetZ(), v.size.GetX() * v.size.GetZ(), v.size.GetX() * v.size.GetY());
        bi.AddForce(v.id, T.Multiply3x3(l * a) * (-0.785f * d.drag * sp));
    } else bi.AddForce(v.id, -lin * (d.drag * d.mass * sp / 150.0f));
}

// Wings (unverified, docs/formats/vehicles.md): per wing, as acceleration x mass along the wing normal:
//   -kLift * setWingLift * v_n * |v|           angle-of-attack lift and damping
//   -kFlap * setFlapLift * deflection * v_f^2   control surface, deflection in [-1, 1] = input x sign(setAcceleration);
//                                               a positive pitch rotation raises the trailing edge (D3D convention), so it pushes down.
//   This gives c_PIRoll +1 = roll right, c_PIYaw +1 = nose right (as cars), c_PIPitch +1 = nose down (stick forward).
//   +g / n_regulated * min(1, (v_f / kRegulateSpeed)^2)   self-levelling main wings. Every retail regulated wing says 4.91
//      (g / 2), but the Il-2 has one such wing and the SBD three; reading it per wing gives them 0.5 g and 1.5 g, so the
//      regulated wings are taken to hold 1 g together. Unverified.
void Physics::Impl::wings(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang, RVec3 com) {
    // shortcut: placeholder constants, tuned so a Mustang climbs out at ~30 m/s and rolls/pitches briskly.
    // Lift values are tuned for g = 9.82: the Mac client's PhysicsWing / PhysicsFloatingBundle::updatePhysics scale
    // them by the world gravity / 9.82.
    const float kLift = 0.01f * kGravity / 9.82f, kFlap = 0.001f * kGravity / 9.82f, kRegulateSpeed = 30.0f;
    BodyInterface& bi = sys.GetBodyInterface();
    const VehicleDef& d = v.def;
    Vec3 fwd = T.GetAxisZ();
    float n_reg = static_cast<float>(std::count_if(d.wings.begin(), d.wings.end(), [](const WingDef& w) { return w.regulate > 0; }));
    Mat44 inv_inertia = Mat44::sZero();
    {
        BodyLockRead lock(sys.GetBodyLockInterface(), v.id);
        if (lock.Succeeded()) inv_inertia = lock.GetBody().GetInverseInertia();
    }
    for (size_t i = 0; i < d.wings.size(); ++i) {
        const WingDef& w = d.wings[i];
        float in = w.input == 1 ? v.pitch : w.input == 2 ? v.roll : w.input == 3 ? v.steer : 0.0f;
        float step = w.rate * kStep;
        v.deflection[i] += std::clamp(in * w.sign - v.deflection[i], -step, step);
        RVec3 p = T * Vec3(w.pos[0], w.pos[1], w.pos[2]);
        Vec3 n = T.Multiply3x3(Vec3(w.normal[0], w.normal[1], w.normal[2]));
        Vec3 vp = lin + ang.Cross(Vec3(p - com));
        float s = vp.Length(), vn = vp.Dot(n), vf = std::max(0.0f, vp.Dot(fwd));
        // Explicit damping must not overshoot: cap the angle-of-attack force at half of what stops v_n in one step,
        // using the effective mass at the wing (a narrow hull has little roll inertia; uncapped it oscillates).
        Vec3 rn = Vec3(p - com).Cross(n);
        float m_eff = 1.0f / (1.0f / d.mass + rn.Dot(inv_inertia.Multiply3x3(rn)));
        float aoa = -kLift * w.lift * vn * s, cap = 0.5f * std::fabs(vn) / kStep * m_eff / d.mass;
        float a = std::clamp(aoa, -cap, cap) - kFlap * w.flap * v.deflection[i] * vf * vf;
        if (w.regulate > 0) a += kGravity / n_reg * std::min(1.0f, vf * vf / (kRegulateSpeed * kRegulateSpeed));
        bi.AddForce(v.id, n * (a * d.mass), p);
    }
}

// The original's aircraft, from the Mac client (out/re/flight_spec.md; facts read from the decompilation, no code taken).
// Everything is an acceleration: mass enters only the drag. One update a step (its 30 Hz tick).
//   Bundles (RotationalBundle::calculateAndClipAngle): normal mode turns the rate toward input x setMaxSpeed x sign of
//   setAcceleration by at most |setAcceleration| dt, then the angle by the rate; setAutomaticReset moves the angle toward
//   input x setMaxRotation by at most |setAcceleration| dt; clamped to the min/max (wrapped when both are 0).
//   Wings (Wing::handleUpdate, PhysicsWing::updatePhysics, calculateLift): the lift normal is the rest normal turned about
//   the wing's x axis by setFlapLift x deflection / (setWingLift + setFlapLift) - setPitchOffset degrees; with s = v^.n,
//   a = asin s, f = a (45 - |a|) / 22.5^2 under 45 deg: L = 0.0025 k |v|^2 (0.25 s + 0.75 f), k = (wingLift + flapLift) g / 9.82;
//   x (1 - height / 1000) in air (absolute height: airDensityZeroAtHeight's default), x 10 under water; clamped to 200;
//   -L n at the wing. Regulated wings feed back: their next pitch input is (L at |v| along the nose + ratio x the
//   undeflected wing's + setRegulateToLift) x -g / 9.82, clamped to 1.
//   Engines (Engine::handleUpdate, PhysicsEngine::updatePhysics): throttle T = bundle angle / max; rpm += 0.05 (T - fb -
//   0.5 rpm) in [-1, 1.2]; x = rpm - (1 - h) v.fwd / setNoPropellerEffectAtSpeed; y = x|x| + 0.1|rpm|; thrust y x 3.5 x
//   setDifferential along the engine at its place; fb = 0.99 y x ratio / setTorque for the next update. Under water: none.
//   Body (PhysicsNode::updatePhysics): drag -drag / mass |v| sum A_i (v.e_i) e_i with A = pi/4 x the box's two other sides;
//   rotational drag alike on the spin; turning from the summed r x a over the box's unit inertia (sides^2 / 3) x
//   inertiaModifier, axis by axis; both clamped to 1000. shortcut: the box is all parts' at rest, not the geometry's alone.
void Physics::Impl::flight(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang) {
    BodyInterface& bi = sys.GetBodyInterface();
    const VehicleDef& d = v.def;
    const float dt = kStep, g = kGravity, kHeight = 1000.0f;
    const RVec3 root = T.GetTranslation();
    const Vec3 X = T.GetAxisX(), Y = T.GetAxisY(), Z = T.GetAxisZ();
    auto vec = [&](const float* p) { return T.Multiply3x3(Vec3(p[0], p[1], p[2])); };
    auto bundle = [&](float input, float& angle, float& rate, float* excess, float mn, float mx, float speed, float acc, bool reset) {
        if (acc == 0) return;
        float e = input;
        if (excess && *excess * input >= 0) *excess = std::clamp(*excess + input, -40.0f, 40.0f), e = std::clamp(*excess, -1.0f, 1.0f), *excess -= e;
        else if (excess) *excess = 0;
        const float sg = acc > 0 ? 1.0f : -1.0f, step = std::fabs(acc) * dt;
        if (reset) angle += std::clamp(sg * e * mx - angle, -step, step);
        else rate += std::clamp(sg * e * speed - rate, -step, step), angle += rate * dt;
        if (mn == 0 && mx == 0) angle = std::remainder(angle, 360.0f);
        else angle = std::clamp(angle, std::min(mn, mx), std::max(mn, mx));
    };
    auto lift = [](Vec3 vel, Vec3 n, float k) {
        const float sp = vel.Length();
        if (sp <= 0) return 0.0f;
        const float s = std::clamp(vel.Dot(n) / sp, -1.0f, 1.0f), a = std::asin(s) * 57.295776f;
        const float f = std::fabs(a) < 45 ? a * (45 - std::fabs(a)) / 506.25f : 0.0f;
        return 0.0025f * k * sp * sp * (0.25f * s + 0.75f * f);
    };
    Vec3 acc = Vec3::sZero(), tau = Vec3::sZero();
    auto push = [&](Vec3 a, RVec3 at) { acc += a, tau += Vec3(at - root).Cross(a); };
    for (size_t i = 0; i < d.wings.size(); ++i) {
        const WingDef& w = d.wings[i];
        const float in = w.regulated ? v.wing_reg[i] : w.input == 1 ? v.pitch : w.input == 2 ? v.roll : w.input == 3 ? v.steer : 0.0f;
        bundle(in, v.deflection[i], v.wing_rate[i], w.excess ? &v.wing_excess[i] : nullptr, w.mn, w.mx, w.speed, w.acc, w.reset);
        const float sum = w.wing_lift + w.flap_lift, k = sum * g / 9.82f;
        const float tilt = ((sum != 0 ? w.flap_lift * v.deflection[i] / sum : 0.0f) - w.pitch_offset) / 57.29578f;
        const Vec3 ny = vec(w.ay), nz = vec(w.az), n = (ny * std::cos(tilt) + nz * std::sin(tilt)).Normalized();
        const RVec3 p = T * Vec3(w.pos[0], w.pos[1], w.pos[2]);
        const Vec3 vp = lin + ang.Cross(Vec3(p - root));
        const bool under = static_cast<float>(p.GetY()) < water;
        float l = lift(vp, n, k) * (under ? 10.0f : 1.0f - std::clamp(static_cast<float>(p.GetY()) / kHeight, 0.0f, 1.0f));
        push(n * -std::clamp(l, -200.0f, 200.0f), p);
        if (w.regulated) {
            const Vec3 u = Z * vp.Length(), neutral = (ny * std::cos(-w.pitch_offset / 57.29578f) + nz * std::sin(-w.pitch_offset / 57.29578f)).Normalized();
            v.wing_reg[i] = std::clamp((lift(u, n, k) + w.to_regulator * lift(u, neutral, k) + w.regulate) * -g / 9.82f, -1.0f, 1.0f);
        }
    }
    for (size_t i = 0; i < d.plane_engines.size(); ++i) {
        const PlaneEngineDef& e = d.plane_engines[i];
        Vehicle::Prop& pr = v.props[i];
        bundle(v.throttle, pr.angle, pr.rate, nullptr, e.mn, e.mx, e.speed, e.acc, e.reset);
        const float th = e.mx != 0 ? pr.angle / e.mx : 0.0f;
        pr.rpm = std::clamp(pr.rpm + 0.05f * ((th - pr.fb) - 0.5f * pr.rpm), -1.0f, 1.2f);
        const RVec3 p = T * Vec3(e.pos[0], e.pos[1], e.pos[2]);
        if (static_cast<float>(p.GetY()) < water) { pr.rpm = 0, pr.fb = 0; continue; }  // drowned
        const Vec3 f = vec(e.fwd);
        const float h = std::clamp(static_cast<float>(p.GetY()) / kHeight, 0.0f, 1.0f), ratio = 3.5f * e.differential;
        const float x = pr.rpm - (1 - h) * lin.Dot(f) / e.no_prop, y = x * std::fabs(x) + 0.1f * std::fabs(pr.rpm);
        pr.fb = 0.99f * y * ratio / e.torque;
        push(f * (y * ratio), p);
    }
    // Drag on the box, axis by axis (in air; the floats' own drag works on water)
    const float bx = d.box[0], by = d.box[1], bz = d.box[2], kPi4 = 3.14f / 4;
    const float A[3] = {kPi4 * by * bz, kPi4 * bx * bz, kPi4 * bx * by};
    if (d.drag > 0 && d.mass > 0) {
        const float c = -d.drag * lin.Length() / d.mass, cr = -d.drag * ang.Length() / d.mass;
        acc += (X * (A[0] * lin.Dot(X)) + Y * (A[1] * lin.Dot(Y)) + Z * (A[2] * lin.Dot(Z))) * c;
        tau += (X * ((A[1] + A[2]) * ang.Dot(X)) + Y * ((A[0] + A[2]) * ang.Dot(Y)) + Z * ((A[0] + A[1]) * ang.Dot(Z))) * cr;
    }
    if (acc.Length() > 1000) acc = acc.Normalized() * 1000.0f;
    if (tau.Length() > 1000) tau = tau.Normalized() * 1000.0f;
    const float I[3] = {(by * by + bz * bz) / 3 * d.inertia_mod[0], (bx * bx + bz * bz) / 3 * d.inertia_mod[1], (bx * bx + by * by) / 3 * d.inertia_mod[2]};
    const Vec3 dw = (X * (tau.Dot(X) / std::max(I[0], 1e-3f)) + Y * (tau.Dot(Y) / std::max(I[1], 1e-3f)) + Z * (tau.Dot(Z) / std::max(I[2], 1e-3f))) * dt;
    bi.SetLinearAndAngularVelocity(v.id, bi.GetLinearVelocity(v.id) + acc * dt, bi.GetAngularVelocity(v.id) + dw);
}

// Floats (unverified, docs/formats/vehicles.md): each lifts setFloatMaxLift x g / 9.82 x mass x the submerged fraction of its
// column, straight up, and damps vertical motion. Sideways slip of the hull is damped at the centre (a keel), so long
// hulls can still turn on their rudders; forward drag is the template's drag (forces()). Returns whether any float is wet.
bool Physics::Impl::floats(Vehicle& v, const RMat44& T, Vec3 lin, Vec3 ang, RVec3 com) {
    // shortcut: drag rates (1/s) are placeholders; the Refractor drag values only set the top speed (forces()).
    const float kSide = 2.0f, kVertical = 4.0f;
    BodyInterface& bi = sys.GetBodyInterface();
    const VehicleDef& d = v.def;
    if (d.floats.empty()) return false;
    Vec3 side = T.GetAxisX();
    float share = d.mass / static_cast<float>(d.floats.size()), wet_share = 0;
    // A submarine (the original's FloatingBundle, world_rules_spec.md 4.1 / 4.2): the pitch input moves the dive
    // control, which stays where it is left. A float lifts with setFloatMinLift until its foot is that many metres
    // under the surface and with setFloatMaxLift from a metre deeper, so the boat settles at the depth asked for.
    // shortcut: the other ships' floats keep the full lift at any depth, and the vertical drag is the placeholder's.
    for (const FloatDef& f : d.floats)
        if (f.dive_max > 0) {
            v.dive = std::clamp(v.dive + v.pitch * f.dive_speed * kStep, 0.0f, f.dive_max);
            break;
        }
    if (v.dive > 0) bi.ActivateBody(v.id);
    for (const FloatDef& f : d.floats) {
        RVec3 p = T * Vec3(f.pos[0], f.pos[1], f.pos[2]);
        const float foot = water - (static_cast<float>(p.GetY()) - f.height);  // metres under the surface
        float sub = std::clamp(foot / f.height, 0.0f, 1.0f);
        if (sub <= 0) continue;
        wet_share += sub / static_cast<float>(d.floats.size());
        Vec3 vp = lin + ang.Cross(Vec3(p - com));
        float lift = f.lift;
        if (f.dive_max > 0 && !old_sub) {
            const float t = std::clamp(foot - v.dive, 0.0f, 1.0f);
            lift = t * f.lift + (1 - t) * f.min_lift;
        }
        bi.AddForce(v.id, Vec3(0, lift * kGravity / 9.82f * sub * d.mass - kVertical * vp.GetY() * sub * share, 0), p);
    }
    if (wet_share > 0) bi.AddForce(v.id, side * (-kSide * lin.Dot(side) * wet_share * d.mass));
    return wet_share > 0;
}

// Moving parts (drawing only): generic joints, propellers. Absolute inputs drive towards setMin/MaxRotation at
// setMaxSpeed deg/s (back to 0 with setAutomaticReset); mouse-look inputs turn at setMaxSpeed and stop at the limits
// when there are any (turret yaw usually has none).
bool Physics::Impl::animate(Vehicle& v) {
    bool moved = false;
    if (!v.props.empty()) {  // the original's propeller: rpm x 20 deg an update, x 400 when barely turning (PhysicsEngine::updatePhysics)
        const float rpm = v.props[0].rpm;
        v.prop_angle = std::fmod(v.prop_angle + rpm * (std::fabs(rpm) >= 0.08f ? 20.0f : 400.0f), 360.0f);
    } else v.prop_angle = std::fmod(v.prop_angle + (300.0f + 1500.0f * std::max(0.0f, v.throttle)) * kStep, 360.0f);  // shortcut: rpm guessed
    for (size_t n = 0; n < v.joints.size(); ++n) {
        const JointDef& j = v.joints[n];
        if (!j.input[0] && !j.input[1] && !j.input[2]) continue;
        auto& a = v.angle[n];
        const auto was = a;
        for (int i = 0; i < 3; ++i) {
            float in = 0;
            switch (j.input[i]) {
                case JointDef::None: continue;
                case JointDef::Pitch: in = v.pitch; break;
                case JointDef::Roll: in = v.roll; break;
                case JointDef::Yaw: in = v.steer; break;
                case JointDef::Throttle: in = v.throttle; break;
                case JointDef::LookX: in = static_cast<size_t>(j.seat) < v.looks.size() ? v.looks[static_cast<size_t>(j.seat)][0] : 0.0f; break;
                case JointDef::LookY: in = static_cast<size_t>(j.seat) < v.looks.size() ? v.looks[static_cast<size_t>(j.seat)][1] : 0.0f; break;
            }
            in *= j.sign[i];
            float lo = std::min(j.mn[i], j.mx[i]), hi = std::max(j.mn[i], j.mx[i]), step = j.speed[i] * kStep;
            if (j.input[i] == JointDef::LookX || j.input[i] == JointDef::LookY) {
                a[i] += in * step;
                if (lo < hi) a[i] = std::clamp(a[i], lo, hi);
                else a[i] = std::remainder(a[i], 360.0f);
                continue;
            }
            if (in == 0 && !j.reset) continue;
            float target = in > 0 ? in * hi : -in * lo;
            a[i] += std::clamp(target - a[i], -step, step);
        }
        moved |= a != was;
    }
    return moved;
}

// Whether the vehicle may stay out of this step; wakes it when something touched it.
bool Physics::Impl::rest(Vehicle& v) {
    const bool touched = v.throttle != 0 || v.steer != 0 || v.pitch != 0 || v.roll != 0 ||
                         std::any_of(v.looks.begin(), v.looks.end(), [](const auto& l) { return l[0] != 0 || l[1] != 0; });
    if (v.def.fixed) return v.parked = !touched || v.gone, true;  // no forces; its gun turns while aimed (animate)
    if (v.parked && !touched && !sys.GetBodyInterface().IsActive(v.id)) return true;
    if (v.parked || touched) v.parked = false, v.still = 0;
    return false;
}

void Physics::look(int vehicle, float x, float y, int seat) {
    auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    if (seat < 0 || seat > 64) return;
    if (v.looks.size() <= static_cast<size_t>(seat)) v.looks.resize(static_cast<size_t>(seat) + 1, {0.0f, 0.0f});
    v.looks[static_cast<size_t>(seat)] = {std::clamp(x, -1.0f, 1.0f), std::clamp(y, -1.0f, 1.0f)};
}

Mat4 Physics::joint(int vehicle, const std::string& name, int occurrence) const {
    const auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    auto it = v.joint_index.find({name, occurrence});
    return it == v.joint_index.end() ? Mat4::identity() : joint(vehicle, it->second);
}

int Physics::joint_index(int vehicle, const std::string& name, int occurrence) const {
    const auto& all = p_->vehicles.at(static_cast<size_t>(vehicle)).joint_index;
    auto it = all.find({name, occurrence});
    return it == all.end() ? -1 : it->second;
}

size_t Physics::vehicles() const { return p_->vehicles.size(); }
bool Physics::parked(int vehicle) const { return p_->vehicles.at(static_cast<size_t>(vehicle)).parked; }

Mat4 Physics::joint(int vehicle, int index) const {
    const auto& v = p_->vehicles.at(static_cast<size_t>(vehicle));
    const JointDef& j = v.joints.at(static_cast<size_t>(index));
    Mat4 m = Mat4::identity();
    if (j.wheel >= 0 && static_cast<size_t>(j.wheel) < v.wheel_spin.size())
        m = translate(0, v.wheel_offset[static_cast<size_t>(j.wheel)], 0) * rotation_ypr(0, v.wheel_spin[static_cast<size_t>(j.wheel)], 0);
    if (j.wing >= 0 && static_cast<size_t>(j.wing) < v.deflection.size())
        m = m * rotation_ypr(0, v.deflection[static_cast<size_t>(j.wing)] * (v.def.plane ? 1.0f : v.def.wings[static_cast<size_t>(j.wing)].range), 0);
    if (j.propeller) m = m * rotation_ypr(0, 0, v.prop_angle);
    const auto& a = v.angle[static_cast<size_t>(index)];
    if (a[0] != 0 || a[1] != 0 || a[2] != 0) m = m * rotation_ypr(a[0], a[1], a[2]);
    return m;
}

// Nearest armour triangle along a ray (vehicle space, Moller-Trumbore); its material, or -1.
int Physics::Impl::armor(const Vehicle& v, RVec3 from, Vec3 dir) const {
    RMat44 inv = sys.GetBodyInterface().GetWorldTransform(v.id).InversedRotationTranslation();
    Vec3 o = Vec3(inv * from), d = inv.Multiply3x3(dir);
    const std::vector<float>& a = v.def.armor;
    float best = 1e30f;
    int mat = -1;
    for (size_t t = 0; t + 8 < a.size(); t += 9) {
        Vec3 p0(a[t], a[t + 1], a[t + 2]), e1 = Vec3(a[t + 3], a[t + 4], a[t + 5]) - p0, e2 = Vec3(a[t + 6], a[t + 7], a[t + 8]) - p0;
        Vec3 h = d.Cross(e2);
        float det = e1.Dot(h);
        if (std::fabs(det) < 1e-9f) continue;
        Vec3 s = o - p0;
        float u = s.Dot(h) / det;
        if (u < 0 || u > 1) continue;
        Vec3 q = s.Cross(e1);
        float w = d.Dot(q) / det, dist = e2.Dot(q) / det;
        if (w < 0 || u + w > 1 || dist < 0 || dist >= best) continue;
        best = dist, mat = v.def.armor_material[t / 9];
    }
    return mat;
}

// shortcut: no drag, full gravity; shots stop at the first contact (grenades do not bounce).
void Physics::Impl::projectiles() {
    Vec3 g = sys.GetGravity();
    for (size_t i = 0; i < shots.size();) {
        Shot& s = shots[i];
        s.ttl -= kStep;
        Vec3 v1 = s.v + g * (kStep * s.gravity), step = (s.v + v1) * (0.5f * kStep);
        bool done = s.ttl <= 0;
        // A bullet's last step covers only the time it had left (a knife's blow lives 0.0665 s: two steps would be
        // 0.0667, so it reached 1.7 m of its 3.3)
        if (done && s.ttl > -kStep + 1e-5f && !s.bounce && s.radius <= 0) step *= (s.ttl + kStep) / kStep, done = false;
        if (!done && s.resting) {
            ++i;
            continue;
        }
        if (!done) {
            BodyID ignore = s.ignore >= 0 && static_cast<size_t>(s.ignore) < vehicles.size() ? vehicles[static_cast<size_t>(s.ignore)].id : BodyID();
            BodyID ignore_c = s.ignore_character >= 0 && static_cast<size_t>(s.ignore_character) < soldiers.size()
                                  ? soldiers[static_cast<size_t>(s.ignore_character)].ch->GetInnerBodyID() : BodyID();
            struct Two final : BodyFilter {
                BodyID a, b, c;
                bool ShouldCollide(const BodyID& id) const override { return id != a && id != b && id != c; }
                bool ShouldCollideLocked(const Body& body) const override { return ShouldCollide(body.GetID()); }
            } filter;
            filter.a = ignore, filter.b = ignore_c;
            if (s.ignore >= 0 && static_cast<size_t>(s.ignore) < vehicles.size()) filter.c = vehicles[static_cast<size_t>(s.ignore)].deck;
            RRayCast ray{RVec3(s.p), step};
            RayCastResult hit;
            Physics::Hit h;
            h.material = s.material, h.material2 = s.material2, h.tag = s.tag, h.radius = s.radius, h.shot = s.id;
            if (s.bounce && sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotShip{}, filter)) {
                // shortcut: restitution 0.3, tangential speed kept at 60 %; rests below 1 m/s (on moving vehicles too)
                RVec3 at = ray.GetPointOnRay(hit.mFraction);
                Vec3 n = -step.Normalized();
                {
                    BodyLockRead lock(sys.GetBodyLockInterface(), hit.mBodyID);
                    if (lock.Succeeded()) n = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, at);
                }
                Vec3 vn = n * v1.Dot(n), vt = v1 - vn;
                s.p = Vec3(at) + n * 0.05f, s.v = vt * 0.6f - vn * 0.3f, s.ignore = -1, s.ignore_character = -1;
                if (s.v.Length() < 1.0f) s.resting = true, s.v = Vec3::sZero();
                ++i;
                continue;
            } else if (s.bounce && s.p.GetY() + step.GetY() < water) {
                s.resting = true, s.v = Vec3::sZero(), s.p.SetY(water);  // shortcut: floats on the surface
                ++i;
                continue;
            } else if (!s.bounce && sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotSoft{}, filter)) {  // bullets and shells pass barbed wire (the user's choice)
                RVec3 at = ray.GetPointOnRay(hit.mFraction);
                for (size_t k = 0; k < soldiers.size(); ++k)
                    if (soldiers[k].ch->GetInnerBodyID() == hit.mBodyID) {
                        h.character = static_cast<int>(k);
                        h.height = static_cast<float>(at.GetY() - soldiers[k].ch->GetPosition().GetY());
                    }
                for (size_t k = 0; k < vehicles.size(); ++k)
                    if (vehicles[k].id == hit.mBodyID || (!vehicles[k].deck.IsInvalid() && vehicles[k].deck == hit.mBodyID)) {
                        h.vehicle = static_cast<int>(k);
                        // From just outside the hull through it: the armour face the shell meets.
                        Vec3 dir = step.Normalized();
                        h.armor = armor(vehicles[k], at - dir * 1.0f, dir);
                    }
                for (int k = 0; k < 3; ++k) h.pos[k] = static_cast<float>(at[static_cast<uint>(k)]);
                hits.push_back(h), done = true;
            } else if (s.p.GetY() + step.GetY() < water) {
                Vec3 at = s.p + step * ((s.p.GetY() - water) / std::max(1e-6f, -step.GetY()));
                h.pos[0] = at.GetX(), h.pos[1] = water, h.pos[2] = at.GetZ();
                hits.push_back(h), done = true;
            }
        }
        if (done && s.ttl <= 0 && s.radius > 0) {  // fuse ran out (grenades): explodes where it is
            Physics::Hit h;
            h.material = s.material, h.material2 = s.material2, h.tag = s.tag, h.radius = s.radius, h.shot = s.id;
            h.pos[0] = s.p.GetX(), h.pos[1] = s.p.GetY(), h.pos[2] = s.p.GetZ();
            hits.push_back(h);
        }
        if (done) {
            shots[i] = shots.back(), shots.pop_back();
            continue;
        }
        s.p += step, s.v = v1;
        ++i;
    }
}

int Physics::fire(const float pos[3], const float vel[3], int material, int material2, float ttl, int ignore_vehicle,
                  int ignore_character, int tag, float radius, bool bounce, float gravity) {
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(pos[k]) || !std::isfinite(vel[k])) return -1;
    int id = p_->next_shot++;
    // Lifetimes up to 6 minutes: mines (360 s) and explosive packs (240 s) wait that long.
    p_->shots.push_back({Vec3(pos[0], pos[1], pos[2]), Vec3(vel[0], vel[1], vel[2]), material, material2, ignore_vehicle,
                         ignore_character, std::clamp(ttl, 0.0f, 360.0f), tag, std::max(0.0f, radius), bounce, gravity, id});
    return id;
}

bool Physics::shot_position(int id, float out[3]) const {
    for (auto& s : p_->shots)
        if (s.id == id) {
            out[0] = s.p.GetX(), out[1] = s.p.GetY(), out[2] = s.p.GetZ();
            return true;
        }
    return false;
}

void Physics::explode(int id) {
    for (auto& s : p_->shots)
        if (s.id == id) s.ttl = 0, s.resting = false;
}

std::vector<Physics::Hit> Physics::take_hits() { return std::exchange(p_->hits, {}); }

int Physics::turned_back() const { return p_->turned_back.load(); }

bool Physics::line_of_sight(const float a[3], const float b[3], int ignore_character, int target_character, int target_vehicle,
                            int ignore_vehicle) const {
    auto inner = [&](int c) {
        return c >= 0 && static_cast<size_t>(c) < p_->soldiers.size() ? p_->soldiers[static_cast<size_t>(c)].ch->GetInnerBodyID() : BodyID();
    };
    struct Four final : BodyFilter {
        BodyID a, b, c, d, e, f;
        bool ShouldCollide(const BodyID& id) const override { return id != a && id != b && id != c && id != d && id != e && id != f; }
        bool ShouldCollideLocked(const Body& body) const override { return ShouldCollide(body.GetID()); }
    } filter;
    auto body = [&](int v) { return v >= 0 && static_cast<size_t>(v) < p_->vehicles.size() ? p_->vehicles[static_cast<size_t>(v)].id : BodyID(); };
    auto deck = [&](int v) { return v >= 0 && static_cast<size_t>(v) < p_->vehicles.size() ? p_->vehicles[static_cast<size_t>(v)].deck : BodyID(); };
    filter.a = inner(ignore_character), filter.b = inner(target_character), filter.c = body(target_vehicle), filter.d = body(ignore_vehicle);
    filter.e = deck(target_vehicle), filter.f = deck(ignore_vehicle);
    RRayCast ray{RVec3(a[0], a[1], a[2]), Vec3(b[0] - a[0], b[1] - a[1], b[2] - a[2])};
    RayCastResult hit;
    return !p_->sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotSoft{}, filter);  // seen through barbed wire, as bullets pass it
}

int Physics::footing(float x, float z, float from_y, float lowest, float& y) const {
    struct Fixed final : BodyFilter {
        bool ShouldCollideLocked(const Body& b) const override { return b.IsStatic(); }
    } fixed;
    const PhysicsMaterial* deadly = p_->steps.deadly;
    bool terrain = false;
    auto down = [&](float from, float& at, bool& kill) {  // the first fixed surface under `from`
        if (from <= lowest) return false;
        RRayCast ray{RVec3(x, from, z), Vec3(0, lowest - from, 0)};
        RayCastResult hit;
        if (!p_->sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotSoft{}, fixed)) return false;
        at = from + (lowest - from) * hit.mFraction;
        BodyLockRead lock(p_->sys.GetBodyLockInterface(), hit.mBodyID);
        kill = deadly && lock.Succeeded() && lock.GetBody().GetShape()->GetMaterial(hit.mSubShapeID2) == deadly;
        terrain = lock.Succeeded() && lock.GetBody().GetShape()->GetSubType() == EShapeSubType::HeightField;
        return true;
    };
    auto room = [&](float at) {  // a soldier's height free over it
        RRayCast ray{RVec3(x, at + 0.3f, z), Vec3(0, 1.5f, 0)};
        RayCastResult hit;
        return !p_->sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotSoft{}, fixed);
    };
    float from = from_y, at = 0;
    bool kill = false;
    for (int k = 0; k < 12 && down(from, at, kill); ++k, from = at - 0.05f) {
        if (kill) return -1;
        if (!room(at)) continue;
        // The terrain with such a face buried under it and something fixed overhead: the ground hidden inside a
        // sealed part (Omaha's concrete stands 2 m over it). Under the open sky it is the earth banked against the
        // building, and under a floor of the building itself the face is where it belongs.
        if (terrain) {
            RRayCast up{RVec3(x, at + 0.3f, z), Vec3(0, 6, 0)};
            RayCastResult roof;
            float under = 0;
            if (p_->sys.GetNarrowPhaseQuery().CastRay(up, roof, {}, NotSoft{}, fixed) && down(at - 0.05f, under, kill) && kill) return -1;
        }
        return y = at, 1;
    }
    return 0;
}

void Physics::projectiles(std::vector<float>& out) const {
    out.clear();
    for (auto& s : p_->shots) out.insert(out.end(), {s.p.GetX(), s.p.GetY(), s.p.GetZ(), s.v.GetX(), s.v.GetY(), s.v.GetZ()});
}

void Physics::projectile_ids(std::vector<int>& out) const {
    out.clear();
    for (auto& s : p_->shots) out.push_back(s.id);
}

// Jump and air movement follow the original (soldier_kit_spec.md); shortcut: the swimming depth is a placeholder.
void Physics::Impl::soldier(Soldier& s, TempAllocator& temp, float every) {
    CharacterVirtual& ch = *s.ch;
    // Standing still on the ground: every fourth step is enough to notice a vehicle pushing or the ground going away.
    const float dt = kStep * every;
    s.since_placed += dt;
    const bool idle = s.want.IsNearZero() && s.push.IsNearZero() && s.through.empty() && !s.jump && s.fall == 0 && s.chute == 0 && !s.swimming && s.ladder == 0 &&
                      ch.GetGroundState() == CharacterBase::EGroundState::OnGround && ch.GetGroundVelocity().IsNearZero();
    s.idle = idle ? s.idle + 1 : 0;
    if (s.idle > 10 && s.idle % std::max(1, static_cast<int>(2 / every))) return;
    Vec3 g = sys.GetGravity(), vel = ch.GetLinearVelocity();
    Vec3 v = Vec3(0, vel.GetY(), 0);
    bool flying = false;
    if (ch.GetGroundState() == CharacterBase::EGroundState::OnGround && vel.GetY() - ch.GetGroundVelocity().GetY() < 0.1f) {
        if (s.fall > 3) ++s.landings;
        const float at_y = static_cast<float>(ch.GetPosition().GetY());
        if (s.fall > 0) {
            s.land_water = false;
            const float sp = s.air_v.Length();
            s.land_speed = sp, s.land_cos = sp > 1e-3f ? std::fabs(s.air_v.Dot(ch.GetGroundNormal())) / sp : 1.0f;
            s.land_drop = s.has_y ? s.last_y - at_y : 0.0f;
        }
        s.last_y = at_y, s.has_y = true;
        if (s.fall > 0) s.landing = s.fall, s.fall = 0;
        s.chute = 0;
        v = ch.GetGroundVelocity();
        // The original's jump: 6 m/s x the ground normal's height x min(1, 1 + normal . walking direction), so less
        // when jumping into a slope (soldier_kit_spec.md 1.4).
        if (s.jump) {
            const Vec3 n = ch.GetGroundNormal(), w = s.want.NormalizedOr(Vec3::sZero());
            v += Vec3(0, 6.0f * std::max(0.0f, n.GetY()) * std::clamp(1.0f + n.Dot(w), 0.0f, 1.0f), 0), ++s.jumps;
        }
        // Standing, gravity is not applied: a push lifts only by what it has over gravity (the pack's passive 7.7 m/s2
        // leaves the soldier on the ground).
        s.push.SetY(std::max(0.0f, s.push.GetY() + g.GetY() * dt));
    } else if (ch.GetGroundState() == CharacterBase::EGroundState::InAir && !s.swimming && s.ladder == 0) {
        // Free of the ground it keeps its velocity; the stick only pushes at 0.75 x the walking velocity a second, and
        // not at all under a parachute.
        flying = true;
        v = vel + (g + s.air + (s.chute > 0 ? Vec3::sZero() : 0.75f * s.want)) * dt;
        const float k = s.chute > 0 ? s.chute : s.drag;
        v *= std::max(0.0f, 1 - k * v.Length() * dt);
        s.fall = std::max(0.0f, -v.GetY()), s.air_v = v;
        // The height a fall counts from is the highest point since the last touch (the original's Armor keeps it so):
        // a soldier thrown up by a blast falls from where the throw ended.
        if (s.has_y) s.last_y = std::max(s.last_y, static_cast<float>(ch.GetPosition().GetY()));
    } else {  // on ground too steep to stand on, in water, on a ladder: steered as on the ground
        v += g * dt;
        s.fall = std::max(0.0f, -v.GetY()), s.air_v = v;
        if (s.swimming || s.ladder != 0) s.last_y = static_cast<float>(ch.GetPosition().GetY()), s.has_y = true;
    }
    v += s.push, s.push = Vec3::sZero();
    float feet = static_cast<float>(ch.GetPosition().GetY());
    // Ladders: within 0.6 m of a ladder's box (feet from 0.5 m below its foot to its top), walking towards it climbs,
    // walking away while off the ground climbs down, standing still holds on. shortcut: 2.5 m/s and the reach are
    // guesses; the original's ladder rules (c_CGLadders) are unread.
    const int was = s.ladder;
    s.ladder = 0;
    Vec3 move = s.want;
    {
        const bool grounded = ch.GetGroundState() == CharacterBase::EGroundState::OnGround;
        // One ladder box in its own frame: p the feet and w the wish in that frame, up its upward axis in the world, base
        // the frame's velocity (a ship's ladders move with it). True if the soldier is on it.
        auto climb = [&](const float* lo, const float* hi, Vec3 p, Vec3 w, Vec3 up, Vec3 base) {
            const float lf = p.GetY(), px = p.GetX(), pz = p.GetZ();
            if (lf < lo[1] - 0.5f || lf > hi[1]) return false;
            float cx = std::clamp(px, lo[0], hi[0]), cz = std::clamp(pz, lo[2], hi[2]);
            if ((px - cx) * (px - cx) + (pz - cz) * (pz - cz) > 0.36f) return false;
            float tx = (lo[0] + hi[0]) / 2 - px, tz = (lo[2] + hi[2]) / 2 - pz;
            float wx = w.GetX(), wz = w.GetZ(), toward = wx * tx + wz * tz;
            float wl = std::sqrt(wx * wx + wz * wz);
            // Up, held at the ladder until its last metre, where it steps off on top. Climbing up in the last 1.5 m it goes
            // on up whichever way it faces: past the ladder's middle there, "away from the ladder" took it back down.
            if (wl > 0.5f && (toward > 0 || (was == 1 && lf > hi[1] - 1.5f))) {
                v = base + up * 2.5f, s.ladder = 1;
                if (lf < hi[1] - 1) move = Vec3::sZero();
            }
            else if (wl > 0.5f && !grounded) v = base - up * 2.5f, s.ladder = -1, move = Vec3::sZero();
            else if (!grounded) v = base, s.ladder = 2;
            else return true;  // standing at its foot: walks as usual
            s.fall = 0, s.jump = false;
            return true;
        };
        const Vec3 pos = ch.GetPosition();
        bool on = false;
        for (const Ladder& l : ladders)
            if ((on = climb(l.lo, l.hi, pos, s.want, Vec3::sAxisY(), Vec3::sZero()))) break;
        // Ladders built into ships (VehicleDef::ladders, ship space).
        const BodyInterface& bi = sys.GetBodyInterface();
        for (size_t i = 0; i < vehicles.size() && !on; ++i) {
            const Vehicle& vh = vehicles[i];
            if (vh.def.ladders.empty() || vh.gone) continue;
            RVec3 at;
            Quat q;
            bi.GetPositionAndRotation(vh.id, at, q);
            const Vec3 d = Vec3(pos - at);
            if (d.LengthSq() > 300.0f * 300.0f) continue;
            const Quat iq = q.Conjugated();
            const Vec3 lp = iq * d, lw = iq * s.want, up = q * Vec3::sAxisY();
            const Vec3 base = vh.parked ? Vec3::sZero() : bi.GetPointVelocity(vh.id, pos);
            for (size_t k = 0; k + 5 < vh.def.ladders.size() && !on; k += 6) on = climb(&vh.def.ladders[k], &vh.def.ladders[k + 3], lp, lw, up, base);
        }
    }
    const bool swam = s.swimming;
    s.swimming = feet < water - (s.swimming ? 1.1f : 1.3f);  // around the 1.4 m hold depth, with a margin against flicker
    // Falling into water deep enough to swim is a landing too (the original's land-or-water rule), against the surface.
    if (s.swimming && !swam && s.fall > 0) {
        const float sp = s.air_v.Length();
        s.land_speed = sp, s.land_cos = sp > 1e-3f ? std::fabs(s.air_v.GetY()) / sp : 1.0f, s.land_drop = s.has_y ? s.last_y - feet : 0.0f;
        s.land_water = true, s.landing = s.fall;
    }
    if (feet < water - 1.4f) v.SetY(std::max(v.GetY(), (water - 1.4f - feet) * 2.0f)), s.fall = 0, s.chute = 0;  // swim: head above the surface
    s.jump = false;
    if (flying && s.ladder == 0 && !s.swimming) move = Vec3::sZero();
    ch.SetLinearVelocity(v + move + s.apart);
    CharacterVirtual::ExtendedUpdateSettings es;
    struct Through : BodyFilter {
        const std::vector<BodyID>& ids;
        explicit Through(const std::vector<BodyID>& i) : ids(i) {}
        bool ShouldCollide(const BodyID& b) const override { return std::find(ids.begin(), ids.end(), b) == ids.end(); }
    };
    if (s.through.empty()) ch.ExtendedUpdate(dt, g, es, sys.GetDefaultBroadPhaseLayerFilter(kSoldier), sys.GetDefaultLayerFilter(kSoldier), {}, {}, temp);
    else ch.ExtendedUpdate(dt, g, es, sys.GetDefaultBroadPhaseLayerFilter(kSoldier), sys.GetDefaultLayerFilter(kSoldier), Through(s.through), {}, temp);
}

namespace {
Ref<Shape> soldier_shape(int posture) {  // a capsule of radius 0.3 standing on the feet
    float h = posture == 2 ? 0.7f : posture == 1 ? 1.2f : 1.8f;
    return new RotatedTranslatedShape(Vec3(0, h / 2, 0), Quat::sIdentity(), new CapsuleShape(h / 2 - 0.3f, 0.3f));
}
}  // namespace

void Physics::character_air(int character, float drag_k, float ax, float ay, float az) {
    auto& s = p_->soldiers.at(static_cast<size_t>(character));
    s.drag = std::clamp(drag_k, 0.0f, 10.0f), s.air = Vec3(ax, ay, az);
}
void Physics::character_velocity(int character, float out[3]) const {
    const Vec3 v = p_->soldiers.at(static_cast<size_t>(character)).ch->GetLinearVelocity();
    out[0] = v.GetX(), out[1] = v.GetY(), out[2] = v.GetZ();
}
void Physics::character_push(int character, float dvx, float dvy, float dvz) {
    p_->soldiers.at(static_cast<size_t>(character)).push += Vec3(dvx, dvy, dvz);
}
void Physics::open_parachute(int character, float k) { p_->soldiers.at(static_cast<size_t>(character)).chute = std::max(0.0f, k); }
bool Physics::parachute_open(int character) const { return p_->soldiers.at(static_cast<size_t>(character)).chute > 0; }
void Physics::add_ladder(const float lo[3], const float hi[3]) { p_->ladders.push_back({{lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}}); }
size_t Physics::ladders() const { return p_->ladders.size(); }
int Physics::character_ladder(int character) const { return p_->soldiers.at(static_cast<size_t>(character)).ladder; }
bool Physics::character_climbing(int character) const { int l = character_ladder(character); return l == 1 || l == -1; }
bool Physics::character_swimming(int character) const { return p_->soldiers.at(static_cast<size_t>(character)).swimming; }
void Physics::character_steps(int character, unsigned& jumps, unsigned& landings) const {
    const auto& s = p_->soldiers.at(static_cast<size_t>(character));
    jumps = s.jumps, landings = s.landings;
}
float Physics::take_landing(int character) { return std::exchange(p_->soldiers.at(static_cast<size_t>(character)).landing, 0.0f); }

bool Physics::set_posture(int character, int posture) {
    auto& s = p_->soldiers.at(static_cast<size_t>(character));
    posture = std::clamp(posture, 0, 2);
    if (posture == s.posture) return true;
    Ref<Shape> sh = soldier_shape(posture);
    IgnoreSingleBodyFilter self(s.ch->GetInnerBodyID());
    // Getting lower always fits; getting up must not push into anything.
    if (!s.ch->SetShape(sh, posture > s.posture ? 1e6f : 0.01f, p_->sys.GetDefaultBroadPhaseLayerFilter(kSoldier),
                        p_->sys.GetDefaultLayerFilter(kSoldier), self, {}, p_->temp))
        return false;
    s.ch->SetInnerBodyShape(sh);
    s.posture = posture, s.idle = 0;
    return true;
}

int Physics::add_character(float x, float y, float z) {
    Ref<CharacterVirtualSettings> cs = new CharacterVirtualSettings();
    cs->mShape = soldier_shape(0);
    cs->mMaxSlopeAngle = DegreesToRadians(50.0f);
    cs->mInnerBodyShape = cs->mShape;  // a body in the broad phase, so projectiles can hit soldiers
    cs->mInnerBodyLayer = kInner;
    Impl::Soldier s;
    s.ch = new CharacterVirtual(cs, RVec3(x, y, z), Quat::sIdentity(), &p_->sys);
    s.ch->SetListener(&p_->steps);
    // Jolt keeps this body awake for sensors, which there are none of: awake, every soldier looked for contacts in every
    // step. Asleep it still stops shots, rays and vehicles.
    p_->sys.GetBodyInterface().DeactivateBody(s.ch->GetInnerBodyID());
    p_->soldiers.push_back(s);
    return static_cast<int>(p_->soldiers.size() - 1);
}

void Physics::walk(int character, float vx, float vz, bool jump) {
    auto& s = p_->soldiers.at(static_cast<size_t>(character));
    s.want = Vec3(std::isfinite(vx) ? vx : 0.0f, 0, std::isfinite(vz) ? vz : 0.0f);
    s.jump = s.jump || jump;
}

void Physics::place_character(int character, float x, float y, float z, bool keep_footing) {
    auto& s = p_->soldiers.at(static_cast<size_t>(character));
    s.ch->SetPosition(RVec3(x, y, z));
    s.ch->SetLinearVelocity(Vec3::sZero());
    s.idle = 0, s.fall = 0, s.has_y = keep_footing && s.has_y, s.since_placed = 0;
    if (keep_footing && s.has_y) s.last_y = y;
}

void Physics::set_character_active(int character, bool active) {
    auto& s = p_->soldiers.at(static_cast<size_t>(character));
    s.active = active;
    // Its inner body would still stop shots and vehicles: park it with the character far below the world.
    if (!active) s.ch->SetPosition(RVec3(s.ch->GetPosition().GetX(), -10000, s.ch->GetPosition().GetZ()));
}

void Physics::kill_character(int character) { set_character_active(character, false); }

void Physics::character_position(int character, float out[3]) const {
    RVec3 p = p_->soldiers.at(static_cast<size_t>(character)).ch->GetPosition();
    out[0] = static_cast<float>(p.GetX()), out[1] = static_cast<float>(p.GetY()), out[2] = static_cast<float>(p.GetZ());
}

bool Physics::character_on_ground(int character) const { return p_->soldiers.at(static_cast<size_t>(character)).ch->IsSupported(); }

void Physics::step(float dt) {
    // A picture that took about a step gets exactly one, so that motion is even at 30 pictures a second.
    if (dt > 0.85f * kStep && dt < 1.15f * kStep && p_->acc < 0.5f * kStep) p_->acc = kStep;
    else p_->acc = std::min(p_->acc + dt, 4 * kStep);  // a long frame drops time rather than spiralling
    const int due = static_cast<int>(p_->acc / kStep);
    for (int sub = 0; p_->acc >= kStep; ++sub) {
        auto last = std::chrono::steady_clock::now();
        float laps[5] = {};
        int lap_no = 0;
        auto lap = [&](float& ms) {
            auto t = std::chrono::steady_clock::now();
            const float took = std::chrono::duration<float, std::milli>(t - last).count();
            ms += took, laps[lap_no++] = took, last = t;
            if (lap_no == 5)
                if (const float all = laps[0] + laps[1] + laps[2] + laps[3] + laps[4]; all > cost.top) cost.top = all, std::copy(laps, laps + 5, cost.top_parts);
        };
        ++cost.steps;
        p_->turn.clear();
        for (size_t i = 0; i < p_->vehicles.size(); ++i) {
            if (p_->steps.deadly) p_->deadly(p_->vehicles[i]);
            if (!p_->rest(p_->vehicles[i])) p_->turn.push_back(static_cast<int>(i));
        }
        // Each vehicle's forces read the world and touch only that vehicle.
        auto push = [&](int i) { p_->forces(p_->vehicles[static_cast<size_t>(p_->turn[static_cast<size_t>(i)])]); };
        if (const int n = static_cast<int>(p_->turn.size()); parallel && n > 1) parallel(n, push);
        else
            for (int i = 0; i < n; ++i) push(i);
        lap(cost.forces);
        for (auto& v : p_->vehicles)
            if (!v.parked && p_->animate(v)) v.still = 0;
        lap(cost.animate);
        const bool once = soldiers_once && due > 1;
        const int every = std::max(1, soldier_every) * (once ? due : 1);
        // Each soldier is its own character: they only read the world and push what they touch, which Jolt locks.
        auto walk = [&](int i) {
            const int who = p_->turn[static_cast<size_t>(i)];
            Impl::Soldier& s = p_->soldiers[static_cast<size_t>(who)];
            for (size_t k = 0;; k = (k + 1) % p_->lanes.size())
                if (!p_->lanes[k].busy.test_and_set(std::memory_order_acquire)) {
                    if (who) p_->soldier(s, p_->lanes[k].temp, static_cast<float>(every));
                    else p_->soldier(s, p_->lanes[k].temp, 0.5f), p_->soldier(s, p_->lanes[k].temp, 0.5f);  // the player: 60 a second
                    return p_->lanes[k].busy.clear(std::memory_order_release);
                }
        };
        // Several soldiers come in at one spawn point in the same wave, as in the original (a usable point is drawn at
        // random, world_rules: BFSpawnGroup::getSpawnPoint). Capsules pressed that deep into each other cost 50 times a
        // usual step each until they were pushed apart (measured: Kursk, 57 soldiers, 20 ms on the PC and 180-280 ms on
        // the Vita, at every wave). Within half a radius of each other they do not touch; they slide apart at 1.5 m/s,
        // through the usual movement, so walls still hold them, and touch again from there.
        {
            std::vector<Impl::Soldier>& all = p_->soldiers;
            for (Impl::Soldier& s : all) s.through.clear(), s.apart = Vec3::sZero();
            std::vector<float>& at = p_->soldier_at;  // x, y, z of each; the inactive far away
            at.resize(all.size() * 3);
            for (size_t i = 0; i < all.size(); ++i) {
                const RVec3 a = all[i].ch->GetPosition();
                at[i * 3] = all[i].active ? static_cast<float>(a.GetX()) : 1e9f + static_cast<float>(i) * 10, at[i * 3 + 1] = static_cast<float>(a.GetY()), at[i * 3 + 2] = static_cast<float>(a.GetZ());
            }
            for (size_t i = 0; i < all.size(); ++i) {
                if (!all[i].active) continue;
                for (size_t k = i + 1; k < all.size(); ++k) {
                    const float dx = at[k * 3] - at[i * 3], dz = at[k * 3 + 2] - at[i * 3 + 2];
                    if (dx * dx + dz * dz > 0.3f * 0.3f || std::fabs(at[k * 3 + 1] - at[i * 3 + 1]) > 1.8f) continue;
                    Vec3 way(dx, 0, dz);
                    if (way.LengthSq() < 1e-6f) way = Vec3(std::sin(static_cast<float>(i * 7 + k) * 2.4f), 0, std::cos(static_cast<float>(i * 7 + k) * 2.4f));
                    way = way.Normalized() * 1.5f;
                    all[i].through.push_back(all[k].ch->GetInnerBodyID()), all[k].through.push_back(all[i].ch->GetInnerBodyID());
                    all[i].apart -= way, all[k].apart += way;
                }
            }
            for (Impl::Soldier& s : all)
                if (const float l = s.apart.Length(); l > 1.5f) s.apart *= 1.5f / l;
        }
        p_->turn.clear();
        if (++p_->ticks % 32 == 0)  // a vehicle that touched a soldier woke that body
            for (auto& s : p_->soldiers) p_->sys.GetBodyInterface().DeactivateBody(s.ch->GetInnerBodyID());
        for (size_t i = 0; i < p_->soldiers.size(); ++i)
            if (p_->soldiers[i].active && (!i || (once ? sub == 0 : (p_->ticks + i) % static_cast<unsigned>(every) == 0))) p_->turn.push_back(static_cast<int>(i));
        const int n = static_cast<int>(p_->turn.size());
        if (parallel && n > 1) parallel(n, walk);
        else
            for (int i = 0; i < n; ++i) walk(i);
        lap(cost.soldiers);
        p_->projectiles();
        lap(cost.shots);
        const size_t known = p_->crashes.size();
        p_->sys.Update(kStep, 1, &p_->temp, jobs ? jobs : &p_->jobs);
        std::sort(p_->crashes.begin() + static_cast<std::ptrdiff_t>(known), p_->crashes.end(), [](const Crash& a, const Crash& b) {  // whichever thread was first
            return std::tie(a.vehicle, a.pos[0], a.pos[1], a.pos[2]) < std::tie(b.vehicle, b.pos[0], b.pos[1], b.pos[2]);
        });
        lap(cost.bodies);
        BodyInterface& bi = p_->sys.GetBodyInterface();
        for (size_t i = 0; i < p_->vehicles.size(); ++i) {  // splashing down: the speed it entered the water with
            auto& v = p_->vehicles[i];
            if (v.parked || v.def.fixed) continue;
            if (const bool fast = !v.def.ship && bi.GetLinearVelocity(v.id).LengthSq() > kSweep * kSweep; fast != v.sweep)
                v.sweep = fast, bi.SetMotionQuality(v.id, fast ? EMotionQuality::LinearCast : EMotionQuality::Discrete);
            const bool slow = bi.GetLinearVelocity(v.id).LengthSq() < kStill * kStill && bi.GetAngularVelocity(v.id).LengthSq() < 0.05f * 0.05f;
            if (v.still = slow ? v.still + 1 : 0; v.still >= 15) v.parked = true, bi.DeactivateBody(v.id);
            RVec3 com = bi.GetCenterOfMassPosition(v.id);
            bool wet = com.GetY() < p_->water;
            if (wet && !v.wet && !v.def.ship) {
                Vec3 lin = bi.GetLinearVelocity(v.id);
                Physics::Crash c;
                c.vehicle = static_cast<int>(i), c.water = true, c.speed = lin.Length();
                c.cos = c.speed > 1e-3f ? std::fabs(lin.GetY()) / c.speed : 0;
                c.pos[0] = static_cast<float>(com.GetX()), c.pos[1] = p_->water, c.pos[2] = static_cast<float>(com.GetZ());
                p_->crashes.push_back(c);
            }
            v.wet = wet;
            if (!v.deck.IsInvalid()) {  // the deck where the hull is now, moving as it moves: what stands on it is carried
                RVec3 at;
                Quat q;
                bi.GetPositionAndRotation(v.id, at, q);
                bi.SetPositionAndRotation(v.deck, at, q, EActivation::DontActivate);
                const Vec3 lin = v.parked ? Vec3::sZero() : bi.GetLinearVelocity(v.id), ang = v.parked ? Vec3::sZero() : bi.GetAngularVelocity(v.id);
                bi.SetLinearAndAngularVelocity(v.deck, lin, ang);
            }
        }
        p_->acc -= kStep;
    }
}

Mat4 Physics::transform(int vehicle) const {
    RMat44 m = p_->sys.GetBodyInterface().GetWorldTransform(p_->vehicles.at(static_cast<size_t>(vehicle)).id);
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        Vec4 col = m.GetColumn4(static_cast<uint>(c));
        for (int i = 0; i < 4; ++i) r.m[c * 4 + i] = col[static_cast<uint>(i)];
    }
    return r;
}

void Physics::spin(int vehicle, float out[3]) const {
    Vec3 v = p_->sys.GetBodyInterface().GetAngularVelocity(p_->vehicles.at(static_cast<size_t>(vehicle)).id);
    out[0] = v.GetX(), out[1] = v.GetY(), out[2] = v.GetZ();
}

void Physics::velocity(int vehicle, float out[3]) const {
    Vec3 v = p_->sys.GetBodyInterface().GetLinearVelocity(p_->vehicles.at(static_cast<size_t>(vehicle)).id);
    out[0] = v.GetX(), out[1] = v.GetY(), out[2] = v.GetZ();
}

float Physics::dive(int vehicle) const { return p_->vehicles.at(static_cast<size_t>(vehicle)).dive; }

std::vector<Physics::RunOver> Physics::take_run_overs() {
    std::vector<Impl::Steps::Met> met;
    {
        std::lock_guard<obf::Lock> g(p_->steps.lock);
        met.swap(p_->steps.met);
    }
    std::vector<RunOver> r;
    for (const auto& e : met)
        for (size_t i = 0; i < p_->soldiers.size(); ++i) {
            const auto& s = p_->soldiers[i];
            if (s.ch.GetPtr() != e.who || !s.active || s.since_placed < 1) continue;
            if (std::any_of(r.begin(), r.end(), [&](const RunOver& o) { return o.character == static_cast<int>(i) && o.vehicle == e.vehicle; })) continue;
            r.push_back({static_cast<int>(i), e.vehicle, e.speed, e.cos, s.has_y ? s.last_y - static_cast<float>(s.ch->GetPosition().GetY()) : 0.0f});
        }
    return r;
}

void Physics::landing_info(int character, float& speed, float& cos, float& drop, bool* water) const {
    const auto& s = p_->soldiers.at(static_cast<size_t>(character));
    speed = s.land_speed, cos = s.land_cos, drop = s.land_drop;
    if (water) *water = s.land_water;
}

// The original's collision test gives what a moving object meets first. Some houses carry a face of material 99 inside
// their walls, 5 cm behind the outer side (italianhouse08): a body rammed into the wall overlaps both for a step here.
// So such a face counts only when nothing fixed stands in front of it where it was touched: the last metre of the
// way to that place along the face's own direction is free. (From the body's middle is not enough: a motorcycle backed
// into the corner of a hangar's door post had its middle beside the post, Kbely.)
bool Physics::shielded(const float at[3], const float normal[3]) const {
    struct Fixed final : BodyFilter {
        bool ShouldCollideLocked(const Body& b) const override { return b.IsStatic(); }
    } fixed;
    Vec3 n(normal[0], normal[1], normal[2]);
    if (n.LengthSq() < 1e-6f) return false;
    n = n.Normalized();
    RRayCast ray{RVec3(at[0], at[1], at[2]) + n, -n * 0.995f};  // to 5 mm short: the skins measured are 3 to 5 cm (Kbely's door post: 3)
    RayCastResult hit;
    return p_->sys.GetNarrowPhaseQuery().CastRay(ray, hit, {}, NotSoft{}, fixed);
}

std::vector<int> Physics::take_deadly_touches() {
    std::vector<Impl::Steps::Doomed> doomed;
    {
        std::lock_guard<obf::Lock> g(p_->steps.lock);
        doomed.swap(p_->steps.doomed);
    }
    std::vector<int> r;
    for (size_t i = 0; i < p_->soldiers.size() && !doomed.empty(); ++i)
        for (const auto& d : doomed) {
            if (d.ch != p_->soldiers[i].ch.GetPtr()) continue;
            const float at[3] = {static_cast<float>(d.at.GetX()), static_cast<float>(d.at.GetY()), static_cast<float>(d.at.GetZ())};
            const float n[3] = {d.n.GetX(), d.n.GetY(), d.n.GetZ()};
            if (shielded(at, n)) {
                ++p_->shielded;
                continue;
            }
            r.push_back(static_cast<int>(i));
            break;
        }
    return r;
}

int Physics::shielded_touches() const { return p_->shielded.load(); }
void Physics::count_shielded() { ++p_->shielded; }

std::vector<Physics::Crash> Physics::take_crashes() {
    std::vector<Physics::Crash> r;
    r.swap(p_->crashes);
    return r;
}

float Physics::distance(int vehicle, const float p[3]) const {
    const TransformedShape s = p_->sys.GetBodyInterface().GetTransformedShape(p_->vehicles.at(static_cast<size_t>(vehicle)).id);
    if (!s.mShape) return 1e9f;
    const Vec3 at = Vec3(s.GetCenterOfMassTransform().InversedRotationTranslation() * RVec3(p[0], p[1], p[2]));
    return std::sqrt(s.mShape->GetLocalBounds().GetSqDistanceTo(at));
}

bool Physics::drives(int vehicle) const {
    const auto& w = p_->vehicles.at(static_cast<size_t>(vehicle)).def.wheels;
    return std::any_of(w.begin(), w.end(), [](const auto& x) { return x.driven; });
}

float Physics::speed(int vehicle) const {
    return p_->sys.GetBodyInterface().GetLinearVelocity(p_->vehicles.at(static_cast<size_t>(vehicle)).id).Length();
}

}  // namespace obf
