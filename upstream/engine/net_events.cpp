// See net_events.h.
#include "net_events.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "net_ghosts.h"

namespace obf::net {

namespace {

struct Kind {
    int id;
    const char* name;
    const char* layout;  // u<bits> s<bits> b r<bytes> S (u8 length + characters); "*": has branches, read by hand
};

// GameEvent::initEvents and each event's deSerialize, as tools/bfnet.py EVENTS has them.
const Kind kKinds[] = {
    {2, "Ack", "u32"},
    {3, "Debug", "s32"},
    {4, "Simulation", "b r4"},
    {5, "CreateMultipleObjects", "u32 u16 u4"},
    {6, "DestroyObject", "u16"},
    {7, "CreateObject", "*"},
    {8, "CreatePlayer", "u3 u4 b u8 u16 u16 u16 u16 b r32"},
    {9, "SetDefaultVehicle", "u8 u16"},
    {10, "SetVehicle", "u8 u16"},
    {11, "ExitVehicle", "b u8"},
    {12, "DestroyPlayer", "u8"},
    {13, "SetPlayerName", "S u8"},
    {14, "SetTempCamera", "u16"},
    {15, "ConnectionType", "u3"},
    {16, "UpdateRate", "u8"},
    {17, "CreatePlayerAck", "u8"},
    {18, "Vote", "u8 u8 u8 u8 u8 r4 u3 u3"},
    {19, "Map", "*"},
    {20, "Challenge", "r10 s32 S r8"},
    {21, "ChallengeResponse", "r73 u32 u32 u32 s32 r32 b"},
    {22, "GameRules", "r4 b b r4 u32 u32 b"},
    {23, "WelcomeMsg", "S s8"},
    {24, "ResetMap", "u32"},
    {25, "CheckSum", "*"},
    {26, "ServerInfo", "S S S"},
    {27, "ServerInfo2", "S"},
    {30, "FlagHolder", "b u8"},
    {35, "HandlePickup", "u8 u16"},
    {36, "GameStatus", "*"},
    {37, "ControlPointCaptured", "u8 u8"},
    {38, "ReqScoutCamera", "u8 u16"},
    {39, "SpecialGame", "u2"},
    {40, "ChatFragment", "*"},
    {41, "TimerSync", "u32 u32"},
    {42, "ScoreMsg", "*"},
    {43, "PBFragment", "*"},
    {47, "SpawnRequest", "u8 u8"},
    {48, "StatsKills", "*"},
    {49, "StatsShots", "*"},
    {50, "StatsHits", "*"},
    {51, "Suicide", ""},
    {52, "DataBaseComplete", "u16 u16"},
    {53, "DatabaseCompleteAck", ""},
    {54, "SetLevel", "r64 r64 u8 u8 u16 u8 u16 u16 u8 u32 u32"},
    {55, "SessionId", "r64"},
    {57, "SetTeam", "u8 u8"},
    {58, "RadioMessage", "u16 b u8"},
    {59, "TriggerObjectSpawner", "u8"},
    {60, "HitFromPos", "u3 u8"},
    {61, "RemoteCommand", "r9 r64"},
    {62, "ChangeKit", "u8"},
};

const Kind* kind_of(int id) {
    for (const Kind& k : kKinds)
        if (k.id == id) return &k;
    return nullptr;
}

std::string raw(BitReader& r, size_t n) {
    std::string s(n, '\0');
    for (char& c : s) c = static_cast<char>(r.u(8));
    return s;
}
void raw(BitWriter& w, const std::string& s) {
    for (char c : s) w.u(static_cast<uint8_t>(c), 8);
}
std::string bits(BitReader& r, size_t n) {  // n bits, packed as they came
    std::string s((n + 7) / 8, '\0');
    for (size_t i = 0; i < n; ++i) s[i / 8] = static_cast<char>(static_cast<uint8_t>(s[i / 8]) | r.u(1) << (i & 7));
    return s;
}

bool is(const Field& f, Field::Kind k) { return f.kind == k; }
bool fits(const Field& f, int bit_count) { return is(f, Field::kNumber) && f.n >= 0 && (bit_count >= 32 ? f.n <= 0xFFFFFFFFll : f.n < (1ll << bit_count)); }

}  // namespace

std::string Event::text(size_t i) const {
    if (i >= f.size()) return {};
    const std::string& s = f[i].b;
    return s.substr(0, s.find('\0'));
}

const char* event_name(int id) {
    const Kind* k = kind_of(id);
    return k ? k->name : nullptr;
}

const char* event_layout(int id) {
    const Kind* k = kind_of(id);
    return k ? k->layout : nullptr;
}

bool read_event(BitReader& r, Event& e) {
    e = Event(static_cast<int>(r.u(7)));
    const Kind* k = kind_of(e.id);
    if (!k || !r.ok()) return false;
    if (k->layout[0] != '*') {
        for (const char* p = k->layout; *p;) {
            const char c = *p++;
            const int n = static_cast<int>(std::strtol(p, const_cast<char**>(&p), 10));
            if (c == 'u') e.num(r.u(n));
            else if (c == 's') e.num(r.s(n));
            else if (c == 'b') e.num(r.u(1));
            else if (c == 'r') e.bytes(raw(r, static_cast<size_t>(n)));
            else if (c == 'S') e.bytes(r.string());
            while (*p == ' ') ++p;
        }
        return r.ok();
    }
    switch (e.id) {
        case 7:  // template, networkable id, a flag; when set the position and rotation
            e.num(r.u(32)).num(r.u(16)).num(r.u(1));
            if (e.n(2))
                for (int i = 0; i < 6; ++i) e.real(r.f32());
            break;
        case 19: {  // a flag, two lengths, a value, two strings
            e.num(r.u(1));
            const uint32_t a = r.u(8), b = r.u(8);
            e.num(r.u(8));
            e.bytes(raw(r, a)), e.bytes(raw(r, b));
            break;
        }
        case 25: {  // two runs of bits with their counts, a sum
            const uint32_t a = r.u(8);
            e.num(a).bytes(bits(r, a));
            const uint32_t b = r.u(8);
            e.num(b).bytes(bits(r, b)).num(r.u(32));
            break;
        }
        case 36:
            e.num(r.u(8));
            if (e.n(0) == 5) e.bytes(raw(r, 5)), e.bytes(r.string());
            break;
        case 40:  // a flag; when set three flags, the player unless the second flag, the channel; then the text
            e.num(r.u(1));
            if (e.n(0)) {
                e.num(r.u(1)).num(r.u(1)).num(r.u(1));
                if (!e.n(2)) e.num(r.u(8));
                e.num(r.u(8));
            }
            e.bytes(raw(r, r.u(4)));
            break;
        case 42:  // kind, player; kinds 3 and 6 add the victim, the weapon's template, a value
            e.num(r.u(4)).num(r.u(8));
            if (e.n(0) == 3 || e.n(0) == 6) e.num(r.u(8)).num(r.u(32)).num(r.u(8));
            break;
        case 43:
            e.num(r.u(1));
            if (e.n(0)) {
                e.num(r.u(32)).num(r.u(16));
                e.bytes(raw(r, r.u(16)));
            }
            break;
        case 48:
        case 49:
        case 50:
            e.num(r.u(8)).num(r.u(8));
            for (int i = 0; i < 10; ++i) e.num(r.u(32)).num(r.u(16));
            break;
        default: return false;
    }
    return r.ok();
}

bool write_event(BitWriter& w, const Event& e) {
    const Kind* k = kind_of(e.id);
    if (!k) return false;
    const std::vector<Field>& f = e.f;
    auto number = [&](size_t i, int n) { return i < f.size() && fits(f[i], n); };
    auto some = [&](size_t i) { return i < f.size() && is(f[i], Field::kBytes); };
    if (k->layout[0] != '*') {  // check first, so nothing half-written is left behind
        size_t i = 0;
        for (int pass = 0; pass < 2; ++pass, i = 0) {
            if (pass) w.u(static_cast<uint32_t>(e.id), 7);
            for (const char* p = k->layout; *p; ++i) {
                const char c = *p++;
                const int n = static_cast<int>(std::strtol(p, const_cast<char**>(&p), 10));
                while (*p == ' ') ++p;
                if (i >= f.size()) return false;
                if (c == 'u' || c == 'b') {
                    if (!fits(f[i], c == 'b' ? 1 : n)) return false;
                    if (pass) w.u(static_cast<uint32_t>(f[i].n), c == 'b' ? 1 : n);
                } else if (c == 's') {
                    if (!is(f[i], Field::kNumber) || std::llabs(f[i].n) >= (1ll << (n - 1))) return false;
                    if (pass) w.s(static_cast<int32_t>(f[i].n), n);
                } else if (c == 'r') {
                    if (!some(i) || f[i].b.size() > static_cast<size_t>(n)) return false;
                    if (pass) raw(w, f[i].b), raw(w, std::string(static_cast<size_t>(n) - f[i].b.size(), '\0'));  // short ones are filled with NULs
                } else if (c == 'S') {
                    if (!some(i) || f[i].b.size() > 255) return false;
                    if (pass) w.string(f[i].b);
                }
            }
            if (i != f.size()) return false;
        }
        return true;
    }
    auto id = [&] { w.u(static_cast<uint32_t>(e.id), 7); };
    auto u = [&](size_t i, int n) { w.u(static_cast<uint32_t>(f[i].n), n); };
    switch (e.id) {
        case 7: {
            if (!number(0, 32) || !number(1, 16) || !number(2, 1) || f.size() != (f[2].n ? 9u : 3u)) return false;
            for (size_t i = 3; i < f.size(); ++i)
                if (!is(f[i], Field::kFloat)) return false;
            id(), u(0, 32), u(1, 16), u(2, 1);
            for (size_t i = 3; i < f.size(); ++i) w.f32(f[i].f);
            return true;
        }
        case 19:
            if (f.size() != 4 || !number(0, 1) || !number(1, 8) || !some(2) || !some(3) || f[2].b.size() > 255 || f[3].b.size() > 255) return false;
            id(), u(0, 1), w.u(static_cast<uint32_t>(f[2].b.size()), 8), w.u(static_cast<uint32_t>(f[3].b.size()), 8), u(1, 8), raw(w, f[2].b), raw(w, f[3].b);
            return true;
        case 25: {
            if (f.size() != 5 || !number(0, 8) || !some(1) || !number(2, 8) || !some(3) || !number(4, 32)) return false;
            if (f[1].b.size() != static_cast<size_t>(f[0].n + 7) / 8 || f[3].b.size() != static_cast<size_t>(f[2].n + 7) / 8) return false;
            id();
            for (size_t part = 0; part < 4; part += 2) {
                u(part, 8);
                for (int64_t i = 0; i < f[part].n; ++i) w.u(static_cast<uint8_t>(f[part + 1].b[static_cast<size_t>(i) / 8]) >> (i & 7) & 1u, 1);
            }
            u(4, 32);
            return true;
        }
        case 36:
            if (!number(0, 8) || f.size() != (f[0].n == 5 ? 3u : 1u)) return false;
            if (f[0].n == 5 && (!some(1) || f[1].b.size() != 5 || !some(2) || f[2].b.size() > 255)) return false;
            id(), u(0, 8);
            if (f[0].n == 5) raw(w, f[1].b), w.string(f[2].b);
            return true;
        case 40: {
            if (!number(0, 1)) return false;
            size_t i = 1;
            if (f[0].n) {
                if (!number(1, 1) || !number(2, 1) || !number(3, 1)) return false;
                i = f[2].n ? 5 : 6;
                for (size_t k2 = 4; k2 < i; ++k2)
                    if (!number(k2, 8)) return false;
            }
            if (f.size() != i + 1 || !some(i) || f[i].b.size() > 15) return false;
            id(), u(0, 1);
            if (f[0].n) {
                u(1, 1), u(2, 1), u(3, 1);
                for (size_t k2 = 4; k2 < i; ++k2) u(k2, 8);
            }
            w.u(static_cast<uint32_t>(f[i].b.size()), 4), raw(w, f[i].b);
            return true;
        }
        case 42: {
            if (!number(0, 4) || !number(1, 8)) return false;
            const bool more = f[0].n == 3 || f[0].n == 6;
            if (f.size() != (more ? 5u : 2u) || (more && (!number(2, 8) || !number(3, 32) || !number(4, 8)))) return false;
            id(), u(0, 4), u(1, 8);
            if (more) u(2, 8), u(3, 32), u(4, 8);
            return true;
        }
        case 43:
            if (!number(0, 1) || f.size() != (f[0].n ? 4u : 1u)) return false;
            if (f[0].n && (!number(1, 32) || !number(2, 16) || !some(3) || f[3].b.size() > 0xFFFF)) return false;
            id(), u(0, 1);
            if (f[0].n) u(1, 32), u(2, 16), w.u(static_cast<uint32_t>(f[3].b.size()), 16), raw(w, f[3].b);
            return true;
        case 48:
        case 49:
        case 50:
            if (f.size() != 22 || !number(0, 8) || !number(1, 8)) return false;
            for (size_t i = 2; i < 22; ++i)
                if (!number(i, i & 1 ? 16 : 32)) return false;
            id(), u(0, 8), u(1, 8);
            for (size_t i = 2; i < 22; ++i) u(i, i & 1 ? 16 : 32);
            return true;
        default: return false;
    }
}

bool read_payload(const Bytes& d, Payload& p, size_t* end) {
    p = Payload();
    BitReader r(d);
    auto done = [&](bool good) {
        if (end) *end = r.at();
        return good && r.ok();
    };
    p.mask = r.u(6);
    if (p.mask & 1) {
        const uint32_t n = r.u(4);
        if (n) p.first_frame = r.s(32);
        for (uint32_t i = 0; i < n && r.ok(); ++i) {
            Action a;
            for (uint16_t& v : a.v) v = static_cast<uint16_t>(r.u(12));
            a.w = r.u(32);
            p.actions.push_back(a);
        }
    }
    if (p.mask & 2) {
        const uint32_t n = r.u(8);
        p.block = static_cast<int>(r.u(5)), p.block_flag = r.u(1) != 0;
        for (uint32_t i = 0; i < n; ++i) {
            Event e;
            if (!read_event(r, e)) return done(false);
            p.events.push_back(std::move(e));
        }
    }
    if (p.mask & 4) {
        p.tick = r.u(32);
        const uint32_t n = r.u(8);
        p.control = r.u(1) != 0;
        if (p.control) {
            p.control_bits = r.u(12), p.control_at = r.at();
            if (p.control_bits > r.left()) return done(false);
            r.skip(p.control_bits);
        }
        for (uint32_t i = 0; i < n; ++i) {
            GhostEntry g;
            g.kind = static_cast<int>(r.u(2)), g.id = static_cast<int>(r.u(16));
            if (g.kind == 2 || !r.ok()) return done(false);
            if (g.kind == 1) {
                g.flag = r.u(1) != 0, g.bits = r.u(11), g.at = r.at();
                if (g.bits > r.left()) return done(false);
                r.skip(g.bits);
            }
            p.ghosts.push_back(g);
        }
    }
    if (p.mask & 8) p.open = true;
    return done(true);
}

Bytes write_payload(const Payload& p) {
    BitWriter w;
    const bool acts = !p.actions.empty(), evs = !p.events.empty();
    w.u((acts ? 1u : 0u) | (evs ? 2u : 0u), 6);
    if (acts) {
        w.u(static_cast<uint32_t>(p.actions.size() & 15), 4), w.s(p.first_frame, 32);
        for (size_t i = 0; i < (p.actions.size() & 15); ++i) {
            for (uint16_t v : p.actions[i].v) w.u(v & 0xFFFu, 12);
            w.u(p.actions[i].w, 32);
        }
    }
    if (evs) {
        w.u(static_cast<uint32_t>(p.events.size() & 255), 8), w.u(static_cast<uint32_t>(p.block) & 31u, 5), w.u(p.block_flag ? 1 : 0, 1);
        for (size_t i = 0; i < (p.events.size() & 255); ++i) write_event(w, p.events[i]);
    }
    return w.bytes();
}

void World::apply(const Event& e) {
    switch (e.id) {
        case 26: game = e.text(0), mod = e.text(1); break;
        case 27: server = e.text(0); break;
        case 23: welcome = e.text(0); break;
        case 54: level = e.text(0), mode = e.text(1); break;
        case 36: status = static_cast<int>(e.n(0)); break;
        case 24: ++rounds; break;
        case 8: {  // the u8 is the player's number (GameClient: createPlayer(number, name)); the first u16, when set, its networkable
            NetPlayer& pl = players[static_cast<int>(e.n(3))];
            pl.name = e.text(9);
            if (e.n(4)) pl.net_id = static_cast<int>(e.n(4)), kinds[pl.net_id].kind = kPlayer;
            // A player already in the battle when this client joins comes with its soldier (the second u16) and
            // its kit (the fourth): no SetDefaultVehicle or HandlePickup follows for them. The third is its camera.
            if (const int soldier = static_cast<int>(e.n(5)); soldier && soldier != e.n(6)) pl.soldier = soldier, kinds[soldier].kind = kSoldier;
            if (const int kit = static_cast<int>(e.n(7)); kit) pl.kit_id = kit, kinds[kit].kind = kKit, arm_kit(kit);
            if (e.n(0) == 1 || e.n(0) == 2) pl.team = static_cast<int>(e.n(0));
            break;
        }
        case 52: kinds[static_cast<int>(e.n(0))].kind = kSpawns, kinds[static_cast<int>(e.n(1))].kind = kScores, spawn_groups = 0; break;
        case 35: {  // HandlePickup: the player wears that kit; the kit's weapons with objects of their own follow it
            const int kit = static_cast<int>(e.n(1));
            kinds[kit].kind = kKit;
            players[static_cast<int>(e.n(0))].kit_id = kit;
            arm_kit(kit);
            break;
        }
        case 60:
            if (hits.size() < 16) hits.push_back({static_cast<int>(e.n(0)), static_cast<int>(e.n(1))});
            break;
        case 17: me = static_cast<int>(e.n(0)); break;
        case 12: players.erase(static_cast<int>(e.n(0))); break;
        case 13: players[static_cast<int>(e.n(1))].name = e.text(0); break;
        case 57: players[static_cast<int>(e.n(1))].team = static_cast<int>(e.n(0)); break;  // the team comes first (GameClient: setTeam(player, first byte))
        case 9: players[static_cast<int>(e.n(0))].soldier = static_cast<int>(e.n(1)), kinds[static_cast<int>(e.n(1))].kind = kSoldier; break;
        case 10:
            players[static_cast<int>(e.n(0))].vehicle = static_cast<int>(e.n(1));
            if (Known& k = kinds[static_cast<int>(e.n(1))]; k.kind == kNone || k.kind == kCreated) k.kind = kVehicle;
            break;
        case 11: players[static_cast<int>(e.n(1))].vehicle = -1; break;
        case 7: {
            NetObject& o = objects[static_cast<int>(e.n(1))];
            o = NetObject();
            o.tmpl = static_cast<uint32_t>(e.n(0)), o.placed = e.n(2) != 0;
            for (int i = 0; i < 3 && o.placed; ++i) o.pos[i] = e.r(3 + static_cast<size_t>(i)), o.rot[i] = e.r(6 + static_cast<size_t>(i));
            if (Known& k = kinds[static_cast<int>(e.n(1))]; k.kind == kNone) k.kind = kCreated;
            break;
        }
        case 5:  // the ids run on from the first, all of the one template (GameClient::handleGameEventManagerEvent)
            for (int i = 0; i < e.n(2); ++i) objects[static_cast<int>(e.n(1)) + i].tmpl = static_cast<uint32_t>(e.n(0)), kinds[static_cast<int>(e.n(1)) + i].kind = kProjectile;  // seen: the grenades of a spawn
            break;
        case 6: {
            const int id = static_cast<int>(e.n(0));
            objects.erase(id), kinds.erase(id);
            for (auto it = arms.begin(); it != arms.end();) {  // a kit's weapons go with it (their ids come again for others)
                if (it->first == id || it->second.kit == id) kinds.erase(it->first), it = arms.erase(it);
                else ++it;
            }
            break;
        }
        case 40:
            // StringManager::processReceivedEvent: the first piece names the whole length and the speaker (unless the
            // second flag: then nobody, the server); pieces are joined until that length is there (64 at most)
            if (e.n(0)) {
                said_.clear();
                said_by_ = e.n(2) ? -1 : static_cast<int>(e.n(4));
                said_whole_ = static_cast<size_t>(e.n(e.n(2) ? 4 : 5));
                saying_ = true;
            } else if (!saying_) break;
            said_ += e.f.back().b;
            if (said_.size() > 64) saying_ = false;
            else if (said_.size() == said_whole_) chat.push_back({said_by_, said_}), saying_ = false;
            break;
        case 42: {
            NetKill k;
            k.kind = static_cast<int>(e.n(0)), k.player = static_cast<int>(e.n(1));
            if (e.f.size() == 5) k.victim = static_cast<int>(e.n(2)), k.weapon = static_cast<uint32_t>(e.n(3));
            if (scores.size() >= 64) scores.erase(scores.begin());
            scores.push_back(k), ++scores_told;
            break;
        }
        default: ++unknown; break;
    }
}

void World::apply(const Payload& p) {
    for (const Event& e : p.events) apply(e);
    if (p.mask & 4) tick = p.tick;
}

namespace {
void take3(float* to, const GhostValue* v) {
    for (int i = 0; v && i < 3; ++i) to[i] = static_cast<float>(v->v[i]);
}
void take_body(NetObject& o, const GhostUpdate& u, uint32_t pos_bit, uint32_t rot_bit, uint32_t vel_bit) {
    if (const GhostValue* v = u.find(pos_bit)) take3(o.pos, v), o.moved = true;
    if (const GhostValue* v = u.find(rot_bit))
        for (int i = 0; i < 4; ++i) o.quat[i] = static_cast<float>(v->v[i]);
    take3(o.vel, u.find(vel_bit));
}
}  // namespace

// An object no event has named: one of the known part lists that reads its update to the bit (its body, if it
// tells a position, within 5 m of where CreateObject put it); else a vehicle if body and engine read and lie
// there; else a control point if the update is 7 bits or less and fits. As tools/bfnet.py classify.
void World::arm_kit(int kit) {
    const auto made = objects.find(kit);
    if (!kit_arms || made == objects.end()) return;
    int id = kit;
    for (NetArmDef& d : kit_arms(made->second.tmpl)) {
        NetArm& a = arms[++id];
        a = NetArm();
        a.weapon = std::move(d.weapon), a.mag = d.mag, a.mags = d.mags, a.kit = kit;
        kinds[id].kind = kArm;
    }
}

void World::arm_kits() {
    std::vector<int> kits;
    for (const auto& [id, k] : kinds)
        if (k.kind == kKit && !arms.count(id + 1)) kits.push_back(id);
    for (int kit : kits) arm_kit(kit);
}

void World::classify(int id, const Bytes& d, const GhostEntry& g, const Base& base) {
    const auto made = objects.find(id);
    const bool placed = made != objects.end() && made->second.placed;
    auto near = [&](const GhostUpdate& body) {
        const GhostValue* v = body.find(0x2);
        if (!v || !placed) return false;
        double sum = 0;
        for (int i = 0; i < 3; ++i) sum += (v->v[i] - made->second.pos[i]) * (v->v[i] - made->second.pos[i]);
        return std::sqrt(sum) < 5;
    };
    Known& k = kinds[id];
    for (const char* name : {"t34-85", "hanomag", "stationary_mg", "vehicle_mg_seat"}) {
        const std::vector<Part>& parts = *known_parts(name);
        BitReader r(d.data(), d.size(), g.at);
        std::vector<GhostUpdate> us;
        if (!read_parts(r, base, parts, us) || r.at() != g.at + g.bits) continue;
        const bool body = parts[0].kind == Part::kBody;
        if (k.kind == kVehicle || !body || !us[0].find(0x2) || near(us[0])) {
            k.kind = kParts, k.parts = name;
            return;
        }
    }
    if (placed) {
        BitReader r(d.data(), d.size(), g.at);
        GhostUpdate body, engine;
        if (read_body(r, base, 7, body) && read_engine(r, -1, engine) && r.at() <= g.at + g.bits && near(body)) {
            k.kind = kVehicle;
            return;
        }
    }
    if (g.bits <= 7) {  // shortcut (the reference's): only flags are this small so far
        BitReader r(d.data(), d.size(), g.at);
        GhostUpdate u;
        if (read_control_point(r, u) && r.at() == g.at + g.bits) k.kind = kControlPoint;
    }
}

void World::apply(const Payload& p, const Bytes& d) {
    apply(p);
    if (!(p.mask & 4)) return;
    Base base;
    if (p.control) {
        BitReader r(d.data(), d.size(), p.control_at);
        int32_t frame;
        bool flag;
        if (read_control(r, frame, flag, base)) {
            for (int i = 0; i < 3; ++i) own_pos[i] = static_cast<float>(base.v[i]);
            own_there = true, own_frame = frame, ++own_states;
            GhostUpdate u;
            int id = -1;
            own_soldier = false;
            if (const auto me_ = players.find(me); read_control_soldier(r, base, id, u) && r.at() <= p.control_at + p.control_bits) {
                own_id = id;
                // a soldier's when it is this player's own body, and has all three of rotation and angles
                const GhostValue *q = u.find(0x4), *a8 = u.find(0x8), *a10 = u.find(0x10);
                if (me_ != players.end() && me_->second.soldier == id && q && a8 && a10) {
                    own_soldier = true;
                    own_heading = static_cast<float>(std::fmod(720 - 2 * std::atan2(q->v[1], q->v[3]) * 57.29577951, 360.0));
                    own_twist = static_cast<float>(-60 * a8->v[0]), own_pitch = static_cast<float>(-114 * a10->v[0]);
                    take3(own_vel, u.find(0x2));
                    if (r.at() == p.control_at + p.control_bits) {  // read to its end: the rest is the soldier's too
                        if (const GhostValue* v = u.find(0x80)) own_hp = static_cast<int>(v->v[0]);
                        if (const GhostValue* v = u.find(0x800)) own_state = static_cast<int>(v->v[0]);
                        if (const GhostValue* v = u.find(0x100)) own_item = static_cast<int>(v->v[0]) & 255;
                        if (const GhostValue* v = u.find(0x20)) own_anim[0] = static_cast<int>(v->v[0]);
                        if (const GhostValue* v = u.find(0x40)) own_anim[1] = static_cast<int>(v->v[0]);
                    }
                }
            }
        }
    }
    for (const GhostEntry& g : p.ghosts) {
        if (g.kind == 3) {  // GhostManager::readData: the object is switched off (disableObject), not destroyed
            const auto mine = players.find(me);
            if (const auto o = objects.find(g.id); o != objects.end() && !(mine != players.end() && (mine->second.soldier == g.id || mine->second.vehicle == g.id))) o->second.hidden = true;
            continue;
        }
        if (g.kind != 1) continue;
        if (const auto o = objects.find(g.id); o != objects.end()) o->second.hidden = false;  // and on again with its next update (enableObject)
        {  // not named yet (or only "a vehicle"), and created or the id after a known one (a vehicle's gun seat)
            const auto it = kinds.find(g.id);
            const Kind was = it == kinds.end() ? kNone : it->second.kind;
            if ((was == kNone || was == kCreated || was == kVehicle) && (it != kinds.end() || kinds.count(g.id - 1))) classify(g.id, d, g, base);
        }
        const auto it = kinds.find(g.id);
        const Known k = it == kinds.end() ? Known() : it->second;
        BitReader r(d.data(), d.size(), g.at);
        const size_t end = g.at + g.bits;
        GhostUpdate u;
        bool good = false;
        switch (k.kind) {
            case kSoldier:
                if ((good = read_soldier(r, base, u) && r.at() == end)) {
                    NetObject& o = objects[g.id];
                    take_body(o, u, 0x1, 0x4, 0x2);
                    if (const GhostValue* v = u.find(0x80)) o.hp = static_cast<int>(v->v[0]);
                    if (const GhostValue* v = u.find(0x800)) o.state = static_cast<int>(v->v[0]);
                    if (const GhostValue* v = u.find(0x100)) o.item = static_cast<int>(v->v[0]) & 255;
                    if (const GhostValue* v = u.find(0x20)) o.anim[0] = static_cast<int>(v->v[0]);
                    if (const GhostValue* v = u.find(0x40)) o.anim[1] = static_cast<int>(v->v[0]);
                    if (const GhostValue* v = u.find(0x1000)) {
                        const int both = static_cast<int>(v->v[0]);
                        o.move[0] = static_cast<int8_t>(both >> 8), o.move[1] = static_cast<int8_t>(both & 255);
                    }
                }
                break;
            case kArm:
                if (const auto a = arms.find(g.id); a != arms.end() && (good = read_firearm(r, a->second.mag, a->second.mags, u) && r.at() == end)) {
                    if (const GhostValue* v = u.find(1)) a->second.rounds = static_cast<int>(v->v[0]) - 1;
                    if (const GhostValue* v = u.find(2)) a->second.spare = std::max(0, static_cast<int>(v->v[0]) - 2);
                    ++a->second.told;
                }
                break;
            case kProjectile:
                if ((good = read_projectile(r, base, u) && r.at() == end)) take_body(objects[g.id], u, 0x2, 0x1, 0x10);
                break;
            case kVehicle: {  // body and engine; the parts after them are not known for this object
                GhostUpdate engine;
                if ((good = read_body(r, base, 7, u) && read_engine(r, -1, engine) && r.at() <= end)) take_body(objects[g.id], u, 0x2, 0x1, 0x4);
                break;
            }
            case kParts: {
                std::vector<GhostUpdate> us;
                const std::vector<Part>& parts = *known_parts(k.parts);
                if ((good = read_parts(r, base, parts, us) && r.at() == end) && parts[0].kind == Part::kBody) take_body(objects[g.id], us[0], 0x2, 0x1, 0x4);
                break;
            }
            case kKit:
                if ((good = read_kit(r, u) && r.at() == end))
                    if (const GhostValue* v = u.find(1)) take3(objects[g.id].pos, v), objects[g.id].moved = true;
                break;
            case kControlPoint:
                if ((good = read_control_point(r, u) && r.at() == end)) {
                    NetObject& o = objects[g.id];
                    if (const GhostValue* v = u.find(1)) o.flag_value = static_cast<int>(v->v[0]);
                    if (const GhostValue* v = u.find(2)) o.flag_set = v->v[0] != 0;
                }
                break;
            case kPlayer:
                if ((good = read_player(r, u) && r.at() == end))
                    for (auto& [number, pl] : players) {
                        if (pl.net_id != g.id) continue;
                        auto take = [&](uint32_t bit, int& to) {
                            if (const GhostValue* v = u.find(bit)) to = static_cast<int>(v->v[0]);
                        };
                        take(0x8, pl.deaths), take(0x10, pl.kills), take(0x200, pl.flag_attacks), take(0x400, pl.teamkills), take(0x800, pl.score), take(0x2000, pl.respawn_in), take(0x800000, pl.kit);
                    }
                break;
            case kScores:
                if ((good = read_score_manager(r, u) && r.at() == end))
                    for (const GhostValue& v : u.f)
                        if (v.bit >= 1 && v.bit <= 22) team_stat[(v.bit - 1) / 11][(v.bit - 1) % 11] = static_cast<int>(v.v[0]);
                break;
            case kSpawns:
                if (!spawn_groups) spawn_groups = fit_spawn_groups(d.data(), d.size(), g.at, g.bits);
                if ((good = spawn_groups && read_spawn_manager(r, spawn_groups, u) && r.at() == end))
                    for (const GhostValue& v : u.f) {
                        SpawnGroup& s2 = spawns[static_cast<int>(v.bit) - 1];
                        s2.team = static_cast<int>(v.v[0]), s2.active = v.v[1] != 0, s2.x = static_cast<float>(v.v[2] * 8), s2.z = static_cast<float>(v.v[3] * 8);
                    }
                break;
            default: break;
        }
        good ? ++updates_read : (++skipped_of[k.kind], ++updates_skipped);
        if (!good && (skipped_at.size() < 256 || skipped_at.count(g.id))) ++skipped_at[g.id];
    }
}

}  // namespace obf::net
