#include "net_game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace obf::net {

namespace {
const double kDeg = 57.29577951308232;
double wrap(double d) { return std::remainder(d, 360.0); }
// The server's rotation (x, y, z, w) as a matrix at pos. Its quaternion turns the other way round from ours: a
// soldier heading 128.3 degrees came as y, w of -128.3 (measured 2026-12-28), so the conjugate is used.
Mat4 placed(const float pos[3], const float q[4]) {
    const float x = -q[0], y = -q[1], z = -q[2], w = q[3];
    Mat4 m = Mat4::identity();
    m.m[0] = 1 - 2 * (y * y + z * z), m.m[1] = 2 * (x * y + w * z), m.m[2] = 2 * (x * z - w * y);
    m.m[4] = 2 * (x * y - w * z), m.m[5] = 1 - 2 * (x * x + z * z), m.m[6] = 2 * (y * z + w * x);
    m.m[8] = 2 * (x * z + w * y), m.m[9] = 2 * (y * z - w * x), m.m[10] = 1 - 2 * (x * x + y * y);
    m.m[12] = pos[0], m.m[13] = pos[1], m.m[14] = pos[2];
    return m;
}
}  // namespace

void level_names(const std::string& level, const std::string& mode, std::string& map, std::string& game_mode) {
    std::string l = lower(level);
    while (!l.empty() && l.back() == '/') l.pop_back();
    map = l.substr(l.rfind('/') + 1);
    game_mode = lower(mode);
    if (const size_t dot = game_mode.rfind('.'); dot != std::string::npos) game_mode.resize(dot);
    if (game_mode == "gpm_cq") game_mode = "conquest";
    else if (game_mode.rfind("gpm_", 0) == 0) game_mode = game_mode.substr(4);
}

NetGame::NetGame(Session& s, Game& g, const Con& con) : s_(s), g_(g), con_(con) {
    g_.on_deploy = [this](int tm, int kit, int group) { want_team_ = tm, want_kit_ = kit, want_group_ = group, team_said_ = false, team_given_ = 0; };
    // the weapons of a kit that are objects of their own, for the session to read their updates (rounds, magazines)
    s_.world.kit_arms = [this](uint32_t tmpl) {
        std::vector<NetArmDef> out;
        const std::vector<std::string>& names = con_.server_templates();
        if (tmpl < names.size())
            for (const Game::NetArmInfo& a : g_.net_kit_arms(names[tmpl])) out.push_back({a.weapon, a.mag, a.mags});
        return out;
    };
    s_.world.arm_kits();  // kits handed out while the level was loading
}

NetGame::~NetGame() { s_.world.kit_arms = nullptr, g_.on_deploy = nullptr; }

namespace {
std::string name_of(const World& w, int player) {
    const auto p = w.players.find(player);
    std::string n = p == w.players.end() ? "" : p->second.name.substr(0, p->second.name.find('\0'));
    return n.empty() ? "Soldier" : n;
}
}  // namespace

void NetGame::input(const GameInput& in) {
    if (s_.stage() != Session::kIn) return;
    Session::Input a;
    // On foot the yaw axis is the step to the side (measured: +1 went 90 degrees right of the view).
    a.throttle = in.forward != 0 ? in.forward : in.throttle, a.yaw = in.right != 0 ? in.right : in.yaw, a.pitch = in.pitch, a.roll = in.roll;
    if (in.fire) a.buttons |= Session::kFire;
    if (in.jump) a.buttons |= Session::kAction;
    if (in.use) a.buttons |= Session::kUse;
    if (in.reload || g_.net_reload_tap()) a.buttons |= Session::kReload;  // the game asks too: when the magazine is empty
    if (in.crouch) a.buttons |= Session::kCrouch;
    if (in.prone) a.buttons |= Session::kLie;
    if (in.pickup) a.buttons |= Session::kDrop;
    if (in.alt_fire || in.zoom) a.buttons |= Session::kAltFire;
    if (in.slow) a.buttons |= Session::kWalk;
    if (in.select >= 0 && in.select < 9) a.buttons |= Session::kSelect1 << in.select;
    if (view_set_ && g_.alive()) {
        // The server turns the view 3 degrees a unit, in steps of 0.02 units (measured): send the step nearest to
        // what the camera turned, and keep the camera where the server will have it.
        auto units = [](double deg) { return std::clamp(std::round(deg / Session::kLookDegrees * 50) / 50, -15.0, 15.0); };
        const double ux = units(wrap(static_cast<double>(g_.cam.yaw) * kDeg - yaw_));
        yaw_ = wrap(yaw_ + ux * Session::kLookDegrees);
        // shortcut: the pitch is taken to turn 3 degrees a unit as the yaw does, upwards for a positive value; the
        // server's own figure (38 units over its whole range) does not say which angle that range is.
        const double uy = units(static_cast<double>(g_.cam.pitch) * kDeg - pitch_);
        pitch_ += uy * Session::kLookDegrees;
        a.look_x = static_cast<float>(ux) + 0.004f, a.look_y = static_cast<float>(uy) + 0.004f;  // the 12 bits round down: stay on the step
        g_.cam.yaw = static_cast<float>(yaw_ / kDeg), g_.cam.pitch = static_cast<float>(pitch_ / kDeg);
    }
    s_.act(a);
    said_.push_back({s_.frame() - 1, yaw_});  // the server's state "of frame n" has taken this action n (measured standing: exact)
    while (said_.size() > 128) said_.pop_front();
}

void NetGame::sync() {
    World& w = s_.world;
    if (s_.stage() != Session::kIn) return;
    if (!line_said_) line_said_ = true, s_.line(5);  // as the recorded client: the server then sends every frame, not four times a second
    const auto me = w.players.find(w.me);
    // the spawn screen's choice: the team first, the place once the server has given the team
    if (want_team_ && me != w.players.end()) {
        if (me->second.team != want_team_) {
            if (!team_said_) team_said_ = true, s_.team(want_team_);
        } else if (want_group_ != -2) {
            // shortcut: ours. After a change of team the place is asked for two seconds after the server's answer, not in the
            // same instant: a person with the original takes about that long between the two (its spawn screen sends the
            // team when it is picked), and one public server closed the line (reason 29, not one of the original's) on a
            // request a frame after its answer, and took one ten seconds after (2027-01-01). Two seconds is not measured.
            if (team_said_ && !team_given_) team_given_ = syncs_ + 1;
            const bool held = team_said_ && syncs_ + 1 - team_given_ < 60;
            int group = want_group_ + 0;  // the level's spawn group numbers are the server's (its control points are named by them)
            if (group < 1)                // any: the first the team holds
                for (const auto& [id, sg] : w.spawns)
                    if (sg.team == want_team_ && sg.active && group < 1) group = id + 1;
            if (group >= 1 && !held) s_.spawn(group, want_kit_), want_group_ = -2, asked_group = group, asked_kit = want_kit_;
        }
    }
    // flags and tickets
    for (size_t i = 0; i < g_.flags(); ++i)
        if (const auto sg = w.spawns.find(g_.flag(i).group - 1); sg != w.spawns.end() && g_.flag(i).group >= 1) g_.net_flag(i, sg->second.active ? sg->second.team : 0);
    g_.net_tickets(static_cast<float>(w.team_stat[0][9]), static_cast<float>(w.team_stat[1][9]));
    if (me != w.players.end() && me->second.respawn_in >= 0) g_.net_wait(static_cast<float>(me->second.respawn_in));
    // the kill list: ScoreMsg 3 a kill (5 follows for the victim), 6 a kill of one's own side (4 follows), 4 alone a
    // death by nobody; what came before this game stood is left out
    if (!kills_begun_) kills_begun_ = true, kills_seen_ = w.scores_told;
    {
        const std::vector<std::string>& weapons = con_.server_templates();
        const size_t fresh = std::min<size_t>(w.scores_told - kills_seen_, w.scores.size());
        for (size_t i = w.scores.size() - fresh; i < w.scores.size(); ++i) {
            const NetKill& k = w.scores[i];
            if (k.kind == 3 || k.kind == 6)
                g_.net_kill(name_of(w, k.player), name_of(w, k.victim), k.weapon < weapons.size() ? weapons[k.weapon] : "", k.kind == 6, k.victim == w.me), ++counts.kill_lines;
            else if (k.kind == 4 && !(i > 0 && w.scores[i - 1].kind == 6 && w.scores[i - 1].victim == k.player))
                g_.net_kill("", name_of(w, k.player), "", false, k.player == w.me), ++counts.kill_lines;
        }
        kills_seen_ = w.scores_told;
    }
    if (syncs_++ % 30 == 0) {  // the score board: the server's players
        std::vector<Game::Score> all;
        for (const auto& [number, p] : w.players) {
            if (p.team != 1 && p.team != 2) continue;
            Game::Score sc;
            sc.name = name_of(w, number), sc.team = p.team, sc.points = p.score, sc.kills = p.kills, sc.deaths = p.deaths, sc.me = number == w.me;
            all.push_back(std::move(sc));
        }
        g_.net_scores(std::move(all));
    }
    // the server's objects
    const std::vector<std::string>& names = con_.server_templates();
    const auto ts = con_.templates.find("objecttemplate");
    const int own = me == w.players.end() ? -1 : me->second.soldier;
    // More of the server's soldiers than stand-ins: the nearest to the player's eye are the ones shown. Twice a
    // second a waiting one takes a free stand-in, or that of a shown one of its side 15 m or more farther off.
    // shortcut: ours; the original shows every soldier the server sends.
    if (syncs_ % 15 == 1 && !waiting_.empty()) {
        std::map<int, std::pair<int, int>> whose;  // soldier -> team, kit
        for (const auto& [number, p] : w.players)
            if (p.soldier >= 0) whose[p.soldier] = {p.team, p.kit};
        const float eye[3] = {g_.cam.x, g_.cam.y, g_.cam.z};
        auto far = [&eye](const NetObject& o) { return std::hypot(o.pos[0] - eye[0], o.pos[1] - eye[1], o.pos[2] - eye[2]); };
        struct Cand {
            float d;
            int id;
        };
        int left = 0;
        for (int tm = 1; tm <= 2; ++tm) {
            std::vector<Cand> want, have;
            for (auto it = waiting_.begin(); it != waiting_.end();) {
                const auto o = w.objects.find(*it);
                if (o == w.objects.end()) {
                    it = waiting_.erase(it);
                    continue;
                }
                const auto wh = whose.find(*it);
                if (!o->second.hidden && wh != whose.end() && wh->second.first == tm) want.push_back({far(o->second), *it});
                ++it;
            }
            if (want.empty()) continue;
            for (const auto& [id, n] : shown_) {
                const auto wh = whose.find(id);
                const auto o = w.objects.find(id);
                if (n.soldier && wh != whose.end() && wh->second.first == tm && o != w.objects.end()) have.push_back({far(o->second), id});
            }
            std::sort(want.begin(), want.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
            std::sort(have.begin(), have.end(), [](const Cand& a, const Cand& b) { return a.d > b.d; });
            size_t next = 0;
            left += static_cast<int>(want.size());
            for (const Cand& c : want) {
                const int kit = whose[c.id].second;
                int index = g_.net_soldier(tm, kit);
                if (index < 0 && next < have.size() && c.d + 15 < have[next].d) {
                    const auto out = shown_.find(have[next++].id);
                    g_.net_soldier_gone(out->second.index), --counts.soldiers, ++counts.swaps;
                    waiting_.insert(out->first), shown_.erase(out);
                    index = g_.net_soldier(tm, kit);
                }
                if (index < 0) break;  // nearest first: none for the farther ones either
                Shown n;
                n.index = index, n.soldier = true, n.pos[0] = 1e30f;  // placed below
                shown_.emplace(c.id, n), waiting_.erase(c.id), ++counts.soldiers, --left;
            }
            left += static_cast<int>(next);  // those that gave their place up wait now
            float far_shown = 0, near_waiting = 1e9f;
            for (const auto& [id, n] : shown_)
                if (const auto wh = whose.find(id); n.soldier && wh != whose.end() && wh->second.first == tm)
                    if (const auto o = w.objects.find(id); o != w.objects.end()) far_shown = std::max(far_shown, far(o->second));
            for (int id : waiting_)
                if (const auto wh = whose.find(id); wh != whose.end() && wh->second.first == tm)
                    if (const auto o = w.objects.find(id); o != w.objects.end() && !o->second.hidden) near_waiting = std::min(near_waiting, far(o->second));
            if (near_waiting < 1e8f) counts.order_gap = std::max(counts.order_gap, far_shown - near_waiting);
        }
        counts.waiting = left;
    }
    for (auto& [id, o] : w.objects) {
        if (passed_.count(id) || waiting_.count(id)) continue;
        auto sh = shown_.find(id);
        if (sh == shown_.end()) {
            if ((!o.placed && !o.moved) || o.hidden) continue;  // not anywhere yet, or switched off
            const std::string name = o.tmpl < names.size() ? names[o.tmpl] : "";
            std::string type = "?";
            if (!name.empty() && ts != con_.templates.end())
                if (const auto t = ts->second.find(name); t != ts->second.end()) type = lower(t->second.type);
            Shown n;
            if (type == "playercontrolobject") {
                n.index = g_.net_vehicle(name, o.moved ? placed(o.pos, o.quat) : translate(o.pos[0], o.pos[1], o.pos[2]) * rotation_ypr(o.rot[0], o.rot[1], o.rot[2]));
                if (n.index < 0) ++counts.no_spare, ++lacking[name];
            } else if (type == "bfsoldier") {
                if (id == own) continue;  // the player's own body is the game's player
                int tm = 0, kit = 1;
                for (const auto& [number, p] : w.players)
                    if (p.soldier == id) tm = p.team, kit = p.kit;
                if (tm != 1 && tm != 2) continue;  // whose it is has not come yet
                n.soldier = true, n.index = g_.net_soldier(tm, kit);
                if (n.index < 0) {
                    ++lacking[name], waiting_.insert(id);
                    continue;
                }
            } else {
                ++other[type];
            }
            if (n.index < 0) {
                passed_.insert(id);
                continue;
            }
            n.pos[0] = 1e30f;  // placed below
            if (log.size() < 400) log.push_back("in " + std::to_string(id) + " " + name + (n.soldier ? " (soldier)" : "") + " at " + std::to_string(static_cast<int>(o.pos[0])) + " " + std::to_string(static_cast<int>(o.pos[2])));
            sh = shown_.emplace(id, n).first;
            ++(n.soldier ? counts.soldiers : counts.vehicles);
        }
        Shown& n = sh->second;
        if (o.hidden) continue;
        if (n.soldier) g_.net_soldier_state(n.index, static_cast<float>(o.hp), o.firing(), o.item);
        if (std::equal(o.pos, o.pos + 3, n.pos) && std::equal(o.quat, o.quat + 4, n.quat)) continue;
        std::copy(o.pos, o.pos + 3, n.pos), std::copy(o.quat, o.quat + 4, n.quat);
        if (n.soldier) {
            const float heading = static_cast<float>(wrap(-2 * std::atan2(static_cast<double>(o.quat[1]), static_cast<double>(o.quat[3])) * kDeg));
            g_.net_soldier_move(n.index, o.pos, heading, std::hypot(o.vel[0], o.vel[2]) > 0.5f);
        } else if (o.moved) {
            g_.net_vehicle_move(n.index, placed(o.pos, o.quat));
        }
    }
    for (auto it = shown_.begin(); it != shown_.end();)  // gone from the server: back among the spares
        if (const auto o = w.objects.find(it->first); o == w.objects.end() || o->second.hidden) {
            if (log.size() < 400) log.push_back((o == w.objects.end() ? "out " : "off ") + std::to_string(it->first));
            if (it->second.soldier) g_.net_soldier_gone(it->second.index), --counts.soldiers;
            else g_.net_vehicle_gone(it->second.index), --counts.vehicles;
            it = shown_.erase(it);
        } else ++it;
    for (auto it = passed_.begin(); it != passed_.end();) it = w.objects.count(*it) ? std::next(it) : passed_.erase(it);
    for (auto it = waiting_.begin(); it != waiting_.end();) it = w.objects.count(*it) ? std::next(it) : waiting_.erase(it);
    if (waiting_.empty()) counts.waiting = 0;
    // the player's own soldier, and the view the server has of it
    const bool there = own >= 0 && w.own_soldier && w.own_id == own;
    g_.net_player(there, w.own_pos);
    // the player's own wounds, hit points and weapons, as the server has them
    for (const NetHit& h : w.hits) g_.net_hurt(h.sector, static_cast<float>(h.strength) / 255.0f), ++counts.wounds;
    w.hits.clear();
    if (there && w.own_hp >= 0) g_.net_health(static_cast<float>(w.own_hp));
    if (there && w.own_item > 0) g_.net_item(w.own_item);
    g_.net_firing(there && w.own_firing());
    if (const int kit = me == w.players.end() ? -1 : me->second.kit_id; kit >= 0) {
        if (kit != own_kit_) own_kit_ = kit, arms_told_.clear();
        for (const auto& [id, a] : w.arms)
            if (unsigned& told = arms_told_[id]; a.kit == kit && a.told != told) told = a.told, g_.net_ammo(a.weapon, a.rounds, a.spare), ++counts.ammo_told;
    }
    if (!there) {
        view_set_ = false;
        return;
    }
    if (!view_set_) {  // just come in: look where the server has the soldier looking
        view_set_ = true, yaw_ = wrap(static_cast<double>(w.own_heading) + static_cast<double>(w.own_twist)), pitch_ = 0;
        g_.cam.yaw = static_cast<float>(yaw_ / kDeg), g_.cam.pitch = 0;
        said_.clear(), still_ = 0;
        return;
    }
    if (w.own_states == seen_) return;
    seen_ = w.own_states;
    // The state shows the view only while the soldier stands: walking, its legs point where it goes and the twist
    // is 0 (measured 2026-12-28). At 42 degrees of twist the legs are still turning after the view.
    still_ = std::equal(w.own_pos, w.own_pos + 3, last_pos_) ? still_ + 1 : 0;
    std::copy(w.own_pos, w.own_pos + 3, last_pos_);
    if (still_ < 3 || std::fabs(w.own_twist) >= 41) return;
    const double has = static_cast<double>(w.own_heading) + static_cast<double>(w.own_twist);
    double near[5] = {};
    bool turning = false, known = false;
    for (size_t i = 0; i < said_.size(); ++i) {
        const int k = said_[i].first - w.own_frame;
        if (k < -2 || k > 2) continue;
        if (i && std::fabs(wrap(said_[i].second - said_[i - 1].second)) > 0.01) turning = true;
        near[k + 2] = wrap(has - said_[i].second), known |= k == 0;
    }
    if (!known) return;
    if (turning) {
        ++fit_of;
        for (int k = 0; k < 5; ++k) fit[k] += std::fabs(near[k]) < 0.05;
        if (trace.size() < 150) {
            char line[200];
            std::snprintf(line, sizeof line, "frame %d: legs %.2f twist %.2f; off the view sent 2 before..2 after: %.2f %.2f %.2f %.2f %.2f", w.own_frame, static_cast<double>(w.own_heading), static_cast<double>(w.own_twist), near[0], near[1],
                          near[2], near[3], near[4]);
            trace.push_back(line);
        }
    }
    // The server repeats an action when none has come in time and drops what comes too late (measured: turns of
    // 240 degrees came out as 253-258 at 27.5 actions a second), so its view can differ from what was sent: follow it.
    const double err = near[2];
    if (std::fabs(err) > 0.05 && correct) {
        ++counts.corrections, counts.corrected += static_cast<float>(std::fabs(err));
        yaw_ = wrap(yaw_ + err), g_.cam.yaw = static_cast<float>(std::remainder(static_cast<double>(g_.cam.yaw) + err / kDeg, 6.283185307179586));
        for (auto& e : said_) e.second = wrap(e.second + err);
    }
}

}  // namespace obf::net
