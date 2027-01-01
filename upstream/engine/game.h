// The game layer: vehicles, soldiers, bots, weapons, damage, conquest, AI, the scripted --shot demos and the
// camera that follows the player. No SDL or GL: renderers read the scene and the soldier views.
// Rules and their status: docs/formats/vehicles.md, docs/formats/weapons.md.
#pragma once
#include <functional>
#include <unordered_map>
#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "con_script.h"
#include "campaign.h"
#include "conquest.h"
#include "effects.h"
#include "damage.h"
#include "hud.h"
#include "mat.h"
#include "nav.h"
#include "ship_nav.h"
#include "physics.h"
#include "sai.h"
#include "scene.h"
#include "terrain.h"
#include "vfs.h"

namespace obf {

struct GameOptions {
    std::string drive;       // --drive: a vehicle in front of the camera, driven unless playing
    std::string play;        // --play: team "1" / "2" or a soldier template
    int kit = 1;             // 0 scout, 1 assault, 2 anti-tank, 3 medic, 4 engineer
    bool fire_ahead = false; // vehicle demo: gun straight ahead, no steering
    bool shot = false;       // --shot: scripted demos, game time is simulated
    int score_limit = 0;     // --score-limit: game.serverScoreLimit (TDM), 0 none as the retail default
    float time_limit = 0;    // --time-limit, in minutes: game.serverGameTime (unit unverified), 0 none as the retail default
    // --friendly-fire, percent: game.serverSoldierFriendlyFire, ...VehicleFriendlyFire and both ...OnSplash at once
    // (retail ServerSettings.con: 100 each); the server scales damage to the shooter's own team by it, clamped to 0-200 %
    float friendly_fire = 1;
    bool choose_spawn = false;  // the player picks team, class and spawn point before each life (deploy)
    int max_players = 32;    // --max-players: game.serverMaxPlayers (retail 32); bots fill the places the player leaves
    float share[3] = {1, 1, 1};  // [team]: weights of the two sides' numbers
    float bot_skill = 0.75f;     // 0 .. 1 (the original's AISettings start at 0.75)
    int death_tickets = 1;       // what each death of the player costs its side
    // A server runs the battle (net_game.h): nothing here decides anything. No bot thinks, nothing moves, fires
    // or dies by itself. Every vehicle the level's spawners can place (for either owner) and max_players soldiers
    // a side stand by out of sight, made before the renderer loads, until the server's objects take them.
    bool net = false;
    // One single-player battle as the menus set it, for the player's side; after the level's scripts have run.
    void single_player(const SingleGame& g, int team, const Con& con);
};

// One frame of player input (keys and mouse, already mapped).
struct GameInput {
    float throttle = 0, yaw = 0, pitch = 0, roll = 0;  // vehicles, [-1, 1]
    float look_x = 0, look_y = 0;                      // turrets, mouse motion scaled
    float forward = 0, right = 0;                      // on foot
    bool jump = false, slow = false, fire = false, use = false, reload = false;
    bool pickup = false;    // pressed this frame: take the kit on the ground here (c_PIDrop)
    bool alt_fire = false;  // in a vehicle: the alternate trigger (bombs), right mouse button as the original's air.con
    int select = -1;  // number key: kit weapon slot (0-based), -1 none
    bool zoom = false;      // pressed this frame, on foot: zoom in / out (the original's alternate fire)
    bool detonate = false;  // explosive packs placed by the player
    bool crouch = false;    // held
    bool prone = false;     // pressed this frame: lie down / get up
    bool view = false;      // pressed this frame: first / third person
    int radio = -1;         // F1..F8 pressed this frame (0-based): radio menu, then message
    int seat = -1;          // number key in a vehicle: move to that seat (0-based)
};

// The lower / upper body animation states a soldier's skinned parts should play; empty: as loaded.
// hold != -1: play once from that time and stay on the last frame.
struct SoldierView {
    size_t first = 0, parts = 0;  // its items in the scene
    std::string lower, upper;
    float hold = -1;
    size_t held_first = 0, held_parts = 0;  // the weapon in its right hand (items with a bone); the renderer places them
    bool first_person = false;               // play the states' first-person animations
    float fov = 0;                           // first person: field of view of the arms (set1pFov), radians
    float upper_hold = -1;                   // >= 0: the upper state plays once from this time (reloads)
    float span = 0;                          // > 0: those play-once states (upper and weapon) last this long (s)
    std::string weapon;                      // state animating the held weapon's skeleton (WeaponReloadThompson)
    float weapon_hold = -1;                  // as upper_hold, for the weapon state
    float lower_hold = -1;                   // >= 0: the lower state plays once from this time (jumps)
    // The original's way (anim_states.h), used where the renderer plays the state table itself:
    std::string gun, pose, act, rest;        // the weapon held; the arms' pose; what he did at act_at; an empty weapon's state
    float act_at = -1;
    bool loop = false;                       // he keeps firing (automatic weapons)
    std::string muzzle;                      // first person: the held weapon's muzzle effect (e_MuzzGun)
    float muzzle_pos[3] = {};                //   its place on the weapon (the weapon template's setPosition)
    float shot = -1;                         //   the last shot's game time: a new one shows the effect
    float aim = 0, sight[6] = {};            // first person, 0..1: the weapon brought to the eye so that its rear and front
                                             //   sight (points on its main mesh) lie on the line of view
};

// Rounds in the weapon and spare magazines. numOfMag read as all magazines, the loaded one included (unverified).
struct Ammo {
    int rounds = 0, spare = 0;
    float reload_until = -1;  // reloading while game time < this
    float busy = -1;          // the shot under way (its bolt, its clip falling out) ends here; a reload waits for it
    bool unlimited = true;
    static Ammo full(const WeaponDef& w);
    bool take(float t, float lasts = 0);    // one round, its shot lasting so long; an empty magazine starts the reload
    void reload(float t, const WeaponDef& w);  // starts one if a spare magazine is left and none is running
    void tick(float t, const WeaponDef& w);    // a finished reload fills the magazine
    bool reloading(float t) const { return t < reload_until; }
    float refill = 0;  // rounds received from a supply depot towards the next spare magazine
    bool supply(float rounds, const WeaponDef& w);  // adds rounds, as spare magazines up to numOfMag; true: one more
};

// A soldier's weapon deviation, as the dedicated server's HandFireArms::updateDeviation (once per 30 Hz input tick):
// accumulators for shots, movement, turning and the air, each growing to its max and decaying; the pose's setDevMod m
// scales movement, turn and air additions by m^2 and decays by 1/m. Total = shots + setMinDev + the three.
// Spec: docs/formats/weapons.md
struct Deviation {
    float fire = 0, speed = 0, turn = 0, misc = 0, total = 0;  // total: as of the last update
    void shot(const WeaponDef& w) { fire = std::min(fire + w.fire_dev[1], w.fire_dev[0]); }
    // ticks: elapsed 30 Hz ticks; forward / side: moving on that input; returns the total, in cm per metre (tan x 100)
    // shortcut: turning adds nothing (mouse-look input scale unread; 2 of 14 retail weapons set setTurnDev).
    float update(const WeaponDef& w, int pose, bool forward, bool side, bool airborne, float ticks);
};

struct Camera {
    float x = -1, y = 0, z = 0, yaw = 0.6f, pitch = -0.5f;  // x < 0: not set (default corner)
    float fov = 1;  // field of view up and down, radians
};

class Game {
public:
    // scene: the level's draw items (spawner-placed movable vehicles are removed); vehicles and soldiers are appended.
    Game(const Vfs& vfs, Con& con, const Heightmap& hm, const TerrainInfo& info, std::vector<DrawItem>& scene,
         const std::vector<SpawnPoint>& spawns, const GameOptions& opt, Camera cam, bool objects);

    void step(float t, float dt, const GameInput& in);  // live play: t is the wall clock in seconds
    void warm_ships(const std::function<void()>& between = {});  // see game.cpp
    std::string ship_cache;  // a folder for the ships' built deck grids (ship_nav_save); empty: built at every loading
    int ship_waits = 0;
    std::unordered_map<uint64_t, bool> gun_reach_;  // see board(): a fixed gun and an 8 m square, whether a route leads from the one to the other
    int gun_searches_ = 0;  // steps a bot stood on a deck waiting for its first route there
    // step() in its three parts, for a caller that runs the middle one beside its drawing (see game.cpp).
    void step_begin(float t, float dt, const GameInput& in);
    void step_physics(float dt);
    void step_end(float t, float dt);
    void demo(float sim_seconds);                        // --shot: the scripted run for --play or --drive
    void pose();                                         // scene matrices, soldier views, camera
    std::vector<Sprite> effect_sprites() const { return effects.sprites(); }
    std::vector<MeshParticle> effect_meshes() const;     // the effects' and the shells, rockets, bombs and thrown things in the air
    std::vector<float> tracers() const;                  // streaks to draw, 6 floats each (position, velocity)
    std::vector<std::string> projectile_shapes();        // their meshes, to load before the battle
    bool controls_camera() const { return cur >= 0 || player >= 0; }
    // The ControlMap that applies: on foot, in a land or sea vehicle, in an aircraft
    const char* control_map() const;
    HudInfo hud_info() const;                            // what the on-screen HUD shows now
    void print_weapon() const;
    std::vector<std::string> cast() const;       // templates of everyone and everything that can act here, hit effects included
    std::vector<std::string> cast_weapons() const;  // the kits' weapons, both teams, lower case
    std::vector<std::string> cast_soldiers() const;  // the soldier templates
    bool flying() const { return cur >= 0 && seat == 0 && vehicles[static_cast<size_t>(cur)].plane; }
    bool own_eyes() const { return first_person; }  // the view is the soldier's own, not over the shoulder
    // Aim down sights (not the original's; the idea is the WWII Reality mod's): per hand weapon, its rear and front
    // sight on its main mesh (tools/sights.py); the renderer lines them up with the view. Empty: the original's zoom.
    std::map<std::string, std::array<float, 6>> sights;
    bool aiming() const { return aim_sights_ && aim_ > 0.5f; }
    float zoom() const { return zoom_fov; }              // the held weapon's zoomed field of view; 1: not zoomed
    std::string scope;                                   // looking through one: its picture (useScope, setScopeIcon)
    float map_range = 200;                               // minimap: metres from its centre to its edge
    size_t weapons() const { return loadout.size(); }  // the player's kit
    int next_weapon(int by) const;                     // the slot that many places on, in the kit's itemIndex order
    // The spawn screen (GameOptions::choose_spawn): the player comes back at the first wave after deploy().
    void deploy(int tm, int kit, int group);  // group: a spawn group its team holds, -1 any
    bool deploying() const { return deploy_; }
    bool alive() const { return player >= 0 && !player_dead; }
    float spawn_wait() const;  // seconds to that wave
    void suicide();
    // --- for a battle a server runs (GameOptions::net) ---
    int net_vehicle(const std::string& tmpl, const Mat4& at);  // a spare one of that template comes in there; -1: none spare
    void net_vehicle_move(int v, const Mat4& at);
    void net_vehicle_gone(int v);
    int net_soldier(int tm, int kit);  // a spare soldier of that team (of that class if one is spare); -1: none
    void net_soldier_move(int s, const float pos[3], float heading, bool moving);  // heading: degrees
    void net_soldier_gone(int s);
    void net_player(bool alive, const float pos[3]);  // the player's own soldier, where the server has it
    void net_flag(size_t flag, int tm);
    void net_tickets(float axis, float allies);
    void net_wait(float seconds) { respawn_at = now + seconds; }  // to the wave that brings the player in
    // The fighting, as the server tells it (docs/formats/network.md "The fighting"). Shots are shown and heard here
    // (the player's own at once, as it pulls the trigger); what they hit, the server alone decides.
    void net_health(float points);          // the player's own hit points
    void net_hurt(int sector, float part);  // the server's HitFromPos: the HUD's wound mark (hurt_from, hurt_part)
    void net_ammo(const std::string& weapon, int rounds, int spare);  // a weapon of the player's kit as the server counts it (-1: not told)
    void net_item(int item_index);          // the weapon the server has in the player's hand (its itemIndex)
    bool net_reload_tap() { return net_reload_taps_ > 0 && net_reload_taps_--; }  // the reload key, for the next action to the server
    void net_firing(bool on) {              // the server's soldier is firing (its state bits): see net_fire
        if (on) net_fire_seen_ = now;
    }
    void net_soldier_state(int s, float hp, bool firing, int item);  // another soldier's; hp < 0: not told
    // One line of the kill list, worded as Game::killed words them. killer empty: nobody's doing. mine: the player's own death.
    void net_kill(const std::string& killer, const std::string& victim, const std::string& with, bool own_side, bool mine);
    struct NetArmInfo {
        std::string weapon;
        int mag = 0, mags = 0;
    };
    // A kit's weapons that are objects of their own on a server (their template sets a networkable info), in the kit's order.
    std::vector<NetArmInfo> net_kit_arms(const std::string& kit) const;
    std::function<void(int tm, int kit, int group)> on_deploy;  // what the spawn screen chose, for the server
    int net_spares(const std::string& tmpl) const;                // tests: spare vehicles of that template
    size_t flags() const { return game.flags.size(); }
    const ConquestFlag& flag(size_t i) const { return game.flags[i]; }
    int player_team() const { return team; }
    int player_kit() const { return opt.kit; }
    // The worn kit part's heat, 0 to 1; -1 without such a part (or dead, or in a vehicle).
    // Seconds left before the damage for being outside the combat area starts (0: it has); -1 inside, or outside for
    // under a second (the original shows its warning from the first whole second).
    // The submarine the player is in: depth now, depth asked for, the deepest it stands, periscope depth, air 0 to 1.
    bool sub_info(float& depth, float& wanted, float& deepest, float& periscope, float& oxygen);
    int outside_left() const { return outside_ >= 1 ? 10 - static_cast<int>(outside_) : -1; }
    float pack_heat() const { return pack_.found && alive() && cur < 0 && pack_.heat_active + pack_.heat_passive > 0 ? std::min(1.0f, pack_heat_) : -1.0f; }
    struct SpawnChoice {
        float x = 0, z = 0;
        int group = -1;
        std::string name;  // the flag's, if one owns it
    };
    std::vector<SpawnChoice> spawn_choices(int tm) const;  // the groups a player of that team can use now
    int kit_count(int tm, int kt) const;                   // living soldiers of that class
    // Arguments of a kit template's settings ("addweaponicon", "setkitname"...), quotes dropped, in file order.
    std::vector<std::vector<std::string>> kit_settings(int tm, int kt, const std::string& method) const;
    std::string team_icon(int tm) const { return team_skins.count(tm) ? minimap_icon(team_skins.at(tm), nullptr) : ""; }
    int weapon_place() const { return weapon_place(hand.name); }  // the held weapon's place among the kit's weapon icons, from 0; -1 unknown
    int weapon_place(const std::string& name) const;
    int weapon_at(int place) const;  // the weapon slot standing there, -1 none
    std::vector<std::pair<const char*, float>> spent;  // ms in think() by part, until cleared
    std::pair<const char*, float> longest{"", 0.0f};  // the single dearest piece of the bots' work, ms (the host resets it)
    std::string slow;  // what took longest in the last think(), to name a hitch
    int vehicle_count() const { return static_cast<int>(vehicles.size()); }
    const std::string& vehicle_name(int i) const { return vehicles[static_cast<size_t>(i)].name; }
    bool land_vehicle(int i) const { return !vehicles[static_cast<size_t>(i)].plane && !vehicles[static_cast<size_t>(i)].ship && phys.drives(vehicles[static_cast<size_t>(i)].id); }
    bool clear_view(const float a[3], const float b[3]) const { return phys.line_of_sight(a, b, -1, -1, -1); }  // nothing solid between
    float trace_next_ = 0, trace_next2_ = 0;  // tests: BOT_TRACE
    struct Blast {  // a destroyed vehicle's explosion, waiting for apply_hits
        float pos[3] = {}, radius = 15, damage = 10, force = 150;  // force: explosionForce
        int material = -1, by = -2, tag = 0, vehicle = -1;
    };
    std::vector<Blast> blasts_;
    int blasts_dealt_ = 0;
    int blast_pushes_ = 0, blast_soldiers_ = 0, deadly_touches_ = 0;  // pushes given; soldiers within a blast; deaths by material 99
    float blast_cover_ = 0;                                           // the sum of those soldiers' shares
    // The share of a soldier (feet at `feet`, posture `pose`) that a blast at `at` reaches; own_vehicle: the wreck it is.
    float blast_share(const float at[3], int character, const float feet[3], int pose, int own_vehicle) const;
    // A soldier template's explosionForceMod, explosionForceMax and damageFromWater (the Armor's defaults 1, 300, 0)
    const std::array<float, 3>& soldier_armor(const std::string& tmpl) const;
    mutable std::map<std::string, std::array<float, 3>> soldier_armor_;
    int no_way_waits_ = 0;            // bot steps spent waiting because the goal is across water
    bool crowd(float at[2]) const;  // a film camera: where living soldiers of both teams are closest together (within 35 m)
    bool enemy_in_sight(float at[3], bool hidden_too = false) const;  // tests: the nearest enemy soldier the player can see (or the nearest at all)
    bool beside(const std::string& name);  // tests: the player next to the nearest empty vehicle of that name
    bool riding(float at[3], float& speed, float& heading) const;
    mutable int held_there_ = 0;  // set by stayed_at_spawn(): those of the team there by order, in a fight, or with nothing to go to
    int stayed_at_spawn(int team) const;  // bots of a team alive 40 s or more and still within 12 m of where they came in
    int in_reach(int* seat = nullptr) const;  // the vehicle the use button would board, -1 none; seat: its entry point's
    std::string in_reach_name() const;  // the vehicle the use key would board, or "pick up kit"
    // The scoreboard. Points by the level's ScoreManager settings; shortcut: attack and defence points are not given
    // (when the original gives them is unread).
    struct Score {
        std::string name;
        int team = 0, points = 0, kills = 0, deaths = 0;
        bool me = false;
    };
    std::vector<Score> scores(int tm) const;  // best first
    void net_scores(std::vector<Score> all) { net_scores_ = std::move(all); }  // a server's battle: its players, for scores()
    void name_soldiers(const std::string& level);  // from the name lists the level's single-player scripts run
    std::string player_name = "Player";
    Tally tally;  // the player's
    const Conquest& rules() const { return game; }
    float think_ms = 0, physics_ms = 0;  // the last step's: bots, physics
    void place(const std::string& tmpl, const Mat4& world, size_t first, size_t count, const std::function<bool(const std::string&)>& hide,
               char kind, bool wreck = false);
    std::map<std::pair<std::string, char>, std::vector<Mat4>> rest_;  // parts' places within an object, by template and view
    std::map<std::string, Rig> rigs_;  // vehicles' trees, by template
    // A vehicle template's tracks: AnimatedBundles with setAnimatedTextureSpeed. part: which of its parts; dir: the
    // sign of the script's speed along u and v; per_m: how far the texture runs per metre of track, measured on the
    // mesh; mid: the middle of the mesh's box, to tell the left track from the right.
    struct Track {
        size_t part = 0;
        float dir[2] = {}, per_m = 0, mid[3] = {};
    };
    std::map<std::string, std::vector<Track>> tracks_;
    float tracks_at_ = -1;  // when the tracks last moved
    // Guided rockets
    std::map<std::string, bool> guided_;
    std::map<std::string, float> heat_inc_;
    bool guided(const WeaponDef& w);
    void end_rocket(bool destroyed);
    int return_veh_ = -1, return_seat_ = 0;
    float exit_locked_ = 0, rocket_heat_ = 0, rocket_at_ = -1e9f;
    long rockets_ = 0;
    struct { float pos[3] = {}, yaw = 0, pitch = 0, until = -1; } delay_cam_;
    long avoided_ = 0;  // thinks in which a bot pilot broke off from another aircraft ahead
    long waited_ = 0;   // thinks in which one held its take-off for traffic on the line
    bool no_wait_ = std::getenv("NO_WAIT") != nullptr;
    std::vector<Mat4> nodes_;

    // The vehicle under control: its template, position and engine load 0..1; "" on foot.
    struct LoopSound {
        // vehicle id * 256 + part; 2^40 + shot id (projectiles in flight); 2^41 + ambient object; 2^42 + 2 * character
        // + patch (falling soldiers)
        long long key;
        std::string tmpl;  // the part's template (it has its own sound script)
        float pos[3];
        float control;     // Engine: load 0..1; RotationalBundle: turning speed, degrees / s
        float speed, accel;  // the vehicle's, m/s and m/s2
        int patch = -1;      // one patch of the script (LandingGear: 0 going down, 1 going up); -1 all of it
        std::string script{};  // set: a soldier sound script ("soldierfallinghigh.ssc"), tmpl the soldier
    };
    // Engine, track, turret and wing loops of every intact vehicle with someone in the driver's seat (the player or a
    // bot), and the in-flight loop of every live projectile whose template has a script; dt: time since the last call
    // (turning and acceleration rates).
    std::vector<LoopSound> loop_sounds(float dt);
    struct SoundPart {
        std::string tmpl, type;  // lower case
        int occurrence;          // Physics::joint's: the how-many-th part of that name in the vehicle
    };
    std::map<std::string, std::vector<SoundPart>> sound_parts_;  // by vehicle template
    std::vector<std::pair<std::string, std::array<float, 3>>> ambient_;  // map objects' looping parts and positions
    bool ambient_found_ = false;
    std::map<long long, Mat4> part_turn_;                        // last joint matrix of each turret part
    std::map<int, float> part_speed_;                            // last speed of each vehicle
    struct Stride {
        float pos[3];
        float next = 0;    // time of its next footstep
        int posture = -1;  // last seen; -1 not seen yet
        unsigned jumps = 0, landings = 0;  // physics counts last seen
        bool chute = false;  // parachute open
        bool swim = false;   // swimming
        bool moving = false; // above 0.5 m/s last frame
        float landed = -10;  // time of its last landing sound
        float jumped = -10;  // time of its last jump
        bool falling = false;  // free fall above 10 m/s, until ground, parachute or water: SoldierFallingHigh
        bool active = false;   // stepped this frame (alive, on foot)
        std::string tmpl;      // its soldier template
        float voiced = -10;  // time of its last hit voice
    };
    std::map<int, Stride> strides_;  // by character: footsteps
    void footsteps(float t, float dt);
    void voice(int ch, const float pos[3], const std::string& tmpl, int source, bool killed);
    bool motion_states(int ch, float forward, SoldierView& v) const;  // swim, ladder, fall, parachute, jump states

    struct SoundEvent {
        std::string tmpl;  // FireArms template; with effect, an EffectBundle (a shot's end effect: explosions)
        float pos[3];
        int source = -1;   // the shooter: -1 the player, a bot's index, 100000 + 16 * vehicle body + seat
        bool reload = false;
        bool effect = false;
        std::string script;  // a soldier sound: the movement script ("soldierrun.ssc"), tmpl the soldier
        int patch = 0;       // its ground patch (0 sand, 1 metal, 2 wood, 3 concrete, 4 grass, 5 gravel)
        SoundEvent(std::string t, std::array<float, 3> p, int src = -1, bool rel = false, bool fx = false, std::string sc = "", int pa = 0)
            : tmpl(std::move(t)), pos{p[0], p[1], p[2]}, source(src), reload(rel), effect(fx), script(std::move(sc)), patch(pa) {}
    };
    // For the HUD, as the original's GameServer::giveDamage sends them: the player's last wound (which of eight
    // directions from where it looks, 0 ahead, clockwise; the damage over its full hit points, at most 0.75) and
    // counts of its wounds and of its own shots that struck an enemy.
    // The original's local kill message (BfMenu::outputLocalKillMessage): the line of the player's own death, shown
    // by the HUD's KillMessage text until the player is in again (BfMenu::updateHud clears it then).
    void wound_for_test(float left) { player_hp = std::min(player_hp, left); }  // the self-test's "weak": the next hit kills
    std::string local_kill;
    int hurt_from = 0;
    float hurt_part = 0;
    unsigned hurts = 0, strikes = 0;
    std::vector<SoundEvent> sounds;  // since the frontend last cleared it
    // phys.fire for a weapon's projectile; remembers its end effect for the sound where it ends.
    int fire(const WeaponDef& w, const float pos[3], const float vel[3], int ignore_vehicle, int ignore_character, int tag, int who = -2);
    std::map<int, std::string> end_effects;  // live shot id -> its projectile's endEffectTemplate
    std::map<int, std::pair<float, float>> blast_push_;  // live shot id -> forceOnExplosion, yModOnExplosion, where not 150 and 1
    std::map<int, std::string> flying_;      // live shot id -> its projectile template, if that has a sound script
    std::map<std::string, bool> has_script_;  // template -> it loads a sound script itself
    std::vector<uint8_t> material_map;       // terrain MaterialManager id per cell, row = z (info.material_size per side)
    int ground_material(float x, float z) const;

    std::function<void(std::function<void()>)> background;  // runs a job on another thread, in order; empty: no threads
    Physics phys;
    Camera cam;
    std::map<std::string, std::string> words;  // lexicon (lexiconAll.dat), set by the window; empty: keys shown
    std::vector<SoldierView> soldiers;
    std::map<std::string, int> skipped;

private:
    struct Seat {
        WeaponDef weapon;
        Mat4 muzzle;  // posed FireArms part, for firing
        bool has_muzzle = false;
        WeaponDef alt;          // on the alternate trigger (bombs); its rack's posed part, rounds and rate
        Mat4 alt_muzzle;
        bool has_alt_muzzle = false;
        Ammo alt_ammo;
        float next_alt = 0;
        float next_fire = 0, exit[3] = {-2, 0, 0}, pos[3] = {};  // pos: the SeatObject, vehicle space
        Mat4 at;                     // the SeatObject's transform, vehicle space
        int show = 0;                // as SeatDef::show
        std::string lower, upper;    // the seated soldier's animation states
        int who = -2;  // -2 empty, -1 the player, else a bot
        std::string pco;  // its PlayerControlObject template (HUD icons)
        Ammo ammo;        // its weapon's rounds (magSize, numOfMag); empty ones refill at depots that workOnVehicles
        Deviation dev, alt_dev;  // FireArms: shots and setMinDev only (no pose, movement or turn parts)
    };
    struct Veh {
        int id = -1;
        std::string name;
        size_t first = 0, parts = 0;
        bool plane = false, ship = false;
        bool fixed = false;  // a gun on the ground (VehicleDef::fixed): its seat 0 aims and fires, nothing drives it
        int kind = -1;  // Tally::Kind
        int team = 0;  // of its crew; 0 empty
        float len = 0, wid = 0, throttle = 0, muzzles_at = -1;  // half its length and width
        float hp = 100;
        int material = 0;
        bool wrecked = false;
        size_t wreck_first = 0, wreck_parts = 0;  // the wreck detail level, drawn once destroyed
        std::vector<Seat> seats;                  // [0] the driver
        struct Entry {  // an EntryPoint (setEntryRadius) under the hull or a seat's PlayerControlObject, vehicle space at rest
            float pos[3] = {}, radius = 0;
            int seat = 0;
        };
        std::vector<Entry> entries;
        Mat4 start;  // where it was placed
        std::vector<std::array<float, 2>> track_shift;  // per Track
        float track_run[2] = {};  // how far the first two have run in all, for checks
        int posed = 0;  // its parts are where they belong: 1 intact, 2 wrecked; 0 not yet or it moves
        bool gear_down = true;  // aircraft landing gear
        float gear_moving = 0;  // seconds of gear travel left
        struct ArmorFx {  // addArmorEffect <hp> <effect> <pos>: running while hp is below <hp>; 0: on destruction
            float below = 0;
            std::string effect;
            float pos[3] = {};
            int id = -1;
        };
        std::vector<ArmorFx> armor_fx;
        struct PartFx {  // an EffectBundle on a part (wheel dust, exhaust, bow wave): vehicle space at rest
            std::string effect;
            Mat4 local = Mat4::identity();
            int id = -1;
        };
        std::vector<PartFx> part_fx;
        float wrecked_at = 0;
        bool gone = false;  // the wreck has been cleared away
        bool spawn_off = false;  // disableSpawnPointsOnEnter
        int rocket = -1, launcher = -1;  // a launcher's guided rocket (kept in reserve); a guided rocket's launcher
        float oxygen = 1, sub_at = 0;  // a submarine's air (0 to 1) and when its depth rules last ran
        float lost_time = -1, lost_far = 0, lost_damage = 0, left_at = 0, lost_hit = 0;
        int hit_by = -2, hit_tag = 0;  // who last hurt it (its blast is theirs for 2 s), and their team
        float hit_at = -1e9f;  // abandoned: see respawn_vehicles; left_at: last manned
        float respawn_min = -1, respawn_max = -1;  // its spawner's delays (s); -1: never comes back
        float no_pilot_until = 0;  // a bot's take-off failed, or it got hopelessly stuck, here: no bot drives it until then
        bool spare = false;        // a server runs the battle: waiting, out of sight, for one of the server's to stand in for
    };
    // LandingGear settings of an aircraft (its first LandingGear part), defaults as the Mac client's template;
    // travel = setMaxRotation / setMaxSpeed (shortcut: the original stops the sound when the rotation stops).
    struct Gear {
        bool has = false;
        float down_height = 30, up_height = 20, down_input = 0.65f, up_input = 0.85f, travel = 1;
    };
    std::map<std::string, Gear> gears_;  // by vehicle template
    void landing_gear(float dt);

    struct Depot {  // placed SupplyDepot (ammo boxes, medic lockers, airfield and vehicle depots; half-tracks' are not placed)
        float pos[3] = {}, radius = 0, health = 0;
        bool soldiers = true, vehicles = false;      // workOnSoldiers, workOnVehicles  // health: hit points per second (setHealth second value; unverified)
        int team = 0;                                // 0: both
        std::map<int, float> ammo;                   // ammoType -> rounds per second (addAmmoType third value; unverified)
    };
    std::vector<Depot> depots;
    void supply(float step);
    void respawn_vehicles();
    void wreck(Veh& v);
    int respawned_vehicles = 0;
    int nearest_depot(const float pos[3], int team, const WeaponDef& w) const;
    struct SpawnPt {
        float pos[3] = {}, yaw = 0;
        int group = -1;
        bool para = false;  // setSpawnAsParaTroper: spawns in the air, parachute open
        int veh = -1, team = 0;  // on a ship (moves with vehicle `veh`, local offset `local`), owned by `team`
        float local[3] = {};
    };
    static int spawn_key(const SpawnPt& sp) { return sp.veh >= 0 ? 1000 + sp.veh : sp.group; }  // a place to choose: a group, or a ship
    void move_spawns();  // spawn points on vehicles follow them
    struct NestedSpawn {
        Mat4 at;
        int group;
        bool para;
    };
    void nested_spawns(const std::string& n, Mat4 at, int depth, std::vector<NestedSpawn>& out) const;
    void launch_rocket(Veh& lv, const Seat& st, float t);
    float rocket_throttle(const Veh& v, float dt);
    struct Plan {
        std::vector<float> path;
        std::atomic<bool> done{false};
    };
    struct ShipPlan {  // a route over a ship's decks being worked out (see walk_ship)
        std::vector<float> path;
        float off[2] = {}, goal[2] = {};
        int ship = -1;
        bool found = false;
        std::atomic<bool> done{false};
    };
    struct Bot {
        int ch = -1, team = 0;
        Score score;
        std::string tmpl;
        size_t first = 0, parts = 0;
        size_t held_first = 0, held_parts = 0;  // its primary weapon's draw items
        float hp = 30, yaw = 0, pos[3] = {};
        bool dead = false, moving = false;
        int order_area = -1;  // the strategic AI area it was last sent to, and the point picked there
        float order_at[2] = {};
        float died_at = 0;
        float hit_at = -10;            // last wound it lived through: flinches
        bool hit_back = false, hit_head = false;
        WeaponDef weapon;
        Ammo ammo;
        Deviation dev;  // shortcut: one for all its weapons (the original keeps one per weapon)
        int kit = 1, posture = 0;  // posture as Physics::set_posture
        WeaponDef grenade;         // the kit's hand grenade, if any
        Ammo grenades;
        float next_grenade = 0;
        WeaponDef sidearm;  // the kit's pistol: fired once the primary has no round and no magazine left
        Ammo side_ammo;
        size_t side_first = 0, side_parts = 0;
        WeaponDef mine, pack;  // engineers: landmines laid near flags its team holds, packs left by enemy vehicles
        Ammo mines, packs;
        float next_mine = 0;
        float next_fire = 0, seen_at = -1, next_look = 0, last_shot = -10;
        float scout_until = 0, next_scout = 0, scout_yaw = 0;  // standing to look at a sound or at what hit it
        bool was_reloading = false;
        int target = -2;  // -2 nobody, -1 the player, else a bot
        float check_at = 0, check_pos[2] = {}, detour_until = 0, detour[2] = {};  // getting unstuck
        // On a ship's decks (see walk_ship): its route there, ship space, and stepping off over the side.
        int ship = -1;
        std::vector<float> ship_path;
        std::shared_ptr<ShipPlan> ship_plan;
        size_t ship_wp = 0;
        float ship_goal[2] = {}, ship_plan_at = 0, ship_check_at = 0, ship_check[3] = {}, off_until = 0, off_dir[2] = {};
        int ship_fails = 0;
        float born_at = 0, born[3] = {};
        float far_at = 0, far_pos[2] = {};
        float drive_at[3] = {};  // a driver with no flag to take: the ordered area's place
        int drive_area = -1;
        float patrol_at = 0;  // holding an area: the next walk to another place in it
        bool patrol = false;  // where it was 20 s ago: walking about one spot is being stuck too  // tests: when and where it last came into the battle
        int veh = -1, vseat = -1;  // the vehicle and seat it sits in
        float board_at = 0;        // next look for a vehicle to board
        float idle_since = 0;      // in a fixed gun: since it last had a target
        float left_gun_at = -1e9f; // got out of a fixed gun
        float board_pos[3] = {};   // where it got into one: where it gets out again
        float held_s = 0, held_at[3] = {};  // held up on foot, s; where it last was (HELD_LIST)
        int want_veh = -1;         // an empty aircraft it walks to, to fly it
        bool no_way = false;  // its goal is across water: it waits for a ride (see the bots' walking)
        bool spare = false;   // a server runs the battle: waiting for one of the server's soldiers to stand in for
        int net_item = -1;    // a server's soldier: the itemIndex of the weapon in its hand
        float want_until = 0;      // gives up walking to it then
        bool airborne = false;     // flying: past the take-off (first time 30 m up)
        float nose = 0, nose_rate = 0;  // flying: the nose's angle (radians) and how fast it rises, for a damped stick
        float takeoff_heading = 0, takeoff_y = 0; // flying: the height it got in at, and: the heading it got in with, held on the take-off run (radians)
        float takeoff_until = 0;   // flying: given up if not up by then
        float jam_at[2] = {};      // where it was last stuck
        int shut = -1;             // driving: a flag there is no way to, left out until then
        float shut_until = 0;
        float reverse_until = 0;   // driving: backing out of a jam
        int jams = 0;              // stuck checks in a row while driving; gives up the vehicle at 4
        int why = 0;               // driving: what it did last (0 on its way, 1 behind a moving one, 2 round a standing one, 3 backing, 4 waiting for a route, 5 turning)
        std::shared_ptr<Plan> plan;  // a route being worked out
        std::vector<float> path;  // waypoints (x, z) to the flag it runs for
        size_t waypoint = 0;
        int path_goal = -1;       // flag index the path leads to
        float replan_at = 0;
        struct Bad { float x = 0, z = 0, r = 0, until = -1; } bad[4];  // where it got stuck: its next routes go round
        int bads = 0;
        float mark_at = 0, mark[2] = {};  // for progress_
    };

    const VehicleDef* def_for(const std::string& name);
    float ground(float x, float z) const;
    bool free_seat(const Veh& v) const;
    float spawn_height(const SpawnPt& sp) const;
    void mark_low_objects(NavGrid& g, const std::map<std::string, CollisionMesh>& meshes, const std::set<std::string>& skip) const;
    // Infantry route from pos to (gx, gz); from a blocked cell it first leaves by the nearest free cell in sight.
    // Routes: worked out by `background` when the frontend gives one (nothing else may plan meanwhile: nav_path keeps its
    // tables between calls), else at once. have_route: takes a finished one; true while one is still awaited.
    void route(Bot& b, float gx, float gz);
    // From inside a building the route map shows as solid (a bunker's spawn point): the way out, felt out a metre at a time, to the
    // nearest open country; x, z pairs, empty if none within 24 m. Kept per starting metre. shortcut: ours, the original's is unread.
    const std::vector<float>& way_outdoors(const float pos[3], int ch);
    std::map<std::pair<int, int>, std::vector<float>> outdoors_;
    std::vector<int> area_size_;
    int felt_out_ = 0;  // places felt in this think step
    struct Feel {
        bool active = false;
        std::pair<int, int> key;
        size_t next = 0;
        float x0 = 0, y0 = 0, z0 = 0;
        int ch = -1;
        std::vector<int> from, queue;
    } feel_;
    void plan(Bot& b, const NavGrid& grid, const NavGrid* second, float x, float z, float gx, float gz, std::vector<float> first);
    static bool awaits_route(Bot& b);
    // Seconds spent wanting to get on, and of those hardly moving (per half second under 0.4 m): on foot, driving
    // why[]: held-up driving time by what the driver was doing (a measurement for the jams; see drive's reasons)
    struct Progress { float going[2] = {}, held[2] = {}, why[8] = {}; } progress_;
    void measure(Bot& b, float t, int driving);
    bool walk_ship(Bot& b, const float goal[3], float t);  // true: it walks on (or off) a ship this step
    const ShipNav* ship_nav_for(const Veh& v);
    void way_out(Bot& b, float t);
    int put = 0;  // soldiers moved by hand in the last resort
    void got_stuck(Bot& b, float x, float z, float r, float t) { b.bad[b.bads++ % 4] = {x, z, r, t + 60}; }
    bool tight(const NavGrid& g, float x, float z) const;  // beside a wall or between two
    // The vehicle in the way of something at pos going (fx, fz): its middle this far ahead and to the right, and how far it reaches both ways.
    struct InWay { int veh = -1; float ahead = 0, side = 0, ahead_half = 0, side_half = 0, speed = 0; };
    // Fixed guns are not counted: soldiers and vehicles meet them as they did when they were scenery (collision only)
    InWay in_the_way(const float pos[3], float fx, float fz, float half_width, float reach, int own, int skip) const;
    void add_vehicle(const std::string& name, Mat4 world, int team = 0);
    const ConObject* object_template(const std::string& n) const;
    float hitpoints(const std::string& n) const;
    static constexpr float kPlayerHealth = 100.0f / 30.0f;
    float player_full() const;  // the player's full health
    std::string primary(int tm, int kt) const;
    std::vector<std::string> kit_weapons(int tm, int kt) const;  // kit order, those with a projectile and medic packs
    int spawn_team(const SpawnPt& sp, int who) const;  // who: 1 the player, 2 a bot
    std::map<int, int> group_team_, group_only_;  // group_only_: 1 onlyForHuman, 2 onlyForAI
    struct Cloth {  // a flag on its pole: one scene item per team that can fly it
        size_t flag = 0, item = 0;
        int team = 0;
        Mat4 world;
    };
    std::vector<Cloth> cloths_;
    std::vector<std::pair<size_t, size_t>> ctf_items_;  // per CTF flag: first scene item, count
    static constexpr int kCtfPlayer = 1 << 20;          // the player's soldier id in CTF  // spawnPointManager.group / groupTeam: spawn groups no flag owns
    void get_in_out();
    void walk(float forward, float right, bool jump, bool slow);
    void fire(float t);
    float game_time() const { return now; }
    // Respawn waves (the dedicated server's gameStatusPlaying, game.serverSpawnTime 20 / serverSpawnDelay 3, the retail
    // ServerSettings): the dead come back at the first wave, every 20 s from the start, at least 3 s after dying.
    static float next_wave(float died) { return std::ceil((died + 3) / 20) * 20; }
    void player_dies(int killer = 0);
    bool deploy_ = true;       // the player wants in at the next wave
    bool lived_ = true;        // has been in the battle: its body lies where it fell
    int spawn_group_ = -1;
    Score score_;              // the player's
    Score* score_of(int who) { return who == -1 ? &score_ : who >= 0 && static_cast<size_t>(who) < bots.size() ? &bots[static_cast<size_t>(who)].score : nullptr; }
    int points(const char* what, int normal) const;  // ScoreManager.<what>
    std::array<std::pair<int, int>, 4096> shooters_{};  // shot id % 4096: shot id + 1, who fired it (-1 the player, a bot, -2 nobody)
    int shooter(int shot) const {
        const auto& s = shooters_[static_cast<size_t>(shot) % shooters_.size()];
        return shot >= 0 && s.first == shot + 1 ? s.second : -2;
    }
    int by_ = -2;                                  // who fired the shot being dealt with
    // What it was fired with, for the kill line: the weapon's template, or the vehicle's for a crew (lower-case names;
    // shot id % 4096 as shooters_). Empty: nothing to name (a wreck's blast).
    std::set<std::string> with_names_;
    std::array<const std::string*, 4096> shot_with_{};
    std::string with_;
    // How the original's bots see (BotMain::sense): only along their own view, out to the level's
    // aiSettings.setViewDistance (AISettings' own 600 where a level sets none), and they fire only within 0.9 x their
    // weapon's weaponTemplate.maxRange (BBPFireInfantery). The weaponTemplates are in Objects/*/AI/Weapons.con.
    struct AiWeapon {
        float min_range = 0, max_range = 0, deviation = 5, sound = 0;  // sound: setSoundSphereRadius
    };
    float view_distance_ = 600;
    bool old_bots_ = false;  // OLD_BOTS=1, for comparing: sight all round to 120 m, the aim of before 2026-12-30, no turning to sounds or hits
    static constexpr float kScoutLook = 2.0f;  // guessed: how long a bot stands looking at a sound or a hit's origin
    std::map<std::string, AiWeapon> ai_weapons_;  // by lower-case weaponTemplate name
    void read_ai();
    // What makes the original's bots turn (BBScout): a heard enemy shot, or a hit, draws a look at where it came from;
    // only what the look then shows is fought. Shots of the step before, for the bots to hear: place, side, radius.
    struct Heard {
        float pos[3] = {}, radius = 0;
        int team = 0;
    };
    std::vector<Heard> heard_, heard_now_;
    const AiWeapon* ai_weapon(const WeaponDef& w) const {
        auto it = w.ai.empty() ? ai_weapons_.end() : ai_weapons_.find(w.ai);
        return it == ai_weapons_.end() ? nullptr : &it->second;
    }
    void chase();  // the camera in a vehicle
    float look_[2] = {}, chase_look_[2] = {}, chase_yaw_ = 0, chase_at_ = -1;
    static std::string fall_state(const Bot& b);
    void hurt_mark(const float from[3], float damage, float full);
    bool position_of(int who, float out[3]) const;  // the player (-1) or a bot
    void killed(int victim, int victim_team);      // by by_: points, deaths, the line of text
    void dress();                                  // the player's body and weapons for its team and class
    struct Body {
        size_t first = 0, parts = 0, fp_first = 0, fp_parts = 0;
    };
    std::map<int, Body> bodies_;                                  // both teams' player bodies (choose_spawn)
    std::map<std::string, std::pair<size_t, size_t>> held_items_;  // hand weapons' draw items
    void apply_hits();
    void think(float t, float step);
    void demo_play(float sim_seconds);
    void demo_vehicle();

    const Vfs& vfs;
    Con& con;
    Effects effects{con};  // smoke, fire, explosions, muzzle flashes (visual only)
    void effect(const std::string& name, const float pos[3], const float dir[3] = nullptr, bool sound = true);
    void armor_effects();
    const Heightmap& hm;
    const TerrainInfo& info;
    std::vector<DrawItem>& scene;
    GameOptions opt;

    std::vector<Veh> vehicles;
    int cur = -1;  // the vehicle under control
    std::map<std::string, std::unique_ptr<VehicleDef>> defs;  // by template; null if it cannot move
    std::map<std::string, std::unique_ptr<ShipNav>> ship_navs;  // by template: ships with a deck mesh; null otherwise

    int player = -1, team = 2;
    int seat = 0;  // the player's seat in vehicle `cur`
    void take_seat(int s);
    size_t sol_first = 0, sol_parts = 0;
    std::map<int, std::string> team_skins;
    // setMinimapIcon / setMinimapIconSize of a template: "Minimap/x.tga" as menu/texture/minimap/x; empty: none
    std::string minimap_icon(const std::string& tmpl, float* size) const;
    std::map<std::pair<int, int>, std::string> kits;
    std::string soldier_tmpl, weapon_name = "M1Garand", lower_state = "lb_stand";
    float move_f = 0, move_r = 0;

    Conquest game;
    Sai sai;          // the level's strategic AI (ai/ scripts), when it has areas
    bool sai_on = false;
    // Objective mode: the objects DestroyTargetObjectives name (a spawner instance's setName), with hit points and a
    // world box; destroyed, their wreck level of detail shows.
    struct Target {
        std::string name;
        float hp = 1, max_hp = 1;
        int material = 0;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        std::vector<size_t> intact;            // scene items of the object as placed
        std::vector<std::pair<size_t, Mat4>> wreck;  // its wreck items, kept out of sight until destroyed
        bool down = false;
        float centre(int k) const { return (lo[k] + hi[k]) / 2; }
    };
    std::vector<Target> targets_;
    int attacker_ = 0;  // objective mode: the team whose root objective is a composite (destroy them all)
    float target_distance(const Target& tg, const float p[3]) const;  // to its box, 0 inside
    void hurt_target(Target& tg, float dmg);
    std::vector<SpawnPt> spawn_points;
    std::vector<Bot> bots;
    NavGrid nav;  // infantry map of the level, 2 m cells; empty: bots run straight
    NavGrid nav_open;  // the same with the majority rule (thin walls and narrow gaps open): routes nav cannot find
    NavGrid tank_nav;  // tank map, 4 m cells; empty: bot drivers go straight
    NavGrid boat_nav;  // landing craft (else boat) map, 4 m cells; empty: boats go straight
    bool troop_boat(const Veh& v) const { return v.ship && !v.plane && v.len < 8; }  // LCVP, Higgins, Daihatsu
    void disembark(Veh& v, float t);
    void ashore(Veh& v, float t);
    // Out of rounds and magazines for its primary (not reloading), with a pistol: it fires the pistol.
    static bool on_sidearm(const Bot& b, float t) {
        return !b.sidearm.name.empty() && !b.ammo.unlimited && b.ammo.rounds == 0 && b.ammo.spare == 0 && !b.ammo.reloading(t);
    }
    void lay_charges(Bot& b, size_t bi, float t);
    void board(Bot& b, float t);
    void crew(Bot& b, float t, float step, const float* target, int target_veh);
    void leave(Bot& b);
    void fire_alt(float t);                         // the player's alternate trigger
    bool drop(Veh& v, Seat& st, float t, int tm);   // the seat's alternate weapon (a bomb), if ready
    void fly(Bot& b, float t, const float* target);
    float takeoff_line(size_t vi) const;  // the heading (radians) of the longest clear, level run from an aircraft
    int want_plane(size_t vi) const;  // the bot walking to that aircraft, or -1
    bool runway_clear(size_t vi) const;  // nothing parked straight ahead of that aircraft
    bool drawn_ = false;  // pose() runs, and keeps the muzzles up to date
    void refresh_muzzles(Veh& v);
    void seat_point(const Veh& v, size_t s, float out[3]) const;
    const Seat* shown_seat(int veh, int s) const;  // the seat if its soldier is drawn (seatFlags), else null
    Mat4 seated(int veh, const Seat& st) const;     // where a seated soldier's model goes
    std::array<int, 3> deaths{0, 0, 0};
    int detours = 0;  // sidesteps taken by stuck bots
    size_t route_printed_ = 0;  // ROUTE_PRINT
    int vaults = 0;   // jumps over knee-high things by stuck bots
    int ship_routes = 0, ship_offs = 0;
    int gun_mans = 0, gun_leaves = 0;  // bots into and out of fixed guns
    int sorties = 0, failed_takeoffs = 0, plane_wrecks = 0;  // bot pilots: take-offs made, given up; aircraft destroyed
    float air_s = 0;                                         // bot pilots' seconds in the air
    float gun_held = 0;                // of the held-up time on foot: within 60 s of leaving one
    float gun_walk_held = 0;           // and walking to one  // routes planned on ships' decks; bots stepped off a ship's side
    int grenades_thrown = 0, boardings = 0, wrecks = 0, mines_laid = 0, packs_laid = 0, bombs = 0;
    int bot_shots_ = 0, bot_hits_ = 0;  // by bots on foot with their guns: fired, and met a soldier (the demo's report)
    float bot_shot_range_ = 0;          // the sum of the distances they fired over
    DamageTable damage;
    WeaponDef hand;  // the weapon in hand, and its ammunition
    Ammo hand_ammo;
    Deviation hand_dev;
    std::vector<std::pair<WeaponDef, Ammo>> loadout;  // the kit's weapons that fire; the held one's ammo lives in hand_ammo
    size_t slot = 0;
    std::vector<std::pair<size_t, size_t>> loadout_items;  // per slot: first draw item, count (held weapon models)
    size_t add_weapon_items(const std::string& weapon);    // appends a hand weapon's parts far below; returns the count
    void select(size_t i);
    void best_loaded();  // the kit's first weapon with rounds left (BFSoldier::selectBestLoadedWeapon)
    void refill_loadout();
    // Thrown weapons: how hard (0 to 1, while the trigger is held), and the throw on its way out of the hand
    float heat_ = 0, threw_at_ = -100;
    // A kit's ActiveKitPart (Secret Weapons' rocket pack), by the original's rules: see Game::pack_step.
    struct Pack {
        bool found = false;
        float active[3] = {0, 0, 0}, passive[3] = {0, 0, 0};  // setActiveAcceleration, setPassiveAcceleration (m/s2)
        float burst = 0;                                      // 1 / burstFrequency: s between two pushes
        float heat_active = 0, heat_passive = 0, cooling = 0; // per tick of 1/30 s (the settings over 30)
        bool no_climb = false, no_crouch = false, no_swim = false, no_lie = false;  // addToNegativeMask
        std::string fx, fx_idle, part;                        // its flame and DefaultEffectTemplate; the part's template
        float persist = 0;                                    // ActiveEffectPersistance, ticks
        bool no_fall = false;                                 // OverrideAirMovementInhibitations: no free fall
        float damping = 1;                                    // Damping: scales the height a fall or a blow counts (the pack: 0)
    } pack_;
    std::string pack_of_ = "?";  // the kit pack_ was read from
    int pack_state_ = 3;         // 0 pushing, 1 passive, 3 barred or too hot
    float pack_heat_ = 0, pack_timer_ = -1, pack_tick_ = 0;
    bool pack_room_ = false;     // 5 m clear overhead at the last push tried
    void pack_step(bool trigger, float dt);
    void outside_step(float dt);
    float outside_ = 0;  // seconds the player has been outside the combat area, up to the time allowed
    // Kits lying at the level's ObjectSpawners (the rocket pack's four maps): taken with the use key.
    struct KitPickup {
        std::string kit;
        float pos[3] = {0, 0, 0}, delay = 60, back_at = -1;  // back_at >= 0: its kit is gone, the next lies there then
        bool away = false;                                   // taken: worn, left elsewhere, or waiting for back_at
        std::vector<std::pair<size_t, Mat4>> items;          // its draw items and where they lie
    };
    std::vector<KitPickup> kit_pickups_;
    std::string picked_kit_;  // the player's kit when not its class's: until it dies
    bool pick_up_kit(bool firing);
    int kit_in_reach() const;
    struct KitLying {  // a kit a soldier left: gone at `until` unless taken
        std::string kit;
        float pos[3] = {0, 0, 0}, until = 0;
        int from = -1;  // the spawner it came from, -1 a class's kit
        size_t item = 0;
        bool shown = false;
    };
    std::vector<KitLying> kits_lying_;
    std::map<std::string, size_t> kit_item_;  // a class kit's lying model in the scene
    int worn_from_ = -1;                      // the spawner whose kit the player wears
    float picked_at_ = -10;
    void lay_kit(const std::string& kit, int from, const float pos[3], float heading);
    void kit_gone(size_t i);
    void pack_show();
    int pack_fx_[2] = {-1, -1};  // running effects: flame, idle
    bool pack_flame_ = false;    // the flame burns (a push, and ActiveEffectPersistance after it)
    float pack_since_ = 0;       // ticks since the last push
    bool free_fall_ = false;     // the player's: the parachute may open
    float air_k_ = 0.01f, chute_speed_ = 0;  // the soldier's drag / mass and setParachuteSpeed
    const std::string* kit_name(int tm, int kt) const;
    struct Throw { WeaponDef w; float at = -1, heat = 1; bool stab = false; } throw_;
    std::map<std::string, WeaponDef> hand_alts_;  // by hand weapon: its child on the alternate trigger
    const WeaponDef* hand_alt();
    float alt_seen_ = -1;  // when the alternate trigger was last down (one stab per press)
    long stabs_ = 0;
    void release(float t);
    struct Shape { std::vector<std::pair<std::string, Mat4>> parts; };
    struct Airborne {  // a shot with something to see
        const Shape* shape = nullptr;
        float spin = 0, born = 0, yaw = 0, turned = 0;
        bool thrown = false, streak = false;
        int trail = -1;
        float pos[3] = {}, vel[3] = {};
        std::array<std::array<float, 3>, 36> path{};  // a thrown one's last places, newest first
        int places = 0;
    };
    const Shape* shape_of(const std::string& projectile);
    void airborne(float dt);
    std::map<std::string, Shape> shapes_;
    std::map<int, Airborne> air_;
    std::map<std::string, int> tracer_turn_;
    bool fire_held = false;  // trigger held last step (fireOnce weapons)
    // a server's battle
    std::vector<Score> net_scores_;
    struct NetShot {  // a round to see (a tracer), flown here for the eye only
        float pos[3], vel[3], until;
    };
    std::vector<NetShot> net_shots_;
    float item_differs_ = -1;  // since when the server has another weapon in the player's hand than the game
    int net_reload_taps_ = 0;     // actions still to carry the reload key
    float net_reload_next_ = 0;   // no reload asked by itself before this
    float fire_edge_ = -10, net_fire_seen_ = -10;  // when the trigger went down; when the server last had the soldier firing
    void net_fire(float t);
    void net_round(const WeaponDef& w, const float pos[3], const float dir[3]);
    float last_shot = -10;   // the player's, game time
    bool was_reloading = false;
    // Upper-body and weapon states for a soldier holding `w`: firing (shot within the last moment), reloading.
    void arm_states(SoldierView& v, const std::string& w, const WeaponDef& def, const Ammo& ammo, float shot, int pose) const;
    int posture = 0;         // the player's: 0 stand, 1 crouch, 2 prone
    size_t chute_first = 0, chute_parts = 0;  // the parachute's draw items (far below while closed)
    size_t fp_first = 0, fp_parts = 0;        // first-person arms and body (far below in third person)
    bool first_person = false;
    float hands[3] = {-0.12f, -1.56f, 0.1f};  // center1pHands: the 1p rig's origin from the camera
    float chute_k = 0;                         // setParachuteDrag / mass of the player's soldier
    float fall_damage(int character, float full);  // hit points lost on the last landing
    float soldier_impact(float v, float a, float drop, float mat, float damping = 1) const;
    mutable float soldier_speed_mod_ = -1;  // the soldier template's speedMod, read on first use
    bool collide_log_ = std::getenv("COLLIDE_LOG") != nullptr;
    // Material 99: the original's collision handlers destroy what touches such a face (soldier, vehicle, any object).
    // In the game's models they are kill floors inside the sealed parts of buildings and under the floors of the
    // others (FIDELITY.md). On since 2026-12-29, once our own ways into sealed parts were shut: stuck bots were put at
    // the terrain's height inside Omaha's concrete, and vehicles went through walls from outside (physics.cpp,
    // old_winding). DEADLY_FACES_OFF=1: the rule off, for comparing.
    bool deadly_on_ = std::getenv("DEADLY_FACES_OFF") == nullptr;
    std::map<int, std::vector<std::array<float, 4>>> trail_;   // log only (COLLIDE_LOG): where each bot was
    std::map<int, std::vector<std::array<float, 7>>> vtrail_;  // and each vehicle
    float trail_at_ = 0, vtrail_at_ = 0;
    int no_footing_ = 0;  // stuck bots not put on their way: nowhere to stand at its next point
    bool lying = false;      // prone toggled on
    float eye_height() const { return posture == 2 ? 0.35f : posture == 1 ? 1.0f : 1.5f; }
    static float body_height(int p) { return p == 2 ? 0.7f : p == 1 ? 1.2f : 1.8f; }  // as the physics capsules
    struct Placed {  // mines (go off near a vehicle) and explosive packs (go off on detonate)
        int shot = -1;
        float near = 0;
        int owner = -1;           // -1 the player, else the bot that placed it
        float radius = 0, at = 0;  // a bot's pack: its blast radius, when it was left
    };
    std::vector<Placed> placed;
    void placed_charges(bool detonate);
    float zoom_fov = 1;
    std::string zoom_of;  // the weapon it belongs to
    void zoom_step(bool toggle, float dt);
    float aim_ = 0, aim_pos_[3] = {}, aim_turn_[3] = {}, fov_now_ = 1;  // the weapon moved to the eye: how far (0..1), where, turned
    bool aim_sights_ = false;
    float hand_next = 0, player_hp = 30, respawn_at = -1, now = 0;
    bool player_dead = false;
    float player_died_at = 0, player_died[3] = {};  // when and where, for the camera and the body
    std::vector<std::pair<float, std::string>> feed;  // (game time, message): kills, captures, destroyed vehicles
    void announce(int patch);  // a GamePlay.ssc announcement to the player, in its language
    void heal(float t);        // the player's medic pack in use
    float healed_sound_ = -10;
    void radio(int key);
    struct RadioLine {
        std::string text, extra, shown;  // lexicon RADIO_HEADING_<text> / RADIO_<text>; extra: a control point's name
                                         // (sent); shown: in the menu instead of extra ("CLOSEST")
        int radio = -1, voice = -1;
    };
    std::vector<RadioLine> radio_items() const;  // the open category, by F-key (7); empty text: nothing there
    std::string word(const std::string& key) const;  // lexicon text, else the key
    int radio_menu_ = -1;  // open radio category, -1 closed
    bool radio_bar_ = true;  // the radio category row shown (F8)
    float radio_until_ = 0, tickets_start_ = 0;
    void note(std::string m) {
        while (!feed.empty() && now - feed.front().first > 6) feed.erase(feed.begin());
        feed.emplace_back(now, std::move(m));
    }
    std::mt19937 rng{1942};  // AI aim error; fixed seed: --shot runs repeat
};

}  // namespace obf
