// Physics (ADR 0004): Jolt owns rigid bodies, contacts and collision queries; the Refractor vehicle parts
// (Spring wheels, Engine) are ours and act on Jolt bodies as forces. Spec: docs/formats/vehicles.md
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <set>
#include <string>
#include <vector>
#include "con_script.h"
#include "mat.h"
#include "scene.h"
#include "sm.h"
#include "terrain.h"

namespace JPH { class JobSystem; }

namespace obf {

// The original's world gravity (BasicPhysicsSystem's default, -14.73 m/s^2 in the Linux server decompilation; no
// retail script changes it): about 1.5 g. Projectiles, soldiers, vehicles and particles all fall at it.
constexpr float kGravity = 14.73f;

struct WheelDef {
    float pos[3] = {};          // wheel centre at rest, vehicle space
    float radius = 0.4f;
    float strength = 25, damping = 5;  // setStrength / setDamping
    float steer_deg = 0, steer_rate = 0;  // RotationalBundle on c_PIYaw above the spring: max angle, deg/s
    bool driven = false;        // under the Engine
};

// Wing: a flat surface pushing along its normal (local y). Control input deflects it (flap lift).
struct WingDef {
    float pos[3] = {}, normal[3] = {0, 1, 0};  // force point (position + setPositionOffset), vehicle space
    float lift = 0, flap = 0, regulate = 0;    // setWingLift, setFlapLift, setRegulateToLift (always 4.91 in retail)
    int input = 0;                             // setInputToPitch: 0 none, 1 c_PIPitch, 2 c_PIRoll, 3 c_PIYaw
    float sign = 1, rate = 4;                  // direction (sign of setAcceleration), full deflections per second
    float range = 0;                           // degrees at full deflection (drawing)
    // The original's model (aircraft; out/re/flight_spec.md, read from the Mac client's PhysicsWing, Wing and
    // RotationalBundle): the pitch axis of its bundle, the wing's rest axes, and the template values as set or defaulted.
    float wing_lift = 1, flap_lift = 0.1f, pitch_offset = 0, to_regulator = 1;  // setWingLift, setFlapLift, setPitchOffset, setWingToRegulatorRatio
    bool regulated = false, reset = false, excess = false;                    // setRegulateToLift given, setAutomaticReset, rememberExcessInput
    float mn = 0, mx = 0, speed = 1, acc = 0.1f;                              // setMin/MaxRotation, setMaxSpeed, setAcceleration: pitch (y)
    float ax[3] = {1, 0, 0}, ay[3] = {0, 1, 0}, az[3] = {0, 0, 1};           // its axes at rest, vehicle space
};

// An aircraft engine (c_ETPlane), as the original's Engine / PhysicsEngine (flight_spec.md 5): throttle on its bundle's
// roll axis, thrust along its forward axis at its position.
struct PlaneEngineDef {
    float pos[3] = {}, fwd[3] = {0, 0, 1};
    float torque = 60, differential = 10, no_prop = 100;      // setTorque, setDifferential, setNoPropellerEffectAtSpeed
    float mn = 0, mx = 0, speed = 1, acc = 0.1f;              // throttle axis (z): setMin/MaxRotation, setMaxSpeed, setAcceleration
    bool reset = false;                                       // setAutomaticReset
};

// FloatingBundle: a buoyant column from pos down setHullHeight; lifts setFloatMaxLift x mass x submerged fraction.
struct FloatDef {
    float pos[3] = {};
    float height = 1, lift = 0;
    // A submarine's (the bundle turns with the pitch input): setFloatMinLift, and how deep the dive control can ask
    // for (setMaxRotation) and how fast it moves (setMaxSpeed), both along the pitch axis. dive_max 0: no diving.
    float min_lift = 0, dive_max = 0, dive_speed = 0;
};

// A moving part, drawn through build_object's JointFn. Generic joints follow an input per axis (yaw, pitch, roll):
// absolute inputs drive towards min/max, mouse-look inputs move at setMaxSpeed and stop at the limits.
struct JointDef {
    enum Input { None, Pitch, Roll, Yaw, Throttle, LookX, LookY };
    Input input[3] = {None, None, None};
    float mn[3] = {}, mx[3] = {}, speed[3] = {}, sign[3] = {1, 1, 1};
    bool reset = false;
    int wheel = -1, wing = -1;  // wheels spin and ride their springs; wings show their deflection
    bool propeller = false;     // spins with the throttle
    int seat = 0;               // the seat whose controls move it (look inputs)
};

// The first FireArms with a projectile in a vehicle tree, and that projectile. Spec: docs/formats/weapons.md
struct WeaponDef {
    std::string name;                   // lower-case FireArms template: its drawn part is the muzzle
    float velocity = 0, interval = 0.1f;  // velocity (m/s); 1 / roundOfFire (rounds per second: Sherman 0.35, MG42 15)
    float ttl = 10;                     // projectile timeToLive
    int material = 0, material2 = -1;   // projectile hit and explosion materials (damage table)
    int mag_size = 0, mags = 0;         // magSize, numOfMag (0: unlimited)
    float reload = 0;                   // reloadTime (s)
    bool empty_only = false;            // allowReloadOnEmptyClipOnly: no reload while rounds are left (M1 Garand)
    float eject = 0;                    // ejectClipTime: the empty clip flies out before a reload (s)
    bool fire_once = false;             // fireOnce: one round per trigger pull
    bool change_empty = false;          // changeWeaponWhenNoAmmo: with none left the soldier takes another weapon by himself
    bool no_select_empty = false;       // cantSelectWhenNoAmmo: with none left it cannot be taken in hand
    float blast_force = 150, blast_ymod = 1;  // the projectile's forceOnExplosion and yModOnExplosion (the ProjectileTemplate's defaults)
    int ammo_type = 0;                  // ammoType: which supply depots refill it
    float radius = 0;                   // projectile radius: explosion (material2 damage falls off to 0 at it)
    std::string end_effect;             // projectile endEffectTemplate (an EffectBundle: explosion sound, later visuals)
    std::string projectile;             // lower-case projectile template (its sound script plays in flight)
    bool bounce = false;                // dieAfterColl 0 with hasCollisionEffect 0 (grenades, mines, explosive packs)
    float near = 0;                     // explodeNearEnemyDistance (mines), 0: none
    bool heals = false;                 // magType 1: a medic pack ("healing type"), fires no projectile
    float fire_delay = 0, hide = 0;     // fireDelay: trigger to release (a throw); hideDuringFireTime: then the hand is empty
    bool charged = false;               // velocityDependentOnHeat: held fire sets how hard it is thrown, let go it leaves
    float heat_add = 0;                 // heatAddWhenFire: that strength per tick of 1/30 s
    float spin = 0;                     // rotationalSpeed about x (read as rad/s)
    int tracer = 0;                     // setTracerTemplate: every so many rounds is one to see, 0: none
    float gravity = 1;                  // the projectile's gravityModifier
    bool unseen = false;                // its invisible
    std::string shape, trail;           // its geometry; its first effect child (e_PanzShootTrail, e_rocketFume)
    bool alt = false;                   // setInputFire c_PIAltFire: on the alternate trigger (bombs)
    std::string muzzle;                 // its EffectBundle child (e_MuzzGun): shown at the muzzle on each shot
    std::string ai;                     // objectTemplate.aiTemplate, lower-case: its weaponTemplate for the bots (ranges)
    float muzzle_pos[3] = {};           // that child's setPosition on the weapon
    // Deviation (hand weapons; spec weapons.md): setFireDev max / per shot / decay, setMinDev, setDevMod by pose
    // (stand, crouch, lie), setSpeedDev and setTurnDev max / two inputs / decay, setMiscDev max / in the air / decay
    float fire_dev[3] = {}, min_dev = 0, dev_mod[3] = {1, 1, 1}, speed_dev[4] = {}, turn_dev[4] = {}, misc_dev[3] = {};
};

// A crew position: the vehicle's own PlayerControlObject (seat 0, the driver) or one nested in it (gunners, passengers).
struct SeatDef {
    std::string name;            // lower-case PlayerControlObject template
    WeaponDef weapon;            // its first FireArms on the fire trigger; empty name: unarmed
    WeaponDef alt;               // its first FireArms on the alternate trigger (a bomb rack); empty name: none
    float exit[3] = {-2, 0, 0};  // setSoldierExitLocation, vehicle space
    float pos[3] = {};           // its SeatObject, vehicle space (at rest)
    Mat4 at = Mat4::identity();  // the SeatObject's transform, vehicle space
    int show = 0;                // seatFlags: 0 hidden (inside), 1 sitting (full body), 2 half body, 3 standing
    std::string lower, upper;    // seatAnimationLowerBody / UpperBody, lower-case; empty: by `show`
};

struct VehicleDef {
    float mass = 1000, drag = 0;
    float torque = 0, differential = 1;  // Engine setTorque / setDifferential
    int gears = 1;              // setNumberOfGears
    float gear_up = 0.7f, gear_down = 0.3f;  // setGearUp / setGearDown: shares of full revs
    bool tracked = false;       // c_ETTank: the engine turns the hull (setInputToYaw) instead of steering wheels
    float turn_rate = 0;        // how fast the tracks follow the steering, full locks a second
    bool plane = false;         // c_ETPlane: the engine is thrust, wheels roll freely
    bool ship = false;          // has a c_ETShip engine: propeller thrust only in water
    bool fixed = false;         // a seated PlayerControlObject with no wheels, wings or floats (MG nests, AA and coastal guns): never moves
    float thrust = 0;           // aircraft and ships: m/s^2 at full throttle, summed over engines
    std::vector<FloatDef> floats;
    std::map<std::pair<std::string, int>, JointDef> joints;  // (lower template name, occurrence) as JointFn
    float exit[3] = {-2, 0, 0};  // setSoldierExitLocation, vehicle space
    float hitpoints = 100;
    float speed_mod = 0.05f;     // ObjectTemplate.speedMod: collision damage per (m/s)^2 (the Mac client's Armor default)
    // ObjectTemplate.submarineData: oxygen use and refill per second, the crew's damage per second without oxygen,
    // periscope depth from and to, the deepest it stands and its damage per second below that (-1: not a submarine).
    float sub_data[7] = {0, 0, 0, 0, 0, -1, 0};
    float angle_mod = 0;         // ObjectTemplate.angleMod: 1 = the angle of a collision with another object does not matter
    float damage_mod = 1;        // ObjectTemplate.damageMod: scales the collision damage it deals to other objects
    float blast_force_mod = 1, blast_force_max = 300;  // explosionForceMod / explosionForceMax: how a blast pushes it (the Armor's defaults)
    int material = 0;            // the PlayerControlObject's material: armour where no face is hit
    std::vector<float> armor;    // triangles (9 floats), vehicle space: the parts' projectile collision blocks
    std::vector<int> armor_material;  // per triangle
    WeaponDef weapon;            // empty name: unarmed
    std::vector<SeatDef> seats;  // [0] the driver
    std::vector<WingDef> wings;
    std::vector<PlaneEngineDef> plane_engines;
    float box[3] = {1, 1, 1};                  // the parts' bounding box at rest, full extents (drag areas, the original's inertia)
    float inertia_mod[3] = {1, 1, 1};          // inertiaModifier
    std::vector<WheelDef> wheels;
    std::vector<float> hull;    // xyz points, vehicle space
    float half_len = 0, half_wid = 0;  // the points' largest |z| and |x|: set by whoever drops them (Physics::drop_hull)
    // End (in floats) of each part's points in hull: one convex hull per part, joined as a compound (a carrier's deck
    // and island, a tank's hull and turret). Empty: one convex hull of all points.
    std::vector<size_t> hull_split;
    // Ships (anything big but aircraft): the parts' own collision blocks as one mesh (triangles, 9 floats, vehicle space), and its
    // face materials. Soldiers, shots, sight and other vehicles meet this, open decks and rooms as the original has
    // them; the columns above only carry the ship on the water and against the shore and other ships.
    std::vector<float> deck;
    std::vector<int> deck_material;
    // Its parts in collision group c_CGLadders (a carrier's ladders): boxes of their collision, 6 floats each (low x y z,
    // high x y z), vehicle space. Soldiers climb them as the level's own ladders.
    std::vector<float> ladders;
};

// FireArms / HandFireArms template and its projectile; empty name if it has none.
WeaponDef weapon_def(const Con& con, const std::string& name);

// Walks an object template tree (first LodObject child only). Throws if it has no hull geometry.
VehicleDef vehicle_def(const Con& con, const Vfs& vfs, const std::string& name);

class Physics {
public:
    // water_level: sea surface height (Terrain.con waterLevel); floats need it.
    Physics(const Heightmap& hm, float world_size, float water_level = -1e9f);
    ~Physics();
    // Static collision for placed .sm meshes (first collision block); returns bodies added.
    // ladders: object templates in collision group c_CGLadders (lower case); their placed boxes become climbable.
    // soft: templates whose objects stop soldiers and not vehicles (the original's Obstacle type: barbed wire)
    // keep: given, the collision meshes read are added to it (the game marks low objects on the bots' map with them)
    size_t add_scene(const std::vector<DrawItem>& items, const Vfs& vfs, const std::set<std::string>& ladders = {}, const std::set<std::string>& soft = {},
                     std::map<std::string, CollisionMesh>* keep = nullptr);
    void add_ladder(const float lo[3], const float hi[3]);  // a climbable world box
    size_t ladders() const;
    void add_static(const std::string& key, const CollisionMesh& mesh, const Mat4& world, bool soft = false);  // soft: stops soldiers, not vehicles
    int add_vehicle(const VehicleDef& def, const Mat4& world);
    // After add_vehicle(def): frees the definition's hull points; later add_vehicle calls with this same object (it
    // must stay where it is) take the shape built then.
    void drop_hull(VehicleDef& def);
    // Inputs in [-1, 1], named after Refractor's c_PI*: yaw +1 = right (cars steer, tanks turn, rudders); roll +1 = right
    // wing down; pitch +1 = nose down (stick forward).
    void drive(int vehicle, float throttle, float yaw, float pitch = 0, float roll = 0);
    void reset_vehicle(int vehicle, const Mat4& world);  // back at `world`, at rest, controls and parts reset
    void set_velocity(int vehicle, float x, float y, float z);
    // A change of velocity (m/s, world) given at a point of the world: off its centre it also turns the vehicle (a blast).
    void push(int vehicle, const float at[3], const float dv[3]);
    void pass_through(int vehicle, int other, float seconds);  // no contact with that vehicle for so long (a rocket leaving its launcher)
    void look(int vehicle, float x, float y, int seat = 0);  // c_PIMouseLookX / Y in [-1, 1]: that seat's turrets and guns
    // Local transform of a moving part for build_object (identity for parts that do not move).
    Mat4 joint(int vehicle, const std::string& name, int occurrence) const;
    int joint_index(int vehicle, const std::string& name, int occurrence) const;  // for joint(vehicle, index); -1: does not move
    Mat4 joint(int vehicle, int index) const;
    // A vehicle at rest with its controls untouched for half a second is left out of the simulation until it is driven,
    // hit or pushed: nothing on it moves.
    bool parked(int vehicle) const;
    size_t vehicles() const;
    // Runs fn(0..n-1) on several threads and returns when all are done; unset: one after the other.
    std::function<void(int n, const std::function<void(int)>& fn)> parallel;
    JPH::JobSystem* jobs = nullptr;  // steps the rigid bodies on several threads; unset: on the caller's
    // Soldiers other than the first (the player's) move every so many steps, that much further: 2 suits a 30 Hz screen.
    int soldier_every = 1;
    // A picture that needs two steps or more (the one before it came late): the bots' bodies take them as one, in the
    // first, where set. Nobody sees the place between, and their turn is the dearest part of a step (Vita, 64
    // soldiers: 7 to 9 ms of 12 to 16; two whole steps outlasted the drawing beside them and made the next picture
    // late as well, and so on: 80 to 110 late of 300 in Kbely Airfield's fights). The player's body takes every step.
    bool soldiers_once = false;
    void step(float dt);  // fixed 60 Hz substeps
    // Time spent since the caller last cleared it (ms): vehicle forces, moving parts, soldiers, shots, rigid bodies; steps.
    struct Cost {
        float forces = 0, animate = 0, soldiers = 0, shots = 0, bodies = 0;
        int steps = 0;
        float top = 0, top_parts[5] = {};  // the dearest single step and its five parts
    } cost;
    Mat4 transform(int vehicle) const;
    bool drives(int vehicle) const;  // has driven wheels
    float speed(int vehicle) const;  // m/s
    float distance(int vehicle, const float p[3]) const;  // metres from its hull's box, 0 inside
    void velocity(int vehicle, float out[3]) const;  // m/s, world
    void spin(int vehicle, float out[3]) const;      // rad/s, world
    float engine_throttle(int vehicle) const;         // aircraft: the first engine's throttle, -1..1, as it has spooled (else the input)

    // Projectiles: ballistic points (gravity), tested against the world each step; never hit `ignore_vehicle`.
    struct Hit {
        int vehicle = -1;     // or -1: terrain, water, static objects
        int character = -1;   // a soldier hit; height: above its feet (head, chest or limbs)
        float height = 0;
        int armor = -1;       // material of the armour face hit (vehicles), else -1
        int material = 0, material2 = -1;
        int tag = 0;          // as given to fire (the game uses the shooter's team)
        float pos[3] = {};
        float radius = 0;     // explosion radius as given to fire; also reported when the shot's time runs out
        int shot = -1;        // the id fire returned
    };
    // Returns the shot's id. bounce (dieAfterColl 0): bounces off whatever it meets and comes to rest, until its
    // time runs out or explode(); no hit on contact.
    int fire(const float pos[3], const float vel[3], int material, int material2, float ttl, int ignore_vehicle = -1,
             int ignore_character = -1, int tag = 0, float radius = 0, bool bounce = false, float gravity = 1);
    bool shot_position(int id, float out[3]) const;  // false once it is gone
    void explode(int id);                            // ends it at the next step (a hit there if it has a radius)
    std::vector<Hit> take_hits();                       // since the last call
    // Nothing between a and b except the given soldiers and vehicle (the looker and its target).
    bool line_of_sight(const float a[3], const float b[3], int ignore_character, int target_character, int target_vehicle,
                       int ignore_vehicle = -1) const;  // ignore_vehicle: the one the looker sits in
    // Where a soldier can stand at (x, z): the first fixed surface (terrain, static objects) under from_y with a
    // soldier's height free over it. 1: found. 0: none down to `lowest`. -1: the inside of a sealed part of a
    // building (a face of material 99 came first, or lies buried under the terrain found).
    int footing(float x, float z, float from_y, float lowest, float& y) const;
    void projectiles(std::vector<float>& out) const;
    // Hull impacts of vehicles since the last call: against the terrain or a static object (wheels are rays and never
    // count), or entering the water (vehicles that are not ships). speed: the vehicle's speed at impact; cos: |cosine|
    // between its velocity and the contact normal. Vehicle against vehicle: one entry for each of the two, `other` the
    // vehicle met and speed the relative speed at the contact point.
    struct Crash {
        int vehicle = -1;
        float speed = 0, cos = 0;
        float pos[3] = {};
        bool water = false;
        int material = -1;  // the static mesh face's MaterialManager id; -1: the terrain (or unknown)
        int other = -1;     // the other vehicle of a vehicle-against-vehicle contact
        float depth = 0;    // how far the hull is in the face (static contacts); negative: that far short of it
        float face[3] = {}, normal[3] = {};  // static contacts: the place on the face, and the way from it to the vehicle
    };
    // A vehicle and a soldier meeting at 8 m/s or more (the original's threshold). speed: the vehicle's speed along the
    // line of approach plus what the soldier's own exceeds 8; drop: how far the soldier is below its last footing.
    struct RunOver {
        int character = -1, vehicle = -1;
        float speed = 0, cos = 1, drop = 0;
    };
    std::vector<RunOver> take_run_overs();
    float dive(int vehicle) const;  // a submarine's dive control: the depth asked for, in metres (0 at the surface)
    // The last landing: speed (m/s), |cosine| between the velocity and the ground normal, and the height lost since the
    // soldier last stood, swam or held a ladder.
    // water: it came down into water deep enough to swim, not onto something (cos is then against the surface).
    void landing_info(int character, float& speed, float& cos, float& drop, bool* water = nullptr) const;
    // Soldiers that touched a face of material 99 since the last call (the original destroys what touches one).
    std::vector<int> take_deadly_touches();
    // A place on a face and the way it looks: something fixed stands within 1 m in front of it there (its own wall's
    // outer side, a floor or the ground over it), so what touched it came through that.
    bool shielded(const float at[3], const float normal[3]) const;
    int shielded_touches() const;  // touches of such a face not counted: it lay behind another face
    void count_shielded();
    int turned_back() const;  // vehicles that, passing through what jammed them, met such a face and were set back
    std::vector<Crash> take_crashes();    // position and velocity (6 floats) per live projectile
    void remove_vehicle(int vehicle);  // a wreck cleared away; reset_vehicle brings it back
    void projectile_ids(std::vector<int>& out) const;   // fire's id per live projectile, in the same order

    // Soldiers: a 1.8 m capsule (Jolt CharacterVirtual) standing at feet position (x, y, z). It walks on the terrain,
    // static meshes and vehicles, steps up 0.4 m, falls, jumps, and swims at the surface.
    int add_character(float x, float y, float z);
    void walk(int character, float vx, float vz, bool jump);  // wanted horizontal velocity, m/s
    void place_character(int character, float x, float y, float z, bool keep_footing = false);  // keep_footing: as if it stepped off a ledge there (fall damage counts the drop)
    void set_character_active(int character, bool active);    // inactive: not simulated (in a vehicle)
    void kill_character(int character);                       // out of the world for good (shots pass)
    void character_position(int character, float out[3]) const;
    // 0 stand (1.8 m), 1 crouch (1.2 m), 2 prone (0.7 m capsule; shortcut: upright, not lying along the body).
    // False, posture kept, when there is no room (standing up under a low roof).
    bool set_posture(int character, int posture);
    // Parachute: the soldier's drag becomes k = setParachuteDrag / mass (24 / 100: falls at about 7.8 m/s); closes on
    // landing.
    void open_parachute(int character, float k);
    // In the air a soldier keeps its velocity (the original's rigid body): gravity, drag k x |v| x v (k = the template's
    // drag / mass x the face area, see FIDELITY.md), 0.75 x the wanted walking velocity as an acceleration, and this
    // one (m/s2: the parachute's and free fall's setParachuteSpeed), kept until set again.
    void character_air(int character, float drag_k, float ax, float ay, float az);
    void character_velocity(int character, float out[3]) const;
    // A change of velocity (m/s, world) added at the soldier's next step: a kit's rocket pack (Game::pack_step).
    void character_push(int character, float dvx, float dvy, float dvz);
    bool parachute_open(int character) const;
    float take_landing(int character);  // downward speed of the last landing (m/s), then 0
    void character_steps(int character, unsigned& jumps, unsigned& landings) const;  // running counts (landings above 3 m/s)
    bool character_swimming(int character) const;  // in water deep enough to swim
    bool character_climbing(int character) const;  // on a ladder, moving up or down
    int character_ladder(int character) const;     // 1 climbing up, -1 down, 2 holding on, 0 off a ladder
    bool character_on_ground(int character) const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace obf
