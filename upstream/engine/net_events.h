// The original's data payload: the player's actions, game events and object ("ghost") updates, and a client's
// picture of the game built from the events. Layouts: docs/formats/network.md and tools/bfnet.py (the reference
// this is checked against). Events are held as their fields in the order sent; what a field means is known only
// where network.md says so.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "net.h"

namespace obf::net {

struct Field {
    enum Kind : uint8_t { kNumber, kBytes, kFloat } kind = kNumber;
    int64_t n = 0;
    std::string b;  // raw bytes or a string's characters
    float f = 0;
};

struct Event {
    int id = 0;
    std::vector<Field> f;
    Event() = default;
    explicit Event(int i) : id(i) {}
    Event& num(int64_t v) { return f.push_back({Field::kNumber, v, {}, 0}), *this; }
    Event& bytes(const std::string& v) { return f.push_back({Field::kBytes, 0, v, 0}), *this; }
    Event& real(float v) { return f.push_back({Field::kFloat, 0, {}, v}), *this; }
    int64_t n(size_t i) const { return i < f.size() ? f[i].n : 0; }
    float r(size_t i) const { return i < f.size() ? f[i].f : 0; }
    std::string text(size_t i) const;  // a bytes field up to its first NUL
};

const char* event_name(int id);                // nullptr: no such event
const char* event_layout(int id);              // its fields (see net_events.cpp), "*" for one with branches
bool read_event(BitReader& r, Event& e);       // false: unknown id or past the end
bool write_event(BitWriter& w, const Event& e);  // false: unknown id or fields that do not fit its layout

struct Action {
    uint16_t v[6] = {};  // six 12-bit values (meaning open)
    uint32_t w = 0;
};

struct GhostEntry {
    int kind = 0;  // 0 nothing more, 1 an update, 3 removed
    int id = 0;    // networkable id
    bool flag = false;
    size_t at = 0, bits = 0;  // where the update lies in the payload (kind 1)
};

struct Payload {
    uint32_t mask = 0;
    // 0: the player's actions (client to server)
    int32_t first_frame = 0;
    std::vector<Action> actions;
    // 1: game events (reliable)
    int block = 0;
    bool block_flag = false;
    std::vector<Event> events;
    // 2: ghosts (server to client)
    uint32_t tick = 0;
    bool control = false;  // the player's own object's state is there
    size_t control_at = 0, control_bits = 0;
    std::vector<GhostEntry> ghosts;
    bool open = false;  // a download section follows, not read
};
// False if a section could not be read to its end. `end`: the bit where reading stopped.
bool read_payload(const Bytes& d, Payload& p, size_t* end = nullptr);
// A client's payload: its actions (if any) and events (if any). Ghosts are never a client's to send.
Bytes write_payload(const Payload& p);

// --- what a client knows of the game, from the events ---

struct NetPlayer {
    std::string name;
    int team = -1;
    int soldier = -1, vehicle = -1;  // networkable ids: the player's own body, and what they sit in (-1: nothing)
    int net_id = -1;                 // the player's own networkable (score, deaths and the rest come as its updates)
    int score = 0, kills = 0, deaths = 0, teamkills = 0, flag_attacks = 0, kit = -1;
    int respawn_in = -1;  // seconds, while waiting
    int kit_id = -1;      // the kit it wears (HandlePickup); its weapons' own objects have the ids after it
};

struct NetObject {
    uint32_t tmpl = 0;  // index into the server's template list
    bool placed = false;
    float pos[3] = {}, rot[3] = {};
    float quat[4] = {0, 0, 0, 1}, vel[3] = {};  // from updates; rot is only what CreateObject said
    bool moved = false;                          // an update has placed it
    int flag_value = 0;                          // a control point's 4-bit value and flag (meaning open)
    bool flag_set = false;
    bool hidden = false;  // the server has stopped telling about it (too far): the original switches it off until its next update
    // a soldier's, from its updates (net_ghosts.h read_soldier)
    int hp = -1;              // hit points, 0 - 30; -1: not told yet
    int state = 0;            // BFSoldier::setStateBits: 0x10 under a parachute, 0x20 zoomed; bits 8 - 12 the recoil state
    int item = -1;            // the itemIndex of the weapon in its hand
    int anim[2] = {-1, -1};   // its two animation state numbers (fields 0x20, 0x40)
    int move[2] = {};         // its movement input: forward, aside, each -127 .. 127
    bool firing() const { return (state >> 10 & 7) != 0; }  // seen: 4 - 7 firing a gun, 17 - 19 healing with the medic's bag; 0 else
};

// A weapon of a kit as its own object (FireArmsNetworkable): only weapons whose template sets a networkable info.
struct NetArm {
    std::string weapon;    // its template
    int mag = 0, mags = 0; // the template's magSize and numOfMag: they set the update's widths
    int rounds = -1, spare = -1;  // in the magazine; magazines besides it. -1: not told yet
    int kit = -1;          // the kit object it belongs to
    unsigned told = 0;     // updates taken
};
struct NetArmDef {
    std::string weapon;
    int mag = 0, mags = 0;
};

// HitFromPos, to the player who was hit (GameServer::giveDamage): from which of eight directions, 0 ahead of where
// it looks and on clockwise, and how hard, 0 - 255 (4 of 30 hit points came as 39, the killing shot as 191).
struct NetHit {
    int sector = 0, strength = 0;
};

struct NetKill {
    int kind = 0, player = 0, victim = -1;
    uint32_t weapon = 0;
};

struct Base;

class World {
public:
    std::string game, mod, server, welcome;
    std::string level, mode;  // "bf1942/levels/berlin/", "conquest.con"
    int status = -1;          // 3 before a round, 1 playing, 2 round over
    int me = -1;              // the player id the server gave this client
    uint32_t tick = 0;        // 30 a second from the round's start
    uint32_t rounds = 0;      // ResetMap messages seen
    std::map<int, NetPlayer> players;
    std::map<int, NetObject> objects;
    struct Said {
        int player;  // -1: the server
        std::string text;
    };
    std::vector<Said> chat;
    std::vector<NetKill> scores;  // ScoreMsg as they came (kept short: the newest 64)
    unsigned scores_told = 0;     // how many came in all: a reader finds the ones it has not seen
    std::vector<NetHit> hits;     // the player's own wounds, for the reader to take and clear (kept short: 16)
    // Weapons' own objects, by networkable id. A kit's are the ids after the kit's own, in the kit's addTemplate
    // order (seen: soldier 1426, its three grenades 1427 - 1429, kit 1430, DP 1431, Colt 1432, grenades 1433; the
    // knife has no networkable info and no object). `kit_arms` names them for a kit template number: without it
    // (nobody has loaded the game's scripts yet) they are not read.
    std::map<int, NetArm> arms;
    std::function<std::vector<NetArmDef>(uint32_t)> kit_arms;
    void arm_kit(int kit);  // the weapon objects of that kit, once `kit_arms` can name them
    void arm_kits();        // of every kit handed out before `kit_arms` was set (a load with the line already open)
    unsigned unknown = 0;         // events taken in without a use here
    // from the object updates
    enum Kind : uint8_t { kNone, kCreated, kSoldier, kPlayer, kSpawns, kScores, kVehicle, kKit, kProjectile, kControlPoint, kParts, kArm };
    struct Known {
        Kind kind = kNone;
        const char* parts = nullptr;  // kParts: which of net_ghosts' known objects
    };
    std::map<int, Known> kinds;  // what each networkable id is, from the events and from fitting its updates
    float own_pos[3] = {};       // the player's own position (the control object state)
    bool own_there = false;
    // The player's own soldier, from the rest of the control object state (measured on a 1.61 server, 2026-12-28:
    // docs/formats/network.md "The player's own state"). The soldier looks along own_heading + own_twist.
    int own_id = -1;           // the networkable the state is of (-1: none read yet)
    bool own_soldier = false;  // the last state read as a soldier's
    float own_heading = 0;     // its legs' heading, degrees: 0 along +z, 90 along +x
    float own_twist = 0;       // its upper body against its legs, degrees (to 60 either way)
    float own_pitch = 0;       // its view up (+) or down, degrees (sign taken from the look input's; unverified)
    float own_vel[3] = {};
    int32_t own_frame = 0;     // the newest of this client's actions the state includes
    unsigned own_states = 0;   // states read
    int own_hp = -1;           // its hit points, 0 - 30 (-1: none read yet)
    int own_state = 0;         // its state bits, as NetObject::state
    int own_item = -1;         // the itemIndex of the weapon the server has in its hand
    int own_anim[2] = {-1, -1};
    bool own_firing() const { return (own_state >> 10 & 7) != 0; }
    int team_stat[2][11] = {};   // the score manager's values per team: 0 deaths, 6 flag attacks, 7 teamkills, 8 score, 9 tickets, 10 rounds won
    int spawn_groups = 0;        // the level's spawn groups (fitted from the first update)
    struct SpawnGroup {
        int team = 0;
        bool active = false;
        float x = 0, z = 0;
    };
    std::map<int, SpawnGroup> spawns;
    unsigned updates_read = 0, updates_skipped = 0;
    std::map<int, unsigned> skipped_at;  // and by object (the first 256), to find what is not understood
    unsigned skipped_of[12] = {};  // the skipped ones by the Kind the object was taken for

    void apply(const Event& e);
    void apply(const Payload& p);                  // events only
    void apply(const Payload& p, const Bytes& d);  // events, then the object updates in d (the payload's own bytes)

private:
    void classify(int id, const Bytes& d, const GhostEntry& g, const Base& base);
    std::string said_;  // a chat line still arriving in pieces
    size_t said_whole_ = 0;
    int said_by_ = -1;
    bool saying_ = false;
};

}  // namespace obf::net
