#include "game.h"
#include "sm.h"

#include <functional>

#include <algorithm>
#include <set>
#include <sstream>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <tuple>

namespace obf {

namespace {

// Third-person view only: the engine swaps these parts by camera and state at runtime.
bool hide_1p(const std::string& t) { return t == "parachute" || t.rfind("1p", 0) == 0 || t.find("1pbody") != std::string::npos; }
bool hide_3p(const std::string& t) { return t == "parachute" || !(t.rfind("1p", 0) == 0 || t.find("1pbody") != std::string::npos); }

}  // namespace

Game::Game(const Vfs& vfs_, Con& con_, const Heightmap& hm_, const TerrainInfo& info_, std::vector<DrawItem>& scene_,
           const std::vector<SpawnPoint>& spawns, const GameOptions& opt_, Camera cam_, bool objects)
    : phys(hm_, info_.world_size, info_.water_level), cam(cam_), vfs(vfs_), con(con_), hm(hm_), info(info_), scene(scene_), opt(opt_) {
    effects.water_level = info_.water_level;
    if (const char* s = std::getenv("SEED")) rng.seed(static_cast<unsigned>(std::atoi(s)));  // measurements: other battles
    std::map<std::string, CollisionMesh> solid;  // collision meshes of the level's objects, for the bots' map below
    std::set<std::string> obstacles;
    if (objects) {
        std::set<std::string> ladders;  // templates in collision group c_CGLadders; of type Obstacle (barbed wire)
        if (auto ts = con.templates.find("objecttemplate"); ts != con.templates.end())
            for (auto& [name, o] : ts->second) {
                if (lower(o.type) == "obstacle") obstacles.insert(lower(o.name));
                for (auto& [k, a] : o.props)
                    if (k == "addtocollisiongroup" && !a.empty() && lower(a[0]) == "c_cgladders") ladders.insert(lower(o.name));
            }
        size_t bodies = phys.add_scene(scene, vfs, ladders, obstacles, &solid);
        std::vector<DrawItem> fixed;  // spawned objects that are not vehicles (silos, factories) collide like the level's
        for (const DrawItem& d : scene)
            if (d.spawned && d.spawn >= 0 && static_cast<size_t>(d.spawn) < spawns.size() && !def_for(spawns[static_cast<size_t>(d.spawn)].name)) {
                const ConObject* o = object_template(spawns[static_cast<size_t>(d.spawn)].name);
                if (o && lower(o->type) == "kit") continue;  // a kit on the ground is picked up, not walked into
                fixed.push_back(d), fixed.back().spawned = false;
            }
        bodies += phys.add_scene(fixed, vfs, ladders, obstacles);
        std::printf("physics: %zu static bodies, %zu ladders, %zu obstacle templates (soldiers only)\n", bodies, phys.ladders(), obstacles.size());

    }
    const std::string& drive = opt.drive;
    const std::string& play = opt.play;
    float cx = cam.x, cz = cam.z, yaw = cam.yaw;

    // Vehicles: the --drive one in front of the camera and, when driving or playing, every parked vehicle that can move
    // (wheels, wings or floats) from the level's spawners. Their parts are appended to the scene and posed each frame.
    if (objects && (!drive.empty() || !play.empty())) {
        std::vector<char> movable(spawns.size());
        for (size_t i = 0; i < spawns.size(); ++i) movable[i] = def_for(spawns[i].name) != nullptr;
        if (std::getenv("FIXED_LIST"))  // the spawners' objects that do not move: what they are
            for (size_t i = 0; i < spawns.size(); ++i)
                if (!movable[i]) {
                    const ConObject* o = object_template(spawns[i].name);
                    std::printf("  fixed: %s type %s team %d at %.0f %.0f %.0f\n", spawns[i].name.c_str(), o ? o->type.c_str() : "?", spawns[i].team,
                                static_cast<double>(spawns[i].world.m[12]), static_cast<double>(spawns[i].world.m[13]), static_cast<double>(spawns[i].world.m[14]));
                }
        scene.erase(std::remove_if(scene.begin(), scene.end(), [&](const DrawItem& d) { return d.spawn >= 0 && movable[static_cast<size_t>(d.spawn)]; }),
                    scene.end());
        for (size_t i = 0; i < spawns.size(); ++i)
            if (movable[i]) {
                add_vehicle(spawns[i].name, spawns[i].world, spawns[i].team);
                vehicles.back().respawn_min = spawns[i].min_delay, vehicles.back().respawn_max = spawns[i].max_delay;
                vehicles.back().lost_time = spawns[i].lost_time, vehicles.back().lost_far = spawns[i].lost_far, vehicles.back().lost_damage = spawns[i].lost_damage;
            }
        // Guided rockets (Secret Weapons' Wasserfall): a weapon whose projectile is itself a PlayerControlObject. The
        // original creates that vehicle at the shot; here each launcher has one in reserve, put away until fired.
        for (size_t i = 0, n = vehicles.size(); i < n; ++i)
            for (size_t k = 0; k < vehicles[i].seats.size() && vehicles[i].rocket < 0; ++k) {
                const WeaponDef w = vehicles[i].seats[k].weapon;
                const ConObject* o = guided(w) ? object_template(w.projectile) : nullptr;
                if (!o || !def_for(o->name)) continue;
                const Mat4 at = vehicles[i].start;
                add_vehicle(o->name, at, 0);
                Veh& r = vehicles.back();
                r.launcher = static_cast<int>(i), r.wrecked = r.gone = true, r.wrecked_at = -1e9f, r.respawn_max = -1, r.posed = 0;
                phys.remove_vehicle(r.id);
                vehicles[i].rocket = static_cast<int>(vehicles.size()) - 1;
            }
        if (opt.net) {
            for (size_t i = 0; i < spawns.size(); ++i)
                for (const std::string& other : spawns[i].others)
                    if (def_for(other)) add_vehicle(other, spawns[i].world, 0);
            for (Veh& v : vehicles) {
                if (v.launcher >= 0) continue;  // a rocket in reserve is away already
                v.spare = v.wrecked = v.gone = true, v.wrecked_at = -1e9f, v.respawn_max = -1, v.posed = 0;
                phys.remove_vehicle(v.id);
            }
        }
        std::printf("vehicles: %zu of %zu spawners%s\n", vehicles.size(), spawns.size(), opt.net ? ", all standing by for the server's" : "");

    }
    // Kits the level's spawners lay out. After the vehicles: their draw items have left the scene, the indices hold.
    if (objects) {
        std::map<int, size_t> at;
        for (size_t i = 0; i < spawns.size(); ++i)
            if (const ConObject* o = object_template(spawns[i].name); o && lower(o->type) == "kit") {
                KitPickup k;
                k.kit = spawns[i].name;
                k.pos[0] = spawns[i].world.m[12], k.pos[1] = spawns[i].world.m[13], k.pos[2] = spawns[i].world.m[14];
                if (spawns[i].min_delay >= 0) k.delay = spawns[i].min_delay;
                at[static_cast<int>(i)] = kit_pickups_.size();
                kit_pickups_.push_back(k);
            }
        for (size_t i = 0; i < scene.size() && !at.empty(); ++i)
            if (auto k = at.find(scene[i].spawn); k != at.end()) {
                // Only the kit's own model lies there: its helmet, weapons and packs are the wearer's
                if (scene[i].owner == lower(kit_pickups_[k->second].kit)) kit_pickups_[k->second].items.push_back({i, scene[i].world});
                else scene[i].world = translate(0, -10000, 0);
            }
        if (!kit_pickups_.empty()) std::printf("kits on the ground: %zu\n", kit_pickups_.size());
    }
    if (objects && !drive.empty()) {
        float sx = cx < 0 ? info.world_size * 0.15f : cx, sz = cx < 0 ? info.world_size * 0.15f : cz;
        sx += std::sin(yaw) * 10, sz += std::cos(yaw) * 10;
        float cell = info.world_size / static_cast<float>(hm.n);
        int r = std::clamp(static_cast<int>(sz / cell), 0, hm.n - 1), c = std::clamp(static_cast<int>(sx / cell), 0, hm.n - 1);
        size_t before = vehicles.size();
        add_vehicle(drive, translate(sx, std::max(hm.height(r, c), info.water_level) + 1, sz) * rotation_ypr(yaw * 57.29578f, 0, 0));
        if (vehicles.size() == before) throw std::runtime_error("--drive " + drive + ": not a vehicle that can move");
        if (play.empty()) cur = static_cast<int>(before);
        const VehicleDef& def = *def_for(drive);
        std::printf("drive %s: mass %.0f, %zu wheels, %zu wings, %zu floats, %zu hull points, %zu parts\n", drive.c_str(), def.mass,
                    def.wheels.size(), def.wings.size(), def.floats.size(), def.hull.size() / 3, vehicles.back().parts);
    }

    // Playable soldier (--play): a character capsule at the camera spot; its parts are appended like the vehicle's.
    // Teams (level Init.con): soldier template per team (game.setTeamSkin), kit per team and class (game.setKit).
    // --play 1 / 2 picks a team; --play <template> a soldier, team by its skin (else 2).
    sol_first = scene.size();
    for (auto& [m, a] : con.settings["game"]) {
        if (m == "setteamskin" && a.size() >= 2) team_skins[std::atoi(a[0].c_str())] = a[1];
        if (m == "setkit" && a.size() >= 3) kits[{std::atoi(a[0].c_str()), std::atoi(a[1].c_str())}] = a[2];
    }
    soldier_tmpl = play;
    if (play == "1" || play == "2") team = std::atoi(play.c_str()), soldier_tmpl = team_skins.count(team) ? team_skins[team] : "";
    else
        for (auto& [t, sk] : team_skins)
            if (lower(sk) == lower(play)) team = t;
    if (!play.empty() && soldier_tmpl.empty()) throw std::runtime_error("--play " + play + ": the level sets no soldier for that team");
    if (!primary(team, opt.kit).empty()) weapon_name = primary(team, opt.kit);
    if (objects && !play.empty()) {
        float sx = cx < 0 ? info.world_size * 0.15f : cx, sz = cx < 0 ? info.world_size * 0.15f : cz;
        float cell = info.world_size / static_cast<float>(hm.n);
        int r = std::clamp(static_cast<int>(sz / cell), 0, hm.n - 1), c = std::clamp(static_cast<int>(sx / cell), 0, hm.n - 1);
        player = phys.add_character(sx, std::max(hm.height(r, c), info.water_level - 1.4f) + 0.5f, sz);
        for (DrawItem& item : build_object(con, vfs, soldier_tmpl, Mat4::identity(), skipped, nullptr, hide_1p)) {
            ++sol_parts;
            scene.push_back(std::move(item));
        }
        fp_first = scene.size();
        for (DrawItem& item : build_object(con, vfs, soldier_tmpl, translate(0, -10000, 0), skipped, nullptr, hide_3p))
            ++fp_parts, scene.push_back(std::move(item));
        first_person = !opt.shot && fp_parts > 0;  // live play starts in first person, as the original
        chute_first = scene.size();
        for (DrawItem& item : build_object(con, vfs, "Parachute", translate(0, -10000, 0), skipped)) ++chute_parts, scene.push_back(std::move(item));
        if (const ConObject* st = object_template(soldier_tmpl)) {
            float drag = 0, mass = 100, own_drag = 1;
            for (auto& [k, a] : st->props)
                if (k == "setparachutedrag" && !a.empty()) drag = static_cast<float>(std::atof(a[0].c_str()));
                else if (k == "setparachutespeed" && !a.empty()) chute_speed_ = std::clamp(static_cast<float>(std::atof(a[0].c_str())), 0.0f, 100.0f);
                else if (k == "drag" && !a.empty()) own_drag = std::clamp(static_cast<float>(std::atof(a[0].c_str())), 0.0f, 100.0f);
                else if (k == "mass" && !a.empty()) mass = std::max(1.0f, static_cast<float>(std::atof(a[0].c_str())));
                else if (k == "center1phands" && !a.empty()) parse_vec3(a[0], hands);
            chute_k = std::isfinite(drag) ? std::max(0.0f, drag) / mass : 0.0f;
            air_k_ = own_drag / mass;
        }
        // One lying model for each class's kit, out of sight until a soldier leaves that kit on the ground
        for (auto& [slot_, name] : kits) {
            if (kit_item_.count(lower(name))) continue;
            for (DrawItem& item : build_object(con, vfs, name, translate(0, -10000, 0), skipped))
                if (item.owner == lower(name) && !kit_item_.count(lower(name))) kit_item_[lower(name)] = scene.size(), scene.push_back(std::move(item));
        }
        std::printf("play %s (team %d, kit %s): %zu parts\n", soldier_tmpl.c_str(), team,
                    kits.count({team, opt.kit}) ? kits[{team, opt.kit}].c_str() : "-", sol_parts);
    }
    // Conquest (engine/conquest.*): flags change hands, tickets run down. Bots of both teams start on the spawn points
    // their team owns: a SpawnPoint's setGroup is a ControlPoint's spawnGroupId, owned by that flag's team (0: nobody).
    game = conquest_from(con);
    game.score_limit = opt.score_limit, game.time_limit = opt.time_limit * 60;
    if (con.mode.rfind("singleplayer", 0) == 0) game.scale_tickets(opt.max_players);
    // Strategic AI: co-op's mode script runs the level's ai.con (as the original's single player); in conquest we
    // run it as well (ours: the original has no bots there), so bots of both modes follow the level's strategies.
    if (game.mode == 2 && !con.settings.count("aistrategicarea") && !con.resolve(con.level_dir + "/ai.con", "").empty())
        con.run(con.level_dir + "/ai.con", {"host"});
    if (game.mode == 2 || game.mode == 4) sai_on = sai.load(con) && (!sai.side[1].list.empty() || !sai.side[2].list.empty());
    if (sai_on) std::printf("strategic AI: %zu areas, %zu / %zu strategies\n", sai.areas.size(), sai.side[1].list.size(), sai.side[2].list.size());
    if (game.mode != 1) game.ctf.clear();
    for (const Objective& o : game.objectives) {  // objective mode: its targets
        if (o.kind != 0) continue;
        for (size_t i = 0; i < spawns.size(); ++i) {
            if (spawns[i].label != o.target) continue;
            Target tg;
            tg.name = o.target;
            if (const ConObject* tt = object_template(spawns[i].name))
                for (auto& [k, a] : tt->props) {
                    float x = a.empty() ? 0.0f : static_cast<float>(std::atof(a[0].c_str()));
                    if (k == "hitpoints") tg.hp = std::max(1.0f, x);
                    else if (k == "maxhitpoints") tg.max_hp = std::max(1.0f, x);
                    else if (k == "material") tg.material = static_cast<int>(x);
                }
            tg.max_hp = std::max(tg.max_hp, tg.hp);
            for (size_t s = 0; s < scene.size(); ++s) {
                if (scene[s].spawn != static_cast<int>(i)) continue;
                tg.intact.push_back(s);
                try {  // the mesh's box, in world coordinates
                    SmMesh m = sm_parse(vfs.read(scene[s].mesh));
                    for (int c = 0; c < 8; ++c) {
                        float q[3] = {m.bbox[c & 1 ? 3 : 0], m.bbox[c & 2 ? 4 : 1], m.bbox[c & 4 ? 5 : 2]};
                        const float* w = scene[s].world.m;
                        for (int k = 0; k < 3; ++k) {
                            float v = w[k] * q[0] + w[4 + k] * q[1] + w[8 + k] * q[2] + w[12 + k];
                            tg.lo[k] = std::min(tg.lo[k], v), tg.hi[k] = std::max(tg.hi[k], v);
                        }
                    }
                } catch (const std::exception&) {
                }
            }
            if (tg.intact.empty() || tg.lo[0] > tg.hi[0]) continue;
            for (DrawItem& item : build_object(con, vfs, spawns[i].name, spawns[i].world, skipped, nullptr, nullptr, true)) {
                tg.wreck.push_back({scene.size(), item.world});
                item.world = translate(0, -10000, 0);
                scene.push_back(std::move(item));
            }
            targets_.push_back(std::move(tg));
            break;
        }
    }
    for (int t = 1; t <= 2; ++t)
        for (const Objective& o : game.objectives)
            if (o.spawner == game.root[static_cast<size_t>(t)] && o.kind == 1) attacker_ = t;
    if (game.mode == 5) {
        std::printf("objectives: %zu, attacker team %d, targets:", game.objectives.size(), attacker_);
        for (const Target& tg : targets_)
            std::printf(" %s %.0f hp at %.0f %.0f %.0f (%.0f x %.0f x %.0f m)", tg.name.c_str(), tg.hp, tg.centre(0), tg.centre(1), tg.centre(2),
                        tg.hi[0] - tg.lo[0], tg.hi[1] - tg.lo[1], tg.hi[2] - tg.lo[2]);
        std::printf("\n");
    }
    // Control points: the template's own flag gives way to the owner's (Mac client: ControlPoint::setTeamGeometry; none while
    // neutral). pose() shows the one that flies.
    for (size_t k = 0, all = scene.size(); k < game.flags.size(); ++k)
        for (size_t i = 0; i < all; ++i) {
            const ConquestFlag& f = game.flags[k];
            if (scene[i].skin.empty() || scene[i].owner != "animatedflag" || std::hypot(scene[i].world.m[12] - f.pos[0], scene[i].world.m[14] - f.pos[2]) > 3) continue;
            for (int tm = 1; tm <= 2; ++tm) {
                DrawItem item = scene[i];
                const size_t slash = item.mesh.rfind('/'), dot = item.mesh.rfind('.');
                if (f.cloth[tm].empty() || slash == std::string::npos || dot == std::string::npos || dot < slash) continue;
                item.mesh = item.mesh.substr(0, slash + 1) + f.cloth[tm] + item.mesh.substr(dot);
                if (!vfs.has(item.mesh)) continue;
                cloths_.push_back({k, scene.size(), tm, item.world});
                scene.push_back(std::move(item));
            }
            scene[i].world = translate(0, -10000, 0);
        }
    for (const CtfFlag& f : game.ctf) {  // the flags' models, moved by pose()
        size_t first = scene.size();
        for (DrawItem& item : build_object(con, vfs, f.tmpl, Mat4::identity(), skipped)) scene.push_back(std::move(item));
        ctf_items_.push_back({first, scene.size() - first});
    }
    if (player >= 0) {
        // Infantry navigation: the level's <Map>/Pathfinding/*infantr*level0map.raw (the name varies by level).
        for (const std::string& p : vfs.paths(con.level_dir + "/pathfinding/")) {
            if (p.find("infantr") == std::string::npos || p.size() < 13 || p.compare(p.size() - 13, 13, "level0map.raw") != 0) continue;
            try {
                NavGrid g = nav_parse(vfs.read(p), info.world_size);
                static const bool mark_env = !std::getenv("NAV_OBJECTS");  // NAV_OBJECTS=0: the map as it is, for measuring
                if (mark_env) mark_low_objects(g, solid, obstacles);
                nav = nav_coarse(g, std::max(1, static_cast<int>(2.0f / g.cell + 0.5f)));
                nav_open = nav_coarse(g, std::max(1, static_cast<int>(2.0f / g.cell + 0.5f)), false);
            } catch (const std::exception& e) {
                std::printf("navigation %s: %s\n", p.c_str(), e.what());
            }
            break;
        }
        // Vehicle maps: Tank0level0map.raw; LandingCraft3level0map.raw, else Boat2level0map.raw (4 levels of 78).
        for (const char* kind : {"tank", "boat", "landingcraft"})
            for (const std::string& p : vfs.paths(con.level_dir + "/pathfinding/")) {
                std::string f = p.substr(p.rfind('/') + 1);
                if (f.rfind(kind, 0) != 0 || f.size() < 13 || f.compare(f.size() - 13, 13, "level0map.raw") != 0) continue;
                try {
                    NavGrid g = nav_parse(vfs.read(p), info.world_size);
                    (std::string(kind) == "tank" ? tank_nav : boat_nav) = nav_coarse(g, std::max(1, static_cast<int>((info.world_size > 2100 || std::string(kind) != "tank" ? 4.0f : 2.0f) / g.cell + 0.5f)), false);  // gates and lanes are 2 to 4 m wide in these maps
                } catch (const std::exception& e) {
                    std::printf("navigation %s: %s\n", p.c_str(), e.what());
                }
                break;
            }
        if (std::getenv("JAM_TRACE") && tank_nav.n > 0) {  // which solid objects the tank path map knows: blocked cells within 3 m of each
            std::map<std::string, std::pair<int, int>> known;  // mesh -> (with a blocked cell near, all)
            for (const DrawItem& d : scene) {
                if (d.spawned || !d.skin.empty() || d.mesh.size() < 3 || d.mesh.compare(d.mesh.size() - 3, 3, ".sm") != 0) continue;
                bool any = false;
                for (float dz = -3; dz <= 3 && !any; dz += tank_nav.cell)
                    for (float dx = -3; dx <= 3 && !any; dx += tank_nav.cell)
                        any = tank_nav.at(static_cast<int>((d.world.m[12] + dx) / tank_nav.cell), static_cast<int>((d.world.m[14] + dz) / tank_nav.cell));
                auto& k = known[d.mesh];
                k.first += any, ++k.second;
                if (nav.n > 0) {  // the infantry map under its box's long middle line: cells blocked of those sampled
                    static std::map<std::string, SmMesh> boxes;
                    if (!boxes.count(d.mesh)) try { boxes[d.mesh] = sm_parse(vfs.read(d.mesh)); } catch (...) { boxes[d.mesh] = {}; }
                    const float* bb = boxes[d.mesh].bbox;
                    const bool along_x = bb[3] - bb[0] > bb[5] - bb[2];
                    const float c0 = along_x ? bb[0] : bb[2], c1 = along_x ? bb[3] : bb[5], m = along_x ? (bb[2] + bb[5]) / 2 : (bb[0] + bb[3]) / 2;
                    int under = 0, all = 0;
                    for (float s = c0 + 0.25f; s <= c1 - 0.25f; s += 0.5f) {
                        const float lx = along_x ? s : m, lz = along_x ? m : s;
                        under += nav.at(static_cast<int>((d.world.m[12] + d.world.m[0] * lx + d.world.m[8] * lz) / nav.cell), static_cast<int>((d.world.m[14] + d.world.m[2] * lx + d.world.m[10] * lz) / nav.cell)), ++all;
                    }
                    known["infantry line: " + d.mesh].first += under, known["infantry line: " + d.mesh].second += all;
                }
                if (d.mesh.find("fence_m1") != std::string::npos && d.mesh.find("milifence") != std::string::npos) {  // the wire parts: along their box's long side
                    static std::map<std::string, SmMesh> boxes;
                    if (!boxes.count(d.mesh)) boxes[d.mesh] = sm_parse(vfs.read(d.mesh));
                    const float* bb = boxes[d.mesh].bbox;
                    const bool along_x = bb[3] - bb[0] > bb[5] - bb[2];
                    const float c0 = along_x ? bb[0] : bb[2], c1 = along_x ? bb[3] : bb[5], mid = along_x ? (bb[2] + bb[5]) / 2 : (bb[0] + bb[3]) / 2;
                    int under = 0, all = 0;
                    for (float s = c0 + 0.5f; s <= c1 - 0.5f; s += 1.0f) {
                        const float lx = along_x ? s : mid, lz = along_x ? mid : s;
                        const float wx = d.world.m[12] + d.world.m[0] * lx + d.world.m[8] * lz, wz = d.world.m[14] + d.world.m[2] * lx + d.world.m[10] * lz;
                        under += tank_nav.at(static_cast<int>(wx / tank_nav.cell), static_cast<int>(wz / tank_nav.cell)), ++all;
                    }
                    known["footprint, tank cells blocked: " + d.mesh].first += under, known["footprint, tank cells blocked: " + d.mesh].second += all;
                }
                if (d.mesh.find("barbwire") != std::string::npos) {  // its own footprint: cells under its long axis (sm boxes)
                    const bool two = d.mesh.find("barbwire2") != std::string::npos;
                    int under = 0, all = 0;
                    for (float s = -4.5f; s <= 4.5f; s += 1.0f) {
                        const float lx = two ? s : 0, lz = two ? 0 : s;
                        const float wx = d.world.m[12] + d.world.m[0] * lx + d.world.m[8] * lz, wz = d.world.m[14] + d.world.m[2] * lx + d.world.m[10] * lz;
                        under += tank_nav.at(static_cast<int>(wx / tank_nav.cell), static_cast<int>(wz / tank_nav.cell)), ++all;
                    }
                    known["footprint, tank cells blocked >= half: " + d.mesh].first += under * 2 >= all, ++known["footprint, tank cells blocked >= half: " + d.mesh].second;
                    known["footprint, tank cells blocked, of 10 each: " + d.mesh].first += under, known["footprint, tank cells blocked, of 10 each: " + d.mesh].second += all;
                    bool inf = false;
                    for (float dz = -3; dz <= 3 && !inf; dz += 1)
                        for (float dx = -3; dx <= 3 && !inf; dx += 1)
                            inf = nav.n > 0 && nav.at(static_cast<int>((d.world.m[12] + dx) / nav.cell), static_cast<int>((d.world.m[14] + dz) / nav.cell));
                    known["infantry map: " + d.mesh].first += inf, ++known["infantry map: " + d.mesh].second;
                }
            }
            std::printf("tank path map: %d cells of %.1f m\n", tank_nav.n, static_cast<double>(tank_nav.cell));
            for (auto& [m, k] : known)
                if (k.second >= 4) std::printf("tank path map knows %d of %d %s\n", k.first, k.second, m.c_str());
        }
        // Supply depots under placed objects (Ammobox -> AmmoboxSupplyDepot); shortcut: at the root's position.
        std::function<const ConObject*(const std::string&, int)> depot_of = [&](const std::string& n, int depth) -> const ConObject* {
            const ConObject* t = object_template(n);
            if (!t || depth > 6) return nullptr;
            if (lower(t->type) == "supplydepot") return t;
            for (auto& [k, a] : t->props)
                if (k == "addtemplate" && !a.empty())
                    if (const ConObject* d = depot_of(a[0], depth + 1)) return d;
            return nullptr;
        };
        for (auto& inst : con.instances) {
            const ConObject* t = inst.deleted ? nullptr : depot_of(inst.name, 0);
            if (!t) continue;
            Depot d;
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                if (k == "radius") d.radius = static_cast<float>(std::atof(a[0].c_str()));
                else if (k == "team") d.team = std::atoi(a[0].c_str());
                else if (k == "workonsoldiers") d.soldiers = std::atoi(a[0].c_str()) != 0;
                else if (k == "workonvehicles") d.vehicles = std::atoi(a[0].c_str()) != 0;
                else if (k == "sethealth" && a.size() >= 2) d.health = std::max(0.0f, static_cast<float>(std::atof(a[1].c_str())));
                else if (k == "addammotype" && a.size() >= 3) d.ammo[std::atoi(a[0].c_str())] = static_cast<float>(std::atof(a[2].c_str()));
            }
            for (auto& [k, a] : inst.props)
                if (k == "absoluteposition" && !a.empty()) parse_vec3(a[0], d.pos);
            if ((d.soldiers || d.vehicles) && d.radius > 0 && (d.health > 0 || !d.ammo.empty())) depots.push_back(d);
        }
        if (auto sm = con.settings.find("spawnpointmanager"); sm != con.settings.end()) {
            int g = -1;
            for (auto& [m, a] : sm->second)
                if (m == "group" && !a.empty()) g = std::atoi(a[0].c_str());
                else if (m == "groupteam" && !a.empty() && g >= 0) group_team_[g] = std::clamp(std::atoi(a[0].c_str()), 0, 2);
                else if ((m == "onlyforhuman" || m == "onlyforai") && !a.empty() && g >= 0 && std::atoi(a[0].c_str()))
                    group_only_[g] = m == "onlyforhuman" ? 1 : 2;
        }
        for (auto& inst : con.instances) {
            const ConObject* t = inst.deleted ? nullptr : object_template(inst.name);
            if (!t || lower(t->type) != "spawnpoint") continue;
            SpawnPt sp;
            for (auto& [k, a] : t->props)
                if (k == "setgroup" && !a.empty()) sp.group = std::atoi(a[0].c_str());
                else if (k == "setspawnasparatroper" && !a.empty()) sp.para = std::atoi(a[0].c_str()) != 0;
            float rot[3] = {};
            for (auto& [k, a] : inst.props)
                if (k == "absoluteposition" && !a.empty()) parse_vec3(a[0], sp.pos);
                else if (k == "rotation" && !a.empty()) parse_vec3(a[0], rot);
            sp.yaw = rot[0];
            spawn_points.push_back(sp);
        }
        for (const SpawnPoint& o : spawns)  // and inside spawned objects that are not vehicles (Battle of Britain's factory)
            if (!def_for(o.name)) {
                std::vector<NestedSpawn> found;
                nested_spawns(o.name, o.world, 0, found);
                for (auto& [m, group, para] : found) {
                    SpawnPt sp;
                    sp.group = group, sp.para = para, sp.pos[0] = m.m[12], sp.pos[1] = m.m[13], sp.pos[2] = m.m[14];
                    sp.yaw = std::atan2(m.m[8], m.m[10]) * 57.29578f;
                    spawn_points.push_back(sp);
                }
            }
        move_spawns();
        // Bots fill the server up to its player limit, the player included, each on the team that is short (the
        // server's gameStatusFirstPlaying). They start spread over their team's spawn points, one a point; the rest
        // come with the first spawn wave.
        int count[3] = {};
        if (team == 1 || team == 2) ++count[team];
        for (int n = 1; n < opt.max_players && !opt.net; ++n) ++count[team_to_add(count[1], count[2], opt.share[1], opt.share[2], rng() & 1)];
        if (opt.net) count[1] = opt.max_players + (team == 1), count[2] = opt.max_players + (team == 2);
        std::vector<const SpawnPt*> places[3];
        for (const SpawnPt& sp : spawn_points)
            if (int tm = spawn_team(sp, 2)) places[tm].push_back(&sp);
        for (int tm = 1; tm <= 2; ++tm) {
            if (!team_skins.count(tm)) continue;
            const std::vector<const SpawnPt*>& at = places[tm];
            const size_t want = static_cast<size_t>(count[tm] - (tm == team));
            for (size_t i = 0; i < want; ++i) {
                const SpawnPt* sp = opt.net ? nullptr : want <= at.size() ? at[i * at.size() / want] : i < at.size() ? at[i] : nullptr;
                Bot b;
                b.spare = opt.net;
                b.team = tm, b.tmpl = team_skins[tm], b.hp = hitpoints(b.tmpl), b.first = scene.size();
                b.kit = static_cast<int>(bots.size() % 5);  // the five classes in turn
                b.weapon = weapon_def(con, primary(tm, b.kit));
                b.ammo = Ammo::full(b.weapon);
                for (const std::string& w : kit_weapons(tm, b.kit)) {
                    WeaponDef g = weapon_def(con, w);
                    WeaponDef& slot = g.bounce && g.radius > 0 && g.ttl < 60 ? b.grenade
                                    : g.bounce && g.near > 0 ? b.mine
                                    : g.bounce ? b.pack
                                    : g.fire_once && !g.heals && g.mag_size > 0 && g.name != b.weapon.name ? b.sidearm : g;
                    if (&slot != &g && slot.name.empty()) slot = g;
                }
                b.grenades = Ammo::full(b.grenade), b.side_ammo = Ammo::full(b.sidearm), b.mines = Ammo::full(b.mine), b.packs = Ammo::full(b.pack);
                if (sp) {
                    b.yaw = sp->yaw;
                    std::copy(sp->pos, sp->pos + 3, b.pos);
                    b.ch = phys.add_character(sp->pos[0], sp->pos[1] + 0.1f, sp->pos[2]);
                    if (sp->para && chute_k > 0) phys.open_parachute(b.ch, chute_k);
                } else {
                    b.pos[1] = -10000, b.dead = true;
                    b.ch = phys.add_character(0, -10000, 0);
                    phys.kill_character(b.ch);
                }
                for (DrawItem& item : build_object(con, vfs, b.tmpl, Mat4::identity(), skipped, nullptr, hide_1p)) ++b.parts, scene.push_back(std::move(item));
                b.held_first = scene.size(), b.held_parts = add_weapon_items(b.weapon.name);
                b.side_first = scene.size(), b.side_parts = add_weapon_items(b.sidearm.name);
                bots.push_back(std::move(b));
            }
        }
        int n1 = static_cast<int>(std::count_if(bots.begin(), bots.end(), [](const Bot& b) { return b.team == 1; }));
        std::printf("conquest: %zu flags, %zu CTF bases, tickets %.0f / %.0f; bots: %d team 1, %zu team 2; %zu spawn points; navigation %d x %d; %zu supply depots\n",
                    game.flags.size(), game.ctf.size(), game.tickets[1], game.tickets[2], n1, bots.size() - static_cast<size_t>(n1), spawn_points.size(), nav.n, nav.n, depots.size());
        // Without --cam the player starts on a spawn point its team owns, as when respawning (it used to start in the
        // map's corner, which on Berlin is under water, out of the playing area).
        std::vector<const SpawnPt*> own;
        for (const SpawnPt& sp : spawn_points)
            if (spawn_team(sp, 1) == team) own.push_back(&sp);
        if (cx < 0 && player >= 0 && !own.empty()) {
            const SpawnPt* sp = own[std::uniform_int_distribution<size_t>(0, own.size() - 1)(rng)];
            phys.place_character(player, sp->pos[0], spawn_height(*sp) + 0.2f, sp->pos[2]);
            if (sp->para && chute_k > 0) phys.open_parachute(player, chute_k);
            cam.yaw = sp->yaw * 3.14159265f / 180.0f;
            std::printf("player starts on a team %d spawn point at %.0f %.0f %.0f\n", team, sp->pos[0], sp->pos[1], sp->pos[2]);
        }
    }
    // Combat: damage tables, the soldier's kit weapon.
    damage = damage_table(con.settings["materialmanager"]);
    if (!info.material_map.empty() && info.material_size > 0 && vfs.has(Vfs::key(info.material_map) + ".raw")) {
        material_map = vfs.read(Vfs::key(info.material_map) + ".raw");
        if (material_map.size() != static_cast<size_t>(info.material_size) * static_cast<size_t>(info.material_size)) material_map.clear();
    }
    hand = weapon_def(con, weapon_name);
    for (const std::string& w : kit_weapons(team, opt.kit)) loadout.push_back({weapon_def(con, w), Ammo::full(weapon_def(con, w))});
    if (loadout.empty() && !hand.name.empty()) loadout.push_back({hand, Ammo::full(hand)});
    if (!loadout.empty()) hand = loadout[0].first;
    if (player >= 0)
        for (auto& [w, a] : loadout) loadout_items.push_back({scene.size(), add_weapon_items(w.name)});
    hand_ammo = Ammo::full(hand);
    player_hp = player_full();
    if (player >= 0 && opt.choose_spawn) {  // everything the player may come back as, so that nothing loads in the battle
        for (size_t i = 0; i < loadout.size(); ++i) held_items_[lower(loadout[i].first.name)] = loadout_items[i];
        for (int tm = 1; tm <= 2; ++tm)
            for (int k = 0; k < 5; ++k)
                for (const std::string& w : kit_weapons(tm, k))
                    if (const std::string n = lower(weapon_def(con, w).name); !held_items_.count(n)) {
                        const size_t first = scene.size();
                        held_items_[n] = {first, add_weapon_items(n)};
                    }
        bodies_[team] = {sol_first, sol_parts, fp_first, fp_parts};
        if (const int other = 3 - team; team_skins.count(other)) {
            Body b;
            b.first = scene.size();
            for (DrawItem& item : build_object(con, vfs, team_skins[other], translate(0, -10000, 0), skipped, nullptr, hide_1p)) ++b.parts, scene.push_back(std::move(item));
            b.fp_first = scene.size();
            for (DrawItem& item : build_object(con, vfs, team_skins[other], translate(0, -10000, 0), skipped, nullptr, hide_3p)) ++b.fp_parts, scene.push_back(std::move(item));
            bodies_[other] = b;
        }
        player_dead = true, deploy_ = lived_ = false, respawn_at = player_died_at = 0;  // the first time in: no wave to wait for
        phys.character_position(player, player_died);
        player_died[1] += 12;  // until then the view is from above a spawn point
        phys.set_character_active(player, false);
    }
    score_.me = true, score_.team = team;
    read_ai();
    if (cam.x < 0) cam.x = info.world_size * 0.15f, cam.y = 300, cam.z = info.world_size * 0.15f;  // default: corner, looking across
}

void Game::read_ai() {
    old_bots_ = std::getenv("OLD_BOTS") != nullptr;
    if (const char* s = std::getenv("BOT_SKILL")) opt.bot_skill = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 1.0f);  // measurements
    if (auto s = con.settings.find("aisettings"); s != con.settings.end())
        for (auto& [m, a] : s->second)
            if (m == "setviewdistance" && !a.empty() && std::atof(a[0].c_str()) > 0) view_distance_ = static_cast<float>(std::atof(a[0].c_str()));
    static const std::string kTail = "/ai/weapons.con";
    for (const std::string& p : vfs.paths("objects/")) {
        if (p.size() < kTail.size() || p.compare(p.size() - kTail.size(), kTail.size(), kTail) != 0) continue;
        const std::vector<uint8_t> d = vfs.read(p);
        std::istringstream lines(std::string(d.begin(), d.end()));
        AiWeapon* cur = nullptr;
        for (std::string line; std::getline(lines, line);) {
            std::istringstream in(line);
            std::string key, value;
            if (!(in >> key >> value)) continue;
            key = lower(key);
            if (key == "weapontemplate.create") cur = &ai_weapons_[lower(value)];
            else if (!cur) continue;
            else if (key == "weapontemplate.maxrange") cur->max_range = static_cast<float>(std::atof(value.c_str()));
            else if (key == "weapontemplate.minrange") cur->min_range = static_cast<float>(std::atof(value.c_str()));
            else if (key == "weapontemplate.deviation") cur->deviation = static_cast<float>(std::atof(value.c_str()));
            else if (key == "weapontemplate.setsoundsphereradius") cur->sound = static_cast<float>(std::atof(value.c_str()));
        }
    }
    std::printf("bots: sight %.0f m, %zu weapon templates\n", static_cast<double>(view_distance_), ai_weapons_.size());
}

std::vector<std::string> Game::cast_weapons() const {
    std::set<std::string> all;
    for (int tm : {1, 2})
        for (int k = 0; k < 5; ++k)
            for (const std::string& w : kit_weapons(tm, k)) all.insert(lower(w));
    return {all.begin(), all.end()};
}

std::vector<std::string> Game::cast_soldiers() const {
    std::set<std::string> all;
    if (!soldier_tmpl.empty()) all.insert(lower(soldier_tmpl));
    for (const Bot& b : bots) all.insert(lower(b.tmpl));
    return {all.begin(), all.end()};
}

std::vector<std::string> Game::cast() const {
    std::set<std::string> all;
    for (const std::string& w : cast_weapons()) all.insert(w);
    for (const std::string& s : cast_soldiers()) all.insert(s);
    for (const Veh& v : vehicles) all.insert(lower(v.name));
    for (const auto& [pair, effect] : damage.effects) all.insert(effect);
    return {all.begin(), all.end()};
}

void Game::print_weapon() const {
    if (player >= 0)
        std::printf("weapon %s: %.0f m/s every %.2f s, material %d; damage table: %zu materials, %zu modifiers\n", hand.name.c_str(),
                    hand.velocity, hand.interval, hand.material, damage.materials.size(), damage.mods.size());
    if (player >= 0 && !loadout.empty()) {
        std::printf("kit:");
        for (size_t i = 0; i < loadout.size(); ++i) {
            const WeaponDef& w = loadout[i].first;
            std::printf(" %zu %s (%d x %d%s)", i + 1, w.name.c_str(), w.mag_size, w.mags, w.radius > 0 ? ", explodes" : "");
        }
        std::printf("\n");
    }
}

const VehicleDef* Game::def_for(const std::string& name) {
    auto it = defs.find(lower(name));
    if (it == defs.end()) {
        std::unique_ptr<VehicleDef> d;
        try {
            VehicleDef v = vehicle_def(con, vfs, name);
            static const bool fixed_env = !std::getenv("FIXED_GUNS") || std::atoi(std::getenv("FIXED_GUNS")) != 0;  // FIXED_GUNS=0: scenery, as before
            if (!v.wheels.empty() || !v.wings.empty() || !v.floats.empty() || (v.fixed && fixed_env)) d = std::make_unique<VehicleDef>(std::move(v));
        } catch (const std::exception&) {
        }
        it = defs.emplace(lower(name), std::move(d)).first;
    }
    return it->second.get();
}

// Spawn points and building interiors can lie in cells the infantry map marks blocked. Planning from the nearest
// free cell would walk the bot into a wall, so it first heads for the nearest free cell it can see (within 15 m).
void Game::route(Bot& b, float gx, float gz) {
    const float* pos = b.pos;
    const int ix = static_cast<int>(pos[0] / nav.cell), iz = static_cast<int>(pos[2] / nav.cell);
    if (!nav.at(ix, iz)) return plan(b, nav, &nav_open, pos[0], pos[2], gx, gz, {});
    auto area = [&](int x, int z) { return nav.area.empty() || nav.at(x, z) ? 0 : static_cast<int>(nav.area[static_cast<size_t>(z) * static_cast<size_t>(nav.n) + static_cast<size_t>(x)]); };
    const int goal = area(static_cast<int>(gx / nav.cell), static_cast<int>(gz / nav.cell));
    const float eye[3] = {pos[0], pos[1] + 1.2f, pos[2]};
    const int reach = static_cast<int>(15.0f / nav.cell);
    float found[2] = {};
    int tried = 0;
    bool any = false;
    for (int r = 1; r <= reach && tried < 60; ++r) {
        std::vector<std::pair<int, std::pair<int, int>>> ring;  // squared distance, cell
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if (std::max(std::abs(dx), std::abs(dz)) == r && !nav.at(ix + dx, iz + dz)) ring.push_back({dx * dx + dz * dz, {ix + dx, iz + dz}});
        std::sort(ring.begin(), ring.end());
        for (const auto& [d2, c] : ring) {
            const bool joined = !goal || area(c.first, c.second) == goal;  // a way to the goal leads from there
            if (!joined && any) continue;
            const float x = (static_cast<float>(c.first) + 0.5f) * nav.cell, z = (static_cast<float>(c.second) + 0.5f) * nav.cell;
            const float to[3] = {x, std::max(ground(x, z), pos[1]) + 1.2f, z};
            ++tried;
            if (!phys.line_of_sight(eye, to, b.ch, -1, -1)) continue;
            // the body's way, not only the eyes': at the knees too and at both shoulders (sandbags, crates, low walls
            // let the eyes through and stopped the soldier: most of those stuck stood in a blocked cell on their way out)
            static const bool body_env = !std::getenv("ROUTE_EYES");  // ROUTE_EYES=1: the old test, for measuring
            if (body_env) {
                const float l = std::max(1e-3f, std::hypot(x - pos[0], z - pos[2])), sx = -(z - pos[2]) / l * 0.3f, sz = (x - pos[0]) / l * 0.3f;
                bool clear = true;
                for (float h : {0.5f, 1.2f})
                    for (float s : {-1.0f, 1.0f}) {
                        const float a[3] = {pos[0] + sx * s, pos[1] + h, pos[2] + sz * s}, e[3] = {x + sx * s, std::max(ground(x, z), pos[1]) + h, z + sz * s};
                        clear = clear && phys.line_of_sight(a, e, b.ch, -1, -1);
                    }
                if (!clear) continue;
            }
            if (joined) return plan(b, nav, &nav_open, x, z, gx, gz, {x, z});
            any = true, found[0] = x, found[1] = z;
        }
    }
    if (any) return plan(b, nav, &nav_open, found[0], found[1], gx, gz, {found[0], found[1]});
    if (const std::vector<float>& out = way_outdoors(pos, b.ch); out.size() >= 2) return plan(b, nav, &nav_open, out[out.size() - 2], out[out.size() - 1], gx, gz, out);
    plan(b, nav, &nav_open, pos[0], pos[2], gx, gz, {});
}

const std::vector<float>& Game::way_outdoors(const float pos[3], int ch) {
    static const std::vector<float> none;
    // pos null: only on with the search in hand (every think step). Asked from within 2 m of an answered place: that answer.
    const std::pair<int, int> key = pos ? std::pair<int, int>{static_cast<int>(std::floor(pos[0] / 2)), static_cast<int>(std::floor(pos[2] / 2))} : feel_.key;
    if (auto it = outdoors_.find(key); pos && it != outdoors_.end()) return it->second;
    if (nav.area.empty() || (!pos && !feel_.active)) return none;
    if (area_size_.empty()) {
        area_size_.assign(65536, 0);
        for (uint16_t a : nav.area) ++area_size_[a];
    }
    // One search at a time, a few places a think step (a whole one took the Vita up to 0.3 s); the others ask again.
    constexpr int R = 40, W = 2 * R + 1;
    constexpr float kPace = 0.6f;
    Feel& f = feel_;
    if (f.active && pos) return none;
    if (!f.active) {
        f.active = true, f.key = key, f.next = 0, f.y0 = pos[1], f.x0 = pos[0], f.z0 = pos[2], f.ch = ch;
        f.from.assign(W * W, -2), f.queue.assign(1, R * W + R), f.from[R * W + R] = -1;
    }
    auto place = [&](int i, float p[3], float h) {
        p[0] = f.x0 + static_cast<float>(i % W - R) * kPace, p[2] = f.z0 + static_cast<float>(i / W - R) * kPace;
        p[1] = std::max(f.y0, ground(p[0], p[2])) + h;
    };
    int end = -1;
    for (; f.next < f.queue.size() && end < 0 && felt_out_ < 24; ++f.next, ++felt_out_) {
        const int i = f.queue[f.next];
        float a[3];
        place(i, a, 0);
        if (i != R * W + R) {
            const int cx = static_cast<int>(a[0] / nav.cell), cz = static_cast<int>(a[2] / nav.cell);
            if (!nav.at(cx, cz) && area_size_[nav.area[static_cast<size_t>(cz) * static_cast<size_t>(nav.n) + static_cast<size_t>(cx)]] > 2000) {
                end = i;
                break;
            }
        }
        for (int d = 0; d < 4; ++d) {
            const int x = i % W + (d == 0) - (d == 1), z = i / W + (d == 2) - (d == 3), j = z * W + x;
            if (x < 0 || z < 0 || x >= W || z >= W || f.from[static_cast<size_t>(j)] != -2) continue;
            bool open = true;
            for (float h : {0.6f, 1.4f}) {
                float p[3], r[3];
                place(i, p, h), place(j, r, h);
                r[1] = p[1] = std::max(p[1], r[1]);
                open = open && phys.line_of_sight(p, r, f.ch, -1, -1);
            }
            if (open) f.from[static_cast<size_t>(j)] = i, f.queue.push_back(j);
        }
    }
    if (end < 0 && f.next < f.queue.size()) return none;  // on with it in the next step
    std::vector<float> out;
    int nth = 0;
    for (int i = end; i >= 0 && f.from[static_cast<size_t>(i)] != -1; i = f.from[static_cast<size_t>(i)]) {
        if (nth++ % 2 && i != end) continue;  // every 1.2 m
        float p[3];
        place(i, p, 0);
        out.insert(out.begin(), {p[0], p[2]});
    }
    f.active = false;
    return outdoors_[key] = std::move(out);
}

void Game::plan(Bot& b, const NavGrid& grid, const NavGrid* second, float x, float z, float gx, float gz, std::vector<float> first) {
    auto p = std::make_shared<Plan>();
    // Round vehicles that stand about and the places it got stuck at; everybody has their own taste in ways, so that a
    // team does not file through one gap.
    std::vector<NavBad> bad;
    for (size_t i = 0; i < vehicles.size(); ++i)
        if (const Veh& v = vehicles[i]; !v.gone && static_cast<int>(i) != b.veh && static_cast<int>(i) != b.want_veh && phys.speed(v.id) < 1) {
            const Mat4 m = phys.transform(v.id);
            bad.push_back({m.m[12], m.m[14], v.len + (b.veh >= 0 ? 2.0f : 0.0f)});
        }
    for (const Bot::Bad& s : b.bad)
        if (now < s.until) bad.push_back({s.x, s.z, s.r});
    const unsigned taste = static_cast<unsigned>(&b - bots.data()) + 1;
    static const float clear_env = std::getenv("ROUTE_CLEAR") ? static_cast<float>(std::atof(std::getenv("ROUTE_CLEAR"))) : 0.4f;
    const float clearance = &grid == &nav || &grid == &nav_open ? clear_env : 0.0f;  // a soldier is 0.3 m to each side
    auto job = [p, &grid, second, x, z, gx, gz, first, bad, taste, clearance] {
        // Superseded before its turn (the bot has a newer plan, or died): nobody waits for it, so no search. Seen on
        // the Vita (El Alamein, 2026-12-21): the queue of stale searches kept 9 bots at their spawn point for 70 s.
        if (p.use_count() == 1) return p->done.store(true, std::memory_order_release);
        std::vector<float> rest = nav_path(grid, x, z, gx, gz, 200000, bad, taste, clearance);
        // Short of the goal (it lies where this map has no way: a passage the 2 m cells shut): the other map too, and
        // the way that ends nearer. Before, only a route of nothing at all tried it.
        auto short_by = [&](const std::vector<float>& r) { return r.size() < 2 ? 1e9f : std::hypot(r[r.size() - 2] - gx, r[r.size() - 1] - gz); };
        static const bool short_env = !std::getenv("ROUTE_SHORT");  // ROUTE_SHORT=1: the old way, for measuring
        if (second && (rest.empty() || (short_env && short_by(rest) > 8))) {
            std::vector<float> other = nav_path(*second, x, z, gx, gz, 200000, bad, taste, clearance);
            if (short_by(other) + 2 < short_by(rest)) rest = std::move(other);
        }
        if (!rest.empty()) rest.insert(rest.begin(), first.begin(), first.end());
        p->path = std::move(rest), p->done.store(true, std::memory_order_release);
    };
    b.plan = p;
    if (background) background(job);
    else job();
}

bool Game::tight(const NavGrid& g, float x, float z) const {
    const int cx = static_cast<int>(x / std::max(g.cell, 1e-3f)), cz = static_cast<int>(z / std::max(g.cell, 1e-3f));
    if (g.n <= 0 || cx < 0 || cz < 0 || cx >= g.n || cz >= g.n || g.edge.empty()) return false;
    const size_t i = static_cast<size_t>(cz) * static_cast<size_t>(g.n) + static_cast<size_t>(cx);
    return g.blocked[i] || g.edge[i] || g.verge[i];
}

const ShipNav* Game::ship_nav_for(const Veh& v) {
    if (v.plane) return nullptr;
    const std::string key = lower(v.name);
    auto it = ship_navs.find(key);
    if (it == ship_navs.end()) {
        std::unique_ptr<ShipNav> g;
        if (const VehicleDef* d = def_for(v.name); d && !d->deck.empty()) {
            ShipNav s;
            const uint32_t built_from = ship_cache.empty() ? 0 : ship_nav_key(d->deck, d->ladders);
            const std::string file = ship_cache.empty() ? std::string() : ship_cache + "/" + key + ".deck";
            bool kept = !file.empty() && ship_nav_load(s, file, built_from);
            if (!kept) {
                s = ship_nav(d->deck, d->ladders);
                if (!file.empty() && !s.empty()) ship_nav_save(s, file, built_from);
            } else std::printf("ship decks: %s from its file\n", key.c_str());
            if (!s.empty()) {
                g = std::make_unique<ShipNav>(std::move(s));
                std::printf("ship decks: %s, %d x %d cells, %zu places to stand, %zu ladders (%d joining floors); built in %.1f MiB\n", key.c_str(), g->nx, g->nz, g->level.size(), d->ladders.size() / 6, g->ladders,
                            static_cast<double>(g->work_bytes) / 1048576.0);
            }
        }
        it = ship_navs.emplace(key, std::move(g)).first;
    }
    return it->second.get();
}

// Every ship's deck grid now, while the level loads, whether or not a bot stands on it in the first step.
void Game::warm_ships(const std::function<void()>& between) {
    // And the size of every joined stretch of the infantry map, which way_outdoors() counted at its first use: once
    // a battle, 134 ms on the Vita (Tobruk, at 87 s, twice the same).
    if (area_size_.empty() && !nav.area.empty()) {
        area_size_.assign(65536, 0);
        for (uint16_t a : nav.area) ++area_size_[a];
    }
    for (const Veh& v : vehicles) {
        if (v.gone || v.plane) continue;
        ship_nav_for(v);
        if (between) between();
    }
}

// A bot on a ship's decks walks the ship's own grid (ShipNav) to its goal on board, or to the side that is best for
// its goal off the ship and over it, into the sea or a boat alongside. With a ship's real decks and rooms the straight
// walk the infantry map gives stopped at bulwarks and bulkheads. shortcut: ours; how the original's bots leave a ship
// is unread. Ladders on ships are not climbed.
bool Game::walk_ship(Bot& b, const float goal[3], float t) {
    static const bool off_env = std::getenv("SHIP_WALK") && std::atoi(std::getenv("SHIP_WALK")) == 0;
    if (off_env) return false;
    if (t < b.off_until) {  // over the side: on in that direction until it has dropped
        b.yaw = std::atan2(b.off_dir[0], b.off_dir[1]) * 57.29578f;
        phys.walk(b.ch, b.off_dir[0] * 4, b.off_dir[1] * 4, true);
        measure(b, t, 0);
        return true;
    }
    int on = -1, node = -1;
    const ShipNav* g = nullptr;
    float local[3] = {};
    Mat4 m;
    for (size_t i = 0; i < vehicles.size() && on < 0; ++i) {
        const Veh& v = vehicles[i];
        if (v.plane || v.gone || v.len < 20) continue;
        m = phys.transform(v.id);
        const float d[3] = {b.pos[0] - m.m[12], b.pos[1] - m.m[13], b.pos[2] - m.m[14]};
        if (d[0] * d[0] + d[2] * d[2] > (v.len + 5) * (v.len + 5)) continue;
        const ShipNav* s = ship_nav_for(v);
        if (!s) continue;
        for (int k = 0; k < 3; ++k) local[k] = m.m[k * 4] * d[0] + m.m[k * 4 + 1] * d[1] + m.m[k * 4 + 2] * d[2];  // rotation transposed
        if (const int n = s->node_at(local[0], local[1], local[2]); n >= 0) on = static_cast<int>(i), node = n, g = s;
    }
    if (on < 0) {
        b.ship = -1, b.ship_path.clear(), b.ship_plan.reset(), b.ship_fails = 0;
        return false;
    }
    if (b.ship_fails >= 3) {  // the ship's grid has no way: the usual ways out for 8 s, then the grid again
        if (b.ship_fails == 3) b.ship_fails = 4, b.ship_plan_at = t + 8;
        if (t < b.ship_plan_at) return false;
        b.ship_fails = 0, b.ship_path.clear();
    }
    const float gd[3] = {goal[0] - m.m[12], goal[1] - m.m[13], goal[2] - m.m[14]};
    float lg[3];
    for (int k = 0; k < 3; ++k) lg[k] = m.m[k * 4] * gd[0] + m.m[k * 4 + 1] * gd[1] + m.m[k * 4 + 2] * gd[2];
    // The search goes to `background` like a land route: at once it took 230 ms on the Vita for a carrier's 73,000
    // places, and a wave spawning on one stopped the battle for up to 2.8 s (Midway, 2026-12-24). Until its first
    // route comes the bot stands; with a route it walks the old one on.
    if (b.ship_plan && b.ship_plan->done.load(std::memory_order_acquire)) {
        const std::shared_ptr<ShipPlan> p = std::move(b.ship_plan);
        b.ship_plan.reset();
        // For this ship and from about here still (it was not killed and put on another deck meanwhile).
        const bool here = p->ship == on && (!p->found || (p->path.size() >= 3 && std::hypot(p->path[0] - local[0], p->path[2] - local[2]) < 4 && std::fabs(p->path[1] - local[1]) < 2));
        if (here && !p->found) {
            b.ship_fails = 3, b.ship_path.clear();
            return false;
        }
        if (here) {
            b.ship_path = std::move(p->path);
            b.ship = on, b.ship_wp = 0, b.ship_goal[0] = p->goal[0], b.ship_goal[1] = p->goal[1], b.ship_plan_at = t + 10;
            b.off_dir[0] = m.m[0] * p->off[0] + m.m[8] * p->off[1], b.off_dir[1] = m.m[2] * p->off[0] + m.m[10] * p->off[1];  // to world
            b.ship_check_at = t + 2, b.ship_check[0] = b.pos[0], b.ship_check[1] = b.pos[2], b.ship_check[2] = b.pos[1];
        }
    }
    if (b.ship != on) b.ship_path.clear();  // another ship's route
    const bool moved_goal = std::hypot(lg[0] - b.ship_goal[0], lg[2] - b.ship_goal[1]) > 5;
    if (!b.ship_plan && (b.ship_path.empty() || moved_goal || t >= b.ship_plan_at)) {
        ++ship_routes;
        std::vector<float> boxes;  // vehicles on its decks, but the one it wants
        for (size_t i = 0; i < vehicles.size(); ++i) {
            const Veh& o = vehicles[i];
            if (static_cast<int>(i) == on || static_cast<int>(i) == b.want_veh || o.gone || o.ship) continue;
            const Mat4 om = phys.transform(o.id);
            const float d[3] = {om.m[12] - m.m[12], om.m[13] - m.m[13], om.m[14] - m.m[14]};
            float c[3], f[3];
            for (int k = 0; k < 3; ++k) c[k] = m.m[k * 4] * d[0] + m.m[k * 4 + 1] * d[1] + m.m[k * 4 + 2] * d[2], f[k] = m.m[k * 4] * om.m[8] + m.m[k * 4 + 1] * om.m[9] + m.m[k * 4 + 2] * om.m[10];
            const float fl = std::hypot(f[0], f[2]);
            if (c[0] < g->x0 || c[2] < g->z0 || c[0] > g->x0 + static_cast<float>(g->nx) * g->cell || c[2] > g->z0 + static_cast<float>(g->nz) * g->cell || fl < 1e-3f) continue;
            boxes.insert(boxes.end(), {c[0], c[2], f[0] / fl, f[2] / fl, o.len, o.wid});
        }
        auto p = std::make_shared<ShipPlan>();
        p->ship = on, p->goal[0] = lg[0], p->goal[1] = lg[2];
        const float goal_x = lg[0], goal_z = lg[2];
        auto job = [p, g, node, goal_x, goal_z, boxes = std::move(boxes)] {
            if (p.use_count() > 1) p->found = g->path(node, goal_x, goal_z, p->path, p->off, boxes);  // else nobody waits for it
            p->done.store(true, std::memory_order_release);
        };
        b.ship_plan = p, b.ship_plan_at = t + 10;
        if (background) background(job);
        else {
            job();
            return walk_ship(b, goal, t);  // it is there: taken above
        }
    }
    if (b.ship_path.empty()) {  // its first route here is being worked out
        ++ship_waits;
        phys.walk(b.ch, 0, 0, false);
        measure(b, t, 0);
        return true;
    }
    if (t >= b.ship_check_at) {  // under 1 m in 2 s (up a ladder too): plan again from where it is; three times and it gives up here
        const bool stuck = std::hypot(b.pos[0] - b.ship_check[0], b.pos[2] - b.ship_check[1]) < 1 && std::fabs(b.pos[1] - b.ship_check[2]) < 1;
        b.ship_fails = stuck ? b.ship_fails + 1 : 0;
        b.ship_check_at = t + 2, b.ship_check[0] = b.pos[0], b.ship_check[1] = b.pos[2], b.ship_check[2] = b.pos[1];
        if (stuck) b.ship_plan_at = t;
    }
    // Along the route, skipping places it is already beside: the next one more than 0.6 m off, at most 2 m ahead.
    while (b.ship_wp + 1 < b.ship_path.size() / 3) {
        const float* p = &b.ship_path[b.ship_wp * 3];
        if (std::hypot(p[0] - local[0], p[2] - local[2]) > 0.6f || std::fabs(p[1] - local[1]) > 0.8f) break;  // at a ladder: once up (or down)
        ++b.ship_wp;
    }
    const float* p = &b.ship_path[std::min(b.ship_wp, b.ship_path.size() / 3 - 1) * 3];
    const bool last = b.ship_wp + 1 >= b.ship_path.size() / 3;
    if (last && std::hypot(p[0] - local[0], p[2] - local[2]) < 0.6f && std::fabs(p[1] - local[1]) < 0.8f) {
        if (b.off_dir[0] != 0 || b.off_dir[1] != 0) {
            b.off_until = t + 2, ++ship_offs, b.ship_path.clear();
            return walk_ship(b, goal, t);
        }
        return false;  // there on board: the usual approach does the last steps
    }
    const float wx = m.m[0] * p[0] + m.m[4] * p[1] + m.m[8] * p[2] + m.m[12], wz = m.m[2] * p[0] + m.m[6] * p[1] + m.m[10] * p[2] + m.m[14];
    if (static const char* tr = std::getenv("BOT_TRACE"); tr && static_cast<int>(&b - bots.data()) == std::atoi(tr))
        std::printf("SHIP %.1f s: ship %d local %.1f %.1f %.1f node %d (%.1f), route %zu at %zu to %.1f %.1f %.1f, off %.2f %.2f, fails %d\n", static_cast<double>(t), on,
                    static_cast<double>(local[0]), static_cast<double>(local[1]), static_cast<double>(local[2]), node, static_cast<double>(g->level[static_cast<size_t>(node)]),
                    b.ship_path.size() / 3, b.ship_wp, static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]), static_cast<double>(b.off_dir[0]),
                    static_cast<double>(b.off_dir[1]), b.ship_fails);
    float gx = wx - b.pos[0], gz = wz - b.pos[2];
    const float gl = std::hypot(gx, gz);
    if (gl < 1e-3f) return false;
    gx /= gl, gz /= gl;
    // Aircraft parked on a carrier's deck are not in the ship's grid: round the nearer end, as on land.
    if (const InWay o = in_the_way(b.pos, gx, gz, 0.4f, 2.5f, on, b.want_veh); o.veh >= 0) {
        const float way = o.side > 0 ? -1.0f : 1.0f, left = std::max(0.2f, (o.ahead - o.ahead_half) / 3), nx = gx * left + gz * way, nz = gz * left - gx * way, nl = std::hypot(nx, nz);
        gx = nx / nl, gz = nz / nl;
        if (static const char* tr = std::getenv("BOT_TRACE"); tr && static_cast<int>(&b - bots.data()) == std::atoi(tr)) std::printf("SHIP round vehicle %d\n", o.veh);
    }
    b.yaw = std::atan2(gx, gz) * 57.29578f;
    phys.walk(b.ch, gx * 4, gz * 4, false);
    measure(b, t, 0);
    return true;
}

void Game::measure(Bot& b, float t, int driving) {
    if (t < b.mark_at + 0.5f) return;
    const float moved = std::hypot(b.pos[0] - b.mark[0], b.pos[2] - b.mark[1]);
    if (t < b.mark_at + 1) {  // wanting to go on half a second ago too
        progress_.going[driving] += t - b.mark_at;
        if (moved < 0.4f) progress_.held[driving] += t - b.mark_at, progress_.why[driving ? std::clamp(b.why, 0, 7) : 7] += driving ? t - b.mark_at : 0;
        if (moved < 0.4f && !driving && t - b.left_gun_at < 60) gun_held += t - b.mark_at;
        if (moved < 0.4f && !driving) b.held_s += t - b.mark_at, std::copy(b.pos, b.pos + 3, b.held_at);
        if (moved < 0.4f && !driving && b.want_veh >= 0 && vehicles[static_cast<size_t>(b.want_veh)].fixed) gun_walk_held += t - b.mark_at;
    }
    b.mark_at = t, b.mark[0] = b.pos[0], b.mark[1] = b.pos[2];
}

// Stuck on something the path map does not know: it looks round (16 directions, at knee and chest height) and walks off
// where there is room, the longer the more often this happened; then it plans anew, round the place it was stuck at.
// Last resort, out of the player's sight after some 15 s: it is put on the next point of its way.
void Game::way_out(Bot& b, float t) {
    ++detours;
    b.replan_at = 0;
    if (b.jams >= 7 && b.waypoint * 2 + 1 < b.path.size()) {
        float me[3] = {1e9f, 0, 1e9f};
        position_of(-1, me);
        // Where it can stand there: on Omaha the way leads over the tops of the concrete, 2 m above the terrain hidden
        // inside it, and bots put at the terrain's height stood inside the block (on its face of material 99).
        // There or 0.7 m beside it (a sill over the very point), from its own height; in a sealed part, from above.
        float x = b.path[b.waypoint * 2], z = b.path[b.waypoint * 2 + 1], y = 0;
        const float low = ground(x, z) - 3, beside[5][2] = {{0, 0}, {0.7f, 0}, {-0.7f, 0}, {0, 0.7f}, {0, -0.7f}};
        // A place to stand with a sealed part open beside it (no wall between at chest height) is inside the shell too.
        auto stand_at = [&](float px, float pz, float& at) {
            const int f = phys.footing(px, pz, b.pos[1] + 1, low, at);
            for (int k = 1; k < 5 && f == 1; ++k) {
                const float a[3] = {px, at + 1, pz}, c[3] = {px + beside[k][0] * 1.2f, at + 1, pz + beside[k][1] * 1.2f};
                float other = 0;
                if (phys.line_of_sight(a, c, -1, -1, -1) && phys.footing(c[0], c[2], at + 1, low, other) < 0) return -1;
            }
            return f;
        };
        const int centre = stand_at(x, z, y);
        bool stand = centre == 1;
        if (centre < 0) stand = phys.footing(x, z, b.pos[1] + 12, low, y) == 1;  // sealed: its top is where the way leads
        for (int k = 1; k < 5 && centre == 0 && !stand; ++k)
            if (stand_at(x + beside[k][0], z + beside[k][1], y) == 1) stand = true, x += beside[k][0], z += beside[k][1];
        if (!stand) ++no_footing_;
        const float eye[3] = {cam.x, cam.y, cam.z}, from[3] = {b.pos[0], b.pos[1] + 1.2f, b.pos[2]}, to[3] = {x, y + 1.2f, z};
        const bool seen = std::hypot(b.pos[0] - cam.x, b.pos[2] - cam.z) < 250 && (phys.line_of_sight(eye, from, player, b.ch, -1) || phys.line_of_sight(eye, to, player, b.ch, -1));
        if (stand && !seen && std::hypot(x - cam.x, z - cam.z) > 15) {
            if (collide_log_ && deadly_on_) std::printf("PUT %.1f bot from %.1f / %.2f / %.1f to %.1f / %.2f / %.1f (the ground there %.2f)\n", static_cast<double>(t), static_cast<double>(b.pos[0]), static_cast<double>(b.pos[1]), static_cast<double>(b.pos[2]), static_cast<double>(x), static_cast<double>(y), static_cast<double>(z), static_cast<double>(ground(x, z)));
            phys.place_character(b.ch, x, y + 0.3f, z), b.jams = 0, ++put;
            return;
        }
    }
    std::uniform_real_distribution<float> any(0, 1);
    const float first = any(rng) * 6.2831853f, reach = 2.0f + std::min(b.jams, 5);
    float best = -1;
    for (int k = 0; k < 16; ++k) {
        const float a = first + static_cast<float>(k) * 0.3926991f, dx = std::sin(a), dz = std::cos(a);
        float room = reach;
        for (float h : {0.5f, 1.4f}) {
            auto open = [&](float r) {
                const float p[3] = {b.pos[0], b.pos[1] + h, b.pos[2]}, q[3] = {b.pos[0] + dx * r, b.pos[1] + h, b.pos[2] + dz * r};
                return phys.line_of_sight(p, q, b.ch, -1, -1);
            };
            if (open(room)) continue;  // mostly one look is enough; else halved to the metre
            float free = 0, shut = room;
            while (shut - free > 1) {
                const float mid = std::floor((free + shut) / 2);
                (open(mid) ? free : shut) = mid;
            }
            room = free;
        }
        const float on = dx * std::sin(b.yaw / 57.29578f) + dz * std::cos(b.yaw / 57.29578f);  // the way it was going failed
        const float worth = room - (on > 0.7f ? 2.0f : 0.0f) + any(rng);
        if (worth > best) best = worth, b.detour[0] = dx, b.detour[1] = dz;
    }
    b.detour_until = t + std::min(0.8f + 0.3f * static_cast<float>(b.jams), 2.5f);
}

Game::InWay Game::in_the_way(const float pos[3], float fx, float fz, float half_width, float reach, int own, int skip) const {
    InWay out;
    for (size_t i = 0; i < vehicles.size(); ++i) {
        const Veh& o = vehicles[i];
        if (o.gone || static_cast<int>(i) == own || static_cast<int>(i) == skip || o.fixed) continue;
        const Mat4 m = phys.transform(o.id);
        const float dx = m.m[12] - pos[0], dz = m.m[14] - pos[2];
        if (dx * dx + dz * dz > (reach + o.len) * (reach + o.len) || std::fabs(m.m[13] - pos[1]) > 5) continue;
        const float ahead = dx * fx + dz * fz, side = dx * fz - dz * fx;
        const float along_f = std::fabs(m.m[8] * fx + m.m[10] * fz), along_r = std::fabs(m.m[0] * fx + m.m[2] * fz);  // how it lies to our way
        const float ah = along_f * o.len + along_r * o.wid, sh = along_r * o.len + along_f * o.wid;
        if (ahead <= 0 || ahead - ah > reach || std::fabs(side) > sh + half_width) continue;
        if (out.veh >= 0 && out.ahead - out.ahead_half < ahead - ah) continue;
        float vel[3];
        phys.velocity(o.id, vel);
        out = {static_cast<int>(i), ahead, side, ah, sh, vel[0] * fx + vel[2] * fz};
    }
    return out;
}

bool Game::awaits_route(Bot& b) {
    if (!b.plan) return false;
    if (!b.plan->done.load(std::memory_order_acquire)) return true;
    b.path = std::move(b.plan->path), b.waypoint = 0, b.plan.reset();
    return false;
}

// Terrain material under (x, z) from the level's material map (row = z, verified with spawn points); 0 if none.
int Game::ground_material(float x, float z) const {
    int n = info.material_size;
    if (material_map.empty() || n <= 0) return 0;
    float cell = info.world_size / static_cast<float>(n);
    int c = std::clamp(static_cast<int>(x / cell), 0, n - 1), r = std::clamp(static_cast<int>(z / cell), 0, n - 1);
    return material_map[static_cast<size_t>(r) * static_cast<size_t>(n) + static_cast<size_t>(c)];
}

// A weapon whose projectile is a vehicle to fly (its template is a PlayerControlObject).
bool Game::guided(const WeaponDef& w) {
    if (w.projectile.empty()) return false;
    auto [it, fresh] = guided_.try_emplace(w.projectile, false);
    if (fresh)
        if (const ConObject* o = object_template(w.projectile)) it->second = lower(o->type) == "playercontrolobject";
    return it->second;
}

// The player, at a launcher, fires its rocket and flies it (out/re/secret_weapons_spec.md, 2): the rocket appears at the
// barrel (plus projectilePosition) flying at its setForwardMod along it, the player is moved into it, the launcher's
// seat stays his, and the enter/exit key is dead for a second. Throttle is always full; the fuel is the engine's heat.
void Game::launch_rocket(Veh& lv, const Seat& st, float t) {
    Veh& r = vehicles[static_cast<size_t>(lv.rocket)];
    if (!r.wrecked) return;
    float off[3] = {}, speed = 0;
    if (const ConObject* o = object_template(st.weapon.name))
        for (auto& [k, a] : o->props)
            if (k == "projectileposition" && !a.empty()) parse_vec3(a[0], off);
    const VehicleDef* d = def_for(r.name);
    if (const ConObject* o = object_template(r.name))
        for (auto& [k, a] : o->props)
            if (k == "setforwardmod" && !a.empty()) speed = static_cast<float>(std::atof(a[0].c_str()));
    Mat4 at = (st.has_muzzle ? st.muzzle : phys.transform(lv.id)) * translate(off[0], off[1], off[2]);
    phys.reset_vehicle(r.id, at);
    at = phys.transform(r.id);
    if (speed > 0) phys.set_velocity(r.id, at.m[8] * speed, at.m[9] * speed, at.m[10] * speed);
    phys.pass_through(r.id, lv.id, 0.5f);  // ours: it starts on the ramp, inside the launcher's hull
    r.wrecked = r.gone = false, r.hp = d ? d->hitpoints : 10, r.team = team, r.left_at = now, r.throttle = 1, r.posed = 0;
    for (Seat& s : r.seats) s.who = -2, s.ammo = Ammo::full(s.weapon), s.alt_ammo = Ammo::full(s.alt), s.next_fire = s.next_alt = 0;
    r.seats[0].who = -1;
    return_veh_ = cur, return_seat_ = seat, cur = lv.rocket, seat = 0, exit_locked_ = t + 1, rocket_heat_ = 0, rocket_at_ = now, ++rockets_;
    std::printf("rocket away: %s from %s\n", r.name.c_str(), lv.name.c_str());
}

// The flight is over (exit key, its own shot, or destroyed with the player in it): the rocket blows up where it is and
// the player is back at the launcher, alive. Destroyed under him: the view stays cameraDelayDistance behind the wreck
// for cameraDelayTime first. The launcher gone meanwhile: he stands where the rocket was.
void Game::end_rocket(bool destroyed) {
    if (cur < 0 || vehicles[static_cast<size_t>(cur)].launcher < 0) return;
    Veh& r = vehicles[static_cast<size_t>(cur)];
    const Mat4 m = phys.transform(r.id);
    r.seats[0].who = -2, r.team = 0;
    phys.drive(r.id, 0, 0);
    const int back = return_veh_;
    cur = back, seat = return_seat_, return_veh_ = -1;
    if (!r.wrecked) r.hp = 0, wreck(r);
    r.wrecked_at = now - 7;  // its wreck is cleared 3 s on, so the launcher can fire again when reloaded
    float hold = 0, far = 0;
    if (const ConObject* o = object_template(r.name))
        for (auto& [k, a] : o->props)
            if (k == "cameradelaytime" && !a.empty()) hold = static_cast<float>(std::atof(a[0].c_str()));
            else if (k == "cameradelaydistance" && !a.empty()) far = static_cast<float>(std::atof(a[0].c_str()));
    if (back < 0 || vehicles[static_cast<size_t>(back)].wrecked) {
        if (back >= 0) vehicles[static_cast<size_t>(back)].seats[static_cast<size_t>(seat)].who = -2;
        cur = -1;
        phys.place_character(player, m.m[12], std::max(m.m[13], ground(m.m[12], m.m[14])) + 0.5f, m.m[14]);
        phys.set_character_active(player, true);
    } else if (destroyed && hold > 0) {
        delay_cam_.until = now + hold;
        for (int i = 0; i < 3; ++i) delay_cam_.pos[i] = m.m[12 + i] - m.m[8 + i] * far;
        delay_cam_.pos[1] = std::max(delay_cam_.pos[1], ground(delay_cam_.pos[0], delay_cam_.pos[2]) + 0.7f);
        delay_cam_.yaw = std::atan2(m.m[8], m.m[10]), delay_cam_.pitch = std::asin(std::clamp(m.m[9], -1.0f, 1.0f));
    }
    std::printf("rocket over (%s): back %s\n", destroyed ? "destroyed" : "left", cur >= 0 ? "at the launcher" : "on foot");
}

// Flying a guided rocket: full throttle while the fuel lasts. shortcut: the original adds HeatIncrement x |rpm| per
// engine update (frame-rate bound); here per 1/60 s at rpm 1.
float Game::rocket_throttle(const Veh& v, float dt) {
    if (rocket_heat_ < 1) {
        float inc = 0;
        if (auto f = heat_inc_.find(v.name); f != heat_inc_.end()) inc = f->second;
        else {
            std::function<void(const std::string&, int)> walk = [&](const std::string& n, int depth) {
                const ConObject* o = object_template(n);
                if (!o || depth > 6) return;
                for (auto& [k, a] : o->props)
                    if (k == "heatincrement" && !a.empty() && lower(o->type) == "engine") inc = static_cast<float>(std::atof(a[0].c_str()));
                    else if (k == "addtemplate" && !a.empty()) walk(a[0], depth + 1);
            };
            walk(v.name, 0);
            heat_inc_[v.name] = inc;
        }
        rocket_heat_ += inc * dt * 60;
    }
    return rocket_heat_ < 1 ? 1.0f : 0.0f;
}

int Game::fire(const WeaponDef& w, const float pos[3], const float vel_in[3], int ignore_vehicle, int ignore_character, int tag, int who) {
    if (guided(w)) return -1;  // only a player at the launcher flies one (bots: the original's launcher AI is unread)
    // Fired from a vehicle: the shot keeps the vehicle's velocity (bombs have velocity 0). shortcut: unverified.
    float vel[3] = {vel_in[0], vel_in[1], vel_in[2]}, carried[3] = {};
    if (ignore_vehicle >= 0) phys.velocity(ignore_vehicle, carried);
    for (int i = 0; i < 3; ++i) vel[i] += carried[i];
    int id = phys.fire(pos, vel, w.material, w.material2, w.ttl, ignore_vehicle, ignore_character, tag, w.radius, w.bounce, w.gravity);
    if (id >= 0) {
        Airborne a;
        a.shape = w.unseen ? nullptr : shape_of(w.projectile), a.thrown = w.bounce, a.spin = w.bounce && w.ttl < 60 ? w.spin : 0, a.born = now, a.yaw = std::atan2(vel[0], vel[2]);
        a.streak = w.tracer > 0 && tracer_turn_[w.name]++ % w.tracer == 0;
        std::copy_n(pos, 3, a.pos), std::copy_n(vel, 3, a.vel);
        if (!w.trail.empty() && drawn_) a.trail = effects.spawn(w.trail, translate(pos[0], pos[1], pos[2]) * rotation_ypr(a.yaw * 57.29578f, -std::atan2(vel[1], std::hypot(vel[0], vel[2])) * 57.29578f, 0), vel);
        if (a.shape || a.streak || a.trail >= 0) air_[id] = a;
    }
    if (id >= 0) {
        shooters_[static_cast<size_t>(id) % shooters_.size()] = {id + 1, who};
        const int vi = who == -1 ? cur : who >= 0 && static_cast<size_t>(who) < bots.size() ? bots[static_cast<size_t>(who)].veh : -1;
        shot_with_[static_cast<size_t>(id) % shot_with_.size()] = &*with_names_.insert(vi >= 0 ? vehicles[static_cast<size_t>(vi)].name : w.name).first;
        if (const AiWeapon* aw = ai_weapon(w); aw && aw->sound > 0 && (tag == 1 || tag == 2) && heard_.size() < 256) heard_.push_back({{pos[0], pos[1], pos[2]}, aw->sound, tag});
    }
    if (id >= 0 && w.radius > 0 && (w.blast_force != 150 || w.blast_ymod != 1)) {
        if (blast_push_.size() > 4096) blast_push_.clear();
        blast_push_[id] = {w.blast_force, w.blast_ymod};
    }
    if (!w.end_effect.empty()) {
        if (end_effects.size() > 4096) end_effects.clear();  // shots that ended without a hit leave entries behind
        end_effects[id] = w.end_effect;
    }
    if (!w.projectile.empty()) {
        auto h = has_script_.find(w.projectile);
        if (h == has_script_.end()) {
            auto& ts = con.templates["objecttemplate"];
            auto t = ts.find(w.projectile);
            bool own = t != ts.end() && std::any_of(t->second.props.begin(), t->second.props.end(),
                                                    [](const auto& p) { return p.first == "loadsoundscript"; });
            h = has_script_.emplace(w.projectile, own).first;
        }
        if (flying_.size() > 4096) flying_.clear();  // loop_sounds prunes it; runs without audio never call it
        if (h->second) flying_[id] = w.projectile;
    }
    return id;
}

// Footsteps of every soldier on foot (SoldierSound.inc frequencies: run 0.36 s, walk 0.66, crouch 0.5, crawl 0.6),
// on the ground patch of the terrain material under it; also its jumps, landings (above 3 m/s, threshold guessed) and
// posture changes. shortcut: materials grouped by name (grass, gravel, rock and paved roads as concrete, the rest
// sand); static objects underfoot count as the ground under them.
void Game::footsteps(float t, float dt) {
    for (auto& [ch, s] : strides_) s.active = false;
    static const int ground_patch[16] = {0, 0, 4, 4, 0, 0, 0, 0, 5, 0, 0, 0, 3, 0, 5, 3};  // terrain materials 0-15
    auto step = [&](int ch, const float* pos, int posture, const std::string& tmpl, int source) {
        if (ch < 0 || tmpl.empty()) return;
        Stride& s = strides_[ch];
        auto play = [&](const char* script, int patch) { sounds.push_back({tmpl, {pos[0], pos[1], pos[2]}, source, false, false, script, patch}); };
        int m = ground_material(pos[0], pos[2]), ground = m >= 0 && m < 16 ? ground_patch[m] : 3;
        float dx = pos[0] - s.pos[0], dy = pos[1] - s.pos[1], dz = pos[2] - s.pos[2];
        float v = dt > 0 ? std::sqrt(dx * dx + dz * dz) / dt : 0.0f, vy = dt > 0 ? dy / dt : 0.0f;
        s.active = true, s.tmpl = tmpl;
        bool seen = s.posture >= 0, teleport = dt > 0 && std::sqrt(dx * dx + dy * dy + dz * dz) / dt > 30;
        std::copy(pos, pos + 3, s.pos);
        // Posture changes: SoldierToCrouch / FromCrouch / ToCrawl / StandUp (patch 0; their layers chain by time).
        if (seen && posture != s.posture && !teleport)
            play(posture == 2 ? "soldiertocrawl.ssc" : s.posture == 2 ? "soldierstandup.ssc" : posture == 1 ? "soldiertocrouch.ssc" : "soldierfromcrouch.ssc", 0);
        s.posture = posture;
        unsigned jumps, landings;
        phys.character_steps(ch, jumps, landings);
        if (seen && !teleport && jumps != s.jumps) play("soldierjump.ssc", 0), s.jumped = t;
        if (seen && !teleport && landings != s.landings && t - s.landed >= 1) play("soldierjumpland.ssc", ground), s.landed = t;  // 1 s cooldown (Mac client SoldierSound)
        s.jumps = jumps, s.landings = landings;
        bool chute = phys.parachute_open(ch);
        if (chute && !s.chute) play("soldieropenparachute.ssc", 0);
        s.chute = chute;
        // Stopping: the original's animation states trigger SoldierStop entering Lb_Stand and SoldierSwimStand entering
        // Lb_Floating (animations/AnimationStates*.con setSoundTrigger); here when a soldier that moved stands still.
        bool moving = v >= 0.5f && v <= 15, stopped = s.moving && !moving && !teleport;
        s.moving = moving;
        // Swimming: SoldierToSwim's splash going in (coming out is SoldierFromSwim, which the archives lack), a
        // SoldierSwim stroke every setSwimFrequency (1 s) while moving.
        bool swim = phys.character_swimming(ch);
        // shortcut: the original forces Lb_ParachuteFall (trigger FallingHigh) from code, condition unread; here a
        // free fall past 10 m/s (about 5 m)
        if (phys.character_on_ground(ch) || chute || swim) s.falling = false;
        else if (vy < -10 && !teleport) s.falling = true;
        if (seen && !teleport && swim && !s.swim) play("soldiertoswim.ssc", 0);
        s.swim = swim;
        if (swim) {
            if (moving && t >= s.next) s.next = t + 1, play("soldierswim.ssc", 0);
            if (stopped) play("soldierswimstand.ssc", 0);
            return;
        }
        if (phys.character_climbing(ch)) {  // SoldierClimbLadder every setLadderFrequency (0.46 s)
            if (t >= s.next) s.next = t + 0.46f, play("soldierclimbladder.ssc", 0);
            return;
        }
        if (!phys.character_on_ground(ch)) return;
        if (stopped && posture == 0) play("soldierstop.ssc", ground);  // crouched and prone stops have no trigger
        if (!moving) return;  // standing, or a teleport (respawn)
        if (t < s.next) return;
        const char* script = posture == 2 ? "soldiercrawlmove.ssc" : posture == 1 ? "soldiercrouchmove.ssc" : v > 4 ? "soldierrun.ssc" : "soldierwalk.ssc";
        s.next = t + (posture == 2 ? 0.6f : posture == 1 ? 0.5f : v > 4 ? 0.36f : 0.66f);
        play(script, ground);
    };
    if (player >= 0 && cur < 0 && !player_dead) {
        float p[3];
        phys.character_position(player, p);
        step(player, p, posture, soldier_tmpl, -1);
    }
    for (size_t i = 0; i < bots.size(); ++i) {
        const Bot& b = bots[i];
        if (!b.dead && b.veh < 0) step(b.ch, b.pos, b.posture, b.tmpl, static_cast<int>(i));
    }
}

void Game::landing_gear(float dt) {
    for (Veh& v : vehicles) {
        if (!v.plane || v.wrecked) continue;
        auto g = gears_.find(v.name);
        if (g == gears_.end()) {
            Gear gear;
            auto& ts = con.templates["objecttemplate"];
            std::function<bool(const std::string&, int)> find = [&](const std::string& n, int depth) {
                auto it = ts.find(lower(n));
                if (it == ts.end() || depth > 12) return false;
                if (lower(it->second.type) == "landinggear") {
                    float rot[3] = {}, speed[3] = {};
                    for (auto& [k, a] : it->second.props) {
                        float x = a.empty() ? 0.0f : static_cast<float>(std::atof(a[0].c_str()));
                        if (k == "setgeardownheight") gear.down_height = x;
                        else if (k == "setgearupheight") gear.up_height = x;
                        else if (k == "setgeardownengineinput") gear.down_input = x;
                        else if (k == "setgearupengineinput") gear.up_input = x;
                        else if (k == "setmaxrotation" && !a.empty()) parse_vec3(a[0], rot);
                        else if (k == "setmaxspeed" && !a.empty()) parse_vec3(a[0], speed);
                    }
                    for (int i = 0; i < 3; ++i)
                        if (rot[i] != 0 && speed[i] != 0) gear.travel = std::fabs(rot[i] / speed[i]);
                    return gear.has = true;
                }
                for (auto& [k, a] : it->second.props)
                    if (k == "addtemplate" && !a.empty() && find(a[0], depth + 1)) return true;
                return false;
            };
            find(v.name, 0);
            g = gears_.emplace(v.name, gear).first;
        }
        const Gear& gear = g->second;
        if (!gear.has) continue;
        v.gear_moving = std::max(0.0f, v.gear_moving - dt);
        if (v.gear_moving > 0) continue;
        Mat4 m = phys.transform(v.id);
        float alt = m.m[13] - std::max(ground(m.m[12], m.m[14]), info.water_level);
        // Mac client LandingGear::handleUpdate: down below the down height at low input, up above the up height at
        // high input (checked last, so it wins); input is the engine's rpm, here the throttle.
        bool down = v.gear_down;
        const float engine = phys.engine_throttle(v.id);  // shortcut: setGearDown/UpEngineInput read as the engine's spooled throttle
        if (alt < gear.down_height && engine <= gear.down_input) down = true;
        if (alt > gear.up_height && engine >= gear.up_input) down = false;
        if (down != v.gear_down) v.gear_down = down, v.gear_moving = gear.travel;
    }
}

// Terrain height under (x, z), bilinear between samples.
// The level's infantry map has 2 m cells (1 m on some); thin things across it (fences, sandbags at 20 to 40 cm) come
// out with gaps, and routes went through them into the fence. The gaps beside cells the map blocks are filled. Low solid objects (at most 2.6 m tall: not buildings,
// whose doorways a 2 m cell would shut) are marked where their collision faces stand at body height, 0.4 to 1.5 m
// over the ground. Measured on Kursk: a third of its fence line was open.
void Game::mark_low_objects(NavGrid& g, const std::map<std::string, CollisionMesh>& meshes, const std::set<std::string>& skip) const {
    if (g.n <= 0) return;
    const std::vector<bool> was = g.blocked;  // the level's own: a gap is filled only beside a cell it blocks
    auto beside = [&](int cx, int cz) {
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = cx + dx, z = cz + dz;
                if (x >= 0 && z >= 0 && x < g.n && z < g.n && was[static_cast<size_t>(z) * static_cast<size_t>(g.n) + static_cast<size_t>(x)]) return true;
            }
        return false;
    };
    size_t added = 0, objects = 0;
    std::map<std::string, float> tall;  // mesh -> its height, model units
    std::map<std::string, size_t> by;   // cells per mesh (JAM_TRACE)
    for (const DrawItem& d : scene) {
        if (d.spawned || d.again || !d.skin.empty() || skip.count(d.owner)) continue;
        auto it = meshes.find(d.mesh);
        if (it == meshes.end() || it->second.faces.empty()) continue;
        const CollisionMesh& c = it->second;
        auto ht = tall.find(d.mesh);
        if (ht == tall.end()) {
            float lo = 1e9f, hi = -1e9f;
            for (size_t i = 1; i < c.vertices.size(); i += 3) lo = std::min(lo, c.vertices[i]), hi = std::max(hi, c.vertices[i]);
            ht = tall.emplace(d.mesh, hi - lo).first;
        }
        const float* m = d.world.m;
        if (ht->second * std::hypot(m[4], m[5], m[6]) > 2.6f) continue;
        ++objects;
        const size_t nv = c.vertices.size() / 3;
        auto world = [&](uint16_t v, float out[3]) {
            const float* p = &c.vertices[static_cast<size_t>(v) * 3];
            for (int k = 0; k < 3; ++k) out[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
        };
        // Something to stand on low down (a ramp, a platform, a rail bed: 1 m2 of top 0.2 to 1.2 m up): walked over, left be
        float step_on = 0;
        for (size_t f = 0; f + 2 < c.faces.size(); f += 3) {
            if (c.faces[f] >= nv || c.faces[f + 1] >= nv || c.faces[f + 2] >= nv) continue;
            float a[3], b[3], e[3];
            world(c.faces[f], a), world(c.faces[f + 1], b), world(c.faces[f + 2], e);
            const float u1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, u2[3] = {e[0] - a[0], e[1] - a[1], e[2] - a[2]};
            const float nx = u1[1] * u2[2] - u1[2] * u2[1], ny = u1[2] * u2[0] - u1[0] * u2[2], nz = u1[0] * u2[1] - u1[1] * u2[0], nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            const float up = (a[1] + b[1] + e[1]) / 3 - ground((a[0] + b[0] + e[0]) / 3, (a[2] + b[2] + e[2]) / 3);
            if (nl > 1e-6f && std::fabs(ny) / nl > 0.7f && up > 0.2f && up < 1.2f) step_on += nl / 2;
        }
        if (step_on >= 1) continue;
        for (size_t f = 0; f + 2 < c.faces.size(); f += 3) {
            if (c.faces[f] >= nv || c.faces[f + 1] >= nv || c.faces[f + 2] >= nv) continue;
            float a[3], b[3], e[3];
            world(c.faces[f], a), world(c.faces[f + 1], b), world(c.faces[f + 2], e);
            const float gy = ground((a[0] + b[0] + e[0]) / 3, (a[2] + b[2] + e[2]) / 3);
            if (std::max({a[1], b[1], e[1]}) < gy + 0.4f || std::min({a[1], b[1], e[1]}) > gy + 1.5f) continue;
            // walls only: steep and at least 35 cm tall (not rails, planks, ramps or floors walked on)
            const float u1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, u2[3] = {e[0] - a[0], e[1] - a[1], e[2] - a[2]};
            const float nx = u1[1] * u2[2] - u1[2] * u2[1], ny = u1[2] * u2[0] - u1[0] * u2[2], nz = u1[0] * u2[1] - u1[1] * u2[0], nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nl < 1e-6f || std::fabs(ny) / nl > 0.5f || std::max({a[1], b[1], e[1]}) - std::min({a[1], b[1], e[1]}) < 0.35f) continue;
            // points over the face, at most 0.5 m apart
            const float span = std::max({std::hypot(b[0] - a[0], b[2] - a[2]), std::hypot(e[0] - a[0], e[2] - a[2]), std::hypot(e[0] - b[0], e[2] - b[2])});
            const int steps = std::clamp(static_cast<int>(span / 0.5f) + 1, 1, 64);
            for (int i = 0; i <= steps; ++i)
                for (int j = 0; i + j <= steps; ++j) {
                    const float u = static_cast<float>(i) / static_cast<float>(steps), v = static_cast<float>(j) / static_cast<float>(steps), w = 1 - u - v;
                    const float x = a[0] * w + b[0] * u + e[0] * v, z = a[2] * w + b[2] * u + e[2] * v;
                    const int cx = static_cast<int>(std::floor(x / g.cell)), cz = static_cast<int>(std::floor(z / g.cell));
                    if (cx < 0 || cz < 0 || cx >= g.n || cz >= g.n) continue;
                    const size_t k = static_cast<size_t>(cz) * static_cast<size_t>(g.n) + static_cast<size_t>(cx);
                    if (!g.blocked[k] && beside(cx, cz)) g.blocked[k] = true, ++added, ++by[d.mesh];
                }
        }
    }
    std::printf("infantry map: %zu cells marked under %zu low objects\n", added, objects);
    if (std::getenv("JAM_TRACE"))
        for (auto& [k, v] : by)
            if (v >= 10) std::printf("  marked %zu cells: %s\n", v, k.c_str());
}

float Game::ground(float x, float z) const {
    float cell = info.world_size / static_cast<float>(hm.n), fx = std::clamp(x / cell, 0.0f, static_cast<float>(hm.n - 1)),
          fz = std::clamp(z / cell, 0.0f, static_cast<float>(hm.n - 1));
    int c = std::min(static_cast<int>(fx), hm.n - 2), r = std::min(static_cast<int>(fz), hm.n - 2);
    float u = fx - static_cast<float>(c), w = fz - static_cast<float>(r);
    return (hm.height(r, c) * (1 - u) + hm.height(r, c + 1) * u) * (1 - w) + (hm.height(r + 1, c) * (1 - u) + hm.height(r + 1, c + 1) * u) * w;
}

static int vehicle_kind(const std::string& type) {  // setVehicleType
    static const std::pair<const char*, Tally::Kind> kTypes[] = {
        {"vtlighttank", Tally::Tank}, {"vtheavytank", Tally::Tank}, {"vtfighter", Tally::Plane}, {"vtbomber", Tally::Plane}, {"vtdivebomber", Tally::Plane}, {"vtscoutcar", Tally::Support}, {"vtapc", Tally::Support},
        {"vtartillery", Tally::Support}, {"vtlcvp", Tally::Support}, {"vtstationarymg", Tally::Stationary}, {"vtdefgun", Tally::Stationary}, {"vtaagun", Tally::Stationary}, {"aagun", Tally::Stationary},
        {"vtcarrier", Tally::Carrier}, {"vtdestroyer", Tally::Destroyer}, {"vtbattleship", Tally::Battleship}, {"vtsubmarine", Tally::Submarine}};
    for (const auto& [n, k] : kTypes)
        if (type == n) return k;
    return -1;
}

void Game::add_vehicle(const std::string& name, Mat4 world, int team_on) {
    const VehicleDef* def = def_for(name);
    if (!def) return;
    // Some retail spawns sit a little under our terrain (M3A1, T95, Sexton fell through it): lift the vehicle until no
    // hull point or wheel bottom is below the ground under it. Vehicles on bridges and decks are above it already.
    float lift = 0;
    auto check = [&](float x, float y, float z) {
        float wx = world.m[0] * x + world.m[4] * y + world.m[8] * z + world.m[12], wy = world.m[1] * x + world.m[5] * y + world.m[9] * z + world.m[13],
              wz = world.m[2] * x + world.m[6] * y + world.m[10] * z + world.m[14];
        lift = std::max(lift, ground(wx, wz) - wy);
    };
    for (size_t i = 0; i + 2 < def->hull.size(); i += 3) check(def->hull[i], def->hull[i + 1], def->hull[i + 2]);
    for (auto& w : def->wheels)
        if (w.strength > 0) check(w.pos[0], w.pos[1] - w.radius, w.pos[2]);
    if (lift > 0 && !def->fixed) world = translate(0, lift + 0.05f, 0) * world;  // a fixed gun stays where the level puts it (gun pits)
    Veh v;
    if (const ConObject* o = object_template(name))
        for (auto& [k, a] : o->props)
            if (k == "setvehicletype" && !a.empty()) v.kind = vehicle_kind(lower(a[0]));
            else if (k == "disablespawnpointsonenter" && !a.empty()) v.spawn_off = std::atoi(a[0].c_str()) != 0;
    v.id = phys.add_vehicle(*def, world);
    if (auto own = defs.find(lower(name)); own != defs.end() && own->second.get() == def) phys.drop_hull(*own->second);
    v.name = name, v.plane = def->plane, v.ship = def->ship, v.fixed = def->fixed, v.first = scene.size(), v.start = world;
    v.len = def->half_len, v.wid = def->half_wid;  // of its hull points, which drop_hull has just measured and freed
    for (size_t i = 2; i < def->hull.size(); i += 3) v.len = std::max(v.len, std::fabs(def->hull[i])), v.wid = std::max(v.wid, std::fabs(def->hull[i - 2]));
    for (DrawItem& item : build_object(con, vfs, name, Mat4::identity(), skipped)) ++v.parts, scene.push_back(std::move(item));
    v.wreck_first = scene.size();
    for (DrawItem& item : build_object(con, vfs, name, Mat4::identity(), skipped, nullptr, nullptr, true))
        ++v.wreck_parts, scene.push_back(std::move(item));
    v.hp = def->hitpoints, v.material = def->material;
    if (const ConObject* t = object_template(name))
        for (auto& [k, a] : t->props)
            if (k == "addarmoreffect" && a.size() >= 3) {
                Veh::ArmorFx fx;
                fx.below = static_cast<float>(std::atof(a[0].c_str())), fx.effect = a[1];
                parse_vec3(a[2], fx.pos);
                if (std::isfinite(fx.below) && fx.below >= 0) v.armor_fx.push_back(fx);  // -1: in water (not drawn)
            }
    std::vector<std::string> entry_pco;  // per entry point, the PlayerControlObject it sits under ("" the root's)
    std::string pco_now;
    {  // effects on parts and entry points: each addTemplate placed by the setPosition / setRotation after it; none under weapons
        std::function<void(const std::string&, const Mat4&, int)> walk = [&](const std::string& n, const Mat4& at, int depth) {
            const ConObject* t = object_template(n);
            if (!t || depth > 12) return;
            std::string type = lower(t->type);
            if (type == "effectbundle") return void(v.part_fx.push_back({lower(n), at, -1}));
            if (type == "entrypoint") {
                Veh::Entry e;
                for (auto& [k, a] : t->props)
                    if (k == "setentryradius" && !a.empty()) e.radius = static_cast<float>(std::atof(a[0].c_str()));
                std::copy_n(at.m + 12, 3, e.pos), e.seat = -1;  // its seat: resolved below by the PlayerControlObject above it
                entry_pco.push_back(pco_now);
                if (e.radius > 0) v.entries.push_back(e); else entry_pco.pop_back();
                return;
            }
            const std::string pco_was = pco_now;
            if (type == "playercontrolobject") pco_now = lower(n);
            if (type == "firearms" || type == "handfirearms") return;
            std::vector<std::pair<std::string, std::array<float, 6>>> kids;
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                if (k == "addtemplate") kids.push_back({a[0], {}});
                else if (k == "setposition" && !kids.empty()) parse_vec3(a[0], kids.back().second.data());
                else if (k == "setrotation" && !kids.empty()) parse_vec3(a[0], kids.back().second.data() + 3);
            }
            for (auto& [kn, pr] : kids) walk(kn, at * translate(pr[0], pr[1], pr[2]) * rotation_ypr(pr[3], pr[4], pr[5]), depth + 1);
            pco_now = pco_was;
        };
        walk(name, Mat4::identity(), 0);
    }
    for (const SeatDef& sd : def->seats) {
        Seat st;
        for (size_t e = 0; e < v.entries.size(); ++e)
            if (entry_pco[e] == lower(sd.name)) v.entries[e].seat = static_cast<int>(v.seats.size());
        st.weapon = sd.weapon, st.pco = sd.name;
        std::copy(sd.exit, sd.exit + 3, st.exit), std::copy(sd.pos, sd.pos + 3, st.pos);
        st.at = sd.at, st.show = sd.show;
        // Seat poses (animationStatesVehicle.con): a seat's own states, else sitting / standing by its flags.
        st.lower = !sd.lower.empty() ? sd.lower : sd.show == 3 || sd.show == 2 ? "lb_standinvehicle" : "lb_sitinvehicle";
        st.upper = !sd.upper.empty() ? sd.upper : "ub_sitinvehicle";
        st.ammo = Ammo::full(sd.weapon);
        st.alt = sd.alt, st.alt_ammo = Ammo::full(sd.alt);
        v.seats.push_back(st);
    }
    if (v.seats.empty()) v.seats.push_back(Seat{}), v.seats[0].weapon = def->weapon, v.seats[0].ammo = Ammo::full(def->weapon), std::copy(def->exit, def->exit + 3, v.seats[0].exit);
    // Ships carry spawn points (FletcherSoldierSpawn): owned by the spawner's team when it has teamOnVehicle 1.
    if (team_on > 0) {
        std::vector<NestedSpawn> found;
        nested_spawns(name, Mat4::identity(), 0, found);
        for (auto& [at, group, para] : found) {
            SpawnPt sp;
            sp.veh = static_cast<int>(vehicles.size()), sp.team = team_on;
            sp.local[0] = at.m[12], sp.local[1] = at.m[13], sp.local[2] = at.m[14];
            spawn_points.push_back(sp);
        }
    }
    vehicles.push_back(v);
}

// The SpawnPoint templates under template `n` (addTemplate children, setPosition / setRotation), each with its
// transform from `at` and its setGroup.
void Game::nested_spawns(const std::string& n, Mat4 at, int depth, std::vector<NestedSpawn>& out) const {
    const ConObject* t = object_template(n);
    if (!t || depth > 12) return;
    if (lower(t->type) == "spawnpoint") {
        NestedSpawn s{at, -1, false};
        for (auto& [k, a] : t->props)
            if (k == "setgroup" && !a.empty()) s.group = std::atoi(a[0].c_str());
            else if (k == "setspawnasparatroper" && !a.empty()) s.para = std::atoi(a[0].c_str()) != 0;
        out.push_back(s);
        return;
    }
    std::string child;
    float pos[3] = {}, rot[3] = {};
    auto flush = [&] {
        if (!child.empty()) nested_spawns(child, at * translate(pos[0], pos[1], pos[2]) * rotation_ypr(rot[0], rot[1], rot[2]), depth + 1, out);
        child.clear(), pos[0] = pos[1] = pos[2] = rot[0] = rot[1] = rot[2] = 0;
    };
    for (auto& [k, a] : t->props) {
        if (a.empty()) continue;
        if (k == "addtemplate") flush(), child = a[0];
        else if (k == "setposition" && !child.empty()) parse_vec3(a[0], pos);
        else if (k == "setrotation" && !child.empty()) parse_vec3(a[0], rot);
    }
    flush();
}

float Game::target_distance(const Target& tg, const float p[3]) const {
    float d2 = 0;
    for (int k = 0; k < 3; ++k) {
        float e = std::max({tg.lo[k] - p[k], 0.0f, p[k] - tg.hi[k]});
        d2 += e * e;
    }
    return std::sqrt(d2);
}

// shortcut: the wreck replaces the object at once; its collision stays (static bodies are not removed) and its
// armour effect (addArmorEffect, smoke) is not shown.
void Game::hurt_target(Target& tg, float dmg) {
    if (tg.down || !(dmg > 0)) return;
    tg.hp -= dmg;
    if (tg.hp > 0) return;
    tg.down = true;
    for (size_t s : tg.intact) scene[s].world = translate(0, -10000, 0);
    for (auto& [s, w] : tg.wreck) scene[s].world = w;
    note(tg.name + " destroyed");
    std::printf("%s destroyed\n", tg.name.c_str());
}

const ConObject* Game::object_template(const std::string& n) const {
    auto& ot = con.templates["objecttemplate"];
    auto it = ot.find(lower(n));
    return it == ot.end() ? nullptr : &it->second;
}

float Game::hitpoints(const std::string& n) const {
    const ConObject* t = object_template(n);
    float hp = 30;
    if (t)
        for (auto& [k, a] : t->props)
            if (k == "hitpoints" && !a.empty()) hp = static_cast<float>(std::atof(a[0].c_str()));
    // Ours (the user's wish, 2026-12-17): soldiers stand 1.3 times what the original's 30 points do, all of them alike.
    return 1.3f * (std::isfinite(hp) && hp > 0 ? hp : 30.0f);
}

// Ours (the user's wish, 2026-12-30: "The player needs way more health", "Still raise the health, bots hit too hard"):
// the player stands kPlayerHealth points for each of the original soldier's 30, 100 in all; the bots keep their 39.
// Not in a server's battle: there the server keeps the health.
float Game::player_full() const {
    const float theirs = hitpoints(soldier_tmpl);
    return opt.net ? theirs / 1.3f : theirs / 1.3f * kPlayerHealth;  // a server counts the template's own points (30)
}

size_t Game::add_weapon_items(const std::string& weapon) {
    if (weapon.empty()) return 0;
    size_t n = 0;
    for (DrawItem& item : build_object(con, vfs, weapon, translate(0, -10000, 0), skipped))
        if (!item.bone.empty()) ++n, scene.push_back(std::move(item));  // parts on a bone only: the held model
    return n;
}

// The kit template's name: the class's (game.setKit), or for the player the kit it picked up.
const std::string* Game::kit_name(int tm, int kt) const {
    if (!picked_kit_.empty() && tm == team && kt == opt.kit) return &picked_kit_;
    auto k = kits.find({tm, kt});
    return k == kits.end() ? nullptr : &k->second;
}

// Kits on the ground, as the original's server runs them (out/re/soldier_kit_spec.md 3). The pick-up key (c_PIDrop, G)
// takes the nearest kit within 1.1 m of the soldier, on foot, not firing, 2 s after the last one. The kit worn goes
// down first, at the soldier's feet, and lies there TimeToLiveAfterDeath (30 s) unless someone takes it; so does the
// kit of a soldier that dies (not in a vehicle). A spawner's kit lies until it is taken, and a new one comes
// SpawnDelay after the old one is gone for good (its 30 s on the ground ran out). shortcut: only the player takes
// and leaves kits (bots' kits vanish with them, as before); a kit taken is full again (the original keeps its
// rounds); one model per kind of kit, so a second kit of the same kind lying about replaces the first.
void Game::lay_kit(const std::string& kit, int from, const float pos[3], float heading) {
    if (kit.empty()) return;
    size_t item = from >= 0 && !kit_pickups_[static_cast<size_t>(from)].items.empty() ? kit_pickups_[static_cast<size_t>(from)].items[0].first : 0;
    bool shown = from >= 0 && !kit_pickups_[static_cast<size_t>(from)].items.empty();
    if (const auto it = kit_item_.find(lower(kit)); !shown && it != kit_item_.end()) item = it->second, shown = true;
    for (size_t i = 0; i < kits_lying_.size(); ++i)
        if (shown && kits_lying_[i].shown && kits_lying_[i].item == item) kit_gone(i--);
    float ttl = 30;
    if (const ConObject* t = object_template(kit))
        for (auto& [k, a] : t->props)
            if (k == "settimetoliveafterdeath" && !a.empty()) ttl = static_cast<float>(std::atof(a[0].c_str()));
    if (shown) scene[item].world = translate(pos[0], pos[1], pos[2]) * rotation_ypr(heading * 57.29578f, 0, 0);
    kits_lying_.push_back({kit, {pos[0], pos[1], pos[2]}, now + ttl, from, item, shown});
}

void Game::kit_gone(size_t i) {  // a kit left lying is gone for good: its spawner counts down to the next
    const KitLying k = kits_lying_[i];
    if (k.shown) scene[k.item].world = translate(0, -10000, 0);
    if (k.from >= 0) kit_pickups_[static_cast<size_t>(k.from)].back_at = now + kit_pickups_[static_cast<size_t>(k.from)].delay;
    kits_lying_.erase(kits_lying_.begin() + static_cast<std::ptrdiff_t>(i));
}

// Which kit the pick-up key would take now: 0.. a spawner's, -1 - i one left lying, INT_MIN none.
int Game::kit_in_reach() const {
    if (!alive() || cur >= 0) return INT_MIN;
    float p[3], best = 1.1f * 1.1f;
    int at = INT_MIN;
    phys.character_position(player, p);
    auto near = [&](const float* q, int id) {
        const float d = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);
        if (d < best) best = d, at = id;
    };
    for (size_t i = 0; i < kit_pickups_.size(); ++i)
        if (!kit_pickups_[i].away) near(kit_pickups_[i].pos, static_cast<int>(i));
    for (size_t i = 0; i < kits_lying_.size(); ++i) near(kits_lying_[i].pos, -1 - static_cast<int>(i));
    return at;
}

std::string Game::in_reach_name() const {
    if (const int v = in_reach(); v >= 0) return vehicles[static_cast<size_t>(v)].name;
    return kit_in_reach() != INT_MIN ? "pick up kit" : "";
}

bool Game::pick_up_kit(bool firing) {
    const int at = kit_in_reach();
    if (at == INT_MIN || firing || now - picked_at_ < 2) return false;
    const std::string* worn = kit_name(team, opt.kit);
    const std::string old = worn ? *worn : "";
    const int old_from = worn_from_;
    std::string kit;
    if (at >= 0) {
        KitPickup& k = kit_pickups_[static_cast<size_t>(at)];
        for (auto& [i, m] : k.items) scene[i].world = translate(0, -10000, 0);
        k.away = true, kit = k.kit, worn_from_ = at;
    } else {
        const KitLying k = kits_lying_[static_cast<size_t>(-1 - at)];
        if (k.shown) scene[k.item].world = translate(0, -10000, 0);
        kit = k.kit, worn_from_ = k.from;
        kits_lying_.erase(kits_lying_.begin() + (-1 - at));
    }
    float p[3];
    phys.character_position(player, p);
    if (!phys.character_on_ground(player)) p[1] = std::min(p[1], std::max(ground(p[0], p[2]), p[1] - 1000));
    lay_kit(old, old_from, p, cam.yaw);
    picked_kit_ = kit, picked_at_ = now;
    dress();
    std::printf("picked up %s, left %s\n", kit.c_str(), old.c_str());
    return true;
}

// A kit's ActiveKitPart, as the Mac client's ActiveKitPart::update and BFSoldier::handlePlayerInput run it, once per
// tick of 1/30 s. While the trigger (the jump key, c_PIAction) is held and the part's timer has run out, and 5 m
// overhead are clear, it pushes with its active acceleration, gains ActiveHeatIncrement / 30 of heat and sets the
// timer to 1 / burstFrequency; on other ticks it is passive: PassiveHeatIncrement / 30, and its passive acceleration if
// the last push found room. Heat falls by CoolingFactor / 30 a tick and the timer by 0.0333; at heat 1 or more, or
// climbing, crouching, swimming or lying (its negative mask), it does nothing. An acceleration counts only above
// 1 m/s2. For the rocket pack (72 up, 30 a second, 2.25 heat) that is a push every other tick and about a second of
// flight from cold. Its flame (the part's effects other than DefaultEffectTemplate) burns from a push until
// ActiveEffectPersistance after it, then the default effect returns; its sound script gets event 0 at a push, 1 back
// at idle, and is stopped when too hot. shortcut: the acceleration is taken as the world's (the original turns it
// with the soldier; the pack's is straight up); a part with an on/off key (setActivater) is not done (the pack has
// none). Bots do not wear it: the original's have no code for kits on the ground or kit parts either.
void Game::pack_step(bool trigger, float dt) {
    const std::string* kn = player >= 0 ? kit_name(team, opt.kit) : nullptr;
    if (const std::string name = kn ? *kn : ""; name != pack_of_) {
        pack_of_ = name, pack_ = {}, pack_state_ = 3, pack_heat_ = 0, pack_timer_ = -1, pack_room_ = false, pack_flame_ = false, pack_since_ = 0;
        if (const ConObject* kit = object_template(name))
            for (auto& [m, a] : kit->props) {
                const ConObject* part = m == "addtemplate" && !a.empty() ? object_template(a[0]) : nullptr;
                if (!part || lower(part->type) != "activekitpart") continue;
                pack_.found = true, pack_.part = lower(part->name);
                std::vector<std::string> fx;
                for (auto& [k, v] : part->props) {
                    if (v.empty()) continue;
                    const float x = static_cast<float>(std::atof(v[0].c_str()));
                    const std::string s = lower(v[0]);
                    if (k == "setactiveacceleration") parse_vec3(v[0], pack_.active);
                    else if (k == "setpassiveacceleration") parse_vec3(v[0], pack_.passive);
                    else if (k == "burstfrequency" && x > 0) pack_.burst = 1.0f / x;
                    else if (k == "activeheatincrement") pack_.heat_active = x / 30.0f;
                    else if (k == "passiveheatincrement") pack_.heat_passive = x / 30.0f;
                    else if (k == "coolingfactor") pack_.cooling = x / 30.0f;
                    else if (k == "activeeffectpersistance" || k == "activeeffectpersistanceperframe") pack_.persist = x * 30.0f;
                    else if (k == "overrideairmovementinhibitations") pack_.no_fall = x != 0;
                    else if (k == "damping") pack_.damping = x;
                    else if (k == "defaulteffecttemplate") pack_.fx_idle = v[0];
                    else if (k == "addtonegativemask") {
                        pack_.no_climb |= s == "climbing", pack_.no_crouch |= s == "crouching";
                        pack_.no_swim |= s == "swiming" || s == "swimming", pack_.no_lie |= s == "lying";
                    } else if (k == "addtemplate") fx.push_back(v[0]);
                }
                for (const std::string& f : fx)
                    if (lower(f) != lower(pack_.fx_idle) && pack_.fx.empty()) pack_.fx = f;
            }
    }
    if (!pack_.found || !alive() || cur >= 0) return void(pack_tick_ = 0);
    pack_tick_ = std::min(pack_tick_ + dt, 0.2f);
    for (; pack_tick_ >= 1.0f / 30; pack_tick_ -= 1.0f / 30) {
        const bool barred = (pack_.no_climb && phys.character_ladder(player) != 0) || (pack_.no_crouch && posture == 1) ||
                            (pack_.no_lie && posture == 2) || (pack_.no_swim && phys.character_swimming(player));
        if (barred || pack_heat_ >= 1) pack_state_ = 3;
        else {
            pack_state_ = 1;
            if (trigger && pack_timer_ <= 0) {
                float p[3];
                phys.character_position(player, p);
                const float a[3] = {p[0], p[1] + 0.1f, p[2]}, b[3] = {p[0], p[1] + 5, p[2]};
                pack_room_ = phys.line_of_sight(a, b, player, -1, -1);
                if (pack_room_) pack_state_ = 0, pack_heat_ += pack_.heat_active, pack_timer_ = pack_.burst, pack_flame_ = true, pack_since_ = 0;
            }
            if (pack_state_ == 1) {
                pack_heat_ += pack_.heat_passive;
                if (pack_since_ <= pack_.persist) pack_since_ += 1;
                else pack_flame_ = false;
            }
        }
        pack_heat_ = std::max(0.0f, pack_heat_ - pack_.cooling), pack_timer_ -= 0.0333f;
        const float* acc = pack_state_ == 0 ? pack_.active : pack_state_ == 1 && pack_room_ ? pack_.passive : nullptr;
        if (acc && acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2] > 1) phys.character_push(player, acc[0] / 30, acc[1] / 30, acc[2] / 30);
    }
}

// The pack's two effects, on the soldier's back. shortcut: placed 1.25 m up and 0.2 m behind the feet, not on the
// skeleton's backpack bone.
// Outside the combat area, as the original's server (world_rules_spec.md 2): the terrain's rectangle, less any ground
// painted with material 7 ("Reserved (Outside map)"). After 10 s the soldier, or the vehicle the player is in, loses
// 5 points a second; back inside the count starts anew. The code's defaults: no script of the game sets either number
// or another area. shortcut: the player only; bots do not leave the area, and what the original does with them is unknown.
void Game::outside_step(float dt) {
    if (!alive()) {
        outside_ = 0;
        return;
    }
    float p[3];
    if (cur >= 0) {
        const Mat4 m = phys.transform(vehicles[static_cast<size_t>(cur)].id);
        p[0] = m.m[12], p[1] = m.m[13], p[2] = m.m[14];
    } else phys.character_position(player, p);
    if (!(p[0] < 0 || p[2] < 0 || p[0] > info.world_size || p[2] > info.world_size || ground_material(p[0], p[2]) == 7)) {
        outside_ = 0;
        return;
    }
    const float allowed = 10, per_second = 5;
    if (outside_ + dt <= allowed) {
        outside_ += dt;
        return;
    }
    outside_ = allowed;
    if (cur >= 0) {
        Veh& v = vehicles[static_cast<size_t>(cur)];
        v.hp -= per_second * dt;
        if (v.hp <= 0 && !v.wrecked) wreck(v);
    } else {
        player_hp -= per_second * dt;
        if (player_hp <= 0) by_ = -2, player_dies();
    }
}

bool Game::sub_info(float& depth, float& wanted, float& deepest, float& periscope, float& oxygen) {
    if (cur < 0 || !alive()) return false;
    const Veh& v = vehicles[static_cast<size_t>(cur)];
    const VehicleDef* d = def_for(v.name);
    if (!d || d->sub_data[5] <= 0) return false;
    depth = std::max(0.0f, info.water_level - phys.transform(v.id).m[13]), wanted = phys.dive(v.id), deepest = d->sub_data[5], periscope = d->sub_data[4], oxygen = v.oxygen;
    return true;
}

void Game::pack_show() {
    const bool worn = pack_.found && alive() && cur < 0 && drawn_;
    const bool want[2] = {worn && pack_flame_, worn && !pack_flame_};
    const std::string* name[2] = {&pack_.fx, &pack_.fx_idle};
    Mat4 at = Mat4::identity();
    if (worn) {
        float p[3];
        phys.character_position(player, p);
        at = translate(p[0], p[1] + 1.25f, p[2]) * rotation_ypr(cam.yaw * 57.29578f, 0, 0) * translate(0, 0, -0.2f);
    }
    for (int i = 0; i < 2; ++i) {
        if (!want[i] || name[i]->empty()) {
            if (pack_fx_[i] >= 0) effects.stop(pack_fx_[i]), pack_fx_[i] = -1;
            continue;
        }
        if (pack_fx_[i] < 0 || !effects.alive(pack_fx_[i])) pack_fx_[i] = effects.spawn(*name[i], at);
        else effects.move(pack_fx_[i], at);
    }
}

std::vector<std::string> Game::kit_weapons(int tm, int kt) const {
    std::vector<std::string> w;
    const std::string* k = kit_name(tm, kt);
    if (const ConObject* t = k ? object_template(*k) : nullptr)
        for (auto& [m, a] : t->props)
            if (m == "addtemplate" && !a.empty() && !weapon_def(con, a[0]).name.empty()) w.push_back(a[0]);
    return w;
}

std::string Game::primary(int tm, int kt) const {  // the kit's first weapon with a projectile
    for (const std::string& w : kit_weapons(tm, kt))
        if (!weapon_def(con, w).heals) return w;
    return "";
}

// Out of rounds altogether; a weapon with unlimited rounds never is.
static bool out_of_rounds(const Ammo& a) { return !a.unlimited && a.rounds + a.spare <= 0; }

void Game::select(size_t i) {
    if (i >= loadout.size() || i == slot) return;
    if (loadout[i].first.no_select_empty && out_of_rounds(loadout[i].second)) return;  // cantSelectWhenNoAmmo: HandFireArms::enable refuses
    loadout[slot].second = hand_ammo;
    hand_ammo.reload_until = -1;  // switching away cancels a reload (shortcut: no switch time)
    slot = i, hand = loadout[i].first, hand_ammo = loadout[i].second, hand_next = now + 0.3f;
}

// changeWeaponWhenNoAmmo (BFSoldier::handlePlayerInput, selectBestLoadedWeapon): the kit's weapons in the kit's own
// order, the first that has rounds; with none, the kit's first. Left out: its other conditions (an animation state
// flag, a flag of the weapon in hand) and its special case that takes item 11.
void Game::best_loaded() {
    for (size_t i = 0; i < loadout.size(); ++i)
        if (i != slot && !out_of_rounds(loadout[i].second)) return select(i);
    select(0);
}

void Game::refill_loadout() {
    for (auto& [w, a] : loadout) a = Ammo::full(w);
    if (slot < loadout.size()) hand_ammo = loadout[slot].second;
}

// ---- the spawn screen and the scoreboard

void Game::dress() {
    const auto body = bodies_.find(team);
    if (body == bodies_.end()) return;
    for (size_t i = 0; i < sol_parts; ++i) scene[sol_first + i].world = translate(0, -10000, 0);
    for (size_t i = 0; i < fp_parts; ++i) scene[fp_first + i].world = translate(0, -10000, 0);
    const Body& b = body->second;
    sol_first = b.first, sol_parts = b.parts, fp_first = b.fp_first, fp_parts = b.fp_parts;
    soldier_tmpl = team_skins[team], score_.team = team;
    loadout.clear(), loadout_items.clear();
    for (const std::string& w : kit_weapons(team, opt.kit)) {
        const WeaponDef d = weapon_def(con, w);
        loadout.push_back({d, Ammo::full(d)});
        const auto items = held_items_.find(lower(d.name));
        loadout_items.push_back(items == held_items_.end() ? std::pair<size_t, size_t>{0, 0} : items->second);
    }
    slot = 0;
    if (!loadout.empty()) hand = loadout[0].first, hand_ammo = loadout[0].second, weapon_name = hand.name;
    hand_dev = {}, zoom_fov = 1, scope.clear();
}

void Game::deploy(int tm, int kit, int group) {
    if (alive() || player < 0) return;
    if (opt.net && on_deploy) on_deploy(tm, kit, group);
    spawn_group_ = group, deploy_ = true;
    if (lived_ && respawn_at <= now) respawn_at = std::ceil(now / 20) * 20;  // that wave has gone: the next
    if ((tm == 1 || tm == 2) && bodies_.count(tm)) team = tm;
    opt.kit = std::clamp(kit, 0, 4), picked_kit_.clear(), worn_from_ = -1;
    dress();
}

void Game::suicide() {
    if (!alive() || opt.net) return;  // a server's battle: only the server kills (the request to it is not sent yet)
    if (cur >= 0) get_in_out();
    by_ = -2, player_hp = 0;
    player_dies();
}

float Game::spawn_wait() const {
    if (!lived_) return 0;
    return std::max(0.0f, (respawn_at > now ? respawn_at : std::ceil(now / 20) * 20) - now);
}

std::vector<Game::SpawnChoice> Game::spawn_choices(int tm) const {
    std::map<int, std::pair<SpawnChoice, int>> groups;
    for (const SpawnPt& sp : spawn_points) {
        if (spawn_team(sp, 1) != tm) continue;
        auto& [c, n] = groups[spawn_key(sp)];
        c.group = spawn_key(sp), c.x += sp.pos[0], c.z += sp.pos[2], ++n;
    }
    std::vector<SpawnChoice> out;
    for (auto& [g, e] : groups) {
        SpawnChoice c = e.first;
        c.x /= static_cast<float>(e.second), c.z /= static_cast<float>(e.second);
        for (const ConquestFlag& f : game.flags)
            if (f.group == g) c.x = f.pos[0], c.z = f.pos[2], c.name = f.name;
        out.push_back(c);
    }
    return out;
}

int Game::kit_count(int tm, int kt) const {
    int n = alive() && team == tm && opt.kit == kt;
    for (const Bot& b : bots) n += !b.dead && b.team == tm && b.kit == kt;
    return n;
}

std::vector<std::vector<std::string>> Game::kit_settings(int tm, int kt, const std::string& method) const {
    std::vector<std::vector<std::string>> out;
    const std::string* k = kit_name(tm, kt);
    if (const ConObject* t = k ? object_template(*k) : nullptr)
        for (const auto& [m, a] : t->props)
            if (m == method) {
                out.push_back({a.begin(), a.end()});
                for (std::string& s : out.back()) s.erase(std::remove(s.begin(), s.end(), '"'), s.end());
            }
    return out;
}

static int item_index(const ConObject* t) {
    if (t)
        for (const auto& [m, a] : t->props)
            if (m == "itemindex" && !a.empty()) return std::atoi(a[0].c_str());
    return 0;
}

int Game::next_weapon(int by) const {
    if (loadout.empty()) return 0;
    std::vector<std::pair<int, int>> order;  // itemIndex, slot
    for (size_t i = 0; i < loadout.size(); ++i) order.push_back({item_index(object_template(loadout[i].first.name)), static_cast<int>(i)});
    std::sort(order.begin(), order.end());
    const int n = static_cast<int>(order.size());
    for (int i = 0; i < n; ++i)
        if (order[static_cast<size_t>(i)].second == static_cast<int>(slot)) {
            // ours: one that cannot be taken in hand (cantSelectWhenNoAmmo) is passed over
            for (int k = 1; k <= n; ++k) {
                const int to = order[static_cast<size_t>(((i + by * k) % n + n) % n)].second;
                const auto& [w, a] = loadout[static_cast<size_t>(to)];
                if (!(w.no_select_empty && out_of_rounds(a))) return to;
            }
            return static_cast<int>(slot);
        }
    return 0;
}

int Game::weapon_at(int place) const {
    for (size_t i = 0; i < loadout.size(); ++i)
        if (place >= 0 && weapon_place(loadout[i].first.name) == place) return static_cast<int>(i);
    return -1;
}

int Game::weapon_place(const std::string& name) const {  // the icons stand in itemIndex order: knife, pistol, primary...
    const int mine = item_index(object_template(name));
    if (mine <= 0) return -1;
    std::set<int> all;
    for (const auto& a : kit_settings(team, opt.kit, "addtemplate"))
        if (const int i = a.empty() ? 0 : item_index(object_template(a[0])); i > 0) all.insert(i);
    const auto at = all.find(mine);
    return at == all.end() ? -1 : static_cast<int>(std::distance(all.begin(), at));
}

int Game::points(const char* what, int normal) const {
    const auto s = con.settings.find("scoremanager");
    if (s != con.settings.end())
        for (const auto& [m, a] : s->second)
            if (m == what && !a.empty()) normal = std::atoi(a[0].c_str());
    return normal;
}

std::vector<Game::Score> Game::scores(int tm) const {
    std::vector<Score> out;
    if (opt.net) {  // the server's players and their counts, not the stand-ins'
        for (const Score& s : net_scores_)
            if (s.team == tm) out.push_back(s);
        std::stable_sort(out.begin(), out.end(), [](const Score& a, const Score& b) { return a.points != b.points ? a.points > b.points : a.kills > b.kills; });
        return out;
    }
    for (const Bot& b : bots)
        if (b.team == tm) out.push_back(b.score);
    if (player >= 0 && team == tm) out.push_back(score_), out.back().name = player_name;
    std::stable_sort(out.begin(), out.end(), [](const Score& a, const Score& b) { return a.points != b.points ? a.points > b.points : a.kills > b.kills; });
    return out;
}

void Game::name_soldiers(const std::string& level) {
    std::vector<std::string> first[3], last[3];
    for (const char* script : {"skirmish.con", "bots.con"}) {
        const std::string path = "bf1942/levels/" + lower(level) + "/singleplayer/" + script;
        if (!vfs.has(path) || !first[1].empty() || !first[2].empty()) continue;
        const std::vector<uint8_t> d = vfs.read(path);
        std::istringstream lines(std::string(d.begin(), d.end()));
        for (std::string line; std::getline(lines, line);) {
            std::istringstream words_in(line);
            std::string run, file;
            words_in >> run >> file;
            file = lower(file);
            if (lower(run) != "run" || file.find("names") == std::string::npos) continue;
            if (file.size() < 4 || file.substr(file.size() - 4) != ".con") file += ".con";
            if (!vfs.has(file)) continue;
            const std::vector<uint8_t> n = vfs.read(file);
            std::istringstream names(std::string(n.begin(), n.end()));
            for (std::string l; std::getline(names, l);) {
                std::istringstream in(l);
                std::string m, name;
                int tm = 0;
                if (!(in >> m >> tm >> name) || tm < 1 || tm > 2) continue;
                m = lower(m);
                if (m == "game.addfirstnameonteam") first[tm].push_back(name);
                else if (m == "game.addsecondnameonteam") last[tm].push_back(name);
            }
        }
    }
    std::set<std::string> used;
    for (Bot& b : bots) {
        const size_t t = static_cast<size_t>(std::clamp(b.team, 1, 2));
        b.score.team = b.team, b.score.name = b.tmpl;
        for (int tries = 0; tries < 20 && !first[t].empty() && !last[t].empty(); ++tries) {
            b.score.name = first[t][std::uniform_int_distribution<size_t>(0, first[t].size() - 1)(rng)] + " " + last[t][std::uniform_int_distribution<size_t>(0, last[t].size() - 1)(rng)];
            if (used.insert(b.score.name).second) break;
        }
    }
}

void Game::killed(int victim, int victim_team) {
    Score *v = score_of(victim), *k = by_ == victim ? nullptr : score_of(by_);
    if (v) ++v->deaths, v->points += points("death", 0);
    auto name = [&](int who, const Score* s) { return who == -1 ? player_name : s && !s->name.empty() ? s->name : std::string("Soldier"); };
    // The lines are the original's (GameServer::handleScore): "<killer> [<with>] <victim>", <with> the lexicon's text
    // for the template the kill was made with (K98: "K 98") or DEFAULT_KILL_TEXT ("killed"); "<killer> " + TEAM_KILL
    // for one of his own side; "<victim> " + DEATH with no killer. The victim, if the player, gets the line as the
    // local kill message too. unverified: the brackets (the program's literals between the parts are unread; from
    // memory of the game), and that a crew's kill names its vehicle.
    auto with = [&]() {
        if (with_.empty()) return word("DEFAULT_KILL_TEXT");
        for (const auto& [key, text] : words)
            if (key.size() == with_.size() && lower(key) == with_) return text;
        return with_;
    };
    std::string line;
    if (!k) line = name(victim, v) + " " + word("DEATH");
    else {
        const bool own = k->team == victim_team;
        if (own) k->points += points("tk", -2);
        else ++k->kills, k->points += points("kill", 1);
        line = name(by_, k) + (own ? " " + word("TEAM_KILL") : " [" + with() + "] " + name(victim, v));
    }
    if (victim == -1) local_kill = line;
    note(std::move(line));
}

void Game::move_spawns() {
    for (SpawnPt& sp : spawn_points) {
        if (sp.veh < 0) continue;
        Mat4 m = phys.transform(vehicles[static_cast<size_t>(sp.veh)].id);
        for (int i = 0; i < 3; ++i) sp.pos[i] = m.m[i] * sp.local[0] + m.m[4 + i] * sp.local[1] + m.m[8 + i] * sp.local[2] + m.m[12 + i];
        sp.yaw = std::atan2(m.m[8], m.m[10]) * 57.29578f;
    }
}

int Game::spawn_team(const SpawnPt& sp, int who) const {
    if (auto o = group_only_.find(sp.group); o != group_only_.end() && o->second != who) return 0;  // onlyForHuman / onlyForAI
    if (sp.veh >= 0) {
        const Veh& v = vehicles[static_cast<size_t>(sp.veh)];
        // disableSpawnPointsOnEnter (the submarines): no spawning on it while it is manned
        if (v.spawn_off && !v.seats.empty() && v.seats[0].who != -2) return 0;
        return v.wrecked ? 0 : sp.team;
    }
    for (auto& f : game.flags)
        if (f.group == sp.group) return f.team;
    auto g = group_team_.find(sp.group);  // shortcut: a flag's owner wins over groupTeam (precedence unverified)
    return g != group_team_.end() ? g->second : 0;
}

// E: get into the vehicle whose EntryPoint (setEntryRadius, placed on the hull and on seats) is nearest within its
// radius, at that entry's seat when free (shortcut: else the driver's or the first free one; the original's choice
// then is unverified; entries on turrets stay where the turret rests). A vehicle with none: 4 m from its hull box.
// Again: out at its setSoldierExitLocation.
const char* Game::control_map() const {  // the gunners' seats of aircraft are VCLand
    if (cur < 0) return "defaultplayerinputcontrolmap";
    return vehicles[static_cast<size_t>(cur)].plane && seat == 0 ? "airplayerinputcontrolmap" : "landseaplayerinputcontrolmap";
}

// Behind the vehicle, distance from its length (Fletcher ~110 m). With a gun: looking where it points, so the middle of
// the screen is what it hits 250 m away; without one: along the hull, a little late, and round it with the look input
// (turrets and aircraft turn with that input themselves). shortcut: the original sits at the seat's own Camera object.
void Game::chase() {
    const Veh& v = vehicles[static_cast<size_t>(cur)];
    const Seat& st = v.seats[static_cast<size_t>(seat)];
    const Mat4 t = phys.transform(v.id);
    const bool pilot = v.plane && seat == 0;
    const bool gun = !st.weapon.name.empty() && st.has_muzzle && !v.wrecked;
    const float* d = gun ? &st.muzzle.m[8] : &t.m[8];
    const float l = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])), dir[3] = {d[0] / l, d[1] / l, d[2] / l};
    const float dt = chase_at_ < 0 || now < chase_at_ ? 1.0f : now - chase_at_;
    chase_at_ = now;
    float yaw = std::atan2(dir[0], dir[2]);
    if (!gun || pilot) {
        auto near = [&](float& x, float to, float rate) { x += (to - x) * (1 - std::exp(-rate * dt)); };
        near(chase_look_[0], look_[0] * 2.6f, 5), near(chase_look_[1], look_[1] * 0.6f, 5);
        chase_yaw_ = dt >= 1 ? yaw : yaw - std::remainder(yaw - chase_yaw_, 6.2831853f) * std::exp(-(pilot ? 9.0f : 6.0f) * dt);
        yaw = chase_yaw_ + chase_look_[0];
    } else chase_look_[0] = chase_look_[1] = 0, chase_yaw_ = yaw;
    const float back = pilot ? 16.0f : std::max(9.0f, v.len * 1.2f), up = pilot ? 4.5f : std::max(3.5f, back * 0.35f);
    const float sink = pilot ? dir[1] * back * 0.8f : 0.0f;  // diving: from higher up
    cam.x = t.m[12] - std::sin(yaw) * back, cam.z = t.m[14] - std::cos(yaw) * back;
    cam.y = std::max(t.m[13] + up - sink, ground(cam.x, cam.z) + 0.7f);
    cam.yaw = yaw, cam.pitch = -0.2f - chase_look_[1];
    if (gun || pilot) {
        const float far = pilot ? 400.0f : 250.0f;
        const float ax = t.m[12] + dir[0] * far - cam.x, ay = t.m[13] + (gun ? st.muzzle.m[13] - t.m[13] : 0) + dir[1] * far - cam.y, az = t.m[14] + dir[2] * far - cam.z;
        if (!pilot) cam.yaw = std::atan2(ax, az);
        cam.pitch = std::clamp(std::atan2(ay, std::hypot(ax, az)) - chase_look_[1], -1.4f, 1.4f);
    }
}

bool Game::crowd(float at[2]) const {
    int most = 0;
    for (const Bot& b : bots) {
        if (b.dead) continue;
        int n[2] = {0, 0};
        float sum[2] = {0, 0};
        for (const Bot& o : bots)
            if (!o.dead && std::hypot(o.pos[0] - b.pos[0], o.pos[2] - b.pos[2]) < 35) ++n[o.team == b.team], sum[0] += o.pos[0], sum[1] += o.pos[2];
        if (const int score = std::min(n[0], n[1]) * 4 + n[0] + n[1]; n[0] && score > most) most = score, at[0] = sum[0] / static_cast<float>(n[0] + n[1]), at[1] = sum[1] / static_cast<float>(n[0] + n[1]);
    }
    return most > 0;
}

bool Game::enemy_in_sight(float at[3], bool hidden_too) const {
    float p[3], best = hidden_too ? 1e9f : 120;
    if (!position_of(-1, p)) return false;
    p[1] += 1.6f;
    bool found = false;
    for (const Bot& b : bots) {
        const float d = std::hypot(b.pos[0] - p[0], b.pos[2] - p[2]);
        const float chest[3] = {b.pos[0], b.pos[1] + 1.1f, b.pos[2]};
        if (b.dead || b.spare || b.team == team || d >= best || (!hidden_too && !phys.line_of_sight(p, chest, player, b.ch, -1))) continue;
        best = d, found = true, std::copy_n(chest, 3, at);
    }
    return found;
}

bool Game::beside(const std::string& name) {
    float p[3], best = 1e9f;
    if (!position_of(-1, p) || cur >= 0) return false;
    int found = -1;
    for (size_t i = 0; i < vehicles.size(); ++i) {
        const Veh& v = vehicles[i];
        if (v.wrecked || v.team || lower(v.name).find(lower(name)) == std::string::npos) continue;
        const Mat4 t = phys.transform(v.id);
        const float d = std::hypot(t.m[12] - p[0], t.m[14] - p[2]);
        if (d < best) best = d, found = static_cast<int>(i);
    }
    if (found < 0) return false;
    const Mat4 t = phys.transform(vehicles[static_cast<size_t>(found)].id);
    const float x = t.m[12] + t.m[0] * 2.5f, z = t.m[14] + t.m[2] * 2.5f;  // inside every entry radius of its kind (2.3 m+ from the hull points)
    phys.place_character(player, x, std::max(ground(x, z), t.m[13]) + 0.5f, z);
    return true;
}

bool Game::riding(float at[3], float& speed, float& heading) const {
    if (cur < 0) return false;
    const int id = vehicles[static_cast<size_t>(cur)].id;
    const Mat4 t = phys.transform(id);
    std::copy_n(t.m + 12, 3, at), speed = phys.speed(id), heading = std::atan2(t.m[8], t.m[10]) * 57.29578f;
    return true;
}

int Game::stayed_at_spawn(int t) const {
    int n = 0;
    held_there_ = 0;
    for (const Bot& b : bots)
        if (b.team == t && !b.dead && now - b.born_at >= 40 && std::hypot(b.pos[0] - b.born[0], b.pos[2] - b.born[2]) <= 12) {
            // Only one that wants to be elsewhere: crews and guards ordered to the place they came in at hold it, and
            // where a map has nothing for them (Coral Sea) they wait. Those were counted as stuck until 2026-12-24.
            if (b.veh >= 0 || !b.moving) {
                ++held_there_;
                continue;
            }
            ++n;
            const int ar = sai_on ? sai.order(static_cast<int>(&b - bots.data())) : -1;
            const Sai::Area* a = ar >= 0 ? &sai.areas[static_cast<size_t>(ar)] : nullptr;
            std::printf("  stayed: bot %d kit %d at %.0f %.0f, %.0f s; vehicle %d; order area %d (centre %.0f %.0f, half %.0f x %.0f, cp %d), to %.0f %.0f (%.0f m), patrol %d, moving %d, target %d, path goal %d\n",
                        static_cast<int>(&b - bots.data()), b.kit, static_cast<double>(b.pos[0]), static_cast<double>(b.pos[2]), static_cast<double>(now - b.born_at), b.veh, ar,
                        a ? static_cast<double>(a->centre[0]) : 0.0, a ? static_cast<double>(a->centre[1]) : 0.0, a ? static_cast<double>(a->half[0]) : 0.0, a ? static_cast<double>(a->half[1]) : 0.0, a ? a->cp : -9,
                        static_cast<double>(b.order_at[0]), static_cast<double>(b.order_at[1]), static_cast<double>(std::hypot(b.order_at[0] - b.pos[0], b.order_at[1] - b.pos[2])),
                        b.patrol, b.moving, b.target, b.path_goal);
        }
    return n;
}

int Game::in_reach(int* seat_out) const {  // the vehicle Enter would board now, -1 none
    if (player < 0 || player_dead || cur >= 0) return -1;
    float p[3], best = 1e9f;
    phys.character_position(player, p);
    int found = -1, found_seat = -1;
    for (size_t i = 0; i < vehicles.size(); ++i) {
        const Veh& v = vehicles[i];
        if (v.wrecked || (v.team && v.team != team)) continue;
        if (std::none_of(v.seats.begin(), v.seats.end(), [](const Seat& s) { return s.who == -2; })) continue;
        if (v.entries.empty()) {  // no entry points: 4 m from the hull's box
            if (const float d = phys.distance(v.id, p); d < 4 && d < best) found = static_cast<int>(i), best = d, found_seat = -1;
            continue;
        }
        const Mat4 t = phys.transform(v.id);
        for (const Veh::Entry& e : v.entries) {
            float d2 = 0;
            for (int k = 0; k < 3; ++k) {
                float w = t.m[k] * e.pos[0] + t.m[4 + k] * e.pos[1] + t.m[8 + k] * e.pos[2] + t.m[12 + k] - p[k];
                // From the soldier's nearest point, feet to head: an MG nest's entry is at gun height, 1.1 m round, which
                // the feet of one standing at the gun never come within. shortcut: the original's point is unread.
                if (k == 1) w -= std::clamp(w, 0.0f, 1.8f);
                d2 += w * w;
            }
            const float d = std::sqrt(d2);
            // An entry point whose seat is taken is passed over (the original's BFfindEntryPoint): the nearest free one wins,
            // and there is no search for "some other free seat" of the vehicle.
            if (e.seat >= 0 && static_cast<size_t>(e.seat) < v.seats.size() && v.seats[static_cast<size_t>(e.seat)].who != -2) continue;
            if (d < e.radius && d < best) found = static_cast<int>(i), best = d, found_seat = e.seat;
        }
    }
    if (seat_out) *seat_out = found_seat;
    return found;
}

void Game::get_in_out() {
    if (player < 0) return;
    if (cur >= 0 && vehicles[static_cast<size_t>(cur)].launcher >= 0) {  // out of a guided rocket: it is destroyed (destroyOnExit)
        if (now >= exit_locked_) end_rocket(false);
        return;
    }
    if (cur >= 0) {
        Veh& v = vehicles[static_cast<size_t>(cur)];
        Mat4 t = phys.transform(v.id);
        const float* x = v.seats[static_cast<size_t>(seat)].exit;
        float e[3];
        for (int i = 0; i < 3; ++i) e[i] = t.m[i] * x[0] + t.m[4 + i] * x[1] + t.m[8 + i] * x[2] + t.m[12 + i];
        if (seat == 0) phys.drive(v.id, 0, 0);
        if (seat == 0 && !v.wrecked && troop_boat(v)) ashore(v, game_time());
        phys.look(v.id, 0, 0, seat);
        v.seats[static_cast<size_t>(seat)].who = -2;
        bool empty = true;
        for (const Seat& s : v.seats) empty = empty && s.who == -2;
        if (empty) v.team = 0;
        phys.place_character(player, e[0], e[1] + 0.5f, e[2]);
        phys.set_character_active(player, true);
        std::printf("out of %s at %.1f %.1f %.1f\n", v.name.c_str(), e[0], e[1], e[2]);
        cur = -1;
        return;
    }
    int at_entry = -1;
    cur = in_reach(&at_entry);
    if (cur < 0) return;
    // The entry point's seat (in_reach passes over entries whose seat is taken). A vehicle without entry points, or an
    // entry whose seat could not be resolved: the first free one (ours).
    Veh& v = vehicles[static_cast<size_t>(cur)];
    seat = at_entry >= 0 && static_cast<size_t>(at_entry) < v.seats.size() && v.seats[static_cast<size_t>(at_entry)].who == -2 ? at_entry : -1;
    for (size_t i = 0; i < v.seats.size() && seat < 0 && at_entry < 0; ++i)
        if (v.seats[i].who == -2) seat = static_cast<int>(i);
    if (seat < 0 || (v.team && v.team != team)) return void(cur = -1);  // full, or crewed by the other team
    v.seats[static_cast<size_t>(seat)].who = -1, v.team = team;
    phys.set_character_active(player, false);
    std::printf("in %s, seat %d of %zu (entry points %zu, this one's seat %d)\n", v.name.c_str(), seat + 1, v.seats.size(), v.entries.size(), at_entry + 1);
}

// F1..F8: move to another free seat of the same vehicle.
void Game::take_seat(int s) {
    if (cur < 0) return;
    Veh& v = vehicles[static_cast<size_t>(cur)];
    if (s < 0 || static_cast<size_t>(s) >= v.seats.size() || s == seat || v.seats[static_cast<size_t>(s)].who != -2) return;
    if (seat == 0) phys.drive(v.id, 0, 0);
    phys.look(v.id, 0, 0, seat);
    v.seats[static_cast<size_t>(seat)].who = -2, v.seats[static_cast<size_t>(s)].who = -1, seat = s;
    std::printf("seat %d of %zu\n", seat + 1, v.seats.size());
}

// On foot: run (5 m/s) or walk with shift (2.5 m/s) relative to the camera; shortcut: speeds guessed.
void Game::walk(float forward, float right, bool jump, bool slow) {
    move_f = forward, move_r = right;
    if (player < 0) return;
    // shortcut: crouching at half speed, crawling at a quarter (no soldier speeds in the templates)
    float l = std::sqrt(forward * forward + right * right),
          sp = (slow ? 2.5f : 5.0f) * (posture == 2 ? 0.25f : posture == 1 ? 0.5f : 1.0f) / std::max(l, 1.0f);
    jump = jump && posture == 0;
    float fx = std::sin(cam.yaw), fz = std::cos(cam.yaw);
    phys.walk(player, (fx * forward + fz * right) * sp, (fz * forward - fx * right) * sp, jump);
}

// Fire the controlled vehicle's weapon from its posed barrel, or the soldier's along the camera. t: game time.
Ammo Ammo::full(const WeaponDef& w) {
    Ammo a;
    a.unlimited = w.mag_size <= 0;
    a.rounds = w.mag_size, a.spare = std::max(0, w.mags - 1);
    return a;
}

bool Ammo::supply(float r, const WeaponDef& w) {
    if (unlimited || w.mag_size <= 0) return false;
    int most = std::max(0, w.mags - 1), had = spare;
    if (most == 0 && rounds < w.mag_size) {  // one magazine (most vehicle guns): it fills round by round
        refill += r;
        int n = static_cast<int>(refill);
        refill -= static_cast<float>(n), rounds = std::min(w.mag_size, rounds + n);
        return false;
    }
    if (spare >= most) {
        refill = 0;
        return false;
    }
    refill += r;
    while (refill >= static_cast<float>(w.mag_size) && spare < most) refill -= static_cast<float>(w.mag_size), ++spare;
    return spare > had;
}

bool Ammo::take(float t, float lasts) {
    if (unlimited) return true;
    if (reloading(t) || rounds <= 0) return false;
    --rounds, busy = t + lasts;
    return true;
}

void Ammo::reload(float t, const WeaponDef& w) {
    if (unlimited || reloading(t) || reload_until >= 0 || spare <= 0 || rounds >= w.mag_size || (w.empty_only && rounds > 0)) return;
    // after the shot under way (a rifle's bolt) and, with an ejectClipTime, the clip
    reload_until = std::max(t, busy + (rounds <= 0 ? w.eject : 0)) + w.reload;
}

void Ammo::tick(float t, const WeaponDef& w) {
    if (unlimited) return;
    if (reload_until >= 0 && t >= reload_until) {
        // shortcut: rounds left in the old magazine are lost, as with a clip; the original keeps them as the last magazine
        rounds = w.mag_size, --spare, reload_until = -1;
    }
    if (rounds <= 0) reload(t, w);  // autoReload is 0 on many weapons; reloading on empty spares a key press
}

float Deviation::update(const WeaponDef& w, int pose, bool forward, bool side, bool airborne, float ticks) {
    float m = w.dev_mod[std::clamp(pose, 0, 2)];
    // add (already x m) for this tick: past the max the value holds at it, else it grows by add x m less the decay
    // and stays within 0..max x m; with nothing added it decays to 0
    auto grow = [&](float& acc, float add, float max, float decay) {
        float cap = max * m, dec = decay / m * ticks;
        if (!(add > 0)) acc = std::max(0.0f, acc - dec);
        else if (acc >= cap) acc = std::max(acc - dec, cap);
        else acc = std::clamp(acc + add * m * ticks - dec, 0.0f, cap);
    };
    grow(speed, ((forward ? w.speed_dev[1] : 0.0f) + (side ? w.speed_dev[2] : 0.0f)) * m, w.speed_dev[0], w.speed_dev[3]);
    grow(turn, 0, w.turn_dev[0], w.turn_dev[3]);
    grow(misc, airborne ? w.misc_dev[1] * m : 0.0f, w.misc_dev[0], w.misc_dev[2]);
    fire = std::max(0.0f, fire - w.fire_dev[2] / m * ticks);
    return total = fire + w.min_dev + speed + turn + misc;
}

// FireArms::fireBarrel: the velocity gains the barrel's right and up axes x velocity / 100 x a uniform in
// [-dev, dev] each, so dev is in cm per metre (its 100: the Mac client's constant).
// A bot's aim, in cm per metre as the weapons': the original's WeaponFireArm::setBotSkill hands FireArms::setAIDeviation
// dev x ((1 - skill) / 4 + max(0, (1 - skill) x 10 s - on) / 10 s), and FireArms::updateDeviation ADDS that to the
// weapon's own deviation of the moment, which a bot's weapon keeps in full as a player's does. dev: the weapon's
// weaponTemplate.deviation (5, the sniper rifles 2); on: seconds at this target; own: the weapon's own deviation.
// (Until 2026-12-30 the own part was scaled by 1 - 0.75 skill: a misreading. That factor belongs to an extra the
// caller passes, 0 but against some targets (30 or 10 a single shot, 3 or 1 held fire: which targets is unread).)
static float bot_deviation(float skill, float dev, float on, float own, bool old = false) {
    constexpr float kCorrect = 10;
    const float bad = 1 - skill, rest = std::max(0.0f, bad * kCorrect - on) / kCorrect;
    return own * (old ? 1 - 0.75f * skill : 1.0f) + dev * (bad * 0.25f + rest);
}

void GameOptions::single_player(const SingleGame& g, int team, const Con& con) {
    int level = 16;  // battle_of_britain names none (guessed)
    if (auto s = con.settings.find("game"); s != con.settings.end())
        for (auto& [m, a] : s->second)
            if (m == "maxnrofplayers" && !a.empty()) level = std::max(2, std::atoi(a[0].c_str()));
    max_players = g.players(level);
    share[team == 1 ? 1 : 2] = g.own, share[team == 1 ? 2 : 1] = g.enemy;
    bot_skill = g.skill, death_tickets = g.death_tickets;
}

static void deviate(float vel[3], float dev, std::mt19937& rng) {
    if (!(dev > 0)) return;
    float s = std::sqrt(vel[0] * vel[0] + vel[2] * vel[2]), v = std::sqrt(s * s + vel[1] * vel[1]);
    if (!(v > 1e-6f)) return;
    float f[3] = {vel[0] / v, vel[1] / v, vel[2] / v};
    float r[3] = {s > 1e-6f ? vel[2] / s : 1.0f, 0, s > 1e-6f ? -vel[0] / s : 0.0f};  // horizontal, across the shot
    float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    std::uniform_real_distribution<float> du(-dev, dev);
    float a = du(rng) / 100 * v, b = du(rng) / 100 * v;
    for (int i = 0; i < 3; ++i) vel[i] += r[i] * a + u[i] * b;
}

// Soldiers inside a depot's radius get ammunition (spare magazines) and hit points.
// A destroyed vehicle comes back at its spawner after MinSpawnDelay + (MaxSpawnDelay - MinSpawnDelay) x (1 - players /
// maximum), the dedicated server's ObjectSpawner::calcSpawnDelay (fewer players, longer waits). shortcut: counted from
// its destruction. One left empty for TimeToLive seconds farther than Distance from where it came loses DamageWhenLost
// points a second, as in the original, until it burns out. Wrecks are cleared away after 10 s: the original's
// SimpleObject counts its template's time down from the destruction, 10 s unless set (which script line sets it is unread).
void Game::wreck(Veh& v) {
    v.wrecked = true, v.wrecked_at = now, ++wrecks;
    if (v.launcher >= 0 && cur == static_cast<int>(&v - vehicles.data())) end_rocket(true);
    plane_wrecks += v.plane;
    const Mat4 m = phys.transform(v.id);
    for (const Veh::ArmorFx& fx : v.armor_fx)
        if (fx.below == 0) {
            float at[3] = {m.m[12], m.m[13], m.m[14]};
            effect(fx.effect, at);
        }
    // Its blast, as the original's Armor::status: at the moment the hit points reach 0, when the template's
    // explosionDamage is over 0.001, from the object's place with explosionRadius, explosionDamage and
    // explosionMaterial (defaults 15 m, 10 points), owned by whoever hit it in the last 2 s. Dealt in apply_hits.
    Blast bl;
    std::copy_n(m.m + 12, 3, bl.pos);
    if (const ConObject* t = object_template(v.name))
        for (auto& [k, a] : t->props) {
            if (a.empty()) continue;
            const float x = static_cast<float>(std::atof(a[0].c_str()));
            if (k == "explosionradius") bl.radius = x;
            else if (k == "explosiondamage") bl.damage = x;
            else if (k == "explosionmaterial") bl.material = static_cast<int>(x);
            else if (k == "explosionforce") bl.force = x;
        }
    const bool owned = now - v.hit_at <= 2;
    bl.by = owned ? v.hit_by : -2, bl.tag = owned ? v.hit_tag : 0, bl.vehicle = v.id;
    if (bl.damage > 0.001f && bl.radius > 0) blasts_.push_back(bl);
    std::printf("%s destroyed\n", v.name.c_str());
}

void Game::respawn_vehicles() {
    float players = static_cast<float>(bots.size() + (player >= 0 ? 1 : 0)), share = 1 - std::min(1.0f, players / static_cast<float>(opt.max_players));
    for (size_t i = 0; i < vehicles.size(); ++i) {
        Veh& v = vehicles[i];
        if (v.wrecked && !v.gone && now - v.wrecked_at > 10) v.gone = true, v.posed = 0, phys.remove_vehicle(v.id);
        if (!v.wrecked && v.lost_time > 0 && v.lost_damage > 0) {
            if (static_cast<int>(i) == cur || std::any_of(v.seats.begin(), v.seats.end(), [](const Seat& s) { return s.who != -2; })) v.left_at = now;
            else if (now - v.left_at > v.lost_time && now - v.lost_hit >= 1) {
                const Mat4 m = phys.transform(v.id);
                if (std::hypot(m.m[12] - v.start.m[12], m.m[14] - v.start.m[14]) > v.lost_far) {
                    v.lost_hit = now, v.hp -= v.lost_damage;
                    if (v.hp <= 0) wreck(v);
                }
            }
        }
        if (!v.wrecked || v.respawn_max < 0 || now - v.wrecked_at < v.respawn_min + (v.respawn_max - v.respawn_min) * share) continue;
        const VehicleDef* d = def_for(v.name);
        phys.reset_vehicle(v.id, v.start);
        v.wrecked = v.gone = false, v.left_at = now, v.team = 0, v.throttle = 0, v.no_pilot_until = 0, v.hp = d ? d->hitpoints : v.hp, v.gear_down = true, v.gear_moving = 0;
        for (Seat& st : v.seats) st.who = -2, st.ammo = Ammo::full(st.weapon), st.alt_ammo = Ammo::full(st.alt);
        ++respawned_vehicles;
    }
}

void Game::supply(float step) {
    auto at = [&](const float p[3], int tm, Ammo& ammo, const WeaponDef& w, float& hp, float full, const std::string& tmpl, int source) {
        for (const Depot& d : depots) {
            float dx = p[0] - d.pos[0], dy = p[1] - d.pos[1], dz = p[2] - d.pos[2];
            if (!d.soldiers || (d.team && d.team != tm) || dx * dx + dy * dy + dz * dz > d.radius * d.radius) continue;
            auto r = d.ammo.find(w.ammo_type);
            if (r != d.ammo.end() && ammo.supply(r->second * step, w))  // a magazine more: SoldierRefillAmmo
                sounds.push_back({tmpl, {p[0], p[1] + 1, p[2]}, source, false, false, "soldierrefillammo.ssc", 0});
            hp = std::min(full, hp + d.health * step);
        }
    };
    if (player >= 0 && !player_dead && cur < 0) {
        float p[3];
        phys.character_position(player, p);
        at(p, team, hand_ammo, hand, player_hp, player_full(), soldier_tmpl, -1);
    }
    for (size_t i = 0; i < bots.size(); ++i)
        if (Bot& b = bots[i]; !b.dead) at(b.pos, b.team, b.ammo, b.weapon, b.hp, hitpoints(b.tmpl), b.tmpl, static_cast<int>(i));
    // Vehicles get rounds for their seats' weapons by ammoType (shortcut: setHealth / addVehicleType repairs not applied)
    for (Veh& v : vehicles) {
        if (v.wrecked) continue;
        Mat4 m = phys.transform(v.id);
        for (const Depot& d : depots) {
            float dx = m.m[12] - d.pos[0], dy = m.m[13] - d.pos[1], dz = m.m[14] - d.pos[2];
            if (!d.vehicles || (d.team && v.team && d.team != v.team) || dx * dx + dy * dy + dz * dz > d.radius * d.radius) continue;
            for (Seat& st : v.seats) {
                if (auto r = d.ammo.find(st.weapon.ammo_type); r != d.ammo.end()) st.ammo.supply(r->second * step, st.weapon);
                if (auto r = d.ammo.find(st.alt.ammo_type); !st.alt.name.empty() && r != d.ammo.end()) st.alt_ammo.supply(r->second * step, st.alt);
            }
        }
    }
}

int Game::nearest_depot(const float pos[3], int tm, const WeaponDef& w) const {
    int best = -1;
    float bd = 1e30f;
    for (size_t i = 0; i < depots.size(); ++i) {
        const Depot& d = depots[i];
        float dx = pos[0] - d.pos[0], dz = pos[2] - d.pos[2];
        if (!d.soldiers || (d.team && d.team != tm) || !d.ammo.count(w.ammo_type) || dx * dx + dz * dz >= bd) continue;
        bd = dx * dx + dz * dz, best = static_cast<int>(i);
    }
    return best;
}

// Mines go off when a vehicle comes within explodeNearEnemyDistance (any vehicle: friendly ones too); packs on detonate.
void Game::placed_charges(bool detonate) {
    for (size_t i = 0; i < placed.size();) {
        float p[3];
        if (!phys.shot_position(placed[i].shot, p)) {
            placed[i] = placed.back(), placed.pop_back();
            continue;
        }
        bool go = detonate && placed[i].near <= 0 && placed[i].owner < 0;
        if (placed[i].owner >= 0 && placed[i].near <= 0) {  // a bot's pack: once it is out of the blast, or after 20 s
            const Bot& o = bots[static_cast<size_t>(placed[i].owner)];
            float dx = o.pos[0] - p[0], dz = o.pos[2] - p[2], r = placed[i].radius + 1;
            go = !o.dead && (dx * dx + dz * dz > r * r || now - placed[i].at > 20);
        }
        for (const Veh& v : vehicles) {
            if (go || placed[i].near <= 0 || v.wrecked) continue;
            Mat4 m = phys.transform(v.id);
            float dx = m.m[12] - p[0], dy = m.m[13] - p[1], dz = m.m[14] - p[2];
            // shortcut: from the vehicle's centre
            float r = placed[i].near + v.len;  // len: the hull's half length
            go = dx * dx + dy * dy + dz * dz < r * r;
        }
        if (go) phys.explode(placed[i].shot);
        ++i;
    }
}

// The alternate trigger in a vehicle: the seat's bomb rack drops one, from its rack part (else under the hull).
// On foot: the hand weapon's child FireArms with setInputFire c_PIAltFire (the Secret Weapons knives: the main trigger
// throws, this one stabs). One per press (altFireOnce), not while the parent is inside its own fire period or a throw
// is pending, and the blow lands its fireDelay later (out/re/secret_weapons_spec.md, 3).
const WeaponDef* Game::hand_alt() {
    auto [it, fresh] = hand_alts_.try_emplace(hand.name);
    if (fresh)
        if (const ConObject* o = object_template(hand.name))
            for (auto& [k, a] : o->props)
                if (k == "addtemplate" && !a.empty())
                    if (WeaponDef w = weapon_def(con, a[0]); w.alt && !w.name.empty()) it->second = w;
    return it->second.name.empty() ? nullptr : &it->second;
}

void Game::fire_alt(float t) {
    if (cur < 0) {
        const bool held = t - alt_seen_ < 0.1f;
        alt_seen_ = t;
        const WeaponDef* w = player >= 0 && !hand.name.empty() ? hand_alt() : nullptr;
        if (!w || held || throw_.at >= 0 || t < hand_next || hand_ammo.reloading(t)) return;
        if (!hand_ammo.unlimited && hand_ammo.rounds + hand_ammo.spare <= 0) return;  // no knives left: the stab goes with them
        hand_next = t + std::max(w->interval, w->fire_delay), last_shot = t;
        throw_ = {*w, t + w->fire_delay, 1.0f};
        throw_.stab = true;
        float p[3];
        phys.character_position(player, p);
        sounds.push_back({w->name, {p[0], p[1] + eye_height(), p[2]}, -1});
        ++stabs_;
        return;
    }
    Veh& v = vehicles[static_cast<size_t>(cur)];
    Seat& st = v.seats[static_cast<size_t>(seat)];
    const bool shot = drop(v, st, t, team);
    // A guided rocket's own shot is its last (DestroyVehicleWhenNoAmmo)
    if (shot && v.launcher >= 0 && !st.alt_ammo.unlimited && st.alt_ammo.rounds + st.alt_ammo.spare <= 0 && !v.wrecked) v.hp = 0, wreck(v);
}

bool Game::drop(Veh& v, Seat& st, float t, int tm) {
    const WeaponDef& w = st.alt;
    if (v.wrecked || w.name.empty() || t < st.next_alt || !st.alt_ammo.take(t)) return false;
    st.next_alt = t + w.interval;
    Mat4 m = st.has_alt_muzzle ? st.alt_muzzle : phys.transform(v.id) * translate(0, -1.5f, 0);
    float d[3] = {m.m[8], m.m[9], m.m[10]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float pos[3] = {m.m[12], m.m[13], m.m[14]}, vel[3] = {};
    if (l > 1e-6f)
        for (int i = 0; i < 3; ++i) vel[i] = d[i] / l * w.velocity;
    deviate(vel, st.alt_dev.total, rng);
    st.alt_dev.shot(w);
    fire(w, pos, vel, v.id, -1, tm, st.who);
    sounds.push_back({w.name, {pos[0], pos[1], pos[2]}, 100000 + 16 * v.id + static_cast<int>(&st - v.seats.data())});
    return true;
}

void Game::fire(float t) {
    if (cur >= 0) {
        Veh& v = vehicles[static_cast<size_t>(cur)];
        Seat& st = v.seats[static_cast<size_t>(seat)];
        const WeaponDef& w = st.weapon;
        if (v.rocket >= 0 && guided(w)) {  // magazine of 1, magazines without end: ready again reloadtime later
            if (v.wrecked || t < st.next_fire || !vehicles[static_cast<size_t>(v.rocket)].wrecked) return;
            st.next_fire = t + std::max(w.reload, 1.0f);
            sounds.push_back({w.name, {st.muzzle.m[12], st.muzzle.m[13], st.muzzle.m[14]}, 100000 + 16 * v.id + seat});
            launch_rocket(v, st, t);
            return;
        }
        if (v.wrecked || w.name.empty() || t < st.next_fire || !st.ammo.take(t)) return;
        st.next_fire = t + w.interval;
        Mat4 m = st.has_muzzle ? st.muzzle : phys.transform(v.id);
        float d[3] = {m.m[8], m.m[9], m.m[10]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(l > 1e-6f)) return;
        float pos[3], vel[3];
        for (int i = 0; i < 3; ++i) d[i] /= l, pos[i] = m.m[12 + i] + d[i] * (st.has_muzzle ? 1.0f : v.len), vel[i] = d[i] * w.velocity;
        deviate(vel, st.dev.total, rng);
        st.dev.shot(w);
        ++tally.fired;
        fire(w, pos, vel, v.id, -1, team, -1);
        effect(w.muzzle, pos, d, false);
        sounds.push_back({w.name, {pos[0], pos[1], pos[2]}, 100000 + 16 * v.id + seat});
    } else if (player >= 0 && hand.heals) {
        heal(t);
    } else if (player >= 0 && hand.fire_delay > 0) {  // thrown or laid: it leaves the hand fireDelay later
        if (throw_.at >= 0 || t < hand_next || !hand_ammo.take(t, hand.interval)) return;
        hand_next = t + std::max(hand.interval, hand.fire_delay), last_shot = t;
        throw_ = {hand, t + hand.fire_delay, hand.charged ? heat_ : 1.0f}, heat_ = 0;
        float p[3];
        phys.character_position(player, p);
        sounds.push_back({hand.name, {p[0], p[1] + eye_height(), p[2]}, -1});
    } else if (player >= 0 && !hand.name.empty() && t >= hand_next && hand_ammo.take(t, hand.interval)) {
        hand_next = t + hand.interval;
        float p[3], d[3] = {std::sin(cam.yaw) * std::cos(cam.pitch), std::sin(cam.pitch), std::cos(cam.yaw) * std::cos(cam.pitch)}, pos[3], vel[3];
        phys.character_position(player, p);
        for (int i = 0; i < 3; ++i) pos[i] = p[i] + (i == 1 ? eye_height() : 0.0f) + d[i] * 0.6f, vel[i] = d[i] * hand.velocity;
        deviate(vel, hand_dev.total, rng);
        hand_dev.shot(hand);
        int id = fire(hand, pos, vel, -1, player, team, -1);
        last_shot = t;
        if (weapon_place() != 0) ++tally.fired;  // the knife does not count
        if (!first_person) effect(hand.muzzle, pos, d, false);  // shortcut: none in first person (the 1p gun is drawn apart)
        sounds.push_back({hand.name, {pos[0], pos[1], pos[2]}, -1});
    }
}

// A thrown weapon leaves the hand, where the player looks now. shortcut: from the eye, not from the hand itself.
void Game::release(float t) {
    const bool stab = throw_.stab;
    const auto [w, at, heat, stab_] = std::exchange(throw_, {});
    (void)stab_;
    if (player < 0 || cur >= 0 || player_dead) return;
    float p[3], d[3] = {std::sin(cam.yaw) * std::cos(cam.pitch), std::sin(cam.pitch), std::cos(cam.yaw) * std::cos(cam.pitch)}, pos[3], vel[3];
    phys.character_position(player, p);
    for (int i = 0; i < 3; ++i) pos[i] = p[i] + (i == 1 ? eye_height() : 0.0f) + d[i] * 0.6f, vel[i] = d[i] * w.velocity * heat;
    const int id = fire(w, pos, vel, -1, player, team, -1);
    if (stab) return;  // a blow, not a shot
    ++tally.fired;
    if (id >= 0 && w.bounce && w.ttl > 60) placed.push_back({id, w.near, -1, w.radius, t});  // not a grenade: waits for a trigger
    threw_at_ = t;
}

// What a projectile looks like: its template's parts, read once.
const Game::Shape* Game::shape_of(const std::string& projectile) {
    auto [it, fresh] = shapes_.try_emplace(projectile);
    if (fresh && !projectile.empty()) {
        for (DrawItem& item : build_object(con, vfs, projectile, Mat4::identity(), skipped))
            if (!item.mesh.empty() && vfs.has(item.mesh)) it->second.parts.push_back({item.mesh, item.world});
    }
    return it->second.parts.empty() ? nullptr : &it->second;
}

std::vector<std::string> Game::projectile_shapes() {
    std::vector<std::string> out;
    auto add = [&](const WeaponDef& w) {
        if (const Shape* s = w.unseen ? nullptr : shape_of(w.projectile))
            for (auto& [mesh, at] : s->parts) out.push_back(mesh);
    };
    for (int tm = 1; tm <= 2; ++tm)
        for (int k = 0; k < 5; ++k)
            for (const std::string& w : kit_weapons(tm, k)) add(weapon_def(con, w));
    for (const Veh& v : vehicles)
        for (const Seat& st : v.seats) add(st.weapon), add(st.alt);
    std::sort(out.begin(), out.end()), out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void Game::airborne(float dt) {
    if (air_.empty()) return;
    std::vector<int> ids;
    std::vector<float> pv;
    phys.projectile_ids(ids), phys.projectiles(pv);
    std::map<int, Airborne> live;
    for (size_t i = 0; i < ids.size() && 6 * i + 5 < pv.size(); ++i) {
        auto f = air_.find(ids[i]);
        if (f == air_.end()) continue;
        Airborne& a = f->second;
        std::copy_n(&pv[6 * i], 3, a.pos), std::copy_n(&pv[6 * i + 3], 3, a.vel);
        const bool lies = a.vel[0] == 0 && a.vel[1] == 0 && a.vel[2] == 0;
        if (!lies) a.turned += a.spin * dt;
        if (a.thrown && a.spin != 0) {
            if (lies) a.places = std::max(0, a.places - 1);  // the streak runs out
            else {
                for (size_t k = a.path.size() - 1; k > 0; --k) a.path[k] = a.path[k - 1];
                a.path[0] = {a.pos[0], a.pos[1], a.pos[2]}, a.places = std::min(a.places + 1, static_cast<int>(a.path.size()));
            }
        }
        if (a.trail >= 0) effects.move(a.trail, translate(a.pos[0], a.pos[1], a.pos[2]) * rotation_ypr(a.yaw * 57.29578f, -std::atan2(a.vel[1], std::hypot(a.vel[0], a.vel[2])) * 57.29578f, 0), a.vel);
        live.insert(*f);
    }
    for (auto& [id, a] : air_)
        if (a.trail >= 0 && !live.count(id)) effects.stop(a.trail);
    air_ = std::move(live);
}

std::vector<MeshParticle> Game::effect_meshes() const {
    std::vector<MeshParticle> out = effects.meshes();
    for (auto& [id, a] : air_) {
        if (!a.shape) continue;
        const float dx = a.pos[0] - cam.x, dz = a.pos[2] - cam.z;
        if (dx * dx + dz * dz > 400.0f * 400.0f) continue;
        const float pitch = a.thrown ? a.turned : -std::atan2(a.vel[1], std::hypot(a.vel[0], a.vel[2]));
        const Mat4 at = translate(a.pos[0], a.pos[1], a.pos[2]) * rotation_ypr(a.yaw * 57.29578f, pitch * 57.29578f, 0);
        for (auto& [mesh, world] : a.shape->parts) out.push_back({at * world, &mesh, {1, 1, 1, 1}});
    }
    return out;
}

// Tracer rounds, and behind a thrown grenade a streak through its last 1.2 s: ours (the user's wish), the original shows
// the grenade alone.
std::vector<float> Game::tracers() const {
    std::vector<float> out;
    for (const NetShot& n : net_shots_) out.insert(out.end(), {n.pos[0], n.pos[1], n.pos[2], n.vel[0], n.vel[1], n.vel[2]});
    for (auto& [id, a] : air_) {
        if (a.streak) out.insert(out.end(), {a.pos[0], a.pos[1], a.pos[2], a.vel[0], a.vel[1], a.vel[2]});
        for (int k = 0; k + 1 < a.places; ++k) {
            const auto &p = a.path[static_cast<size_t>(k)], &q = a.path[static_cast<size_t>(k) + 1];
            constexpr float kBack = 0.03f;  // the renderer's streak: this many seconds back along the velocity
            out.insert(out.end(), {p[0], p[1], p[2], (p[0] - q[0]) / kBack, (p[1] - q[1]) / kBack, (p[2] - q[2]) / kBack});
        }
    }
    return out;
}

// Engineer bots (shortcut: rules guessed, the original AI's are unread): an explosive pack dropped within 6 m of a
// vehicle with an enemy aboard, set off once the bot is out of its blast; a landmine within 20 m of a flag its
// team holds, one every 30 s, at most a magazine's worth lying at once.
void Game::lay_charges(Bot& b, size_t bi, float t) {
    if (t < b.next_mine) return;
    auto place = [&](const WeaponDef& w, Ammo& a, float wait) {
        if (!a.take(t)) return false;
        float pos[3] = {b.pos[0], b.pos[1] + 0.5f, b.pos[2]}, vel[3] = {0, -1, 0};
        int id = fire(w, pos, vel, -1, b.ch, b.team, static_cast<int>(&b - bots.data()));
        if (id >= 0) placed.push_back({id, w.near, static_cast<int>(bi), w.radius, t});
        sounds.push_back({w.name, {pos[0], pos[1], pos[2]}, static_cast<int>(bi)});
        b.next_mine = t + wait;
        return true;
    };
    auto near2d = [&](const float* q, float r) { return (q[0] - b.pos[0]) * (q[0] - b.pos[0]) + (q[2] - b.pos[2]) * (q[2] - b.pos[2]) < r * r; };
    if (!b.pack.name.empty()) {
        std::vector<int> enemy;  // vehicles with an enemy aboard
        if (cur >= 0 && team != b.team && !player_dead) enemy.push_back(cur);
        for (const Bot& o : bots)
            if (!o.dead && o.veh >= 0 && o.team != b.team) enemy.push_back(o.veh);
        for (int vi : enemy) {
            const Veh& v = vehicles[static_cast<size_t>(vi)];
            Mat4 m = phys.transform(v.id);
            float q[3] = {m.m[12], m.m[13], m.m[14]};
            if (!v.wrecked && near2d(q, 6 + v.len) && place(b.pack, b.packs, 5)) return void(++packs_laid);
        }
        for (const Target& tg : targets_)  // an attacker at an objective target
            if (!tg.down && b.team == attacker_ && target_distance(tg, b.pos) < 4 && place(b.pack, b.packs, 5)) return void(++packs_laid);
    }
    if (!b.mine.name.empty()) {
        int lying = 0;
        for (const Placed& pl : placed) lying += pl.owner == static_cast<int>(bi) && pl.near > 0;
        if (lying >= std::max(1, b.mine.mag_size)) return;
        for (const ConquestFlag& f : game.flags)
            if (f.team == b.team && near2d(f.pos, 20) && place(b.mine, b.mines, 30)) return void(++mines_laid);
    }
}

// Medic pack (Mac client BFSoldier::useMedPack): each round (roundOfFire) heals the first hurt teammate within
// healDistance by healFactor hit points, else the medic itself by selfHealFactor (the soldier template's,
// CommonSoldierData.inc: 10 m, 0.25, 0.15; hit points per round inferred). The healed soldier plays
// SoldierHealedByMedic, at most once a second.
void Game::heal(float t) {
    if (t < hand_next || cur >= 0 || player_dead) return;
    float dist = 10, other = 0.25f, self = 0.15f;
    if (const ConObject* o = object_template(soldier_tmpl))
        for (auto& [k, a] : o->props) {
            float x = a.empty() ? 0.0f : static_cast<float>(std::atof(a[0].c_str()));
            if (!std::isfinite(x) || x < 0) continue;
            if (k == "healdistance") dist = x;
            else if (k == "healfactor") other = x;
            else if (k == "selfhealfactor") self = x;
        }
    float p[3];
    phys.character_position(player, p);
    Bot* best = nullptr;
    for (Bot& b : bots) {
        if (b.dead || b.veh >= 0 || b.team != team || b.hp >= hitpoints(b.tmpl)) continue;
        float v[3] = {b.pos[0] - p[0], b.pos[1] - p[1], b.pos[2] - p[2]};
        if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] <= dist * dist) {
            best = &b;
            break;
        }
    }
    float full = player_full();
    if (!best && player_hp >= full) return;  // nobody to heal: the pack is not used
    if (!hand_ammo.take(t)) return;
    hand_next = t + hand.interval, last_shot = t;
    if (best) best->hp = std::min(hitpoints(best->tmpl), best->hp + other);
    else player_hp = std::min(full, player_hp + self);
    if (t - healed_sound_ < 1) return;
    healed_sound_ = t;
    const float* at = best ? best->pos : p;
    sounds.push_back({best ? best->tmpl : soldier_tmpl, {at[0], at[1] + 1, at[2]}, best ? static_cast<int>(best - bots.data()) : -1, false, false, "soldierhealedbymedic.ssc", 0});
}

std::vector<Game::LoopSound> Game::loop_sounds(float dt) {
    std::vector<LoopSound> out;
    std::vector<int> done;
    auto add = [&](size_t vi) {
        const Veh& v = vehicles[vi];
        if (v.wrecked || std::find(done.begin(), done.end(), v.id) != done.end()) return;
        done.push_back(v.id);
        auto& parts = sound_parts_[v.name];
        if (parts.empty()) {  // the tree in Physics' walk order, so occurrences match its joints
            std::map<std::string, int> seen;
            std::function<void(const std::string&, int)> walk = [&](const std::string& n, int depth) {
                auto& ts = con.templates["objecttemplate"];
                auto it = ts.find(lower(n));
                if (it == ts.end() || depth > 12) return;
                const ConObject& o = it->second;
                std::string type = lower(o.type), name = lower(o.name);
                int occ = seen[name]++;
                bool own = std::any_of(o.props.begin(), o.props.end(), [](const auto& p) { return p.first == "loadsoundscript"; });
                if (own && (type == "engine" || type == "animatedbundle" || type == "rotationalbundle" || type == "wing" || type == "landinggear"))
                    parts.push_back({name, type, occ});
                for (auto& [k, a] : o.props)
                    if (k == "addtemplate" && !a.empty()) walk(a[0], depth + 1);
            };
            walk(v.name, 0);
            if (parts.empty()) parts.push_back({"", "", -1});  // marks "looked, none"
        }
        Mat4 m = phys.transform(v.id);
        float speed = std::fabs(phys.speed(v.id)), prev = part_speed_.count(v.id) ? part_speed_[v.id] : speed;
        float accel = dt > 0 ? (speed - prev) / dt : 0.0f;
        part_speed_[v.id] = speed;
        for (size_t i = 0; i < parts.size(); ++i) {
            const SoundPart& p = parts[i];
            if (p.tmpl.empty()) continue;
            long long key = static_cast<long long>(v.id) * 256 + static_cast<long long>(i);
            if (p.type == "landinggear") {  // only while it moves (patch 0 going up, 1 down); a new key each way
                if (v.gear_moving > 0) out.push_back({key + (v.gear_down ? 0 : 128), p.tmpl, {m.m[12], m.m[13], m.m[14]}, 0, speed, accel, v.gear_down ? 1 : 0});
                continue;
            }
            float control = 0;
            if (p.type == "engine") {
                // shortcut: engine load from speed (30 m/s = full; aircraft 80), until engines expose their rpm
                control = std::clamp(speed / (v.plane ? 80.0f : 30.0f), 0.0f, 1.0f);
            } else if (p.type == "rotationalbundle") {  // turning rate from the joint's rotation since the last call
                Mat4 j = phys.joint(v.id, p.tmpl, p.occurrence);
                auto last = part_turn_.find(key);
                if (last != part_turn_.end() && dt > 0) {
                    const float* a = last->second.m;
                    float tr = a[0] * j.m[0] + a[1] * j.m[1] + a[2] * j.m[2] + a[4] * j.m[4] + a[5] * j.m[5] + a[6] * j.m[6] +
                               a[8] * j.m[8] + a[9] * j.m[9] + a[10] * j.m[10];
                    control = std::acos(std::clamp((tr - 1) / 2, -1.0f, 1.0f)) * 57.29578f / dt;
                }
                part_turn_[key] = j;
            }
            out.push_back({key, p.tmpl, {m.m[12], m.m[13], m.m[14]}, control, speed, accel});
        }
    };
    if (cur >= 0 && seat == 0) add(static_cast<size_t>(cur));
    for (auto& [ch, s] : strides_)  // falling soldiers: the wind (patch 0) and a scream (patch 1, from 3.3 s)
        if (s.active && s.falling)
            for (int pa = 0; pa < 2; ++pa)
                out.push_back({(1LL << 42) + 2LL * ch + pa, s.tmpl, {s.pos[0], s.pos[1], s.pos[2]}, 0, 0, 0, pa, "soldierfallinghigh.ssc"});
    for (const Bot& b : bots)
        if (!b.dead && b.veh >= 0 && b.vseat == 0) add(static_cast<size_t>(b.veh));
    if (!ambient_found_) {  // placed map objects whose parts loop a script of their own: flags, towers, coastline
        ambient_found_ = true;
        auto& ts = con.templates["objecttemplate"];
        std::function<void(const std::string&, const float*, int)> walk = [&](const std::string& n, const float* at, int depth) {
            auto it = ts.find(lower(n));
            if (it == ts.end() || depth > 8) return;
            std::string type = lower(it->second.type);
            if (type == "objectspawner" || type == "playercontrolobject" || type == "supplydepot") return;  // vehicles; refills are events
            bool own = std::any_of(it->second.props.begin(), it->second.props.end(), [](const auto& p) { return p.first == "loadsoundscript"; });
            if (own && (type == "animatedbundle" || type == "bundle" || type == "areaobject" || type == "simpleobject" || type == "rotationalbundle"))
                ambient_.push_back({lower(it->second.name), {at[0], at[1], at[2]}});
            for (auto& [k, a] : it->second.props)
                if (k == "addtemplate" && !a.empty()) walk(a[0], at, depth + 1);
        };
        for (const ConObject& inst : con.instances) {
            float p[3] = {};
            for (auto& [k, a] : inst.props)
                if (k == "absoluteposition" && !a.empty()) parse_vec3(a[0], p);
            walk(inst.name, p, 0);
        }
    }
    for (size_t i = 0; i < ambient_.size(); ++i) {
        const auto& [tmpl, at] = ambient_[i];
        out.push_back({(1LL << 41) + static_cast<long long>(i), tmpl, {at[0], at[1], at[2]}, 0, 0, 0});
    }
    if (!flying_.empty()) {  // shells and rockets in flight: their projectile template's own script
        std::vector<int> ids;
        std::vector<float> pv;
        phys.projectile_ids(ids);
        phys.projectiles(pv);
        std::map<int, std::string> live;
        for (size_t i = 0; i < ids.size() && 6 * i + 5 < pv.size(); ++i) {
            auto f = flying_.find(ids[i]);
            if (f == flying_.end()) continue;
            const float* q = &pv[6 * i];
            float sp = std::sqrt(q[3] * q[3] + q[4] * q[4] + q[5] * q[5]);
            out.push_back({(1LL << 40) + ids[i], f->second, {q[0], q[1], q[2]}, 0, sp, 0});
            live.insert(*f);
        }
        flying_ = std::move(live);  // forget shots that ended
    }
    // A kit's active part (the rocket pack): patch 0 of its script while it pushes, patch 1 at idle, nothing when too
    // hot or barred (soldier_kit_spec.md 5.5: events 0, 1 and a stop).
    if (pack_.found && alive() && cur < 0 && (pack_flame_ || pack_state_ == 1)) {
        float p[3];
        phys.character_position(player, p);
        out.push_back({(1LL << 43) + (pack_flame_ ? 0 : 1), pack_.part, {p[0], p[1] + 1.2f, p[2]}, pack_flame_ ? 1.0f : 0.0f, 0, 0, pack_flame_ ? 0 : 1});
    }
    return out;
}

// A landing (GameServer::handleCollisionLandOrWater, world_rules_spec.md 1.4): only the speed over 8 m/s counts. On
// the ground the angle counts cubed against the ground's material; into water squared, against the table's water
// (material 1), and only for a template with damageFromWater. The player's kit part damps the height (soldier_impact).
// shortcut: every soldier is taken to have the player's template's damageFromWater (the game's soldiers share it).
float Game::fall_damage(int character, float full) {
    static_cast<void>(full);
    if (phys.take_landing(character) <= 0) return 0;
    float speed, cos, drop, p[3];
    bool water = false;
    phys.landing_info(character, speed, cos, drop, &water);
    phys.character_position(character, p);
    if (water && soldier_armor(soldier_tmpl)[2] == 0) return 0;
    const float damping = character == player && pack_.found ? pack_.damping : 1.0f;
    const float d = soldier_impact(speed - 8, water ? cos * cos : cos * cos * cos, drop, damage.damage(water ? 1 : ground_material(p[0], p[2]), 41), damping);
    return d > 1 ? d : 0.0f;
}

const std::array<float, 3>& Game::soldier_armor(const std::string& tmpl) const {
    auto [it, fresh] = soldier_armor_.try_emplace(tmpl, std::array<float, 3>{1.0f, 300.0f, 0.0f});
    if (fresh)
        if (const ConObject* t = object_template(tmpl))
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                const float x = static_cast<float>(std::atof(a[0].c_str()));
                if (k == "explosionforcemod") it->second[0] = x;
                else if (k == "explosionforcemax") it->second[1] = x;
                else if (k == "damagefromwater") it->second[2] = x;
            }
    return it->second;
}

// The share of a soldier a blast reaches (GameServer::checkForHitOnSoldier): lines between the blast and 3 points of
// a lying soldier, 9 of a crouching or a standing one; those with nothing in the way count, over 3, 9 and 18. So a
// standing soldier in the open takes half of what a crouching or lying one takes, and one behind a wall nothing.
// guessed: where the points are (the original's three tables are program data the decompilation lacks): across the
// body at three heights. Ours: the line is drawn from the soldier and stops 5 cm short of the blast, which lies on
// the very surface the shell struck. shortcut: what stands in the way is whatever stops a look (line_of_sight); the
// original asks its object manager with a flag (0x200) whose members are unread.
float Game::blast_share(const float at[3], int character, const float feet[3], int pose, int own_vehicle) const {
    static const float lying[3][2] = {{0, 0.25f}, {0.3f, 0.25f}, {-0.3f, 0.25f}};
    static const float low[3] = {0.2f, 0.6f, 1.0f}, tall[3] = {0.3f, 0.9f, 1.6f}, side[3] = {-0.25f, 0, 0.25f};
    const int n = pose == 2 ? 3 : 9;
    int seen = 0;
    for (int k = 0; k < n; ++k) {
        const float dx = pose == 2 ? lying[k][0] : side[k % 3], dy = pose == 2 ? lying[k][1] : (pose == 1 ? low : tall)[k / 3];
        const float p[3] = {feet[0] + dx, feet[1] + dy, feet[2]};
        const float d[3] = {at[0] - p[0], at[1] - p[1], at[2] - p[2]}, len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 0.1f) {
            ++seen;
            continue;
        }
        const float to[3] = {at[0] - d[0] / len * 0.05f, at[1] - d[1] / len * 0.05f, at[2] - d[2] / len * 0.05f};
        if (phys.line_of_sight(p, to, -1, character, -1, own_vehicle)) ++seen;
    }
    return static_cast<float>(seen) / (pose == 2 ? 3.0f : pose == 1 ? 9.0f : 18.0f);
}

// The original's damage to a soldier from an impact (world_rules_spec.md 1.3 / 1.4): v the speed that counts, a the
// angle factor, drop the height lost since the last footing, mat the material table's damage for the pair.
// damping: the smallest ActiveKitPart "Damping" the soldier wears (1 without one; the rocket pack's is 0, so its
// wearer's fall never counts the height).
float Game::soldier_impact(float v, float a, float drop, float mat, float damping) const {
    if (v <= 0) return 0;
    if (soldier_speed_mod_ < 0) {
        soldier_speed_mod_ = 0.05f;  // the Armor's default
        if (const ConObject* t = object_template(soldier_tmpl))
            for (auto& [k, arg] : t->props)
                if (k == "speedmod" && !arg.empty()) soldier_speed_mod_ = static_cast<float>(std::atof(arg[0].c_str()));
    }
    const float h = drop - 1;
    if (h >= 2) a = 1;
    else if (h >= 1) a += (1 - a) * (h - 1);
    const float m = std::max(1.0f, (h < 1 ? 1.0f : h) * damping);
    if (v > 30) a = 1;
    else if (v > 10) a += (1 - a) * (v - 10) / 20;
    return m * m * a * soldier_speed_mod_ * v * v * mat;
}

// Swimming, ladders, free falls, an open parachute and jumps (animations/AnimationStates{Swim,Climb,Parachute}.con,
// Lb_StandJump / Lb_RunJump): their states replace the walking ones; the swim, ladder and fall states hide the weapon
// (c_AsmHideWeapon). shortcut: one climb cycle (Ladder1, 1B down, Idle1) loops; the start, end and exit states and
// the swim start / end are not played.
bool Game::motion_states(int ch, float forward, SoldierView& v) const {
    auto it = strides_.find(ch);
    if (ch < 0 || it == strides_.end()) return false;
    const Stride& s = it->second;
    auto both = [&](const std::string& m) { v.lower = "lb_" + m, v.upper = v.pose = "ub_" + m, v.weapon.clear(), v.act.clear(), v.rest.clear(), v.held_parts = 0; };
    int ladder = phys.character_ladder(ch);
    if (s.swim) both(forward > 0.1f ? "swimforward" : forward < -0.1f ? "swimbackward" : "floating");
    else if (ladder) both(ladder == 1 ? "climbladder1" : ladder == -1 ? "climbladder1b" : "climbladderidle1");
    else if (s.falling) both("parachutefall");
    else if (phys.parachute_open(ch)) v.lower = "lb_parachuteidle";
    else if (!phys.character_on_ground(ch) && now - s.jumped < 1.5f) v.lower = s.moving ? "lb_runjump" : "lb_standjump", v.lower_hold = s.jumped;
    else return false;
    return true;
}

void Game::arm_states(SoldierView& v, const std::string& w, const WeaponDef& def, const Ammo& ammo, float shot, int pose) const {
    // As the original: a state is started (a shot, a reload), and its table says what follows (a rifle's bolt).
    v.gun = w, v.pose = v.upper;
    const float from = ammo.reload_until - def.reload;
    if (ammo.reloading(now) && now >= from) v.act = (pose == 2 ? "ub_liereload" : "ub_standreload") + w, v.act_at = from;
    else if (ammo.reloading(now) && def.eject > 0 && now >= ammo.busy) v.act = (pose == 2 ? "ub_lieejectclip" : "ub_standejectclip") + w, v.act_at = ammo.busy;
    else if (def.fire_once || now - shot < std::max(0.15f, def.interval * 1.5f)) v.act = (pose == 2 ? "ub_liefire" : "ub_fire") + w, v.act_at = shot, v.loop = !def.fire_once;
    if (ammo.rounds == 0 && !ammo.unlimited && !(ammo.reloading(now) && now >= from)) v.rest = "weaponoutofammo" + w;
    if (ammo.reloading(now)) {
        v.upper = (pose == 2 ? "ub_liereload" : "ub_standreload") + w, v.upper_hold = ammo.reload_until - def.reload;
        v.weapon = "weaponreload" + w, v.weapon_hold = v.upper_hold, v.span = def.reload;
    } else if (now - shot < std::max(0.25f, def.interval * 1.5f)) {  // looping fire states while shots keep coming
        v.upper = (pose == 2 ? "ub_liefire" : "ub_fire") + w;
        v.weapon = "weaponfire" + w;
        // fireOnce weapons (pistols, rifles, bazooka): their fire states play once (c_AsmPlayOnce), from the shot; looped
        // at the clock's phase the pistol's slide could show anywhere in its travel
        if (def.fire_once) v.upper_hold = v.weapon_hold = shot;
    }
    // Empty with no magazine left (an empty one with spares starts reloading): WeaponOutOfAmmo<w>, played once from
    // the last shot and held at its end, locks the pistol's slide / the bolt back.
    if (ammo.rounds == 0 && !ammo.reloading(now)) v.weapon = "weaponoutofammo" + w, v.weapon_hold = shot, v.span = 0;
}

bool Game::position_of(int who, float out[3]) const {
    const int vi = who == -1 ? cur : who >= 0 && static_cast<size_t>(who) < bots.size() ? bots[static_cast<size_t>(who)].veh : -1;
    if (vi >= 0) {
        const Mat4 m = phys.transform(vehicles[static_cast<size_t>(vi)].id);
        std::copy_n(m.m + 12, 3, out);
    } else if (who == -1 && player >= 0) phys.character_position(player, out);
    else if (who >= 0 && static_cast<size_t>(who) < bots.size()) std::copy_n(bots[static_cast<size_t>(who)].pos, 3, out);
    else return false;
    return true;
}

// The sectors are the original's (cosines 0.9238 and 0.3826: 22.5 and 67.5 degrees).
void Game::hurt_mark(const float from[3], float damage, float full) {
    float p[3];
    if (damage <= 0 || !position_of(-1, p)) return;
    const float yaw = cam.yaw;
    const float dx = from[0] - p[0], dz = from[2] - p[2], l = std::max(1e-3f, std::hypot(dx, dz));
    const float ahead = (dx * std::sin(yaw) + dz * std::cos(yaw)) / l, right = (dx * std::cos(yaw) - dz * std::sin(yaw)) / l;
    hurt_from = ahead > 0.9238f ? 0 : ahead > 0.3826f ? 1 : ahead > -0.3826f ? 2 : ahead > -0.9238f ? 3 : 4;
    if (right < 0 && hurt_from % 4) hurt_from = 8 - hurt_from;
    hurt_part = std::clamp(damage / std::max(1.0f, full), 0.0f, 0.75f), ++hurts;
}

void Game::player_dies(int killer) {
    player_dead = true, player_died_at = game_time(), respawn_at = next_wave(game_time());
    if (const std::string* worn = kit_name(team, opt.kit)) {  // its kit stays where it fell; lost with a vehicle
        float p[3];
        phys.character_position(player, p);
        if (cur < 0) lay_kit(*worn, worn_from_, p, cam.yaw);
        else if (worn_from_ >= 0) kit_pickups_[static_cast<size_t>(worn_from_)].back_at = now + kit_pickups_[static_cast<size_t>(worn_from_)].delay;
    }
    picked_kit_.clear(), worn_from_ = -1;
    killed(-1, team), by_ = -2;
    if (opt.choose_spawn) deploy_ = false;
    else note("You were killed, back in " + std::to_string(static_cast<int>(std::ceil(respawn_at - player_died_at))) + " s");
    phys.character_position(player, player_died);  // the camera stays with the body
    phys.set_character_active(player, false);
    game.death(team, killer, opt.death_tickets);
    std::printf("you died\n");
}

// A hurt soldier's voice: SoldierKilled when it dies, else SoldierHitDamage at most once a second
// (SoldierSound.inc setHitDamageFrequency 1.0; its random 0.2 left out).
void Game::voice(int ch, const float pos[3], const std::string& tmpl, int source, bool killed) {
    float& last = strides_[ch].voiced;
    if (!killed && now - last < 1) return;
    last = now;
    sounds.push_back({tmpl, {pos[0], pos[1] + 1.5f, pos[2]}, source, false, false, killed ? "soldierkilled.ssc" : "soldierhitdamage.ssc", 0});
}

// Hits: damage = hit material vs the armour face met (else the vehicle's material). The explosion material (material2)
// hits everything within the projectile's radius, falling off linearly to 0 at its edge (unverified); without a radius
// it adds to the direct hit. Damage to the shooter's own team (shots carry the shooter's team as their tag) is scaled
// by the friendly-fire ratio, as the dedicated server's GameServer::calcDamage: a soldier, or a vehicle with a crew of
// that team; an empty vehicle takes it all. shortcut: the four ratios (soldier, vehicle, each direct and splash) are one.
void Game::apply_hits() {
    auto ff = [&](int tag, int target_team) { return tag == target_team ? opt.friendly_fire : 1.0f; };
    float from[3] = {};  // where the shot being dealt with came from
    auto hurt_player = [&](float d, int tag) {
        if (d <= 0) return;
        player_hp -= d, hurt_mark(from, d, player_full());
        std::printf("you are hit: %.1f hp left\n", std::max(0.0f, player_hp));
        float p[3];
        phys.character_position(player, p);
        voice(player, p, soldier_tmpl, -1, player_hp <= 0);
        if (player_hp <= 0) player_dies(tag);
    };
    auto hurt_bot = [&](Bot& b, float d, int tag, bool head = false) {
        if (d <= 0) return;
        b.hp -= d, b.hit_at = now, b.hit_head = head;
        if (b.hp > 0 && b.veh < 0 && b.target == -2 && !old_bots_) b.scout_yaw = std::atan2(from[0] - b.pos[0], from[2] - b.pos[2]) * 57.29578f, b.scout_until = now + kScoutLook;
        const float yaw = b.yaw * 3.14159265f / 180;
        b.hit_back = (from[0] - b.pos[0]) * std::sin(yaw) + (from[2] - b.pos[2]) * std::cos(yaw) < 0;
        if (by_ == -1 && b.team != team) {
            ++strikes;
            if (b.veh < 0) std::printf("your shot: %.1f damage, %.1f of %.0f hp left\n", d, std::max(0.0f, b.hp), hitpoints(b.tmpl));
        }
        voice(b.ch, b.pos, b.tmpl, static_cast<int>(&b - bots.data()), b.hp <= 0);
        if (b.hp > 0) return;
        b.dead = true, b.died_at = game_time();
        phys.character_position(b.ch, b.pos);
        phys.kill_character(b.ch);
        game.death(b.team, tag);
        ++deaths[static_cast<size_t>(std::clamp(b.team, 0, 2))];
        killed(static_cast<int>(&b - bots.data()), b.team);
    };
    auto hurt_vehicle = [&](size_t i, float d, int armour, int tag) {
        Veh& v = vehicles[i];
        v.hp -= d;
        if (d > 0 && by_ != -2) v.hit_by = by_, v.hit_tag = tag, v.hit_at = now;
        if (by_ == -1 && d > 0 && static_cast<int>(i) != cur && v.team && v.team != team) ++strikes;
        if (static_cast<int>(i) == cur) {
            const VehicleDef* def = def_for(v.name);
            hurt_mark(from, d, def ? def->hitpoints : 100);
        }
#ifndef NDEBUG  // Debug builds only: hundreds of hits per battle flood the console
        std::printf("hit %s (armour %d): %.1f damage, %.1f hp left\n", v.name.c_str(), armour, d, std::max(0.0f, v.hp));
#else
        static_cast<void>(armour);
#endif
        if (v.hp > 0) return;
        if (static const bool tr = std::getenv("FLY_TRACE") != nullptr; tr && v.plane) {
            const Mat4 m = phys.transform(v.id);
            std::printf("DOWN %.0f %s: %.0f damage (tag %d, armour %d, by %d), speed %.0f, height %.0f over the ground\n", static_cast<double>(now), v.name.c_str(), static_cast<double>(d), tag, armour, by_,
                        static_cast<double>(phys.speed(v.id)), static_cast<double>(m.m[13] - std::max(ground(m.m[12], m.m[14]), info.water_level)));
        }
        if (by_ == -1 && v.kind >= 0) ++tally.destroyed[static_cast<size_t>(v.kind)];
        wreck(v);
        for (Seat& st : v.seats)
            if (st.who >= 0) {
                Bot& cb = bots[static_cast<size_t>(st.who)];
                leave(cb);
                hurt_bot(cb, 1e6f, tag);
            }
        note(v.name + " destroyed");
        if (static_cast<int>(i) == cur && player >= 0) get_in_out(), player_dies(tag);  // the crew dies with it
        phys.drive(v.id, 0, 0);
    };
    // A blast, a shell's or a wreck's alike (GameServer::handleExplosionOnObject). full(material): its damage at the
    // centre to that material. The distance counts the height ymod times (yModOnExplosion); the damage falls to 0 at
    // the radius. A soldier takes the share of it that reaches him (blast_share): none behind cover.
    // The push, to whatever took damage: for one physics step (1/30 s) an acceleration of force x the victim's
    // explosionForceMod / radius, at most its explosionForceMax. A soldier's by his share and the friendly-fire ratio,
    // a tenth in water, and only within half the radius (GameServer's 0.5), where the line's height becomes
    // 5 x (1 - distance / radius): he is thrown upwards. Its direction is the victim's own axis nearest the line from
    // the blast, plus that line. On a vehicle it acts where the blast is, no further from its middle than the hull's
    // half length (shortcut for the object's radius), so it turns the vehicle too. Left out: a crew in open seats,
    // the soldier's falling animation. shortcut: "in water" is swimming (the original: its node is under water).
    // For the log: the static objects within 25 m of a place, nearest first, with the place in each one's own frame.
    auto whereabouts = [&](const float q[3]) {
        std::vector<std::pair<float, size_t>> near;
        for (size_t i = 0; i < scene.size(); ++i) {
            const DrawItem& it = scene[i];
            if (it.spawned || it.mesh.size() < 3 || it.mesh.substr(it.mesh.size() - 3) != ".sm") continue;
            const float dx = it.world.m[12] - q[0], dy = it.world.m[13] - q[1], dz = it.world.m[14] - q[2], d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < 625) near.push_back({d2, i});
        }
        std::sort(near.begin(), near.end());
        std::string out = near.empty() ? "nothing near" : "";
        for (size_t k = 0; k < near.size() && k < 5; ++k) {
            const Mat4& w = scene[near[k].second].world;
            const float e[3] = {q[0] - w.m[12], q[1] - w.m[13], q[2] - w.m[14]};
            char text[200];
            std::snprintf(text, sizeof text, "%s%s at %.1f / %.2f / %.1f", k ? "; " : "", scene[near[k].second].mesh.c_str() + scene[near[k].second].mesh.rfind('/') + 1, static_cast<double>(e[0] * w.m[0] + e[1] * w.m[1] + e[2] * w.m[2]),
                          static_cast<double>(e[0] * w.m[4] + e[1] * w.m[5] + e[2] * w.m[6]), static_cast<double>(e[0] * w.m[8] + e[1] * w.m[9] + e[2] * w.m[10]));
            out += text;
        }
        return out;
    };
    auto blast = [&](const float at[3], float radius, float force, float ymod, int tag, int own, const std::function<float(int)>& full) {
        if (radius <= 0) return;
        auto thrust = [&](const float d[3], float far, const float axes[9], float a, bool soldier, float dv[3]) {
            float dot[3], n[3], v[3], l = 0;
            for (int i = 0; i < 3; ++i) dot[i] = d[0] * axes[i * 3] + d[1] * axes[i * 3 + 1] + d[2] * axes[i * 3 + 2], n[i] = d[i] / far;
            const float ar = std::fabs(dot[0]), au = std::fabs(dot[1]), af = std::fabs(dot[2]);
            const int k = au <= ar || au <= af ? (af <= ar ? 0 : 2) : 1;  // its right, up or forward axis
            if (soldier) n[1] = 5.0f * (1 - far / radius);
            for (int i = 0; i < 3; ++i) v[i] = axes[k * 3 + i] * (dot[k] < 0 ? -1.0f : 1.0f) + n[i], l += v[i] * v[i];
            l = std::sqrt(l);
            for (int i = 0; i < 3; ++i) dv[i] = l > 1e-6f ? v[i] / l * a / 30.0f : 0.0f;
        };
        auto soldier = [&](int ch, const float feet[3], int pose, float yaw, const std::string& tmpl, int tm) {
            const float d[3] = {feet[0] - at[0], (feet[1] + 1 - at[1]) * ymod, feet[2] - at[2]};
            const float far = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (far >= radius) return 0.0f;
            const float share = blast_share(at, ch, feet, pose, own);
            ++blast_soldiers_, blast_cover_ += share;
            const float asked = share * full(41) * (1 - far / radius), dmg = asked * ff(tag, tm);
            if (dmg <= 0) return 0.0f;
            if (far >= 0.001f && far / radius <= 0.5f) {
                const std::array<float, 3>& arm = soldier_armor(tmpl);
                float a = share * force * arm[0] / radius;
                if (phys.character_swimming(ch)) a *= 0.1f;
                a = std::min(a * dmg / asked, arm[1]);
                const float sn = std::sin(yaw), cs = std::cos(yaw), axes[9] = {cs, 0, -sn, 0, 1, 0, sn, 0, cs};
                float dv[3];
                thrust(d, far, axes, a, true, dv);
                phys.character_push(ch, dv[0], dv[1], dv[2]), ++blast_pushes_;
                if (collide_log_) std::printf("BLAST %.0f soldier at %.1f of %.1f m, share %.2f: %.1f damage, thrown %.1f / %.1f / %.1f m/s\n", static_cast<double>(now), static_cast<double>(far), static_cast<double>(radius), static_cast<double>(share), static_cast<double>(dmg), static_cast<double>(dv[0]), static_cast<double>(dv[1]), static_cast<double>(dv[2]));
            }
            return dmg;
        };
        if (player >= 0 && !player_dead && cur < 0) {
            float q[3];
            phys.character_position(player, q);
            hurt_player(soldier(player, q, posture, cam.yaw, soldier_tmpl, team), tag);
        }
        for (Bot& b : bots)
            if (!b.dead && b.veh < 0)  // crews are inside their vehicle
                hurt_bot(b, soldier(b.ch, b.pos, b.posture, b.yaw * 3.14159265f / 180, b.tmpl, b.team), tag);
        for (size_t i = 0; i < vehicles.size(); ++i) {
            Veh& v = vehicles[i];
            if (v.wrecked || v.id == own) continue;
            const Mat4 m = phys.transform(v.id);
            // shortcut: distance to the vehicle's centre of mass, not its hull
            const float d[3] = {m.m[12] - at[0], (m.m[13] - at[1]) * ymod, m.m[14] - at[2]};
            const float far = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (far >= radius) continue;
            const float dmg = full(v.material) * (1 - far / radius) * ff(tag, v.team);
            if (dmg <= 0) continue;
            if (far >= 0.001f) {
                const VehicleDef* def = def_for(v.name);
                const float a = std::min(force * (def ? def->blast_force_mod : 1.0f) / radius, def ? def->blast_force_max : 300.0f);
                const float axes[9] = {m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9], m.m[10]};
                float dv[3], p[3] = {at[0], at[1], at[2]};
                const float e[3] = {at[0] - m.m[12], at[1] - m.m[13], at[2] - m.m[14]}, el = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                if (v.len > 0 && el > v.len)
                    for (int k = 0; k < 3; ++k) p[k] = m.m[12 + k] + e[k] / el * v.len;
                thrust(d, far, axes, a, false, dv);
                phys.push(v.id, p, dv), ++blast_pushes_;
                if (collide_log_) std::printf("BLAST %.0f %s at %.1f of %.1f m: %.1f damage, pushed %.2f / %.2f / %.2f m/s\n", static_cast<double>(now), v.name.c_str(), static_cast<double>(far), static_cast<double>(radius), static_cast<double>(dmg), static_cast<double>(dv[0]), static_cast<double>(dv[1]), static_cast<double>(dv[2]));
            }
            hurt_vehicle(i, dmg, v.material, tag);
        }
    };
    for (const Physics::Hit& h : phys.take_hits()) {
        by_ = shooter(h.shot);
        const std::string* with = by_ == -2 ? nullptr : shot_with_[static_cast<size_t>(h.shot) % shot_with_.size()];
        if (by_ >= 0 && h.character >= 0 && h.radius <= 0 && bots[static_cast<size_t>(by_)].veh < 0) ++bot_hits_;
        with_ = with ? *with : std::string();
        if ((h.radius > 0 && h.material2 >= 0) || !position_of(by_, from)) std::copy_n(h.pos, 3, from);  // blasts: from where they go off
        if (by_ == -1 && (h.character >= 0 || h.vehicle >= 0)) ++tally.hits;
        if (auto fx = end_effects.find(h.shot); fx != end_effects.end()) {
            effect(fx->second, h.pos);
            end_effects.erase(fx);
        } else {  // the MaterialManager's effect for what it hit: ricochets, blood, shell explosions
            // shortcut: a static object counts as the ground material under it (hits do not carry the face material)
            int target = h.character >= 0 ? (h.height > 1.45f ? 40 : h.height > 0.85f ? 41 : 42) : ground_material(h.pos[0], h.pos[2]);
            for (const Veh& v : vehicles)
                if (h.vehicle >= 0 && v.id == h.vehicle) target = h.armor >= 0 ? h.armor : v.material;
            std::string fx2 = damage.effect(h.material, target);
            if (fx2.empty() && h.material2 >= 0) fx2 = damage.effect(h.material2, target);
            if (!fx2.empty()) effect(fx2, h.pos);
        }
        bool splash = h.radius > 0 && h.material2 >= 0;
        auto direct = [&](int target) {
            return damage.damage(h.material, target) + (h.material2 >= 0 && !splash ? damage.damage(h.material2, target) : 0.0f);
        };
        // Body part by hit height: head 40, chest 41, limbs 42 (setSkeletonCollisionBone materials).
        // shortcut: heights stand in for the bones; arms count as chest.
        int part = h.height > 1.45f ? 40 : h.height > 0.85f ? 41 : 42;
        if (h.character >= 0 && h.character == player) {
            float hh = h.height * 1.8f / (posture == 2 ? 0.7f : posture == 1 ? 1.2f : 1.8f);  // as if standing
            part = hh > 1.45f ? 40 : hh > 0.85f ? 41 : 42;
            if (!player_dead) hurt_player(direct(part) * ff(h.tag, team), h.tag);
        } else if (h.character >= 0) {
            for (Bot& b : bots)
                if (b.ch == h.character && !b.dead) {
                    float hh = h.height * 1.8f / body_height(b.posture);  // as if standing
                    hurt_bot(b, direct(hh > 1.45f ? 40 : hh > 0.85f ? 41 : 42) * ff(h.tag, b.team), h.tag, hh > 1.45f);
                }
        } else if (h.vehicle >= 0) {
            for (size_t i = 0; i < vehicles.size(); ++i)
                if (vehicles[i].id == h.vehicle && !vehicles[i].wrecked) {
                    int target = h.armor >= 0 ? h.armor : vehicles[i].material;
                    hurt_vehicle(i, direct(target) * ff(h.tag, vehicles[i].team), target, h.tag);
                }
        }
        for (Target& tg : targets_) {  // objective targets: a hit on (or within 0.5 m of) the box, and the blast
            float d = target_distance(tg, h.pos), dmg = d < 0.5f ? direct(tg.material) : 0.0f;
            if (splash && d < h.radius) dmg += damage.damage(h.material2, tg.material) * (1 - d / h.radius);
            hurt_target(tg, dmg);
        }
        const auto own_push = blast_push_.find(h.shot);
        const std::pair<float, float> push = own_push == blast_push_.end() ? std::pair<float, float>{150.0f, 1.0f} : own_push->second;
        if (own_push != blast_push_.end()) blast_push_.erase(own_push);
        if (!splash) continue;
        blast(h.pos, h.radius, push.first, push.second, h.tag, -1, [&](int target) { return damage.damage(h.material2, target); });
    }
    // Destroyed vehicles' blasts (Armor::status -> GameServer::handleExplosion): explosionDamage x the table's
    // modifier of the blast's material against what is hit, with explosionForce (150) and the height counted once;
    // a vehicle this destroys blasts in its turn. guessed: modifier 1 where the template names no explosionMaterial
    // the table knows.
    for (size_t n = 0; n < blasts_.size() && n < 64; ++n) {
        const Blast bl = blasts_[n];
        by_ = bl.by, with_.clear(), std::copy_n(bl.pos, 3, from);
        auto mod = [&](int target) {
            const auto a = damage.materials.find(bl.material), d = damage.materials.find(target);
            if (a == damage.materials.end() || d == damage.materials.end()) return 1.0f;
            const auto m = damage.mods.find({a->second.att, d->second.def});
            return m == damage.mods.end() ? 1.0f : m->second;
        };
        blast(bl.pos, bl.radius, bl.force, 1, bl.tag, bl.vehicle, [&](int target) { return bl.damage * mod(target); });
        ++blasts_dealt_;
    }
    blasts_.clear();
    by_ = -2;
    // Hull impacts, as the Mac client's GameServer::handleCollisionLandOrWater (read from the decompilation):
    // damage(ground material, vehicle material) x speed^2 x |cos|^k x speedMod, k = 2 in water (material 1), 3 on land,
    // where under 1 hit point does nothing. Static objects by the face hit. shortcut: the Armor flag that allows water
    // impacts is unidentified; only aircraft take them (the table's water against light armour, ~800, would wreck a
    // Willys driving into the shallows).
    for (const Physics::Crash& c : phys.take_crashes())
        for (size_t i = 0; i < vehicles.size(); ++i) {
            Veh& v = vehicles[i];
            if (v.id != c.vehicle || v.wrecked) continue;
            const VehicleDef* d = def_for(v.name);
            if (c.other >= 0) {  // another vehicle: damageMod(other) x A x speedMod x v^2 x the material pair, over 1 point
                auto o = std::find_if(vehicles.begin(), vehicles.end(), [&](const Veh& w) { return w.id == c.other; });
                if (o == vehicles.end()) break;
                // A guided rocket against its own launcher: nothing (ours: it starts on the ramp, inside the launcher's hull)
                if (o->launcher == static_cast<int>(i) || v.launcher == static_cast<int>(o - vehicles.begin())) break;
                const VehicleDef* od = def_for(o->name);
                // Ours: an aircraft brushing a ship (under 2 m/s towards it) takes nothing. Our hulls are coarser than the
                // original's meshes, and aircraft leaving a carrier slide along its bow: the ship's material against an
                // aircraft's is so hard (x 32) that even the 3% the angle leaves destroyed 4 of Coral Sea's that way.
                {
                    // a ship: what floats and is no aircraft (carriers do not carry the ship engine type)
                    const bool v_ship = !v.plane && d && !d->floats.empty(), o_ship = !o->plane && od && !od->floats.empty();
                    if (((v.plane && o_ship) || (v_ship && o->plane)) && c.speed * c.cos < 2) break;
                }
                const float am = d ? d->angle_mod : 0.0f, a = am + (1 - am) * std::sin(c.cos * 1.5707963f);
                const float hit = (od ? od->damage_mod : 1.0f) * a * (d ? d->speed_mod : 0.05f) * c.speed * c.speed * damage.damage(o->material, v.material);
                if (hit > 1) {
                    // credit: the other's driver, unless a team mate rammed into by the faster victim
                    const bool own_fault = o->team && o->team == v.team && phys.speed(v.id) > phys.speed(o->id);
                    by_ = own_fault || o->seats.empty() ? -2 : o->seats[0].who, with_ = o->name;
                    if (collide_log_) std::printf("COLLIDE %.0f %s%s into %s%s at %.1f m/s (cos %.2f): %.1f damage of %.0f\n", static_cast<double>(now), o->name.c_str(), o->ship ? "[ship]" : o->plane ? "[plane]" : "", v.name.c_str(), v.ship ? "[ship]" : v.plane ? "[plane]" : "", static_cast<double>(c.speed), static_cast<double>(c.cos), static_cast<double>(hit), static_cast<double>(v.hp));
                    hurt_vehicle(i, hit, v.material, own_fault ? 0 : o->team);
                    by_ = -2;
                }
                break;
            }
            if (c.material == 99 && !deadly_on_) break;  // switched off for comparing (see deadly_on_); the table knows no material 99, so no damage either
            if (c.material == 99) {  // behind another face (inside a wall the hull rammed): not what it met first
                if (phys.shielded(c.face, c.normal)) {
                    phys.count_shielded();
                    break;
                }
            }
            if (c.material == 99) {  // PlayerControlObject::handleCollision: what touches material 99 is destroyed
                if (collide_log_) std::printf("DEADLY %.0f %s touched material 99 at %.1f / %.2f / %.1f, speed %.1f, %.3f m into the face; the hull's middle at %.1f / %.2f / %.1f, the ground under it %.2f: %s\n", static_cast<double>(now), v.name.c_str(), static_cast<double>(c.pos[0]), static_cast<double>(c.pos[1]), static_cast<double>(c.pos[2]), static_cast<double>(c.speed), static_cast<double>(c.depth), static_cast<double>(phys.transform(v.id).m[12]), static_cast<double>(phys.transform(v.id).m[13]), static_cast<double>(phys.transform(v.id).m[14]), static_cast<double>(ground(phys.transform(v.id).m[12], phys.transform(v.id).m[14])), whereabouts(c.pos).c_str());
                if (collide_log_) std::printf("DEADLY   on the face at %.2f / %.2f / %.2f, which looks %.2f / %.2f / %.2f\n", static_cast<double>(c.face[0]), static_cast<double>(c.face[1]), static_cast<double>(c.face[2]), static_cast<double>(c.normal[0]), static_cast<double>(c.normal[1]), static_cast<double>(c.normal[2]));
                if (collide_log_) {
                    std::printf("DEADLY   its way (time: middle, nose):");
                    for (const auto& t : vtrail_[v.id]) std::printf(" [%.2f] %.1f/%.2f/%.1f nose %.1f/%.2f/%.1f", static_cast<double>(t[0]), static_cast<double>(t[1]), static_cast<double>(t[2]), static_cast<double>(t[3]), static_cast<double>(t[4]), static_cast<double>(t[5]), static_cast<double>(t[6]));
                    std::printf("\n");
                }
                ++deadly_touches_;
                hurt_vehicle(i, 1e10f, v.material, 0);
                break;
            }
            if (v.launcher >= 0 && now - rocket_at_ < 0.5f) break;  // ours: a guided rocket leaving its ramp (it starts inside the launcher)
            int ground = c.water ? 1 : c.material >= 0 ? c.material : ground_material(c.pos[0], c.pos[2]);
            if (ground == 1 && !v.plane) continue;  // water (also terrain painted water): aircraft only
            float hit = damage.damage(ground, v.material) * c.speed * c.speed * std::pow(c.cos, c.water ? 2.0f : 3.0f) * (d ? d->speed_mod : 0.05f);
            if (c.water ? hit > 0 : hit > 1) hurt_vehicle(i, hit, v.material, 0);
        }
    // Soldiers met by vehicles at 8 m/s or more (the original has no instant kill: a large speed and the vehicle's
    // material against the soldier's do it). A soldier is not hurt by the vehicle it has just left.
    for (const Physics::RunOver& r : phys.take_run_overs()) {
        auto o = std::find_if(vehicles.begin(), vehicles.end(), [&](const Veh& w) { return w.id == r.vehicle; });
        if (o == vehicles.end()) continue;
        const float d = soldier_impact(r.speed, 1, r.drop, damage.damage(o->material, 41), r.character == player && pack_.found ? pack_.damping : 1.0f);  // the soldiers' angleMod is 1 in the game's data
        if (d <= 1) continue;
        const Mat4 m = phys.transform(o->id);
        from[0] = m.m[12], from[1] = m.m[13], from[2] = m.m[14];
        by_ = o->seats.empty() ? -2 : o->seats[0].who, with_ = o->name;
        const int tag = by_ == -2 ? 0 : o->team;
        if (r.character == player) {
            if (cur < 0 && !player_dead) {
                if (collide_log_) std::printf("RUNOVER %.0f you by %s at %.1f m/s: %.1f damage\n", static_cast<double>(now), o->name.c_str(), static_cast<double>(r.speed), static_cast<double>(d));
                hurt_player(d * ff(tag, team), tag);
            }
        } else
            for (Bot& b : bots)
                if (b.ch == r.character && !b.dead && b.veh < 0) {
                    if (collide_log_) std::printf("RUNOVER %.0f bot (team %d) by %s (team %d) at %.1f m/s: %.1f damage\n", static_cast<double>(now), b.team, o->name.c_str(), tag, static_cast<double>(r.speed), static_cast<double>(d));
                    hurt_bot(b, d * ff(tag, b.team), tag);
                }
        by_ = -2;
    }
    // Material 99 (BFSoldier::handleCollision): the soldier that touches such a face dies at once. In the game's
    // models these are flat faces inside the closed parts of buildings, wagons and gun mounts.
    if (collide_log_ && deadly_on_ && now >= trail_at_) {  // for the log: where each bot was, every quarter second, the last 15 s
        trail_at_ = now + 0.1f;
        for (Bot& b : bots)
            if (!b.dead && b.veh < 0) {
                float q[3];
                phys.character_position(b.ch, q);
                auto& t = trail_[b.ch];
                t.push_back({now, q[0], q[1], q[2]});
                if (t.size() > 600) t.erase(t.begin());
            } else
                trail_.erase(b.ch);
    }
    if (collide_log_ && deadly_on_ && now >= vtrail_at_) {  // for the log: where each manned vehicle was, the last 8 s
        vtrail_at_ = now + 0.1f;
        for (const Veh& v : vehicles) {
            if (v.fixed || v.id < 0) continue;
            const Mat4 m = phys.transform(v.id);
            auto& t = vtrail_[v.id];
            t.push_back({now, m.m[12], m.m[13], m.m[14], m.m[12] + m.m[8] * v.len, m.m[13] + m.m[9] * v.len, m.m[14] + m.m[10] * v.len});
            if (t.size() > 80) t.erase(t.begin());
        }
    }
    for (const int ch : phys.take_deadly_touches()) {
        if (!deadly_on_) continue;
        phys.character_position(ch, from);
        if (ch == player) {
            if (cur >= 0 || player_dead) continue;
            if (collide_log_) std::printf("DEADLY %.0f you touched material 99 at %.0f / %.0f / %.0f\n", static_cast<double>(now), static_cast<double>(from[0]), static_cast<double>(from[1]), static_cast<double>(from[2]));
            ++deadly_touches_, hurt_player(1e10f, 0);
        } else
            for (Bot& b : bots)
                if (b.ch == ch && !b.dead && b.veh < 0) {
                    if (collide_log_) std::printf("DEADLY %.0f bot (alive %.1f s) touched material 99 at %.1f / %.2f / %.1f, the ground there %.2f: %s\n", static_cast<double>(now), static_cast<double>(now - b.born_at), static_cast<double>(from[0]), static_cast<double>(from[1]), static_cast<double>(from[2]), static_cast<double>(ground(from[0], from[2])), whereabouts(from).c_str());
                    if (collide_log_) {
                        std::printf("DEADLY   came into the battle at %.1f / %.2f / %.1f; its way:", static_cast<double>(b.born[0]), static_cast<double>(b.born[1]), static_cast<double>(b.born[2]));
                        for (const auto& t : trail_[b.ch]) std::printf(" [%.2f] %.1f/%.2f/%.1f (ground %.2f)", static_cast<double>(t[0]), static_cast<double>(t[1]), static_cast<double>(t[2]), static_cast<double>(t[3]), static_cast<double>(ground(t[1], t[3])));
                        std::printf("\n");
                    }
                    ++deadly_touches_, hurt_bot(b, 1e10f, 0);
                }
    }
    // Submarines (ObjectTemplate.submarineData, world_rules_spec.md 4.3), every half second: below the deepest it
    // stands the hull takes damage; down to periscope depth the air refills, deeper it is used up, and without any
    // the crew takes damage.
    for (size_t i = 0; i < vehicles.size(); ++i) {
        Veh& v = vehicles[i];
        const VehicleDef* d = def_for(v.name);
        if (!d || d->sub_data[5] <= 0 || v.wrecked || now - v.sub_at < 0.5f) continue;
        const float t = std::min(now - v.sub_at, 1.0f), depth = info.water_level - phys.transform(v.id).m[13];
        v.sub_at = now;
        from[0] = from[1] = from[2] = 0;
        if (depth > d->sub_data[5]) hurt_vehicle(i, d->sub_data[6] * t, v.material, 0);
        if (depth <= d->sub_data[4]) v.oxygen = std::min(1.0f, v.oxygen + d->sub_data[1] * t);
        else if ((v.oxygen -= d->sub_data[0] * t) <= 0) {
            v.oxygen = 0;
            if (static_cast<int>(i) == cur && !player_dead) hurt_player(d->sub_data[2] * t, 0);
            for (Bot& b : bots)
                if (!b.dead && b.veh == static_cast<int>(i)) hurt_bot(b, d->sub_data[2] * t, 0);
        }
    }
    // Bots in the air open the parachute as the original's AI asks for it (airborne, more than 5 m up); it opens
    // only in the free fall that lets the player's open: faster than 8 m/s down, more than 10 m over the terrain.
    for (Bot& b : bots)
        if (!b.dead && b.veh < 0 && chute_k > 0 && !phys.character_on_ground(b.ch) && !phys.parachute_open(b.ch)) {
            float p[3], vel[3];
            phys.character_position(b.ch, p), phys.character_velocity(b.ch, vel);
            if (vel[1] < -8 && p[1] - std::max(ground(p[0], p[2]), info.water_level) > 10) phys.open_parachute(b.ch, chute_k);
        }
    // Bots fall as the player does
    for (Bot& b : bots)
        if (!b.dead && b.veh < 0)
            if (const float d = fall_damage(b.ch, 0); d > 0) {
                if (collide_log_) std::printf("FALL %.0f bot: %.1f damage\n", static_cast<double>(now), static_cast<double>(d));
                from[0] = b.pos[0], from[1] = b.pos[1], from[2] = b.pos[2];
                hurt_bot(b, d, 0);
            }
}

// AI (shortcut: no path finding, no squads, no vehicles; numbers guessed). Every 0.3 s a bot picks the nearest
// opponent (bot or player) it can see within 120 m; with one it turns, waits 0.7 s and fires its kit weapon at
// half the weapon's rate with ~2 deg of aim error plus the weapon's deviation. Otherwise it runs at 4 m/s straight
// for the nearest flag its team does not hold (main bases cannot change hands) and waits there. The dead come back after 10 s (the
// player after 3) on a spawn point their team owns. Then the flags and tickets move on. t: game time.
// Bots as crew. shortcut: all numbers guessed; large ships only manned, never sailed; seats by order, not EntryPoint.
void Game::seat_point(const Veh& v, size_t s, float out[3]) const {
    Mat4 m = phys.transform(v.id);
    const float* p = v.seats[s].pos;
    for (int i = 0; i < 3; ++i) out[i] = m.m[i] * p[0] + m.m[4 + i] * p[1] + m.m[8 + i] * p[2] + m.m[12 + i];
    out[1] += 1.0f;  // the head over the seat
}

const Game::Seat* Game::shown_seat(int veh, int s) const {
    if (veh < 0 || s < 0) return nullptr;
    const Veh& v = vehicles[static_cast<size_t>(veh)];
    const Seat& st = v.seats[static_cast<size_t>(s)];
    return v.wrecked || !st.show ? nullptr : &st;
}

// The SeatObject marks the pelvis: the model's origin goes the pose's pelvis height below it (sitting 0.83 m, standing
// 1.0 m, measured on 3PWillySitLower / 3PStandLower); checked on a Willys: both seated, facing forward.
Mat4 Game::seated(int veh, const Seat& st) const {
    return phys.transform(vehicles[static_cast<size_t>(veh)].id) * st.at * translate(0, st.show >= 2 ? -1.0f : -0.83f, 0);
}

void Game::refresh_muzzles(Veh& v) {  // as pose() does, for runs that do not draw
    std::vector<DrawItem> parts = build_object(con, vfs, v.name, phys.transform(v.id), skipped,
                                               [&](const std::string& n, int o) { return phys.joint(v.id, n, o); });
    for (const DrawItem& d : parts)
        for (Seat& st : v.seats) {
            if (!st.weapon.name.empty() && d.owner == st.weapon.name) st.muzzle = d.world, st.has_muzzle = true;
            if (!st.alt.name.empty() && d.owner == st.alt.name) st.alt_muzzle = d.world, st.has_alt_muzzle = true;
        }
}

// A bot with nothing to shoot boards a vehicle within 10 m: an empty land vehicle's driver seat, or a free armed
// seat of one its team already crews. Checked every 3 s.
void Game::board(Bot& b, float t) {
    if (t < b.board_at || game.carrying(static_cast<int>(&b - bots.data())) >= 0) return;  // flag carriers stay on foot
    b.board_at = t + 3;
    for (size_t vi = 0; vi < vehicles.size(); ++vi) {
        Veh& v = vehicles[vi];
        bool boat = troop_boat(v), big = v.ship && !boat;
        if (v.wrecked || (v.team && v.team != b.team)) continue;
        Mat4 m = phys.transform(v.id);
        float dx = m.m[12] - b.pos[0], dz = m.m[14] - b.pos[2];
        if (dx * dx + dz * dz > (10 + v.len) * (10 + v.len)) continue;
        int s = -1, aboard = 0;
        for (const Seat& st : v.seats) aboard += st.who != -2;
        if (v.fixed) {  // a gun on the ground: from where a soldier could reach its entry, within 4 m and in sight of it
            if (v.seats[0].who != -2 || v.entries.empty()) continue;
            const Veh::Entry& e = v.entries[0];
            float w[3];
            for (int k = 0; k < 3; ++k) w[k] = m.m[k] * e.pos[0] + m.m[4 + k] * e.pos[1] + m.m[8 + k] * e.pos[2] + m.m[12 + k];
            const float dy = w[1] - b.pos[1], gap = std::hypot(w[0] - b.pos[0], dy - std::clamp(dy, 0.0f, 1.8f), w[2] - b.pos[2]);
            const float eye[3] = {b.pos[0], b.pos[1] + 1.2f, b.pos[2]}, to[3] = {w[0], std::max(w[1], b.pos[1] + 0.5f), w[2]};
            if (gap > std::max(e.radius, 4.0f) || !phys.line_of_sight(eye, to, b.ch, -1, static_cast<int>(vi))) continue;
            s = 0;
        } else if (v.seats[0].who == -2 && !v.team && !big) s = 0;
        // Landing craft also take passengers. Larger ships (gunboats, destroyers, carriers) are not sailed: bots man
        // their guns from within 10 m of the seat, at most 2 a ship (shortcut: guessed, so most stay in the fight).
        for (size_t k = 1; k < v.seats.size() && s < 0 && (v.team || big) && (!big || aboard < 2); ++k) {
            if (v.seats[k].who != -2 || (!boat && v.seats[k].weapon.name.empty())) continue;
            float q[3];
            seat_point(v, k, q);
            float sx = q[0] - b.pos[0], sy = q[1] - b.pos[1], sz = q[2] - b.pos[2];
            if (!big || sx * sx + sy * sy + sz * sz < 10 * 10) s = static_cast<int>(k);
        }
        if (s < 0) continue;
        if (s == 0 && (t < v.no_pilot_until || (v.plane && !runway_clear(vi)))) continue;
        if (v.plane && s == 0 && want_plane(vi) != static_cast<int>(&b - bots.data()) && want_plane(vi) >= 0) continue;
        b.want_veh = -1, b.airborne = false, b.jams = 0, b.takeoff_heading = v.plane ? takeoff_line(vi) : std::atan2(m.m[8], m.m[10]), b.takeoff_until = t + 60, b.takeoff_y = m.m[13];
        v.seats[static_cast<size_t>(s)].who = static_cast<int>(&b - bots.data()), v.team = b.team;
        b.veh = static_cast<int>(vi), b.vseat = s, b.path.clear(), b.plan.reset(), b.path_goal = -1, ++boardings;
        b.idle_since = t, gun_mans += v.fixed, std::copy(b.pos, b.pos + 3, b.board_pos);
        phys.set_character_active(b.ch, false), phys.walk(b.ch, 0, 0, false);
        if (phys.set_posture(b.ch, 0)) b.posture = 0;
        return;
    }
    // None at hand: an empty aircraft within 80 m that no other bot walks to, for at most 30 s (shortcut: guessed).
    for (size_t vi = 0; vi < vehicles.size() && b.want_veh < 0; ++vi) {
        const Veh& v = vehicles[vi];
        Mat4 m = phys.transform(v.id);
        float dx = m.m[12] - b.pos[0], dz = m.m[14] - b.pos[2];
        if (v.plane && !v.wrecked && !v.team && v.seats[0].who == -2 && t >= v.no_pilot_until && want_plane(vi) < 0 && dx * dx + dz * dz < (b.no_way ? 400.0f * 400.0f : 80.0f * 80.0f) &&
            runway_clear(vi))  // one with no way on foot to its goal looks as far as 400 m for its ride (ours)
            b.want_veh = static_cast<int>(vi), b.want_until = t + (b.no_way ? 90 : 30);
    }
    // A free fixed gun within 40 m that no other bot walks to: to its entry, for at most 20 s. Not at the base's own guns
    // only: any. shortcut: guessed (the original bots' use of stationary weapons is unread).
    for (size_t vi = 0; vi < vehicles.size() && b.want_veh < 0; ++vi) {
        const Veh& v = vehicles[vi];
        if (!v.fixed || v.wrecked || v.gone || v.team || v.seats[0].who != -2 || v.entries.empty() || want_plane(vi) >= 0) continue;
        Mat4 m = phys.transform(v.id);
        const float dx = m.m[12] - b.pos[0], dz = m.m[14] - b.pos[2];
        if (dx * dx + dz * dz >= 40 * 40) continue;
        // Only one its infantry map leads to: its entry within reach of the route's end (a bunker's slit seen from
        // outside is not; bots walked at the wall for 20 s, 601 s in 42 battles).
        const float* ep = v.entries[0].pos;
        float w[3];
        for (int k = 0; k < 3; ++k) w[k] = m.m[k] * ep[0] + m.m[4 + k] * ep[1] + m.m[8 + k] * ep[2] + m.m[12 + k];
        if (nav.n > 0) {
            // Asked once for a gun and the 8 m square the bot stands in (neither moves), and one search a step at most:
            // each takes the Vita 20 to 32 ms, and several bots near a row of guns asked in the same step (Stalingrad:
            // a frame of 150 ms). One that finds the step's search spent asks again in 3 s.
            const uint64_t key = (static_cast<uint64_t>(vi) << 40) | (static_cast<uint64_t>(static_cast<uint32_t>(b.pos[0] / 8) & 0xFFFFF) << 20) | (static_cast<uint32_t>(b.pos[2] / 8) & 0xFFFFF);
            auto known = gun_reach_.find(key);
            if (known == gun_reach_.end()) {
                if (gun_searches_ >= 1) continue;
                ++gun_searches_;
                const std::vector<float> p = nav_path(nav, b.pos[0], b.pos[2], w[0], w[2], 20000, {}, 0, 0, 1);
                known = gun_reach_.emplace(key, p.size() >= 2 && std::hypot(p[p.size() - 2] - w[0], p[p.size() - 1] - w[2]) <= std::max(v.entries[0].radius, 2.0f)).first;
            }
            if (!known->second) continue;
        }
        b.want_veh = static_cast<int>(vi), b.want_until = t + 20;
    }
    // On a ship's deck (over the sea, off the ground): to the nearest landing craft of its side with a seat free, within
    // 150 m. Without it, those who came in far along the deck from the boats walked at the shore into the ship's sides
    // (Iwo Jima, 2026-12-22). shortcut: ours; the original bots' way off a ship is unread.
    const bool on_deck = ground(b.pos[0], b.pos[2]) < info.water_level && b.pos[1] > info.water_level + 3;
    float near = 150 * 150;
    for (size_t vi = 0; vi < vehicles.size() && on_deck && b.want_veh < 0; ++vi) {
        const Veh& v = vehicles[vi];
        if (!troop_boat(v) || v.wrecked || (v.team && v.team != b.team) || !free_seat(v)) continue;
        Mat4 m = phys.transform(v.id);
        const float d2 = (m.m[12] - b.pos[0]) * (m.m[12] - b.pos[0]) + (m.m[14] - b.pos[2]) * (m.m[14] - b.pos[2]);
        if (d2 < near) near = d2, b.want_veh = static_cast<int>(vi), b.want_until = t + 40;
    }
}

// A spawn point on a ship whose deck is above it (ours float lower than the original's, for which the points were
// placed: Iwo Jima's troop ship by 1.5 m): on the deck, else those coming in there were pushed out through the hull
// into the sea. Only over the sea; on land a spawn point under a roof stays where it is.
float Game::spawn_height(const SpawnPt& sp) const {
    if (ground(sp.pos[0], sp.pos[2]) >= info.water_level || sp.pos[1] < info.water_level + 1) return sp.pos[1];
    const float in[3] = {sp.pos[0], sp.pos[1] + 0.3f, sp.pos[2]}, over[3] = {sp.pos[0], sp.pos[1] + 2.5f, sp.pos[2]};
    if (phys.line_of_sight(in, over, -1, -1, -1)) return sp.pos[1];  // room above: fine as it is
    float lo = sp.pos[1], hi = sp.pos[1] + 2.5f;  // the deck's top: from 2.5 m up, down to the first surface
    for (int k = 0; k < 16; ++k) {
        const float mid = (lo + hi) / 2, at[3] = {sp.pos[0], mid, sp.pos[2]};
        (phys.line_of_sight(over, at, -1, -1, -1) ? hi : lo) = mid;
    }
    return hi < sp.pos[1] + 2.4f ? hi : sp.pos[1];
}

bool Game::free_seat(const Veh& v) const {
    for (const Seat& st : v.seats)
        if (st.who == -2) return true;
    return false;
}

// No other vehicle in the 60 m ahead of a parked aircraft's nose, as wide as both (aircraft parked in a row on a deck
// wait for the one in front). shortcut: straight ahead only, no taxiing round obstacles.
bool Game::runway_clear(size_t vi) const {
    Mat4 m = phys.transform(vehicles[vi].id);
    float fx = m.m[8], fz = m.m[10], fl = std::sqrt(fx * fx + fz * fz);
    if (fl < 1e-3f) return true;
    fx /= fl, fz /= fl;
    for (size_t k = 0; k < vehicles.size(); ++k) {
        if (k == vi || vehicles[k].wrecked) continue;
        Mat4 o = phys.transform(vehicles[k].id);
        float rx = o.m[12] - m.m[12], rz = o.m[14] - m.m[14], along = rx * fx + rz * fz, side = std::fabs(rx * fz - rz * fx);
        if (along > 0 && along < 60 && side < (vehicles[k].len + vehicles[vi].len) * 0.5f) return false;
    }
    return true;
}

// Where a bot takes off to (ours; the original's pilots are unread): aircraft are often parked across the airfield or
// nose to tail (Wake), so the heading they stand on runs into scenery. Every 15 deg round the aircraft, the run is clear
// as far as the ground stays within 1.5 m of where it stands and above the sea, and nothing stands in the way at
// the body and both wing tips (in 25 m pieces, to 300 m). The heading it stands on wins unless it is blocked within 25 m
// (aircraft are off the ground in 35 to 60 m and placed to take off as they stand, over low things); otherwise the
// longest run does, the smaller turn among equals. On a ship: the heading it stands on (the deck is no ground).
float Game::takeoff_line(size_t vi) const {
    const Veh& v = vehicles[vi];
    const Mat4 m = phys.transform(v.id);
    const float here = std::atan2(m.m[8], m.m[10]), x0 = m.m[12], z0 = m.m[14], g0 = ground(x0, z0);
    if (m.m[13] - g0 > 4 || g0 < info.water_level) return here;  // on a deck
    const float half = std::max(4.0f, v.len * 0.5f);
    auto run = [&](float h) {
        const float dx = std::sin(h), dz = std::cos(h);
        float clear = 0;
        for (float d = 25; d <= 300; d += 25) {
            for (float s = d - 25 + 5; s <= d; s += 5) {
                const float g = ground(x0 + dx * s, z0 + dz * s);
                if (std::fabs(g - g0) > 1.5f || g < info.water_level) {
                    if (std::getenv("FLY_TRACE")) std::printf("  heading %.0f: ground %.1f (stands at %.1f) %.0f m on\n", static_cast<double>(h * 57.3f), static_cast<double>(g), static_cast<double>(g0), static_cast<double>(s));
                    return clear;
                }
            }
            for (float side : {0.0f, -half, half}) {
                const float a[3] = {x0 + dx * (d - 25) + dz * side, g0 + 1.5f, z0 + dz * (d - 25) - dx * side};
                const float e[3] = {x0 + dx * d + dz * side, g0 + 1.5f, z0 + dz * d - dx * side};
                if (!phys.line_of_sight(a, e, -1, -1, -1, v.id)) {
                    if (std::getenv("FLY_TRACE")) std::printf("  heading %.0f: something in the way %.0f to %.0f m on, side %.0f\n", static_cast<double>(h * 57.3f), static_cast<double>(d - 25), static_cast<double>(d), static_cast<double>(side));
                    return clear;
                }
            }
            clear = d;
        }
        return clear;
    };
    if (std::getenv("FLY_AROUND"))  // what stands round the aircraft: clear metres every 15 deg from its nose, at three heights
        for (float up : {0.4f, 1.2f, 2.5f}) {
            std::printf("AROUND %s %.1f m up:", v.name.c_str(), static_cast<double>(up));
            for (int k = 0; k < 24; ++k) {
                const float h = here + static_cast<float>(k) * 0.2618f, a[3] = {x0, g0 + up, z0};
                float lo = 0, hi = 40;
                const float far[3] = {x0 + std::sin(h) * hi, g0 + up, z0 + std::cos(h) * hi};
                if (!phys.line_of_sight(a, far, -1, -1, -1, v.id))
                    for (int i = 0; i < 8; ++i) {
                        const float mid = (lo + hi) / 2, e[3] = {x0 + std::sin(h) * mid, g0 + up, z0 + std::cos(h) * mid};
                        (phys.line_of_sight(a, e, -1, -1, -1, v.id) ? lo : hi) = mid;
                    }
                else lo = 40;
                std::printf(" %.0f", static_cast<double>(lo));
            }
            std::printf("\n");
        }
    float best = here, best_run = run(here);
    if (best_run < 25)
        for (int k = 1; k < 24; ++k) {
            const float turn = (k % 2 ? 1.0f : -1.0f) * static_cast<float>((k + 1) / 2) * 0.2618f, r = run(here + turn);  // nearest first
            if (r > best_run) best_run = r, best = here + turn;
        }
    if (static const bool tr = std::getenv("FLY_TRACE") != nullptr; tr)
        std::printf("LINE %s at %.0f %.0f: stands on %.0f deg, takes off on %.0f deg (%.0f m clear)\n", v.name.c_str(), static_cast<double>(x0), static_cast<double>(z0),
                    static_cast<double>(here * 57.3f), static_cast<double>(best * 57.3f), static_cast<double>(best_run));
    return best;
}

int Game::want_plane(size_t vi) const {
    for (size_t i = 0; i < bots.size(); ++i)
        if (bots[i].want_veh == static_cast<int>(vi) && !bots[i].dead) return static_cast<int>(i);
    return -1;
}

void Game::leave(Bot& b) {
    if (b.veh < 0) return;
    Veh& v = vehicles[static_cast<size_t>(b.veh)];
    Seat& st = v.seats[static_cast<size_t>(b.vseat)];
    st.who = -2;
    if (b.vseat == 0) phys.drive(v.id, 0, 0);
    phys.look(v.id, 0, 0, b.vseat);
    if (v.fixed) b.left_gun_at = game_time();
    Mat4 m = phys.transform(v.id);
    float e[3];
    for (int i = 0; i < 3; ++i) e[i] = m.m[i] * st.exit[0] + m.m[4 + i] * st.exit[1] + m.m[8 + i] * st.exit[2] + m.m[12 + i];
    // A bot leaves a fixed gun where it got in: the gun's exit (inside a bunker, at the slit) was cut off from its routes.
    // shortcut: ours; the player gets out at the exit, as the original's setSoldierExitLocation puts him.
    if (v.fixed) std::copy(b.board_pos, b.board_pos + 3, e), e[1] -= 0.5f;
    phys.place_character(b.ch, e[0], e[1] + 0.5f, e[2]);
    phys.set_character_active(b.ch, true);
    bool empty = true;
    for (const Seat& s : v.seats) empty = empty && s.who == -2;
    if (empty) v.team = 0;
    b.veh = b.vseat = -1;
}

// Landing craft at the beach, or a vehicle hopelessly stuck: everyone gets out (and boards nothing for a minute).
void Game::disembark(Veh& v, float t) {
    phys.drive(v.id, 0, 0);
    for (Seat& st : v.seats)
        if (st.who >= 0) {
            Bot& cb = bots[static_cast<size_t>(st.who)];
            leave(cb);
            cb.board_at = t + 60;
        }
}

// The player's landing craft: the bots aboard get out where the bow is in wading depth (our rule: what the original's
// passengers do is unread).
void Game::ashore(Veh& v, float t) {
    Mat4 m = phys.transform(v.id);
    const float* x = v.seats[0].exit;
    float ex = m.m[0] * x[0] + m.m[4] * x[1] + m.m[8] * x[2] + m.m[12], ez = m.m[2] * x[0] + m.m[6] * x[1] + m.m[10] * x[2] + m.m[14];
    if (ground(ex, ez) > info.water_level - 2) disembark(v, t);
}

// A crew member: the driver heads for the flag (tank map route), every armed seat turns its gun onto the target and fires.
void Game::crew(Bot& b, float t, float step, const float* target, int target_veh) {
    Veh& v = vehicles[static_cast<size_t>(b.veh)];
    Seat& st = v.seats[static_cast<size_t>(b.vseat)];
    Mat4 m = phys.transform(v.id);
    std::copy(m.m + 12, m.m + 15, b.pos);
    b.moving = false;
    if (target && !st.weapon.name.empty()) {
        if (!drawn_ && t >= v.muzzles_at) refresh_muzzles(v), v.muzzles_at = t + 0.1f;
        Mat4 mz = st.has_muzzle ? st.muzzle : m;
        float f[3] = {mz.m[8], mz.m[9], mz.m[10]}, o[3] = {mz.m[12], mz.m[13], mz.m[14]};
        float d[3] = {target[0] - o[0], target[1] - o[1], target[2] - o[2]};
        float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (dist > 1 && fl > 1e-4f) {
            float tof = dist / std::max(st.weapon.velocity, 1.0f);
            d[1] += 0.5f * kGravity * st.weapon.gravity * tof * tof;  // lead the drop
            float yaw_err = std::remainder(std::atan2(d[0], d[2]) - std::atan2(f[0], f[2]), 6.2831853f) * 57.29578f;
            float pitch_err = (std::atan2(d[1], std::sqrt(d[0] * d[0] + d[2] * d[2])) - std::asin(std::clamp(f[1] / fl, -1.0f, 1.0f))) * 57.29578f;
            // Mouse right turns right, mouse down lowers the gun (the player's mapping).
            phys.look(v.id, std::clamp(yaw_err / 10, -1.0f, 1.0f), std::clamp(-pitch_err / 5, -1.0f, 1.0f), b.vseat);
            float tol = v.plane && b.vseat == 0 ? 6.0f : 3.0f;  // a pilot's fixed guns: a wider cone (guessed)
            if (std::fabs(yaw_err) < tol && std::fabs(pitch_err) < tol && dist < 250 && t >= st.next_fire && st.ammo.take(t)) {
                st.next_fire = t + st.weapon.interval * (st.weapon.interval > 1 ? 1.0f : 2.0f);
                float l = dist;
                float dir[3] = {f[0] / fl, f[1] / fl, f[2] / fl}, pos[3], vel[3];
                l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                for (int i = 0; i < 3; ++i) pos[i] = o[i] + dir[i] / l * 1.0f, vel[i] = dir[i] / l * st.weapon.velocity;
                const WeaponDef& w = st.weapon;
                deviate(vel, bot_deviation(opt.bot_skill, 5, b.seen_at < 0 ? 0 : t - b.seen_at, st.dev.total, old_bots_), rng);
                st.dev.shot(w);
                fire(w, pos, vel, v.id, -1, b.team, static_cast<int>(&b - bots.data()));
                sounds.push_back({w.name, {pos[0], pos[1], pos[2]}, 100000 + 16 * v.id + b.vseat});
                b.last_shot = t;
            }
        }
    } else {
        phys.look(v.id, 0, 0, b.vseat);
    }
    (void)target_veh;
    if (v.fixed) {  // a gun on the ground: stays while it has something to shoot. shortcut: ours, the original's is unread
        if (target || b.idle_since <= 0) b.idle_since = t;
        else if (t - b.idle_since > 30) leave(b), b.board_at = t + 60, ++gun_leaves;  // nothing for 30 s: back on foot
        return;
    }
    if (b.vseat != 0) return;
    if (v.plane) return air_s += b.airborne ? step : 0.0f, fly(b, t, target);
    // Driving: the nearest flag its team does not hold; stop 15 m from it. Stuck: back out for 2 s.
    const ConquestFlag* goal = nullptr;
    float best = 1e30f, seems = 1e30f;
    for (const ConquestFlag& fl : game.flags) {
        float g = (fl.pos[0] - b.pos[0]) * (fl.pos[0] - b.pos[0]) + (fl.pos[2] - b.pos[2]) * (fl.pos[2] - b.pos[2]);
        // not all to the same one: each vehicle finds some flags up to 60 % farther than they are
        const float like = 1 + 0.15f * static_cast<float>((static_cast<size_t>(v.id) * 7 + static_cast<size_t>(&fl - game.flags.data()) * 13) % 5);
        if (t < b.shut_until && b.shut == static_cast<int>(&fl - game.flags.data())) continue;  // no way there
        if (fl.team != b.team && !fl.locked && g * like * like < seems) seems = g * like * like, best = g, goal = &fl;
    }
    const float* gp = goal ? goal->pos : nullptr;
    int gi = goal ? static_cast<int>(goal - game.flags.data()) : -1;
    // Nothing to take (a defending side): to the area the strategic AI orders it to, not parked at the base. shortcut: the
    // original's vehicle orders are unread; the area's vehicle position if it has one, else the infantry's.
    if (int ar = !goal && sai_on ? sai.order(static_cast<int>(&b - bots.data())) : -1; ar >= 0) {
        if (b.drive_area != ar) {
            float q[2];
            sai.order_position(ar, "tank", q);
            if (q[0] == sai.areas[static_cast<size_t>(ar)].centre[0] && q[1] == sai.areas[static_cast<size_t>(ar)].centre[1]) sai.order_position(ar, "infantry", q);
            b.drive_area = ar, b.drive_at[0] = q[0], b.drive_at[1] = ground(q[0], q[1]), b.drive_at[2] = q[1];
        }
        gp = b.drive_at, gi = static_cast<int>(game.flags.size()) + 500 + ar;
        best = (gp[0] - b.pos[0]) * (gp[0] - b.pos[0]) + (gp[2] - b.pos[2]) * (gp[2] - b.pos[2]);
    }
    bool ctf = false;
    for (const CtfFlag& e : game.ctf)  // CTF: drive to the enemy flag's base, and get out there to take it on foot
        if (e.team != b.team) {
            gp = e.base, gi = static_cast<int>(game.flags.size() + 1 + (&e - game.ctf.data())), ctf = true;
            best = (gp[0] - b.pos[0]) * (gp[0] - b.pos[0]) + (gp[2] - b.pos[2]) * (gp[2] - b.pos[2]);
        }
    bool boat = troop_boat(v);
    if (boat && gp && best < 40 * 40) return disembark(v, t);
    if (ctf && best < 15 * 15) return phys.drive(v.id, 0, 0), leave(b), b.board_at = t + 60, void();
    if (!gp || (!boat && (best < 15 * 15 || (target && !tight(tank_nav, b.pos[0], b.pos[2]))))) {  // there, or fighting: hold (landing craft keep going; nobody stops in a narrow place)
        phys.drive(v.id, 0, 0);
        return;
    }
    bool stuck = false;
    if (t >= b.check_at && t >= b.reverse_until) {  // under 2 m in 3 s
        float mx = b.pos[0] - b.check_pos[0], mz = b.pos[2] - b.check_pos[1];
        stuck = mx * mx + mz * mz < 4;
        if (stuck) ++b.jams, b.jam_at[0] = b.pos[0], b.jam_at[1] = b.pos[2];
        static const bool jam_trace = std::getenv("JAM_TRACE") != nullptr;
        if (stuck && jam_trace) {  // what a stuck driver is up against: a measurement for the jams
            const float hx = m.m[8], hz = m.m[10], ahead = ground(b.pos[0] + hx * (v.len + 3), b.pos[2] + hz * (v.len + 3)) - ground(b.pos[0], b.pos[2]);
            const InWay o = in_the_way(b.pos, hx, hz, v.wid + 0.8f, v.len + 6, b.veh, -1);
            std::printf("JAM t %.0f bot %d %s at %.0f,%.0f why %d jams %d speed %.1f rise %.1f over %.0f m, tight %d, vehicle ahead %d at %.1f, waypoint %zu of %zu\n", static_cast<double>(t),
                        static_cast<int>(&b - bots.data()), v.name.c_str(), static_cast<double>(b.pos[0]), static_cast<double>(b.pos[2]), b.why, b.jams, static_cast<double>(phys.speed(v.id)),
                        static_cast<double>(ahead), static_cast<double>(v.len + 3), tight(tank_nav, b.pos[0], b.pos[2]), o.veh, static_cast<double>(o.ahead), b.waypoint, b.path.size() / 2);
            // the solid objects nearest the nose
            std::vector<std::pair<float, const DrawItem*>> near;
            const float nx = b.pos[0] + hx * v.len, nz = b.pos[2] + hz * v.len;
            for (const DrawItem& d : scene)
                if (!d.spawned && d.skin.empty() && d.mesh.size() > 3 && d.mesh.compare(d.mesh.size() - 3, 3, ".sm") == 0)
                    if (float dd = std::hypot(d.world.m[12] - nx, d.world.m[14] - nz); dd < 12) near.push_back({dd, &d});
            std::sort(near.begin(), near.end(), [](auto& a, auto& c) { return a.first < c.first; });
            const bool clear_fwd = [&] { const float a[3] = {b.pos[0], b.pos[1] + 1.0f, b.pos[2]}, c[3] = {nx + hx * 2.5f, b.pos[1] + 1.0f, nz + hz * 2.5f}; return phys.line_of_sight(a, c, -1, -1, -1, b.veh); }();
            std::printf("    clear ahead at 1 m: %d;", clear_fwd);
            for (size_t k = 0; k < near.size() && k < 3; ++k) {
                const float ox = near[k].second->world.m[12], oz = near[k].second->world.m[14];
                const int cx = static_cast<int>(ox / tank_nav.cell), cz = static_cast<int>(oz / tank_nav.cell);
                const bool blk = tank_nav.n > 0 && cx >= 0 && cz >= 0 && cx < tank_nav.n && cz < tank_nav.n && tank_nav.blocked[static_cast<size_t>(cz) * static_cast<size_t>(tank_nav.n) + static_cast<size_t>(cx)];
                std::printf(" %s %.1f m path-map %s;", near[k].second->mesh.c_str(), static_cast<double>(near[k].first), blk ? "blocked" : "open");
            }
            std::printf("\n");
        }
        else if (std::hypot(b.pos[0] - b.jam_at[0], b.pos[2] - b.jam_at[1]) > 15) b.jams = 0;  // backing out and back in is no way on
        b.check_at = t + 3, b.check_pos[0] = b.pos[0], b.check_pos[1] = b.pos[2];
    }
    if (boat && b.jams >= 2) return disembark(v, t);  // beached (or aground): everybody out
    // Last resort, out of the player's sight: the vehicle is put on an open place of its way within 60 m.
    if (b.jams >= 4 && !boat && cur != b.veh) {
        const float eye[3] = {cam.x, cam.y, cam.z};
        auto seen = [&](float x, float y, float z) {
            const float at[3] = {x, y + 2, z};
            const float far = std::hypot(x - cam.x, z - cam.z);
            return far < 30 || (far < 400 && phys.line_of_sight(eye, at, player, -1, b.veh));
        };
        for (size_t k = b.waypoint; !seen(b.pos[0], b.pos[1], b.pos[2]) && k * 2 + 1 < b.path.size(); ++k) {
            const float x = b.path[k * 2], z = b.path[k * 2 + 1], y = ground(x, z), from[3] = {x - 12, y, z};
            if (std::hypot(x - b.pos[0], z - b.pos[2]) > 60) break;
            if (tight(tank_nav, x, z) || in_the_way(from, 1, 0, 8, 24, b.veh, -1).veh >= 0 || seen(x, y, z)) continue;
            const bool more = k * 2 + 3 < b.path.size();
            const float dir = more ? std::atan2(b.path[k * 2 + 2] - x, b.path[k * 2 + 3] - z) * 57.29578f : 0.0f;
            phys.reset_vehicle(v.id, translate(x, y + 1.5f, z) * rotation_ypr(dir, 0, 0));
            b.jams = 0, b.waypoint = k, b.reverse_until = 0, ++put;
            return;
        }
    }
    if (b.jams >= 7) {  // hopeless (parked vehicles, rocks): on foot, and no boarding for a minute
        v.no_pilot_until = t + 60, b.jams = 0;  // the crew too: a driverless vehicle keeps its team, nobody would drive it
        return disembark(v, t);
    }
    measure(b, t, 1);
    if (stuck) {  // two nose to nose do not back out for equally long
        const float back = in_the_way(b.pos, -m.m[8], -m.m[10], v.wid, v.len + 2, b.veh, -1).veh >= 0 ? 0.0f : 1.0f;  // no room behind
        b.reverse_until = t + back * (2 + 0.7f * static_cast<float>(v.id % 4)), b.replan_at = 0;
        got_stuck(b, b.pos[0] + m.m[8] * (v.len + 2), b.pos[2] + m.m[10] * (v.len + 2), 4, t);
    }
    const NavGrid& grid = boat ? boat_nav : tank_nav;
    if (grid.n > 0 && (gi != b.path_goal || (stuck && t >= b.replan_at))) {
        plan(b, grid, nullptr, b.pos[0], b.pos[2], gp[0], gp[2], {});
        b.path_goal = gi, b.replan_at = t + 5;
    }
    if (awaits_route(b) && b.waypoint * 2 + 1 >= b.path.size()) return phys.drive(v.id, 0, 0), b.check_at = std::max(b.check_at, t + 1), b.why = 4, void();
    if (b.path.empty() && grid.n > 0 && !boat) {  // another flag, or on foot if it was the only one
        if (t < b.shut_until && b.shut != gi) return disembark(v, t);
        b.shut = gi, b.shut_until = t + 60, b.path_goal = -1;
        return phys.drive(v.id, 0, 0);
    }
    float tx = gp[0], tz = gp[2];
    while (b.waypoint * 2 + 1 < b.path.size()) {
        float wx = b.path[b.waypoint * 2], wz = b.path[b.waypoint * 2 + 1];
        if ((wx - b.pos[0]) * (wx - b.pos[0]) + (wz - b.pos[2]) * (wz - b.pos[2]) > (tight(grid, b.pos[0], b.pos[2]) ? 4 * 4 : 6 * 6)) {
            tx = wx, tz = wz;
            break;
        }
        ++b.waypoint;
    }
    float heading = std::atan2(m.m[8], m.m[10]), want = std::atan2(tx - b.pos[0], tz - b.pos[2]);
    float err = std::remainder(want - heading, 6.2831853f) * 57.29578f;
    if (t < b.reverse_until) phys.drive(v.id, -1.0f, t < b.reverse_until - 1.5f ? 0.0f : (err > 0 ? -1.0f : 1.0f)), b.why = 3;  // straight back, then turning
    else {
        // A sharp turn slowly; but from standing 0.3 does not get a vehicle round (stuck turning, measured 2026-12-22): up
        // to 0.8 while under 3 m/s. shortcut: ours, the original's bot driving is unread.
        const float now_speed = phys.speed(v.id);
        float gas = std::fabs(err) < 45 ? 1.0f : std::max(0.3f, 0.8f * std::clamp(1 - std::fabs(now_speed) / 3, 0.0f, 1.0f));
        b.why = std::fabs(err) < 45 ? 0 : 5;
        // Traffic: behind one going the same way it keeps its distance; one standing or coming towards it, it passes: both
        // keep right, a standing one on the side with more room.
        const float fx = std::sin(heading), fz = std::cos(heading), speed = phys.speed(v.id);
        if (const InWay o = boat ? InWay{} : in_the_way(b.pos, fx, fz, v.wid + 0.8f, v.len + 4 + speed * 1.2f, b.veh, -1); o.veh >= 0) {
            const float gap = o.ahead - o.ahead_half - v.len;
            if (o.speed > 1) gas = std::min(gas, std::clamp((gap - 3) / 8, 0.0f, 1.0f)), b.check_at = std::max(b.check_at, t + 1), b.why = 1;
            else {
                b.why = 2;
                const float room = o.side_half + v.wid + 1.5f;
                float way = o.speed < -1 || o.side < 0 ? 1.0f : -1.0f;
                auto shut = [&](float w) {
                    const float off = o.side + w * room, x = b.pos[0] + fx * o.ahead + fz * off, z = b.pos[2] + fz * o.ahead - fx * off;
                    return tank_nav.n > 0 && tank_nav.at(static_cast<int>(x / tank_nav.cell), static_cast<int>(z / tank_nav.cell));
                };
                if (shut(way) && !shut(-way)) way = -way;
                err = std::atan2(o.side + way * room, std::max(1.0f, o.ahead - o.ahead_half)) * 57.29578f;
                gas = std::min(gas, gap < 3 && std::fabs(err) > 25 ? 0.4f : 0.7f);
            }
        }
        phys.drive(v.id, gas, std::clamp(err / 30, -1.0f, 1.0f));
    }
    (void)step;
}

// A pilot: full throttle down the runway or deck, pulling up from 30 m/s until 30 m up. Then a bank-to-turn
// autopilot toward the nearest flag its team does not hold, 100 m over the highest ground up to 5 s ahead. A target
// within 60 deg of the nose and 500 m: it points the nose at it (crew() fires the fixed guns once aligned), pulling out
// under 40 m plus 2.5 s of its sink rate. With bombs left and the target on the ground it flies over it level instead.
// Stuck for 12 s (also after coming down) or not up after 40 s: it gets out, and bots leave that aircraft alone for
// 5 minutes (shortcut: no taxiing; parked aircraft facing a wall never get off).
// shortcut: our own controller with guessed gains and heights (the original's AI flight is unread); no landing.
void Game::fly(Bot& b, float t, const float* target) {
    Veh& v = vehicles[static_cast<size_t>(b.veh)];
    Mat4 m = phys.transform(v.id);
    const float X[3] = {m.m[0], m.m[1], m.m[2]}, Z[3] = {m.m[8], m.m[9], m.m[10]}, P[3] = {m.m[12], m.m[13], m.m[14]};
    float speed = phys.speed(v.id), hl = std::sqrt(Z[0] * Z[0] + Z[2] * Z[2]);
    float fx = hl > 1e-3f ? Z[0] / hl : 0, fz = hl > 1e-3f ? Z[2] / hl : 1;
    auto floor_at = [&](float x, float z) { return std::max(ground(x, z), info.water_level); };
    float floor_h = floor_at(P[0], P[2]);
    for (float ahead = 1; ahead <= 5; ++ahead) floor_h = std::max(floor_h, floor_at(P[0] + fx * speed * ahead, P[2] + fz * speed * ahead));
    float alt = P[1] - floor_h;
    float sink = std::max(0.0f, -Z[1] * speed);  // m/s downwards along the nose
    float low = 40 + 4.0f * sink;                // pull out with room for the dive (a 60 deg dive at 60 m/s takes ~150 m)
    if (t >= b.check_at) {  // under 2 m in 3 s, four checks in a row: the take-off failed (or it came down), get out
        float mx = P[0] - b.check_pos[0], mz = P[2] - b.check_pos[1];
        b.jams = mx * mx + mz * mz < 4 ? b.jams + 1 : 0;
        b.check_at = t + 3, b.check_pos[0] = P[0], b.check_pos[1] = P[2];
        if (b.jams >= 4 || (!b.airborne && t > b.takeoff_until))
            return failed_takeoffs += !b.airborne, phys.drive(v.id, 0, 0), leave(b), v.no_pilot_until = t + 300, b.board_at = t + 60, b.jams = 0, void();
    }
    // Airborne: 8 m above where it got in and flying, or high above the ground or sea and fast (a carrier's deck is ~30 m up)
    const bool up = (P[1] > b.takeoff_y + 8 && speed > 25) || (alt > 30 && speed > 35);  // climbing away, or high (rising ground ahead: fly it)
    if (!b.airborne && up) ++sorties;
    b.airborne = b.airborne || up;
    {
        const float nose = std::asin(std::clamp(Z[1], -1.0f, 1.0f));
        b.nose_rate += ((nose - b.nose) * 60 - b.nose_rate) * 0.3f, b.nose = nose;  // shortcut: one think a 1/60 s step assumed
    }
    if (!b.airborne) {  // the take-off run (runway or deck), rudder holding the heading it got in with
        if (static const bool tr = std::getenv("FLY_TRACE") != nullptr; tr && std::fmod(t, 0.5f) < 1.0f / 60)
            std::printf("RUN %.1f bot %d %s alt %.0f rise %.1f speed %.0f nose %.0f at %.0f %.1f %.0f heading %.0f (held %.0f) ground %.1f water %.1f\n", static_cast<double>(t), static_cast<int>(&b - bots.data()), v.name.c_str(),
                        static_cast<double>(alt), static_cast<double>(P[1] - b.takeoff_y), static_cast<double>(speed), static_cast<double>(std::asin(std::clamp(Z[1], -1.0f, 1.0f)) * 57.3f),
                        static_cast<double>(P[0]), static_cast<double>(P[1]), static_cast<double>(P[2]), static_cast<double>(std::atan2(fx, fz) * 57.3f), static_cast<double>(b.takeoff_heading * 57.3f),
                        static_cast<double>(ground(P[0], P[2])), static_cast<double>(info.water_level));
        if (static const bool tr = std::getenv("FLY_TRACE") != nullptr; tr && std::fmod(t, 1.5f) < 1.0f / 60)
            for (const Veh& o : vehicles) {
                if (!o.ship || o.plane || o.wrecked || o.gone) continue;
                const Mat4 om = phys.transform(o.id);
                if (std::hypot(om.m[12] - P[0], om.m[14] - P[2]) > 150) continue;
                float ov[3];
                phys.velocity(o.id, ov);
                std::printf("  SHIP %s at %.0f %.1f %.0f heading %.0f speed %.1f, %s\n", o.name.c_str(), static_cast<double>(om.m[12]), static_cast<double>(om.m[13]), static_cast<double>(om.m[14]),
                            static_cast<double>(std::atan2(om.m[8], om.m[10]) * 57.3f), static_cast<double>(std::hypot(ov[0], ov[2])), o.seats[0].who != -2 ? "has a captain" : "no captain");
            }
        // Before it rolls fast: another vehicle moving on the line ahead (70 m, 8 m to either side; a manned aircraft
        // also standing) is waited for. Ours: two Zeros started together on Guadalcanal and met at 9 m/s, a jeep
        // crossed a Corsair's run; since 2026-12-23 such meetings destroy them.
        if (speed < 12 && !no_wait_) {
            const float lx = std::sin(b.takeoff_heading), lz = std::cos(b.takeoff_heading);
            for (const Veh& o : vehicles) {
                if (&o == &v || o.wrecked || o.gone || o.fixed || o.ship) continue;
                const Mat4 om = phys.transform(o.id);
                const float qx = om.m[12] - P[0], qz = om.m[14] - P[2], ahead = qx * lx + qz * lz, side = qx * lz - qz * lx;
                if (ahead < 3 || ahead > 70 || std::fabs(side) > 8 || std::fabs(om.m[13] - P[1]) > 6) continue;
                if (phys.speed(o.id) < 1 && !(o.plane && !o.seats.empty() && o.seats[0].who != -2)) continue;
                b.takeoff_until += 1.0f / 60, b.jams = 0, ++waited_;
                return phys.drive(v.id, 0, 0);
            }
        }
        float hold = std::remainder(b.takeoff_heading - std::atan2(fx, fz), 6.2831853f);
        // From 15 m/s (aircraft lift off by themselves about then) the stick holds the nose at 10 deg, damped by how fast it rises (the elevator is strong at take-off
        // speed: a fixed or undamped pull over-rotates off a carrier's bow and stalls)
        // Off the line by more than 12 deg: taxi round onto it first, at a walking pace
        if (std::fabs(hold) > 0.21f && speed < 20) return phys.drive(v.id, speed > 5 ? 0.0f : 0.4f, hold > 0 ? 1.0f : -1.0f, 0, 0);
        const float slow = (40 / std::max(speed, 15.0f)) * (40 / std::max(speed, 15.0f));  // the elevator bites with the square of the speed
        float rotate = std::clamp(((b.nose - 0.1745f) * 1.5f + b.nose_rate * 0.4f) * slow, -1.0f, 0.5f);  // little push: barely flying, it would sink back
        // Fast and still flat (the heavy Il-2 ran 150 m at 40 m/s with its nose at 2 deg, into Kursk's hill): pull harder
        if (speed > 28 && b.nose < 0.12f) rotate = std::min(rotate, -std::clamp(0.3f + (speed - 28) * 0.07f, 0.0f, 1.0f));
        // The rudder holds the line, gently once it flies (hard rudder rolls it over); the ailerons keep the wings level
        const float bank_now = std::asin(std::clamp(-X[1], -1.0f, 1.0f)), most = speed < 15 ? 1.0f : 0.3f;
        return phys.drive(v.id, 1, std::clamp(hold * 3, -most, most), speed < 15 ? 0.0f : rotate, speed < 15 ? 0.0f : std::clamp(-bank_now * 2, -1.0f, 1.0f));
    }
    // Objective mode: an attacker with bombs left goes for the nearest standing target (our rule; the original's
    // bombers follow the level's ai/ strategies, unread).
    float objective[3];
    if (const Seat& st0 = v.seats[0]; game.mode == 5 && b.team == attacker_ && !st0.alt.name.empty() && st0.alt_ammo.rounds > 0) {
        float tb = 1e30f;
        for (const Target& tg : targets_) {
            float g = (tg.centre(0) - P[0]) * (tg.centre(0) - P[0]) + (tg.centre(2) - P[2]) * (tg.centre(2) - P[2]);
            if (!tg.down && g < tb) tb = g, objective[0] = tg.centre(0), objective[1] = tg.lo[1], objective[2] = tg.centre(2);
        }
        if (tb < 1e30f) target = objective;
    }
    float goal[3] = {P[0] + fx * 100, P[1], P[2] + fz * 100}, best = 1e30f;
    for (const ConquestFlag& f : game.flags) {
        float g = (f.pos[0] - P[0]) * (f.pos[0] - P[0]) + (f.pos[2] - P[2]) * (f.pos[2] - P[2]);
        if (f.team != b.team && g < best) best = g, std::copy(f.pos, f.pos + 3, goal);
    }
    float d[3] = {goal[0] - P[0], goal[1] - P[1], goal[2] - P[2]};
    float want_pitch = std::clamp((100 - alt) * 0.01f, -0.25f, 0.35f);  // nose up, radians
    bool attack = false, bomb_run = false;
    if (target) {
        float e[3] = {target[0] - P[0], target[1] - P[1], target[2] - P[2]};
        float dist = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
        float off = std::remainder(std::atan2(e[0], e[2]) - std::atan2(fx, fz), 6.2831853f);
        const Seat& st0 = v.seats[0];
        bomb_run = !st0.alt.name.empty() && st0.alt_ammo.rounds > 0 && target[1] - floor_at(target[0], target[2]) < 4;
        if (bomb_run) std::copy(e, e + 3, d);  // bombs on a ground target: fly over it level, the drop below releases them
        else if (dist < 500 && alt > low && std::fabs(off) < 1.05f)
            attack = true, std::copy(e, e + 3, d), want_pitch = std::max(-0.5f, std::atan2(e[1], std::sqrt(e[0] * e[0] + e[2] * e[2])));  // dives to 30 deg
    }
    // Another aircraft in the air close ahead (120 m, within 30 m to the side and 25 m in height): break off, turning to
    // the side it is not on and away from it in height. Ours: attack runs flew straight into their targets, and since
    // 2026-12-23 that destroys both. The original's pilots are unread.
    static const bool no_avoid = std::getenv("NO_AVOID") != nullptr;
    for (const Veh& o : vehicles) {
        if (no_avoid || !o.plane || o.wrecked || &o == &v) continue;
        const Mat4 om = phys.transform(o.id);
        const float q[3] = {om.m[12] - P[0], om.m[13] - P[1], om.m[14] - P[2]};
        const float ahead = q[0] * fx + q[2] * fz, side = q[0] * fz - q[2] * fx;  // side: + to the right
        if (ahead < 0 || ahead > 120 || std::fabs(side) > 30 || std::fabs(q[1]) > 25) continue;
        if (om.m[13] - floor_at(om.m[12], om.m[14]) < 8) continue;  // standing or rolling on the ground
        const float s = side > 0 ? 1.0f : -1.0f;
        attack = bomb_run = false;
        d[0] = fx - s * fz, d[1] = 0, d[2] = fz + s * fx;
        want_pitch = q[1] > 0 ? std::min(want_pitch, alt > low + 30 ? -0.15f : 0.0f) : std::max(want_pitch, 0.25f);
        ++avoided_;
        break;
    }
    if (alt < low) want_pitch = std::max(want_pitch, 0.3f);
    float err = std::remainder(std::atan2(d[0], d[2]) - std::atan2(fx, fz), 6.2831853f);  // + target to the right
    float roll_now = std::asin(std::clamp(-X[1], -1.0f, 1.0f)), pitch_now = std::asin(std::clamp(Z[1], -1.0f, 1.0f));
    // Banks up to 45 deg (70 attacking), wings level while low or while the nose sinks well under where it should be.
    bool sinking = pitch_now < want_pitch - 0.3f;
    float bank = attack ? 0.95f : 0.8f;  // 55 deg attacking: steeper, the nose falls through under the original's wings
    float gain = attack ? 3.0f : bomb_run ? 4.0f : 1.5f;  // a bomb run lines up tightly
    // Slow (under 35 m/s; they stop flying at 15 to 24): wings level and the nose down to the horizon or under it, to get
    // the speed back before anything else, unless the ground is near.
    const bool slow = speed < 35;
    if (slow && alt >= low) want_pitch = std::min(want_pitch, -0.1f);
    float want_roll = alt < low || sinking || slow ? 0.0f : std::clamp(err * gain, -bank, bank);
    float roll = std::clamp((want_roll - roll_now) * 2, -1.0f, 1.0f);
    // Bombs: released when their fall (no drag) lands them within 20 m of a target on the ground. shortcut: guessed.
    if (Seat& st = v.seats[0]; target && !st.alt.name.empty() && target[1] - floor_at(target[0], target[2]) < 4) {
        float vel[3];
        phys.velocity(v.id, vel);
        float h = P[1] - 1.5f - target[1], disc = vel[1] * vel[1] + 2 * kGravity * h;
        if (h > 5 && disc >= 0) {
            float tf = (vel[1] + std::sqrt(disc)) / kGravity, ix = P[0] + vel[0] * tf - target[0], iz = P[2] + vel[2] * tf - target[2];
            if (ix * ix + iz * iz < 20 * 20 && drop(v, st, t, b.team)) ++bombs;
        }
    }
    float pull = (want_pitch - pitch_now) * 3 - b.nose_rate * 0.4f + 1.2f * (1 - std::cos(roll_now));  // damped; banked: more pull holds the height
    if (static const bool tr = std::getenv("FLY_TRACE") != nullptr; tr && std::fmod(t, 2.0f) < 1.0f / 60)
        std::printf("FLY %.0f bot %d %s alt %.0f speed %.0f nose %.0f bank %.0f want %.0f/%.0f%s\n", static_cast<double>(t), static_cast<int>(&b - bots.data()), v.name.c_str(),
                    static_cast<double>(alt), static_cast<double>(speed), static_cast<double>(pitch_now * 57.3f), static_cast<double>(roll_now * 57.3f),
                    static_cast<double>(want_pitch * 57.3f), static_cast<double>(want_roll * 57.3f), attack ? " attack" : bomb_run ? " bombing" : "");
    float pitch = std::clamp(-pull, -1.0f, 1.0f);
    phys.drive(v.id, 1, slow ? 0.0f : std::clamp(err * (bomb_run ? 4.0f : 1.0f), -0.4f, 0.4f), pitch, roll);  // little rudder: it skids the speed away
}

void Game::think(float t, float step) {
    auto mark = std::chrono::steady_clock::now();
    float longest = 0;
    auto lap = [&](const char* what) {
        const auto now_at = std::chrono::steady_clock::now();
        const float ms = std::chrono::duration<float, std::milli>(now_at - mark).count();
        if (ms > longest) longest = ms, slow = what;
        if (ms > this->longest.second) this->longest = {what, ms};
        auto at = std::find_if(spent.begin(), spent.end(), [&](const auto& s) { return s.first == what; });
        if (at == spent.end()) spent.push_back({what, ms});
        else at->second += ms;
        mark = now_at;
    };
    move_spawns();
    if (sai_on && !game.winner) {
        std::vector<Sai::Unit> units;
        for (size_t i = 0; i < bots.size(); ++i)
            if (!bots[i].dead) units.push_back({static_cast<int>(i), bots[i].team, bots[i].pos[0], bots[i].pos[2]});
        if (player >= 0 && !player_dead) {
            float p[3];
            phys.character_position(player, p);
            units.push_back({-1, team, p[0], p[2]});  // seen, never ordered
        }
        std::vector<Sai::ControlPoint> cps;
        for (const ConquestFlag& f : game.flags) cps.push_back({f.pos[0], f.pos[2], f.team});
        std::string was[3] = {"", sai.strategy(1), sai.strategy(2)};
        sai.update(t, units, cps, game.tickets.data(), rng);
        for (int tm = 1; tm <= 2; ++tm)
            if (sai.strategy(tm) != was[tm]) std::printf("team %d strategy: %s\n", tm, sai.strategy(tm).c_str());
    }
    lap("strategy");
    auto owned_spawn = [&](int tm, int who) -> const SpawnPt* {
        std::vector<const SpawnPt*> c;
        if (who == 1 && spawn_group_ >= 0)  // the group the player chose, while its team holds it
            for (const SpawnPt& sp : spawn_points)
                if (spawn_key(sp) == spawn_group_ && spawn_team(sp, who) == tm) c.push_back(&sp);
        if (c.empty())
            for (const SpawnPt& sp : spawn_points)
                if (spawn_team(sp, who) == tm) c.push_back(&sp);
        return c.empty() ? nullptr : c[std::uniform_int_distribution<size_t>(0, c.size() - 1)(rng)];
    };
    if (player >= 0 && player_dead && deploy_ && t >= respawn_at && !game.winner)
        if (const SpawnPt* sp = owned_spawn(team, 1)) {
            phys.place_character(player, sp->pos[0], spawn_height(*sp) + 0.2f, sp->pos[2]);
            phys.set_character_active(player, true);
            if (sp->para && chute_k > 0) phys.open_parachute(player, chute_k);
            player_dead = false, lived_ = true, first_person = fp_parts > 0 && !opt.shot, player_hp = player_full(), cam.yaw = sp->yaw * 3.14159265f / 180.0f;
            local_kill.clear();
            refill_loadout();
            if (phys.set_posture(player, 0)) posture = 0, lying = false;
            std::printf("respawned\n");
        }
    // A wave comes in six a step, the rest in the next steps (a wave of 30 within 0.17 s): all in one step took the
    // Vita 25 to 28 ms of it (Omaha Beach, Stalingrad, 2026-12-24). Ours; the original puts a wave in at once.
    int came_in = 0;
    gun_searches_ = 0;
    for (Bot& b : bots) {
        if (!b.dead && b.veh < 0) phys.character_position(b.ch, b.pos);
        if (!b.dead && b.born_at == 0 && b.born[0] == 0 && b.born[2] == 0) std::copy(b.pos, b.pos + 3, b.born);
        if (!b.dead || t < next_wave(b.died_at) || game.winner || came_in >= 6) continue;
        const SpawnPt* sp = owned_spawn(b.team, 2);
        if (!sp) continue;
        ++came_in;
        phys.place_character(b.ch, sp->pos[0], spawn_height(*sp) + 0.2f, sp->pos[2]);
        phys.set_character_active(b.ch, true);
        if (sp->para && chute_k > 0) phys.open_parachute(b.ch, chute_k);
        b.dead = false, b.hp = hitpoints(b.tmpl), b.yaw = sp->yaw, b.target = -2, b.seen_at = -1;
        b.ammo = Ammo::full(b.weapon), b.grenades = Ammo::full(b.grenade), b.side_ammo = Ammo::full(b.sidearm);
        b.dev = {};
        b.mines = Ammo::full(b.mine), b.packs = Ammo::full(b.pack);
        if (phys.set_posture(b.ch, 0)) b.posture = 0;
        b.veh = b.vseat = -1, b.want_veh = -1, b.path.clear(), b.plan.reset(), b.path_goal = -1;
        std::copy(sp->pos, sp->pos + 3, b.pos);
        std::copy(sp->pos, sp->pos + 3, b.born), b.born_at = t;
    }
    lap("spawning");
    float ppos[3] = {};
    int pveh = -1;
    bool palive = player >= 0 && !player_dead;
    if (palive && cur >= 0) {
        Mat4 m = phys.transform(vehicles[static_cast<size_t>(cur)].id);
        ppos[0] = m.m[12], ppos[1] = m.m[13] + 1, ppos[2] = m.m[14], pveh = vehicles[static_cast<size_t>(cur)].id;
    } else if (palive) {
        phys.character_position(player, ppos);
        ppos[1] += posture == 2 ? 0.3f : posture == 1 ? 0.8f : 1.2f;
    }
    std::normal_distribution<float> err(0.0f, 0.035f);
    // Only so many look round in one step, or all of them fall into the same one (0.3 s are at least 9 steps).
    const size_t kLooks = bots.size() / 8 + 1;
    size_t looks = 0, ways = 0;  // ways: one stuck soldier looks for its way out per step
    felt_out_ = 0;
    way_outdoors(nullptr, -1);
    heard_now_.swap(heard_), heard_.clear();
    for (size_t bi = 0; bi < bots.size(); ++bi) {
        Bot& b = bots[bi];
        lap("a soldier on foot");
        if (b.dead) continue;
        if (game.winner) {
            phys.walk(b.ch, 0, 0, false), b.moving = false;
            continue;
        }
        float eye[3] = {b.pos[0], b.pos[1] + body_height(b.posture) - 0.2f, b.pos[2]};
        int own_veh = b.veh >= 0 ? vehicles[static_cast<size_t>(b.veh)].id : -1;
        if (b.veh >= 0) seat_point(vehicles[static_cast<size_t>(b.veh)], static_cast<size_t>(b.vseat), eye);
        else b.dev.update(b.weapon, b.posture, b.moving, false, !phys.character_on_ground(b.ch), step * 30);
        auto aim_point = [&](int who, float out[3], int& ch, int& veh) {
            if (who == -1) return std::copy(ppos, ppos + 3, out), ch = cur >= 0 ? -1 : player, veh = pveh, void();
            const Bot& o = bots[static_cast<size_t>(who)];
            if (o.veh >= 0) {  // crew: aim at the vehicle
                const Veh& ov = vehicles[static_cast<size_t>(o.veh)];
                Mat4 om = phys.transform(ov.id);
                return out[0] = om.m[12], out[1] = om.m[13] + 1, out[2] = om.m[14], ch = -1, veh = ov.id, void();
            }
            out[0] = o.pos[0], out[1] = o.pos[1] + body_height(o.posture) * 0.65f, out[2] = o.pos[2], ch = o.ch, veh = -1;
        };
        if (t >= b.next_look && looks < kLooks) {  // nearest visible opponent; line of sight checked for the three nearest
            ++looks, b.next_look = t + 0.3f, b.target = -2;
            std::vector<std::pair<float, int>> cand;
            auto d2 = [&](const float* q) {
                return (q[0] - b.pos[0]) * (q[0] - b.pos[0]) + (q[1] - b.pos[1]) * (q[1] - b.pos[1]) + (q[2] - b.pos[2]) * (q[2] - b.pos[2]);
            };
            if (palive && team != b.team) cand.push_back({d2(ppos), -1});
            for (size_t oi = 0; oi < bots.size(); ++oi)
                if (!bots[oi].dead && bots[oi].team != b.team) cand.push_back({d2(bots[oi].pos), static_cast<int>(oi)});
            std::sort(cand.begin(), cand.end());
            // A soldier on foot leaves alone a vehicle its weapon barely hurts (rifles against tanks and half-tracks),
            // else it stands and fires at it for good instead of running for its flag.
            // shortcut: "barely" = more than 10 hits to destroy it, guessed; the original AI's rule is unread.
            auto harmless = [&](int who) {
                int vi = who == -1 ? cur : bots[static_cast<size_t>(who)].veh;
                if (b.veh >= 0 || vi < 0 || b.weapon.name.empty()) return false;
                const Veh& v = vehicles[static_cast<size_t>(vi)];
                float hit = damage.damage(b.weapon.material, v.material) +
                            (b.weapon.material2 >= 0 ? damage.damage(b.weapon.material2, v.material) : 0.0f);
                return hit * 10 < v.hp;
            };
            cand.erase(std::remove_if(cand.begin(), cand.end(), [&](const auto& c) { return harmless(c.second); }), cand.end());
            // Sight, as the original's BotMain::sense: only what lies in a frustum along the bot's own view (a soldier's
            // facing, a crew's gun or else its vehicle's nose), out to the level's view distance; the nearest first,
            // known at once when a ray to it is clear. A soldier on foot takes on only what is within 0.9 x his
            // weapon's maxRange (BBPFireInfantery's gate), where the weapon has an AI template.
            // guessed: the frustum's angle, 45 degrees to each side (the original's table of angles, three by depth,
            // is unread), with 1 m more for the target's own size; three rays a look.
            // shortcut: pilots still see all round, 400 m (800 m with bombs left, room to line up a run), guessed.
            bool pilot = b.veh >= 0 && b.vseat == 0 && vehicles[static_cast<size_t>(b.veh)].plane;
            const Seat* ps = pilot ? &vehicles[static_cast<size_t>(b.veh)].seats[0] : nullptr;
            float range = !pilot ? (old_bots_ ? 120.0f : view_distance_) : !ps->alt.name.empty() && ps->alt_ammo.rounds > 0 ? 800.0f : 400.0f;
            float face[3] = {std::sin(b.yaw * 0.01745329f), 0, std::cos(b.yaw * 0.01745329f)};
            if (old_bots_) {
            } else if (b.veh < 0) {
                if (const AiWeapon* w = ai_weapon(b.weapon); w && w->max_range > 0) range = std::min(range, 0.9f * w->max_range);
            } else if (!pilot) {
                const Veh& bv = vehicles[static_cast<size_t>(b.veh)];
                const Seat& st = bv.seats[static_cast<size_t>(b.vseat)];
                const Mat4 m = st.has_muzzle ? st.muzzle : phys.transform(bv.id);
                const float l = std::max(1e-4f, std::sqrt(m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10]));
                face[0] = m.m[8] / l, face[1] = m.m[9] / l, face[2] = m.m[10] / l;
            }
            auto in_view = [&](const float q[3]) {
                const float d[3] = {q[0] - eye[0], q[1] - eye[1], q[2] - eye[2]};
                return d[0] * face[0] + d[1] * face[1] + d[2] * face[2] + 1.0f >= 0.7071f * std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            };
            for (size_t c = 0, rays = 0; c < cand.size() && rays < 3 && cand[c].first < range * range; ++c) {
                float q[3];
                int ch, veh;
                aim_point(cand[c].second, q, ch, veh);
                if (!pilot && !old_bots_ && !in_view(q)) continue;
                ++rays;
                if (phys.line_of_sight(eye, q, b.ch, ch, veh, own_veh)) {
                    b.target = cand[c].second;
                    break;
                }
            }
        }
        if (b.target == -1 && !palive) b.target = -2;
        if (b.target >= 0 && bots[static_cast<size_t>(b.target)].dead) b.target = -2;
        if (b.veh >= 0) {
            float q[3];
            int ch = -1, veh = -1;
            if (b.target != -2) aim_point(b.target, q, ch, veh), b.seen_at = b.seen_at < 0 ? t : b.seen_at;
            else b.seen_at = -1;
            lap("looking round");
            crew(b, t, step, b.target != -2 ? q : nullptr, veh);
            lap("a vehicle's crew");
            continue;
        }
        lap("looking round");
        lay_charges(b, bi, t);
        if (b.target != -2) {
            float q[3];
            int ch, veh;
            aim_point(b.target, q, ch, veh);
            float d[3] = {q[0] - eye[0], q[1] - eye[1], q[2] - eye[2]}, dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (b.seen_at < 0) b.seen_at = t;
            b.yaw = std::atan2(d[0], d[2]) * 57.29578f, b.moving = false;
            phys.walk(b.ch, 0, 0, false);
            // shortcut: in a fight scouts lie down and the others crouch (the original AI's choice is unread)
            if (int want = b.kit == 0 ? 2 : 1; b.posture != want && phys.set_posture(b.ch, want)) b.posture = want;
            b.ammo.tick(t, b.weapon), b.side_ammo.tick(t, b.sidearm);
            bool side = on_sidearm(b, t);
            const WeaponDef& gun = side ? b.sidearm : b.weapon;
            Ammo& gun_ammo = side ? b.side_ammo : b.ammo;
            if (bool r = gun_ammo.reloading(t); r && !b.was_reloading) sounds.push_back({gun.name, {b.pos[0], b.pos[1] + 1.5f, b.pos[2]}, static_cast<int>(bi), true});
            b.was_reloading = gun_ammo.reloading(t);
            // A grenade at soldiers 12-35 m away, at most every 8 s (guessed): the low arc that lands on them.
            float hd = std::sqrt(d[0] * d[0] + d[2] * d[2]), v = b.grenade.velocity, gr = kGravity;
            float disc = v * v * v * v - gr * (gr * hd * hd + 2 * d[1] * v * v);
            if (!b.grenade.name.empty() && veh < 0 && hd > 12 && hd < 35 && disc > 0 && t >= b.next_grenade && t - b.seen_at > 1.5f &&
                b.grenades.take(t)) {
                b.next_grenade = t + 8;
                float tan_a = (v * v - std::sqrt(disc)) / (gr * hd), ca = 1 / std::sqrt(1 + tan_a * tan_a), sa = tan_a * ca;
                float dir[3] = {d[0] / hd * ca + err(rng), sa + err(rng), d[2] / hd * ca + err(rng)}, pos[3], vel[3];
                for (int i = 0; i < 3; ++i) pos[i] = eye[i] + dir[i] * 0.5f, vel[i] = dir[i] * v;
                fire(b.grenade, pos, vel, -1, b.ch, b.team, static_cast<int>(&b - bots.data()));
                sounds.push_back({b.grenade.name, {pos[0], pos[1], pos[2]}, static_cast<int>(bi)});
                ++grenades_thrown;
                continue;
            }
            if (dist > 0.5f && t - b.seen_at > 0.7f && t >= b.next_fire && !gun.name.empty() && gun_ammo.take(t, gun.interval)) {
                b.next_fire = t + 2 * gun.interval;
                float dir[3] = {d[0] / dist, d[1] / dist, d[2] / dist};
                float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), pos[3], vel[3];
                for (int i = 0; i < 3; ++i) pos[i] = eye[i] + dir[i] / l * 0.6f, vel[i] = dir[i] / l * gun.velocity;
                const AiWeapon* aw = ai_weapon(gun);  // weaponTemplate.deviation: 5 unless it says otherwise (the sniper rifles: 2)
                ++bot_shots_, bot_shot_range_ += dist;
                deviate(vel, bot_deviation(opt.bot_skill, aw ? aw->deviation : lower(gun.name).find("sniper") != std::string::npos ? 2.0f : 5.0f, t - b.seen_at, b.dev.total, old_bots_), rng);
                b.dev.shot(gun);
                fire(gun, pos, vel, -1, b.ch, b.team, static_cast<int>(&b - bots.data()));
                effect(gun.muzzle, pos, dir, false);
                b.last_shot = t;
                sounds.push_back({gun.name, {pos[0], pos[1], pos[2]}, static_cast<int>(bi)});
            }
            continue;
        }
        b.seen_at = -1;
        // Hearing, as the original's (BotManager::actionHearing, BBScout): an enemy's shot within its weapon's
        // setSoundSphereRadius is missed with a chance of 0.01 at no distance to 0.15 at the radius; a bot hears
        // nothing for 3 s after a shot of its own. Heard, it draws a look at its place; so does a hit (above).
        // guessed (the original weighs this against its other urges by curves that are unread): it always looks, for
        // kScoutLook seconds, standing, at most every 5 s for sounds, and not at what its view already covers or
        // lies beyond its sight.
        if (now >= b.next_scout && now >= b.scout_until && now - b.last_shot > 3 && !old_bots_)
            for (const Heard& h : heard_now_) {
                if (h.team == b.team) continue;
                const float dx = h.pos[0] - b.pos[0], dz = h.pos[2] - b.pos[2], far = std::hypot(dx, dz);
                if (far >= h.radius || far > view_distance_ || far < 1) continue;
                const float yaw = b.yaw * 0.01745329f;
                if ((dx * std::sin(yaw) + dz * std::cos(yaw)) / far >= 0.7071f) continue;
                if (std::uniform_real_distribution<float>(0, 1)(rng) < 0.01f + 0.14f * far / h.radius) continue;
                b.scout_yaw = std::atan2(dx, dz) * 57.29578f, b.scout_until = now + kScoutLook, b.next_scout = now + 5;
                break;
            }
        if (now < b.scout_until) {
            b.yaw = b.scout_yaw, b.moving = false;
            phys.walk(b.ch, 0, 0, false);
            continue;
        }
        if (b.posture != 0 && phys.set_posture(b.ch, 0)) b.posture = 0;  // up again to move on
        board(b, t);
        lap("boarding");
        if (b.veh >= 0) continue;
        // The flag it already runs for, while it can still take it; else the nearest one its team does not hold
        // (two flags at about the same distance would otherwise swap goals every step).
        const ConquestFlag* goal = nullptr;
        float best = 1e30f;
        if (b.path_goal >= 0 && static_cast<size_t>(b.path_goal) < game.flags.size()) {
            const ConquestFlag& f = game.flags[static_cast<size_t>(b.path_goal)];
            if (f.team != b.team && !f.locked)
                goal = &f, best = (f.pos[0] - b.pos[0]) * (f.pos[0] - b.pos[0]) + (f.pos[2] - b.pos[2]) * (f.pos[2] - b.pos[2]);
        }
        for (const ConquestFlag& f : game.flags) {
            float g = (f.pos[0] - b.pos[0]) * (f.pos[0] - b.pos[0]) + (f.pos[2] - b.pos[2]) * (f.pos[2] - b.pos[2]);
            if (!goal && f.team != b.team && !f.locked && g < best) best = g, goal = &f;
        }
        float gpos[3] = {}, arrive = 8;
        int gi = -1;
        if (goal) std::copy(goal->pos, goal->pos + 3, gpos), gi = static_cast<int>(goal - game.flags.data());
        // Strategic AI order: its area's control point while the team does not hold it (ours: the order position may
        // lie outside the flag radius), else a point in the area, as the server's order: a random one open on the
        // infantry path-finding map (20 tries), else the area's Infantry order position; reached within 0.25 x the
        // area's extent + 1 m. shortcut: the server's points span -0.5 to +0.3 of the extent (read as is, unexplained);
        // ours are centred.
        if (int ar = sai_on ? sai.order(static_cast<int>(&b - bots.data())) : -1; ar >= 0) {
            const Sai::Area& a = sai.areas[static_cast<size_t>(ar)];
            const ConquestFlag* cf = a.cp >= 0 && static_cast<size_t>(a.cp) < game.flags.size() ? &game.flags[static_cast<size_t>(a.cp)] : nullptr;
            if (cf && cf->team != b.team && !cf->locked) {
                std::copy(cf->pos, cf->pos + 3, gpos), gi = static_cast<int>(cf - game.flags.data()), arrive = 8;
            } else {
                // Holding it: every 15 to 35 s on to another place in it, not a statue at the spawn point. shortcut: ours, the
                // original's guard behaviour is unread.
                if (b.order_area == ar && !b.moving && t >= b.patrol_at) b.order_area = -1, b.patrol = true;
                if (b.order_area != ar) {
                    b.patrol = b.patrol && b.order_area == -1;
                    b.patrol_at = t + 15 + std::uniform_real_distribution<float>(0, 20)(rng);
                    b.order_area = ar;
                    sai.order_position(ar, "infantry", b.order_at);
                    std::uniform_real_distribution<float> u(-1, 1);
                    for (int k = 0; k < 20 && nav.n > 0; ++k) {
                        float x = a.centre[0] + a.half[0] * u(rng), z = a.centre[1] + a.half[1] * u(rng);
                        if (!nav.at(static_cast<int>(x / nav.cell), static_cast<int>(z / nav.cell))) {
                            b.order_at[0] = x, b.order_at[1] = z;
                            break;
                        }
                    }
                }
                const float* q = b.order_at;
                gpos[0] = q[0], gpos[1] = ground(q[0], q[1]), gpos[2] = q[1];
                arrive = b.patrol ? 3.0f : 0.5f * std::min(a.half[0], a.half[1]) + 1;
                gi = static_cast<int>(game.flags.size() + depots.size() + vehicles.size() + bots.size()) + 1000 + ar;
            }
            best = (gpos[0] - b.pos[0]) * (gpos[0] - b.pos[0]) + (gpos[2] - b.pos[2]) * (gpos[2] - b.pos[2]);
            goal = cf;
        }
        // TDM: flags only move spawns, so it hunts the nearest living enemy instead (shortcut: our rule, the original
        // bots' TDM strategy is unread); its route is replanned every 5 s as the enemy moves.
        bool hunting = false;
        if (game.mode == 3) {
            float hb = 1e30f;
            int hi = -1;
            auto consider = [&](const float* q, int id) {
                float g = (q[0] - b.pos[0]) * (q[0] - b.pos[0]) + (q[2] - b.pos[2]) * (q[2] - b.pos[2]);
                if (g < hb) hb = g, hi = id, std::copy(q, q + 3, gpos);
            };
            for (const Bot& e : bots)
                if (!e.dead && e.team != b.team) consider(e.pos, static_cast<int>(&e - bots.data()));
            if (player >= 0 && !player_dead && team != b.team) {
                float q[3];
                phys.character_position(player, q);
                consider(q, static_cast<int>(bots.size()));
            }
            if (hi >= 0) hunting = true, best = hb, arrive = 15, gi = static_cast<int>(game.flags.size() + depots.size() + vehicles.size()) + hi;
        }
        // CTF: a carrier runs home; every third bot goes for its own flag while it is away (to return it or catch the
        // carrier), the rest for the enemy flag. shortcut: our rule, the original bots' CTF strategy is unread.
        for (size_t k = 0; k < game.ctf.size(); ++k) {
            const CtfFlag& own = game.ctf[k];
            if (own.team != b.team) continue;
            int bi = static_cast<int>(&b - bots.data()), id = static_cast<int>(game.flags.size() + depots.size() + vehicles.size() + bots.size()) + 1;
            const CtfFlag* to = nullptr;
            if (game.carrying(bi) >= 0) to = &own, std::copy(own.base, own.base + 3, gpos), arrive = 1;
            else if (!own.home && own.carrier != bi && bi % 3 == 0) to = &own, std::copy(own.pos, own.pos + 3, gpos), arrive = 1;
            else
                for (const CtfFlag& e : game.ctf)
                    if (e.team != b.team && e.carrier != bi) to = &e, std::copy(e.pos, e.pos + 3, gpos), arrive = 1;
            if (!to) break;
            hunting = true, gi = id + static_cast<int>(to - game.ctf.data());
            best = (gpos[0] - b.pos[0]) * (gpos[0] - b.pos[0]) + (gpos[2] - b.pos[2]) * (gpos[2] - b.pos[2]);
            break;
        }
        // Objective mode: attackers go for the nearest standing target (to its side), defenders guard it from 20 m.
        // shortcut: our rule, the original bots' objective strategy (the level ai/ files) is unread.
        if (game.mode == 5 && attacker_) {
            const Target* to = nullptr;
            float tb = 1e30f;
            for (const Target& tg : targets_) {
                float g = (tg.centre(0) - b.pos[0]) * (tg.centre(0) - b.pos[0]) + (tg.centre(2) - b.pos[2]) * (tg.centre(2) - b.pos[2]);
                if (!tg.down && g < tb) tb = g, to = &tg;
            }
            if (to) {
                gpos[0] = to->centre(0), gpos[1] = to->lo[1], gpos[2] = to->centre(2), best = tb, hunting = false;
                arrive = (b.team == attacker_ ? 2.0f : 20.0f) + std::max(to->hi[0] - to->lo[0], to->hi[2] - to->lo[2]) / 2;
                gi = static_cast<int>(game.flags.size() + depots.size() + vehicles.size() + bots.size()) + 100 + static_cast<int>(to - targets_.data());
            }
        }
        // Out of spare magazines: to the nearest depot of its team that has its ammunition, and wait there until full.
        bool dry = !b.ammo.unlimited && b.ammo.spare == 0 && b.ammo.rounds < std::max(1, b.weapon.mag_size / 2);
        if (int di = dry ? nearest_depot(b.pos, b.team, b.weapon) : -1; di >= 0) {
            const Depot& d = depots[static_cast<size_t>(di)];
            std::copy(d.pos, d.pos + 3, gpos), gi = static_cast<int>(game.flags.size()) + di, arrive = d.radius * 0.7f;
            best = (gpos[0] - b.pos[0]) * (gpos[0] - b.pos[0]) + (gpos[2] - b.pos[2]) * (gpos[2] - b.pos[2]);
        }
        if (b.want_veh >= 0) {  // still free: walk to it (board() gets in within reach)
            const Veh& v = vehicles[static_cast<size_t>(b.want_veh)];
            Mat4 vm = phys.transform(v.id);
            if (t > b.want_until) b.want_veh = -1, b.board_at = t + 60;  // not reached in 30 s
            else if (troop_boat(v) ? v.wrecked || (v.team && v.team != b.team) || !free_seat(v) : v.wrecked || v.team || v.seats[0].who != -2) b.want_veh = -1;
            else if (v.fixed && b.jams >= 2) b.want_veh = -1, b.board_at = t + 60;  // no way to it (a bunker's slit from outside)
            else if (v.fixed && !v.entries.empty()) {  // a gun: to its entry point
                const float* e = v.entries[0].pos;
                for (int k = 0; k < 3; ++k) gpos[k] = vm.m[k] * e[0] + vm.m[4 + k] * e[1] + vm.m[8 + k] * e[2] + vm.m[12 + k];
                arrive = 1;
                gi = static_cast<int>(game.flags.size() + depots.size()) + b.want_veh;
                best = (gpos[0] - b.pos[0]) * (gpos[0] - b.pos[0]) + (gpos[2] - b.pos[2]) * (gpos[2] - b.pos[2]);
                b.board_at = std::min(b.board_at, t + 0.5f);
            } else {
                gpos[0] = vm.m[12], gpos[1] = vm.m[13], gpos[2] = vm.m[14], arrive = 3;
                gi = static_cast<int>(game.flags.size() + depots.size()) + b.want_veh;
                best = (gpos[0] - b.pos[0]) * (gpos[0] - b.pos[0]) + (gpos[2] - b.pos[2]) * (gpos[2] - b.pos[2]);
                b.board_at = std::min(b.board_at, t + 0.5f);
            }
        }
        b.moving = gi >= 0 && best > arrive * arrive;
        if (static const char* tr = std::getenv("BOT_TRACE"); tr && static_cast<int>(&b - bots.data()) == std::atoi(tr) && t >= trace_next2_ && (trace_next2_ = t + 2) > 0)
            std::printf("TRACE2 %.0f s: goal %d at %.0f %.0f, far %.0f, arrive %.0f, moving %d, awaits %d, route %zu at %zu, want_veh %d, target %d\n", static_cast<double>(t), gi, static_cast<double>(gpos[0]),
                        static_cast<double>(gpos[2]), static_cast<double>(std::sqrt(best)), static_cast<double>(arrive), b.moving, awaits_route(b), b.path.size() / 2, b.waypoint, b.want_veh, b.target);
        if (static const char* tr = std::getenv("BOT_TRACE"); tr && static_cast<int>(&b - bots.data()) == std::atoi(tr) && std::getenv("ROUTE_PRINT") && b.path.size() != route_printed_) {
            route_printed_ = b.path.size();
            std::printf("ROUTE");
            for (size_t k = 0; k + 1 < b.path.size(); k += 2)
                std::printf(" %.0f,%.0f(g%.1f%s)", static_cast<double>(b.path[k]), static_cast<double>(b.path[k + 1]), static_cast<double>(ground(b.path[k], b.path[k + 1])),
                            nav.at(static_cast<int>(b.path[k] / nav.cell), static_cast<int>(b.path[k + 1] / nav.cell)) ? " blocked" : "");
            std::printf("\n");
        }
        if (!b.moving) {
            phys.walk(b.ch, 0, 0, false);
            b.far_at = t + 20, b.far_pos[0] = b.pos[0], b.far_pos[1] = b.pos[2];
            continue;
        }
        if (walk_ship(b, gpos, t)) {
            b.check_at = t + 2, b.check_pos[0] = b.pos[0], b.check_pos[1] = b.pos[2], b.far_at = t + 20, b.far_pos[0] = b.pos[0], b.far_pos[1] = b.pos[2];
            continue;
        }
        if (t >= b.far_at) {  // under 8 m in 20 s of wanting to go somewhere: as stuck as can be
            if (b.far_at > 0 && std::hypot(b.pos[0] - b.far_pos[0], b.pos[2] - b.far_pos[1]) < 8) b.jams = std::max(b.jams, 7), lap("a goal"), way_out(b, t), lap("a way out");
            b.far_at = t + 20, b.far_pos[0] = b.pos[0], b.far_pos[1] = b.pos[2];
        }
        // Route on the infantry map: planned when the goal changes, and again when stuck (at most every 5 s).
        bool stuck = false;
        // Waiting for its route is not being stuck: counted as stuck, it asked for a new route every 5 s while the
        // last one was still queued, and the queue grew faster than one core could plan.
        const bool planning = b.plan && !b.plan->done.load(std::memory_order_acquire);
        const float mx = b.pos[0] - b.check_pos[0], mz = b.pos[2] - b.check_pos[1];
        if (const bool slow_now = mx * mx + mz * mz < 4; planning) b.check_at = t + 2, b.check_pos[0] = b.pos[0], b.check_pos[1] = b.pos[2], b.far_at = t + 20, b.far_pos[0] = b.pos[0], b.far_pos[1] = b.pos[2];
        else if (t >= b.check_at && (!slow_now || !ways)) {  // under 2 m in 2 s
            stuck = slow_now, ways += stuck;
            b.check_at = t + 2, b.check_pos[0] = b.pos[0], b.check_pos[1] = b.pos[2];
            b.jams = stuck ? b.jams + 1 : std::max(0, b.jams - 1);
            // Something knee-high in the way and room above it (a low wall, sandbags): over it, as a player would
            // jump, before looking for another way. (Omaha's defenders stood at a low concrete wall for the battle.)
            static const bool vault_env = !std::getenv("ROUTE_NOVAULT");
            bool vault = false;
            if (stuck && vault_env && b.jams <= 3) {
                const float hx = std::sin(b.yaw / 57.29578f), hz = std::cos(b.yaw / 57.29578f);
                const float k0[3] = {b.pos[0], b.pos[1] + 0.5f, b.pos[2]}, k1[3] = {b.pos[0] + hx * 1.2f, b.pos[1] + 0.5f, b.pos[2] + hz * 1.2f};
                const float c0[3] = {b.pos[0], b.pos[1] + 1.6f, b.pos[2]}, c1[3] = {b.pos[0] + hx * 1.2f, b.pos[1] + 1.6f, b.pos[2] + hz * 1.2f};
                vault = !phys.line_of_sight(k0, k1, b.ch, -1, -1) && phys.line_of_sight(c0, c1, b.ch, -1, -1);
                if (vault) b.detour[0] = hx, b.detour[1] = hz, b.detour_until = t + 1.2f, ++vaults;
            }
            if (stuck && !vault) got_stuck(b, b.pos[0] + std::sin(b.yaw / 57.29578f) * 1.5f, b.pos[2] + std::cos(b.yaw / 57.29578f) * 1.5f, 1.5f, t), lap("a goal"), way_out(b, t), lap("a way out");
            static const bool foot_trace = std::getenv("FOOT_TRACE") != nullptr;
            if (stuck && foot_trace) {  // what a stuck soldier faces: a measurement for the routes
                const float hx = std::sin(b.yaw / 57.29578f), hz = std::cos(b.yaw / 57.29578f), nx = b.pos[0] + hx * 1.5f, nz = b.pos[2] + hz * 1.5f;
                std::vector<std::pair<float, const DrawItem*>> near;
                for (const DrawItem& d : scene)
                    if (!d.spawned && d.skin.empty() && d.mesh.size() > 3 && d.mesh.compare(d.mesh.size() - 3, 3, ".sm") == 0)
                        if (float dd = std::hypot(d.world.m[12] - nx, d.world.m[14] - nz); dd < 15) near.push_back({dd, &d});
                std::sort(near.begin(), near.end(), [](auto& a, auto& c) { return a.first < c.first; });
                const float eye[3] = {b.pos[0], b.pos[1] + 0.5f, b.pos[2]}, fwd[3] = {nx, b.pos[1] + 0.5f, nz};
                const float eye2[3] = {b.pos[0], b.pos[1] + 1.5f, b.pos[2]}, fwd2[3] = {nx, b.pos[1] + 1.5f, nz};
                const int cx = static_cast<int>(b.pos[0] / nav.cell), cz = static_cast<int>(b.pos[2] / nav.cell);
                std::printf("FOOT t %.0f bot %d at %.0f,%.0f jams %d route %zu at %zu; in blocked cell %d, ahead blocked %d; rise %.1f; knee clear %d, chest clear %d; water %d;",
                            static_cast<double>(t), static_cast<int>(&b - bots.data()), static_cast<double>(b.pos[0]), static_cast<double>(b.pos[2]), b.jams, b.path.size() / 2, b.waypoint,
                            nav.at(cx, cz), nav.at(static_cast<int>(nx / nav.cell), static_cast<int>(nz / nav.cell)), static_cast<double>(ground(nx, nz) - ground(b.pos[0], b.pos[2])),
                            phys.line_of_sight(eye, fwd, b.ch, -1, -1), phys.line_of_sight(eye2, fwd2, b.ch, -1, -1), b.pos[1] < info.water_level + 0.5f);
                for (size_t k = 0; k < near.size() && k < 2; ++k) std::printf(" %s %.1f m;", near[k].second->mesh.c_str(), static_cast<double>(near[k].first));
                std::printf(" blocked at");  // heights above the feet where 1.2 m ahead is blocked, every 0.1 m
                for (int h = 1; h <= 25; ++h) {
                    const float a0[3] = {b.pos[0], b.pos[1] + 0.1f * h, b.pos[2]}, a1[3] = {b.pos[0] + hx * 1.2f, b.pos[1] + 0.1f * h, b.pos[2] + hz * 1.2f};
                    if (!phys.line_of_sight(a0, a1, b.ch, -1, -1)) std::printf(" %.1f", 0.1 * h);
                }
                std::printf("; y %.1f\n", static_cast<double>(b.pos[1]));
            }
        }
        // No way there on foot: the goal lies on other ground than the bot stands on (across the sea: Battle of
        // Britain's airfields, an island), both grounds too large to be a mapping fault. It waits where it is for a
        // ride instead of walking at the shore. Ours: the original's bots are unread here.
        if (b.moving && b.want_veh < 0 && nav.n > 0 && !nav.area.empty() && best > 200.0f * 200.0f) {
            // The sizes are counted while the level loads (warm_ships); a second count here at first need cost one
            // frame of 42 to 46 ms a battle on the Vita (seen 2026-12-29 on six maps, 183 ms on Tobruk).
            if (area_size_.empty()) {
                area_size_.assign(65536, 0);
                for (uint16_t a : nav.area) ++area_size_[a];
            }
            auto area = [&](float x, float z) {
                const int cx = static_cast<int>(x / nav.cell), cz = static_cast<int>(z / nav.cell);
                if (cx < 0 || cz < 0 || cx >= nav.n || cz >= nav.n || nav.at(cx, cz)) return 0;
                return static_cast<int>(nav.area[static_cast<size_t>(cz) * static_cast<size_t>(nav.n) + static_cast<size_t>(cx)]);
            };
            const int from = area(b.pos[0], b.pos[2]), to = area(gpos[0], gpos[2]);
            auto big = [&](int a) { return a > 0 && static_cast<size_t>(a) < area_size_.size() && area_size_[static_cast<size_t>(a)] >= 400; };
            b.no_way = from != to && big(from) && big(to);
            if (b.no_way) {
                phys.walk(b.ch, 0, 0, false), b.moving = false, b.check_at = std::max(b.check_at, t + 1);
                ++no_way_waits_;
                continue;
            }
        }
        if (nav.n > 0 && (gi != b.path_goal || (!planning && (b.jams > 0 || hunting) && t >= b.replan_at && t >= b.detour_until))) {
            lap("a goal");
            route(b, gpos[0], gpos[2]);
            lap("a route");
            b.path_goal = gi, b.replan_at = t + 5;
            if (!awaits_route(b)) stuck = stuck && b.path.empty();
        }
        if (awaits_route(b) && b.waypoint * 2 + 1 >= b.path.size()) {  // a moment: on along the old route, else it stands
            phys.walk(b.ch, 0, 0, false), b.moving = false, b.check_at = std::max(b.check_at, t + 1);
            continue;
        }
        // At the end of a route that stops short of the goal, with no straight way on: it waits there (for a new route
        // every 5 s) instead of walking into what is between. Defenders on Omaha walked into their bunker walls for
        // the whole battle.
        static const bool hold_env = !std::getenv("ROUTE_SHORT");
        if (hold_env && !b.path.empty() && b.waypoint * 2 + 1 >= b.path.size() && nav.n > 0) {
            const float ex = b.path[b.path.size() - 2], ez = b.path[b.path.size() - 1];
            if (std::hypot(ex - gpos[0], ez - gpos[2]) > 8 && std::hypot(ex - b.pos[0], ez - b.pos[2]) < 3 && !nav_clear(nav, b.pos[0], b.pos[2], gpos[0], gpos[2], 0.3f)) {
                phys.walk(b.ch, 0, 0, false), b.moving = false;
                b.check_at = t + 2, b.check_pos[0] = b.pos[0], b.check_pos[1] = b.pos[2], b.far_at = t + 20, b.far_pos[0] = b.pos[0], b.far_pos[1] = b.pos[2];
                if (t >= b.replan_at && !planning) route(b, gpos[0], gpos[2]), b.replan_at = t + 5;
                continue;
            }
        }
        float tx = gpos[0], tz = gpos[2];
        static const bool corner_env = !std::getenv("ROUTE_CORNERS");  // ROUTE_CORNERS=1: the old way, for measuring
        while (b.waypoint * 2 + 1 < b.path.size()) {
            float wx = b.path[b.waypoint * 2], wz = b.path[b.waypoint * 2 + 1];
            const float d2 = (wx - b.pos[0]) * (wx - b.pos[0]) + (wz - b.pos[2]) * (wz - b.pos[2]);
            // Within 2.5 m it heads for the next one, but only once the way there is clear from where it stands:
            // waypoints sit at the corners of what it goes round, and turning early took it into them.
            const bool next = b.waypoint * 2 + 3 < b.path.size();
            if (d2 > 2.5f * 2.5f ||
                (corner_env && next && d2 > 0.6f * 0.6f && !nav_clear(nav, b.pos[0], b.pos[2], b.path[b.waypoint * 2 + 2], b.path[b.waypoint * 2 + 3], 0.3f))) {
                tx = wx, tz = wz;
                break;
            }
            ++b.waypoint;
        }
        float gx = tx - b.pos[0], gz = tz - b.pos[2], gl = std::sqrt(gx * gx + gz * gz);
        if (gl < 1e-3f) gx = 0, gz = 1, gl = 1;
        gx /= gl, gz /= gl;
        if (const InWay o = in_the_way(b.pos, gx, gz, 0.6f, 3, -1, -1); o.veh >= 0 && o.veh != b.want_veh) {  // a vehicle: round its nearer end
            const float way = o.side > 0 ? -1.0f : 1.0f, left = std::max(0.2f, (o.ahead - o.ahead_half) / 3), nx = gx * left + gz * way, nz = gz * left - gx * way, nl = std::hypot(nx, nz);
            gx = nx / nl, gz = nz / nl;
        }
        if (t < b.detour_until) gx = b.detour[0], gz = b.detour[1];  // finding its way out
        if (static const char* tr = std::getenv("BOT_TRACE"); tr && static_cast<int>(&b - bots.data()) == std::atoi(tr) && t >= trace_next_ && (trace_next_ = t + 2) > 0)
            std::printf("TRACE %.0f s: at %.1f %.1f %.1f, to %.1f %.1f (goal %.0f %.0f, %d), route %zu places, at %zu, jams %d, detour %d (%.2f %.2f), ground %.1f\n", static_cast<double>(t),
                        static_cast<double>(b.pos[0]), static_cast<double>(b.pos[1]), static_cast<double>(b.pos[2]), static_cast<double>(tx), static_cast<double>(tz), static_cast<double>(gpos[0]),
                        static_cast<double>(gpos[2]), gi, b.path.size() / 2, b.waypoint, b.jams, t < b.detour_until, static_cast<double>(b.detour[0]), static_cast<double>(b.detour[1]),
                        static_cast<double>(ground(b.pos[0], b.pos[2])));
        measure(b, t, 0);
        b.yaw = std::atan2(gx, gz) * 57.29578f;
        phys.walk(b.ch, gx * 4, gz * 4, t < b.detour_until);  // jumping while stuck helps over low walls
    }
    for (Veh& v : vehicles)
        for (Seat& st : v.seats) {
            st.ammo.tick(t, st.weapon), st.alt_ammo.tick(t, st.alt);
            st.dev.update(st.weapon, 0, false, false, false, step * 30), st.alt_dev.update(st.alt, 0, false, false, false, step * 30);
        }
    lap("ammunition");
    supply(step);
    lap("supplies");
    respawn_vehicles();
    lap("vehicles coming back");
    // Who stands at each flag.
    std::vector<std::array<int, 3>> present(game.flags.size(), std::array<int, 3>{0, 0, 0});
    for (size_t i = 0; i < game.flags.size(); ++i) {
        const ConquestFlag& f = game.flags[i];
        auto near = [&](const float* q) {
            float dx = q[0] - f.pos[0], dy = q[1] - f.pos[1], dz = q[2] - f.pos[2];
            return dx * dx + dy * dy + dz * dz <= f.radius * f.radius;
        };
        for (const Bot& b : bots)
            if (!b.dead && near(b.pos)) ++present[i][static_cast<size_t>(std::clamp(b.team, 0, 2))];
        if (palive && near(ppos)) ++present[i][static_cast<size_t>(std::clamp(team, 0, 2))];
    }
    if (!game.ctf.empty()) {  // CTF: soldier ids are bot indices, the player kCtfPlayer
        std::vector<CtfSoldier> alive;
        for (const Bot& b : bots)
            if (!b.dead) alive.push_back({static_cast<int>(&b - bots.data()), b.team, {b.pos[0], b.pos[1], b.pos[2]}, b.veh < 0});
        if (palive) alive.push_back({kCtfPlayer, team, {ppos[0], ppos[1], ppos[2]}, cur < 0});
        for (const std::string& ev : game.update_ctf(step, alive)) std::printf("[%.0f s] %s\n", t, ev.c_str()), note(ev);
    }
    std::vector<int> owners;
    for (const ConquestFlag& f : game.flags) owners.push_back(f.team);
    auto enemy_area = [&] {  // what the enemy's flags weigh: at 100 our tickets bleed
        int sum = 0;
        for (const ConquestFlag& f : game.flags) sum += f.team == 3 - team ? f.area_value : 0;
        return sum;
    };
    bool bleeding_before = enemy_area() >= 100;
    float tickets_before = game.tickets[static_cast<size_t>(std::clamp(team, 1, 2))];
    for (const std::string& ev : game.update(step, present)) std::printf("[%.0f s] %s\n", t, ev.c_str()), note(ev);
    for (size_t i = 0; i < owners.size() && i < game.flags.size(); ++i) {
        const ConquestFlag& f = game.flags[i];
        // taken: every living soldier of that team in the radius gets the "attack" points (2 in the game's script), as
        // the original's ControlPoint does; its "capture" points (10) are Capture the Flag's
        if (!f.team || f.team == owners[i]) continue;
        auto near = [&](const float* q) { return std::hypot(q[0] - f.pos[0], q[1] - f.pos[1], q[2] - f.pos[2]) <= f.radius; };
        for (Bot& b : bots)
            if (!b.dead && b.team == f.team && near(b.pos)) b.score.points += points("attack", 2);
        if (palive && team == f.team && near(ppos)) score_.points += points("attack", 2);
    }
    if (game.mode == 5) {
        std::map<std::string, float> health;
        for (const Target& tg : targets_) health[tg.name] = tg.down ? 0.0f : tg.hp / tg.max_hp;
        for (const Objective& o : game.objectives)  // a target that never appeared (not placed): untouched
            if (o.kind == 0 && !health.count(o.target)) health[o.target] = 1;
        for (const std::string& ev : game.update_objectives(step, health)) std::printf("[%.0f s] %s\n", t, ev.c_str()), note(ev);
    }
    // Announcements to the player's team, GamePlay.ssc patches: 0 GainControlPoint, 1 LoseControlPoint,
    // 2 AutoLoseTickets when the team's tickets start bleeding (the enemy's flags reach areaValue 100), 3 TicketLow when its tickets drop
    // to a fifth of the start (Mac client: Score::checkTicketLow, re-armed above it; its last-5 % sound left out).
    if (player < 0) return;
    for (size_t i = 0; i < owners.size(); ++i)
        if (game.flags[i].team != owners[i]) {
            if (game.flags[i].team == team) announce(0);
            else if (owners[i] == team) announce(1);
        }
    if (!bleeding_before && enemy_area() >= 100 && game.tickets_count()) announce(2);
    float tickets = game.tickets[static_cast<size_t>(std::clamp(team, 1, 2))];
    if (tickets_start_ <= 0) tickets_start_ = tickets_before;
    if (tickets_before > tickets_start_ / 5 && tickets <= tickets_start_ / 5 && tickets > tickets_start_ / 20) announce(3);
}

void Game::announce(int patch) {
    float p[3] = {cam.x, cam.y, cam.z};
    if (player >= 0 && !player_dead && cur < 0) phys.character_position(player, p);
    sounds.push_back({soldier_tmpl, {p[0], p[1] + 1.5f, p[2]}, -1, false, false, "bf1942/game/gameplay.ssc", patch});
}

// The radio menu (key layout from the Mac client's Radio::handleRadioInput, per the decompilation; F1 = first key
// inferred): F1-F7 open a category, then F1-F7 send one of its messages. Team radio plays the radio crackle
// (GamePlay.ssc patch 5) and menu/MenuRadioSound.ssc; local messages the sender's SoldierVoice.ssc, heard around it.
namespace {
struct RadioMsg {
    int key;           // F-key in the category, 0-based
    const char* text;  // lexicon RADIO_HEADING_<text> (menu), RADIO_<text> (feed)
    int radio, voice;  // MenuRadioSound / SoldierVoice patch, -1 none
    const char* in_vehicle = nullptr;  // the message instead in a vehicle of vehicle_kind (0 any, 1 ship, 2 aircraft)
    int vehicle_kind = 0, vehicle_voice = -1;
};
const std::vector<std::pair<const char*, std::vector<RadioMsg>>>& radio_menus() {
    static const std::vector<std::pair<const char*, std::vector<RadioMsg>>> menus = {
        {"RADIO_CONFIRM", {{0, "ROGER", 0, -1}, {1, "NEGATIVE", 1, -1}}},
        {"RADIO_REQUEST", {{0, "PICKUP", 6, -1}, {1, "REINFORCEMENT", 7, -1}, {2, "ANTITANK_SUPPORT", 8, -1}, {3, "NAVAL_SUPPORT", 9, -1},
                           {4, "AIR_SUPPORT", 10, -1}, {5, "ARTILLERY_READY", 11, -1}, {6, "APC_SUPPORT", 13, -1}}},
        {"RADIO_ENEMY_SPOTTED", {{0, "ARMOR_SPOTTED", 14, -1}, {1, "INFANTRY_SPOTTED", 15, -1}, {2, "UNIT_SPOTTED", 16, -1}, {3, "SHIP_SPOTTED", 17, -1},
                                 {4, "SUBMARINE_SPOTTED", 18, -1}, {5, "AIRPLANE_SPOTTED", 19, -1}, {6, "SCOUT_SPOTTED", 20, -1}}},
        {"RADIO_GAME", {}},  // conquest: control points, built in radio_items
        {"LOCAL_CONFIRM", {{2, "LOCAL_DEFENDING", -1, 0}, {3, "LOCAL_ATTACKING", -1, 1}, {4, "LOCAL_ROGER", -1, 3}, {5, "LOCAL_NEGATIVE", -1, 2}}},
        {"LOCAL_ALARMS", {{0, "LOCAL_WAIT", -1, 4}, {1, "LOCAL_FIRE", -1, 19}, {2, "LOCAL_HOLD_FIRE", -1, 18}, {3, "LOCAL_FIRE_IN_HOLE", -1, 9},
                          {4, "LOCAL_MEDIC", -1, 20, "LOCAL_NEED_REPAIRS", 0, 21}, {5, "LOCAL_TAKE_COVER", -1, 10, "LOCAL_CHECK_YOUR_SIX", 2, 11},
                          {6, "LOCAL_BAIL_OUT", -1, 12, "LOCAL_ABANDON_SHIP", 1, 13}}},
        {"LOCAL_TACTICS", {{0, "LOCAL_COVER_ME", -1, 14}, {1, "LOCAL_HOLD_POSITION", -1, 15}, {2, "LOCAL_GO_FOR_ENEMY_FLAG", -1, 16},
                           {3, "LOCAL_FALL_BACK", -1, 17}, {4, "LOCAL_STICK_TOGETHER", -1, 7, "LOCAL_GET_IN", 0, 8},
                           {5, "LOCAL_FOLLOW_ME", -1, 6}, {6, "LOCAL_GO", -1, 5}}},
    };
    return menus;
}
}  // namespace

namespace {
// A message's button in menu/texture/radio (icon_<name>); the lexicon key's words, shortened as the files are named.
std::string radio_icon(const std::string& text) {
    static const std::map<std::string, std::string> names = {
        {"ROGER", "roger"}, {"NEGATIVE", "negative"}, {"PICKUP", "pickup"}, {"REINFORCEMENT", "reinforcement"},
        {"ANTITANK_SUPPORT", "at_support"}, {"NAVAL_SUPPORT", "naval_support"}, {"AIR_SUPPORT", "air_support"},
        {"ARTILLERY_READY", "art_ready"}, {"APC_SUPPORT", "apc_support"}, {"ARMOR_SPOTTED", "armor_spotted"},
        {"INFANTRY_SPOTTED", "inf_spotted"}, {"UNIT_SPOTTED", "unit_spotted"}, {"SHIP_SPOTTED", "ship_spotted"},
        {"SUBMARINE_SPOTTED", "sub_spotted"}, {"AIRPLANE_SPOTTED", "air_spotted"}, {"SCOUT_SPOTTED", "scout_spotted"},
        {"LOCAL_DEFENDING", "defending"}, {"LOCAL_ATTACKING", "attacking"}, {"LOCAL_ROGER", "roger"}, {"LOCAL_NEGATIVE", "negative"},
        {"LOCAL_WAIT", "wait"}, {"LOCAL_FIRE", "fire"}, {"LOCAL_HOLD_FIRE", "hold_fire"}, {"LOCAL_FIRE_IN_HOLE", "fire_hole"},
        {"LOCAL_MEDIC", "medic"}, {"LOCAL_NEED_REPAIRS", "need_repairs"}, {"LOCAL_TAKE_COVER", "take_cover"},
        {"LOCAL_CHECK_YOUR_SIX", "take_cover"}, {"LOCAL_BAIL_OUT", "bail_out"}, {"LOCAL_ABANDON_SHIP", "bail_out"},
        {"LOCAL_COVER_ME", "cover_me"}, {"LOCAL_HOLD_POSITION", "hold"}, {"LOCAL_GO_FOR_ENEMY_FLAG", "get_enemy_flag"},
        {"LOCAL_FALL_BACK", "fall_back"}, {"LOCAL_STICK_TOGETHER", "stick_together"}, {"LOCAL_GET_IN", "get_in"},
        {"LOCAL_FOLLOW_ME", "follow"}, {"LOCAL_GO", "go"}};
    auto it = names.find(text);
    return "icon_" + (it != names.end() ? it->second : std::string("cancel"));
}
}  // namespace

std::string Game::word(const std::string& key) const {
    auto it = words.find(key);
    return it != words.end() ? it->second : key;
}

// The open category's messages as they apply now: index = F-key, empty text = nothing on that key.
std::vector<Game::RadioLine> Game::radio_items() const {
    std::vector<RadioLine> items(7);
    if (radio_menu_ < 0) return items;
    int kind = cur < 0 ? -1 : vehicles[static_cast<size_t>(cur)].ship ? 1 : vehicles[static_cast<size_t>(cur)].plane ? 2 : 0;
    if (radio_menu_ == 3) {  // conquest: F1-F3 control points 1-3, F4 the closest, F5-F7 points 4-6; attack or defend by owner
        float p[3] = {cam.x, cam.y, cam.z};
        if (player >= 0 && cur < 0) phys.character_position(player, p);
        int closest = -1;
        float bd = 1e30f;
        for (size_t i = 0; i < game.flags.size(); ++i) {
            float dx = game.flags[i].pos[0] - p[0], dz = game.flags[i].pos[2] - p[2];
            if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, closest = static_cast<int>(i);
        }
        for (int k = 0; k < 7; ++k) {
            int f = k == 3 ? closest : k < 3 ? k : k - 1;
            if (f < 0 || f >= static_cast<int>(game.flags.size())) continue;
            bool own = game.flags[static_cast<size_t>(f)].team == team;
            const std::string& name = game.flags[static_cast<size_t>(f)].name;
            items[static_cast<size_t>(k)] = {own ? "DEFEND" : "ATTACK", name, k == 3 ? word("RADIO_CLOSEST_CONTROLPOINT") : name, own ? 22 : 21, -1};
        }
        return items;
    }
    for (const RadioMsg& m : radio_menus()[static_cast<size_t>(radio_menu_)].second) {
        bool swap = m.in_vehicle && kind >= 0 && (m.vehicle_kind == 0 || m.vehicle_kind == kind);
        items[static_cast<size_t>(m.key)] = {swap ? m.in_vehicle : m.text, "", "", m.radio, swap ? m.vehicle_voice : m.voice};
    }
    return items;
}

void Game::radio(int key) {
    if (now > radio_until_) radio_menu_ = -1;  // shortcut: the menu closes after 5 s untouched (timing unread)
    if (key < 0 || player < 0 || player_dead) return;
    if (radio_menu_ < 0) {
        if (key < 7) radio_menu_ = key, radio_until_ = now + 5;
        else if (key == 7) radio_bar_ = !radio_bar_;  // F8: the category row on / off
        return;
    }
    auto items = radio_items();
    radio_menu_ = -1;
    if (key >= 7 || items[static_cast<size_t>(key)].text.empty()) return;  // nothing on that key: closes the menu
    const RadioLine& m = items[static_cast<size_t>(key)];
    float p[3] = {cam.x, cam.y, cam.z};
    if (cur < 0) phys.character_position(player, p);
    else {
        Mat4 v = phys.transform(vehicles[static_cast<size_t>(cur)].id);
        p[0] = v.m[12], p[1] = v.m[13], p[2] = v.m[14];
    }
    if (m.radio >= 0) {
        announce(5);
        sounds.push_back({soldier_tmpl, {p[0], p[1] + 1.5f, p[2]}, -1, false, false, "menu/menuradiosound.ssc", m.radio});
    } else {
        sounds.push_back({soldier_tmpl, {p[0], p[1] + 1.5f, p[2]}, -1, false, false, "soldiervoice.ssc", m.voice});
    }
    std::string text = word("RADIO_" + m.text) + (m.extra.empty() ? "" : " " + m.extra);
    std::printf("radio: %s\n", text.c_str());
    note("You: " + text);
}

// Zoom (alternate fire on foot): the weapon's own zoomFov while it lasts; ends with the weapon, its reload, death or
// boarding. shortcut: at once, without the original's movement of the weapon (soldierZoomPosition, soldierZoomFov).
void Game::zoom_step(bool toggle, float dt) {
    const bool can = player >= 0 && cur < 0 && !player_dead && !hand_ammo.reloading(now);
    if (!can || hand.name != zoom_of) zoom_fov = 1, scope.clear(), zoom_of = hand.name;
    if (can && toggle) {
        if (zoom_fov != 1) zoom_fov = 1, scope.clear();
        else if (const ConObject* w = object_template(hand.name)) {
            bool through = false;
            aim_pos_[0] = aim_pos_[1] = aim_pos_[2] = aim_turn_[0] = aim_turn_[1] = aim_turn_[2] = 0, aim_sights_ = false;
            std::string icon;
            for (auto& [k, a] : w->props) {
                if (a.empty()) continue;
                const float v = static_cast<float>(std::atof(a[0].c_str()));
                if (k == "zoomfov" && v > 0.02f && v < 2) zoom_fov = v;
                else if (k == "soldierzoomposition") parse_vec3(a[0], aim_pos_);
                else if (k == "usescope") through = v != 0;
                else if (k == "setscopeicon") icon = lower(a[0]);
            }
            icon.erase(std::remove(icon.begin(), icon.end(), '"'), icon.end());
            if (through && zoom_fov != 1 && icon.size() > 4) scope = "menu/texture/" + icon.substr(0, icon.size() - 4);
            auto s = sights.find(lower(hand.name));
            if (scope.empty() && s != sights.end()) {
                std::copy_n(s->second.begin(), 3, aim_pos_), std::copy_n(s->second.begin() + 3, 3, aim_turn_), aim_sights_ = true;  // here: rear, front
                if (zoom_fov == 1) zoom_fov = 0.999f;  // a weapon the original does not zoom still comes to the eye
            }
        }
    }
    // The weapon comes to the eye and the view narrows over 0.15 s. shortcut: the time is a guess (the original's is
    // unread); through a scope the view changes at once, as before.
    const float to = zoom_fov != 1 ? 1.0f : 0.0f, rate = dt / 0.15f;
    aim_ = !can ? 0 : aim_ < to ? std::min(to, aim_ + rate) : std::max(to, aim_ - rate);
    fov_now_ = !scope.empty() || !can ? zoom_fov : fov_now_ + (zoom_fov - fov_now_) * std::min(1.0f, dt / 0.05f);
    if (std::fabs(fov_now_ - zoom_fov) < 0.004f) fov_now_ = zoom_fov;
    cam.fov = fov_now_;
}

// One step is three parts in this order: what the player and the bots do, the physics, what came of it. The physics
// part touches nothing outside `phys`, so a caller may run it on another thread while it draws the frame posed after
// the first part (the Vita does); the order of the three never changes, so neither does any result.
void Game::step(float t, float dt, const GameInput& in) {
    sounds.clear();
    step_begin(t, dt, in);
    step_physics(dt);
    step_end(t, dt);
}

void Game::step_physics(float dt) {
    if (opt.net) return;  // the server's physics moves everything
    const auto t1 = std::chrono::steady_clock::now();
    phys.step(dt);
    physics_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t1).count();
}

void Game::step_end(float t, float dt) {
    if (opt.net) {
        for (size_t i = 0; i < net_shots_.size();) {
            NetShot& n = net_shots_[i];
            for (int k = 0; k < 3; ++k) n.pos[k] += n.vel[k] * dt;
            if (now >= n.until || n.pos[1] < ground(n.pos[0], n.pos[2])) n = net_shots_.back(), net_shots_.pop_back();
            else ++i;
        }
        return effects.step(dt);
    }
    apply_hits();
    airborne(dt);
    footsteps(t, dt);
    landing_gear(dt);
    armor_effects();
    effects.step(dt);
}

void Game::step_begin(float t, float dt, const GameInput& in) {  // `sounds` is the caller's to clear, once it has played them
    now = t;
    move_f = move_r = 0;
    if (opt.net) {  // only what is the player's own to show: the view, the stance, the weapon in hand
        zoom_step(in.zoom, dt);
        if (player < 0) return;
        if (in.select >= 0 && cur < 0) select(static_cast<size_t>(in.select));
        if (in.prone) lying = !lying;
        if (in.view && fp_parts) first_person = !first_person;
        if (!player_dead) posture = lying ? 2 : in.crouch ? 1 : 0, move_f = in.forward, move_r = in.right;
        // The weapon in hand: its shots and reloads are shown as the trigger and the reload key ask for them; the
        // rounds are the server's count (net_ammo), so a shot shows only while the server has left one.
        // The server does not reload an empty weapon by itself (measured 2026-12-31: a DP fired empty stayed empty
        // for 100 s with the trigger held or pulled again, and was full 3.6 s after the reload key): the reload is
        // asked for here once the server's count is 0. shortcut: ours, always on; whether the original client asks
        // by itself too (no retail weapon sets FireArmsTemplate's autoReload) is unread.
        if (hand_ammo.reload_until >= 0 && t >= hand_ammo.reload_until) hand_ammo.reload_until = -1;  // shown to its end; the rounds come from the server
        const bool empty = !hand_ammo.unlimited && hand_ammo.rounds == 0 && hand_ammo.spare > 0 && t >= net_reload_next_;
        if ((in.reload || empty) && !player_dead && cur < 0 && !hand_ammo.reloading(t)) {
            hand_ammo.reload(t, hand);
            if (hand_ammo.reloading(t)) net_reload_taps_ = 4, net_reload_next_ = hand_ammo.reload_until + 1.0f;  // again if the server's count stays 0
        }
        if (bool r = hand_ammo.reloading(t); r && !was_reloading && !player_dead) {
            float p[3];
            phys.character_position(player, p);
            sounds.push_back({hand.name, {p[0], p[1] + 1.5f, p[2]}, -1, true});
        }
        was_reloading = hand_ammo.reloading(t);
        const bool pull = in.fire && !(hand.fire_once && fire_held);
        if (in.fire && !fire_held) fire_edge_ = t;
        fire_held = in.fire;
        if (pull && !player_dead && cur < 0) net_fire(t);
        return;
    }
    // The pick-up key, or the use key with no vehicle to board (the Vita has one button for both)
    const bool took = (in.pickup || (in.use && cur < 0 && in_reach() < 0)) && pick_up_kit(in.fire);
    if (in.use && !took) get_in_out();
    for (KitPickup& k : kit_pickups_)
        if (k.back_at >= 0 && now >= k.back_at) {
            k.back_at = -1, k.away = false;
            for (auto& [i, m] : k.items) scene[i].world = m;
        }
    for (size_t i = 0; i < kits_lying_.size(); ++i)
        if (now >= kits_lying_[i].until) kit_gone(i--);
    pack_step(in.jump, dt);
    outside_step(dt);
    pack_show();
    zoom_step(in.zoom, dt);
    radio(in.radio);
    if (player >= 0) {
        if (cur < 0 && !player_dead)
            hand_dev.update(hand, posture, in.forward != 0, in.right != 0, !phys.character_on_ground(player), dt * 30);
        if (in.select >= 0 && cur < 0) select(static_cast<size_t>(in.select));
        if (in.prone) lying = !lying;
        if (in.view && fp_parts) first_person = !first_person;
        // Space while falling opens the parachute (shortcut: the original's key and opening rules unread).
        // Free fall and the parachute (soldier_kit_spec.md 4): falling faster than 8 m/s more than 10 m over the terrain
        // the soldier is in free fall, unless it wears a kit part that overrides it (the rocket pack); only then the
        // parachute key (9, c_PIMenuSelect9) opens it. In free fall setParachuteSpeed pushes along the view (never
        // upwards), under the parachute along the body. shortcut: the jump key opens it too (the Vita has no ninth
        // weapon key), and free fall ends on landing only.
        if (cur < 0 && !player_dead) {
            float p[3], vel[3], a[3] = {0, 0, 0};
            phys.character_position(player, p), phys.character_velocity(player, vel);
            const bool open = phys.parachute_open(player), down = phys.character_on_ground(player) || phys.character_swimming(player);
            if (down || open) free_fall_ = false;
            else if (vel[1] < -8 && p[1] - ground(p[0], p[2]) > 10 && !pack_.no_fall) free_fall_ = true;
            if (free_fall_ && (in.jump || in.select == 8) && chute_k > 0) phys.open_parachute(player, chute_k), free_fall_ = false;
            if (phys.parachute_open(player)) a[0] = std::sin(cam.yaw) * chute_speed_, a[2] = std::cos(cam.yaw) * chute_speed_;
            else if (free_fall_)
                a[0] = std::sin(cam.yaw) * std::cos(cam.pitch) * chute_speed_, a[1] = std::min(0.0f, std::sin(cam.pitch)) * chute_speed_,
                a[2] = std::cos(cam.yaw) * std::cos(cam.pitch) * chute_speed_;
            phys.character_air(player, air_k_, a[0], a[1], a[2]);
        }
        if (float d = fall_damage(player, player_full()); d > 0 && !player_dead) {
            player_hp -= d;
            std::printf("fall: %.1f damage\n", d);
            float p[3];
            phys.character_position(player, p);
            voice(player, p, soldier_tmpl, -1, player_hp <= 0);
            if (player_hp <= 0) player_dies();
        }
        if (int want = lying ? 2 : in.crouch ? 1 : 0; cur < 0 && !player_dead && want != posture && phys.set_posture(player, want)) posture = want;
        placed_charges(in.detonate);
        hand_ammo.tick(t, hand);
        if (in.reload) hand_ammo.reload(t, hand);
        if (bool r = hand_ammo.reloading(t); r && !was_reloading && !player_dead) {
            float p[3];
            phys.character_position(player, p);
            sounds.push_back({hand.name, {p[0], p[1] + 1.5f, p[2]}, -1, true});
        }
        was_reloading = hand_ammo.reloading(t);
    }
    bool pull = in.fire && !(cur < 0 && hand.fire_once && fire_held);  // fireOnce: one round per click on foot
    fire_held = in.fire;
    const bool throws = cur < 0 && !player_dead && hand.charged && throw_.at < 0 && t >= hand_next && !hand_ammo.reloading(t) && (hand_ammo.unlimited || hand_ammo.rounds > 0);
    if (!throws) heat_ = 0;
    if (throws && in.fire) heat_ = std::min(1.0f, heat_ + hand.heat_add * 30 * dt);  // the longer it is held the further it flies
    else if (throws && heat_ > 0.01f) fire(t);
    else if (pull && !player_dead && !(cur < 0 && hand.charged)) fire(t);
    if (throw_.at >= 0 && t >= throw_.at) release(t);
    if (player >= 0 && cur < 0 && !player_dead && hand.change_empty && out_of_rounds(hand_ammo) && throw_.at < 0) best_loaded();
    if (in.alt_fire && !player_dead) fire_alt(t);
    if (cur >= 0 && !vehicles[static_cast<size_t>(cur)].wrecked) {
        Veh& v = vehicles[static_cast<size_t>(cur)];
        float th = in.throttle;
        // Aircraft: the throttle input is held, as the original's (Controls/Air.con maps W/S to the c_PIThrottle axis;
        // ControlMap::buttonsToAxis follows the keys with 0.001 s rise and fall): released, it is 0. The engine's own
        // throttle then moves toward it at setAcceleration (physics.cpp flight()): ~5 s from idle to full, and back.
        if (v.plane) th = v.throttle = std::clamp(th, -1.0f, 1.0f);
        if (v.launcher >= 0) th = v.throttle = rocket_throttle(v, dt);
        if (in.seat >= 0 && v.launcher < 0) take_seat(in.seat);
        if (seat == 0 && in.pitch > 0 && troop_boat(v)) ashore(v, t);  // the ramp (c_PIPitch) goes down; before drive(): it zeroes the controls
        if (seat == 0) phys.drive(v.id, th, in.yaw, in.pitch, in.roll);
        phys.look(v.id, in.look_x, in.look_y, seat);
        look_[0] = in.look_x, look_[1] = in.look_y;
        walk(0, 0, false, false);
    } else {
        walk(in.forward, in.right, in.jump, in.slow);
    }
    const auto t0 = std::chrono::steady_clock::now();
    think(t, dt);
    think_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// An effect at pos with its z axis ("Dof") along dir; without one, up (shortcut: impacts face up, not along the hit
// surface's normal, which hits do not carry). sound: also its sound script (EffectBundle loadSoundScript).
void Game::effect(const std::string& name, const float pos[3], const float dir[3], bool sound) {
    if (name.empty()) return;
    if (sound) sounds.push_back({name, {pos[0], pos[1], pos[2]}, -1, false, true});
    float z[3] = {0, 1, 0};
    if (dir) {
        float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (l > 1e-6f) z[0] = dir[0] / l, z[1] = dir[1] / l, z[2] = dir[2] / l;
    }
    float ref[3] = {0, 1, 0};
    if (std::fabs(z[1]) > 0.9f) ref[1] = 0, ref[2] = 1;
    float x[3] = {ref[1] * z[2] - ref[2] * z[1], ref[2] * z[0] - ref[0] * z[2], ref[0] * z[1] - ref[1] * z[0]};
    float xl = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (float& c : x) c /= xl;
    float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    Mat4 m = Mat4::identity();
    for (int i = 0; i < 3; ++i) m.m[i] = x[i], m.m[4 + i] = y[i], m.m[8 + i] = z[i], m.m[12 + i] = pos[i];
    effects.spawn(name, m);
}

// Damage smoke and fire (addArmorEffect) while a vehicle's hit points are below their mark, on its body; a wreck
// burns on for 30 s (guessed: the original wreck's lifetime is unread). Part effects (dust, exhaust, bow waves) run
// while it has a driver and is not wrecked, over the ground materials they list (addWorkOnMaterial; 1: water) and
// within 1.5 m of that surface (shortcut: parts at their rest position, suspension travel ignored).
void Game::armor_effects() {
    std::vector<char> driven(vehicles.size(), 0);
    if (cur >= 0 && seat == 0 && !player_dead) driven[static_cast<size_t>(cur)] = 1;
    for (const Bot& b : bots)
        if (!b.dead && b.veh >= 0 && b.vseat == 0) driven[static_cast<size_t>(b.veh)] = 1;
    for (size_t vi = 0; vi < vehicles.size(); ++vi) {
        Veh& v = vehicles[vi];
        if (v.armor_fx.empty() && v.part_fx.empty()) continue;
        Mat4 m = phys.transform(v.id);
        float sp = phys.speed(v.id), vel[3] = {m.m[8] * sp, m.m[9] * sp, m.m[10] * sp};
        for (Veh::PartFx& fx : v.part_fx) {
            Mat4 at = m * fx.local;
            bool want = driven[vi] && !v.wrecked;
            if (const EffectDef* d = want ? effects.lookup(fx.effect) : nullptr; d && !d->materials.empty()) {
                float x = at.m[12], y = at.m[13], z = at.m[14];
                bool wet = info.water_level > ground(x, z) && y - info.water_level < 1.5f;
                bool on_ground = y - ground(x, z) < 1.5f && !wet;
                int mat = ground_material(x, z);
                want = std::any_of(d->materials.begin(), d->materials.end(), [&](int k) { return k == 1 ? wet : on_ground && k == mat; });
            }
            if (want && (fx.id < 0 || !effects.alive(fx.id))) fx.id = effects.spawn(fx.effect, at, vel);
            else if (want) effects.move(fx.id, at, vel);
            else if (fx.id >= 0) effects.stop(fx.id), fx.id = -1;
        }
        for (Veh::ArmorFx& fx : v.armor_fx) {
            if (fx.below <= 0) continue;
            bool want = v.hp < fx.below && !(v.wrecked && now - v.wrecked_at > 30);
            Mat4 at = m * translate(fx.pos[0], fx.pos[1], fx.pos[2]);
            if (want && (fx.id < 0 || !effects.alive(fx.id))) fx.id = effects.spawn(fx.effect, at);  // again if it ran out
            else if (want) effects.move(fx.id, at);
            else if (fx.id >= 0) effects.stop(fx.id), fx.id = -1;
        }
    }
}

void Game::demo(float sim_seconds) {
    move_f = move_r = 0;
    sounds.clear();
    if (player >= 0) demo_play(sim_seconds);
    else if (cur >= 0) demo_vehicle();
    for (const auto& v : vehicles)
        if (!phys.parked(v.id)) {
            const Mat4 m = phys.transform(v.id);
            std::printf("  moving: %s, %.2f m/s at %.0f %.1f %.0f%s\n", v.name.c_str(), static_cast<double>(phys.speed(v.id)), static_cast<double>(m.m[12]), static_cast<double>(m.m[13]), static_cast<double>(m.m[14]), v.wrecked ? ", wreck" : "");
        }
}

// --shot with --play: settle, shoot at the nearest enemy, run 2 s, get into the nearest vehicle, drive 2 s, get out,
// then sim_seconds of conquest; prints the track, the game and how far the parked vehicles moved while settling.
void Game::demo_play(float sim_seconds) {
    auto tick = [&] {
        hand_ammo.tick(now, hand);
        const auto from = std::chrono::steady_clock::now();
        think(now, 1.0f / 60);
        const float took = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - from).count();
        if (took > 8) std::printf("slow at %.1f s: %.1f ms, most in %s\n", static_cast<double>(now), static_cast<double>(took), slow.c_str());
        phys.step(1.0f / 60);
        apply_hits();
        armor_effects();
        effects.step(1.0f / 60);
        now += 1.0f / 60;
    };
    auto track = [&](const char* what) {
        float p[3];
        phys.character_position(player, p);
        std::printf("%s: soldier %.1f %.1f %.1f%s\n", what, p[0], p[1], p[2], cur >= 0 ? " (in a vehicle)" : "");
    };
    for (int i = 0; i < 60; ++i) walk(0, 0, false, false), tick();
    track("start");
    if (collide_log_) {  // what each kind of vehicle does to a soldier it meets at 10 and 20 m/s
        std::set<std::string> seen;
        for (const Veh& v : vehicles)
            if (seen.insert(v.name).second)
                std::printf("RUNOVER table: %s (material %d): %.1f at 10 m/s, %.1f at 20 m/s\n", v.name.c_str(), v.material, static_cast<double>(soldier_impact(10, 1, 0, damage.damage(v.material, 41))),
                            static_cast<double>(soldier_impact(20, 1, 0, damage.damage(v.material, 41))));
    }
    // FALL_CHECK=1: dropped from 300 m; free fall for 6 s, then the parachute. Prints the fall every second.
    if (std::getenv("FALL_CHECK")) {
        float p[3], v[3];
        phys.character_position(player, p);
        const float y0 = ground(p[0], p[2]);
        phys.place_character(player, p[0], y0 + 300, p[2]);
        phys.character_air(player, air_k_, 0, 0, 0);
        for (int i = 0; i < 2400; ++i) {
            if (i == 360) phys.open_parachute(player, chute_k);
            walk(i > 30 && i < 200 ? 1.0f : 0.0f, 0, i == 0, false);
            tick();
            phys.character_position(player, p), phys.character_velocity(player, v);
            if (i % 60 == 59 || (i > 30 && phys.character_on_ground(player))) std::printf("FALL %.0f s: %.0f m up, falling %.1f m/s, sideways %.1f m/s%s\n", (i + 1) / 60.0, p[1] - y0, -v[1], std::hypot(v[0], v[2]), phys.parachute_open(player) ? ", parachute" : "");
            if (i > 30 && phys.character_on_ground(player)) break;
        }
        std::printf("FALL landing: %.1f damage, drag %.3f, parachute %.2f\n", fall_damage(player, player_full()), air_k_, chute_k);
        // and a jump on the spot, then one running
        for (int run = 0; run < 2; ++run) {
            for (int i = 0; i < 90; ++i) walk(static_cast<float>(run), 0, false, false), tick();
            float a[3], top = 0;
            phys.character_position(player, a);
            for (int i = 0; i < 90; ++i) {
                walk(static_cast<float>(run), 0, i == 0, false), tick();
                phys.character_position(player, p);
                top = std::max(top, p[1] - a[1]);
            }
            std::printf("FALL jump %s: %.2f m high, %.1f m along in 1.5 s\n", run ? "running" : "standing", top, std::hypot(p[0] - a[0], p[2] - a[2]));
        }
        return;
    }
    // OUTSIDE_CHECK=1: how much of the map is painted "outside", then the player stands 30 m beyond the edge for 20 s.
    // DROP_CHECK=1: the player is dropped from 3 to 12 m; the landing's damage each time.
    if (std::getenv("OUTSIDE_CHECK")) {
        const size_t painted = static_cast<size_t>(std::count(material_map.begin(), material_map.end(), static_cast<uint8_t>(7)));
        {
            int in = 0, all = 0;
            for (const auto& c : spawn_choices(1)) ++all, in += ground_material(c.x, c.z) != 7;
            for (const auto& c : spawn_choices(2)) ++all, in += ground_material(c.x, c.z) != 7;
            std::printf("OUTSIDE spawns: %d of %d spawn groups stand inside the painted area\n", in, all);
        }
        std::printf("OUTSIDE map: %zu of %zu cells are material 7 (%.1f%%), world %.0f m\n", painted, material_map.size(), material_map.empty() ? 0.0 : 100.0 * static_cast<double>(painted) / static_cast<double>(material_map.size()), static_cast<double>(info.world_size));
        float p[3];
        phys.character_position(player, p);
        phys.place_character(player, -30, ground(0, p[2]) + 0.5f, p[2]);
        for (int i = 0; i < 20 * 60 && alive(); ++i) {
            tick();
            outside_step(1.0f / 60);
            if (i % 120 == 119) std::printf("OUTSIDE %.0f s: warning %d, %.1f hp\n", (i + 1) / 60.0, outside_left(), static_cast<double>(player_hp));
        }
        std::printf("OUTSIDE end: %s\n", alive() ? "alive" : "dead");
        return;
    }
    // SUB_CHECK=1: the first submarine is asked down for 10 s, left for 50, asked up again; its depth and air.
    if (std::getenv("SUB_CHECK")) {
        for (size_t i = 0; i < vehicles.size(); ++i) {
            Veh& v = vehicles[i];
            const VehicleDef* d = def_for(v.name);
            if (!d || d->sub_data[5] <= 0) continue;
            if (static int skip = std::getenv("SUB_N") ? std::atoi(std::getenv("SUB_N")) : 0; skip-- > 0) continue;
            std::printf("SUB %s: %zu floats, first lifts %.3f to %.3f, dive to %.0f at %.1f a second; deepest %.0f, periscope to %.1f\n", v.name.c_str(), d->floats.size(), d->floats.empty() ? 0.0 : static_cast<double>(d->floats[0].min_lift),
                        d->floats.empty() ? 0.0 : static_cast<double>(d->floats[0].lift), d->floats.empty() ? 0.0 : static_cast<double>(d->floats[0].dive_max), d->floats.empty() ? 0.0 : static_cast<double>(d->floats[0].dive_speed),
                        static_cast<double>(d->sub_data[5]), static_cast<double>(d->sub_data[4]));
            for (const FloatDef& f : d->floats) std::printf("SUB float at %.1f %.1f %.1f: height %.2f, lift %.3f to %.3f, dive %.0f\n", static_cast<double>(f.pos[0]), static_cast<double>(f.pos[1]), static_cast<double>(f.pos[2]), static_cast<double>(f.height), static_cast<double>(f.min_lift), static_cast<double>(f.lift), static_cast<double>(f.dive_max));
            {
                const Mat4 m = phys.transform(v.id);
                for (float along : {-40.0f, -20.0f, 0.0f, 20.0f, 40.0f}) std::printf("SUB sea bed %.0f m along the hull: %.1f m under the surface (hull there at %.1f)\n", static_cast<double>(along), static_cast<double>(info.water_level - ground(m.m[12] + m.m[8] * along, m.m[14] + m.m[10] * along)), static_cast<double>(info.water_level - (m.m[13] + m.m[9] * along)));
                std::printf("SUB hull box: %zu points\n", d->hull.size() / 3);
                std::printf("SUB at %.0f %.0f, sea bed %.1f m under the surface, mass %.0f\n", static_cast<double>(m.m[12]), static_cast<double>(m.m[14]), static_cast<double>(info.water_level - ground(m.m[12], m.m[14])), static_cast<double>(d->mass));
            }
            for (int k = 0; k < 150 * 60; ++k) {
                const float sec = static_cast<float>(k) / 60;
                phys.drive(v.id, sec > 20 && sec < 60 ? 1.0f : 0.0f, 0, sec >= 10 && sec < 20 ? 1.0f : sec >= 70 && sec < 82 ? -1.0f : sec >= 100 && sec < 125 ? 1.0f : 0.0f, 0);
                tick();
                apply_hits();
                if (k % 300 == 299) {
                    const Mat4 m = phys.transform(v.id);
                    std::printf("SUB %3.0f s: asked %.1f m, depth %.1f m, pitch %.1f deg, speed %.1f m/s, air %.2f, %.0f hp, sea bed %.0f\n", static_cast<double>(sec + 1.0f / 60), static_cast<double>(phys.dive(v.id)), static_cast<double>(info.water_level - m.m[13]),
                                static_cast<double>(std::asin(std::clamp(m.m[9], -1.0f, 1.0f)) * 57.3f), static_cast<double>(phys.speed(v.id)), static_cast<double>(v.oxygen), static_cast<double>(v.hp), static_cast<double>(info.water_level - ground(m.m[12], m.m[14])));
                }
            }
            return;
        }
        std::printf("SUB: no submarine on this map\n");
        return;
    }
    if (std::getenv("SPAWN_LIST")) {  // every spawn group: whose it is now, how many points, how high over the ground
        std::map<int, std::array<float, 4>> g;
        for (const SpawnPt& sp : spawn_points) {
            auto& e = g[spawn_key(sp)];
            e[0] += 1, e[1] = static_cast<float>(spawn_team(sp, 1)), e[2] = sp.pos[1] - ground(sp.pos[0], sp.pos[2]), e[3] = sp.para;
        }
        for (auto& [k, e] : g) std::printf("SPAWN group %d: %.0f points, team %.0f, %.0f m over the ground%s\n", k, static_cast<double>(e[0]), static_cast<double>(e[1]), static_cast<double>(e[2]), e[3] > 0 ? ", by parachute" : "");
        return;
    }
    // KNIFE_CHECK=<weapon>: an enemy bot is stood 2, 3 and 4.5 m ahead and stabbed (alternate trigger, held: one blow);
    // then one knife is thrown at it from 12 m.
    if (const char* kc = std::getenv("KNIFE_CHECK")) {
        hand = weapon_def(con, kc), hand_ammo = Ammo::full(hand), hand_next = 0;
        std::printf("KNIFE check: %s, %d to throw at %.0f m/s after %.2f s; second trigger: %s\n", hand.name.c_str(), hand_ammo.rounds, static_cast<double>(hand.velocity), static_cast<double>(hand.fire_delay), hand_alt() ? hand_alt()->name.c_str() : "nothing");
        for (const WeaponDef* w : {static_cast<const WeaponDef*>(&hand), hand_alt()})
            if (w) std::printf("KNIFE   %s: projectile %s material %d, lives %.3f s at %.0f m/s, gravity x %.1f; against a chest %.1f, a head %.1f\n", w->name.c_str(), w->projectile.c_str(), w->material, static_cast<double>(w->ttl),
                               static_cast<double>(w->velocity), static_cast<double>(w->gravity), static_cast<double>(damage.damage(w->material, 41)), static_cast<double>(damage.damage(w->material, 40)));
        float p[3];
        phys.character_position(player, p);
            for (const float far : {4.8f, 3.4f, 2.0f, 12.0f, 8.0f}) {
                Bot* foe = nullptr;
                for (Bot& b : bots)
                    if (!b.dead && b.team != team && b.veh < 0 && !foe) foe = &b;
                if (!foe) break;
                const float before = foe->hp;
                const long was = stabs_;
                bool thrown = false;
                float gap = 0;
                for (int k = 0; k < 90 && !foe->dead; ++k) {
                    if (k == 0) phys.place_character(player, p[0], p[1], p[2]), phys.place_character(foe->ch, p[0], p[1], p[2] + far);
                    else if (far > 6) phys.place_character(foe->ch, p[0], p[1], p[2] + far, true);  // held still: a thrown knife takes 0.7 s from the press
                    float q[3], me[3];
                    phys.character_position(foe->ch, q), phys.character_position(player, me);
                    const float far_now = std::hypot(q[0] - me[0], q[2] - me[2]);
                    cam.yaw = std::atan2(q[0] - me[0], q[2] - me[2]);
                    cam.pitch = std::atan2(q[1] + 0.5f - me[1] - eye_height(), far_now) + (far > 10 ? 0.07f : 0.0f);  // at its body, standing or lying; the throw a little higher
                    if (throw_.at >= 0 && now + 1.0f / 60 >= throw_.at) gap = far_now;
                    player_hp = 1e6f;  // the others shoot back
                    if (far < 6 && k >= 5 && k < 40) fire_alt(now);
                    if (far > 6 && k >= 5 && !thrown) fire(now), thrown = true;
                    tick();
                    if (throw_.at >= 0 && now >= throw_.at) release(now);
                }
                std::printf("KNIFE check: %s from %.1f m: %ld blows, the bot had %.1f points, has %.1f%s; knives left %d\n", far < 6 ? "stab" : "throw", static_cast<double>(gap), stabs_ - was, static_cast<double>(before),
                            static_cast<double>(std::max(0.0f, foe->hp)), foe->dead ? " (dead)" : "", hand_ammo.rounds);
            }
        // The last knife, thrown through the player's own input step: the soldier then changes weapon by himself
        // (changeWeaponWhenNoAmmo), and the knife cannot be taken in hand again (cantSelectWhenNoAmmo).
        size_t knife = loadout.size();
        for (size_t i = 0; i < loadout.size(); ++i)
            if (loadout[i].first.change_empty && knife == loadout.size()) knife = i;
        if (knife == loadout.size()) return static_cast<void>(std::printf("KNIFE check: the player's kit has no weapon with changeWeaponWhenNoAmmo\n"));
        slot = knife, hand = loadout[knife].first, hand_ammo = Ammo::full(hand), hand_ammo.rounds = 1, hand_ammo.spare = 0, hand_next = 0, throw_.at = -1;
        std::printf("KNIFE check: kit:");
        for (const auto& [w, a] : loadout) std::printf(" %s", w.name.c_str());
        std::printf("; in hand %s with 1 left\n", hand.name.c_str());
        for (int k = 0; k < 90; ++k) {
            GameInput in;
            in.fire = k >= 5 && k < 10;
            player_hp = 1e6f;
            step_begin(now, 1.0f / 60, in);
            if (k == 5 || hand.name != loadout[knife].first.name) std::printf("KNIFE check: %.2f s after the press: in hand %s (knives left %d)\n", static_cast<double>(k - 5) / 60, hand.name.c_str(), k == 5 ? hand_ammo.rounds : loadout[knife].second.rounds);
            if (hand.name != loadout[knife].first.name) break;
            tick();
        }
        const std::string held = hand.name;
        select(knife);
        std::printf("KNIFE check: taking the knife back with none left: %s; next weapon from here: %s\n", hand.name == held ? "refused" : "taken", loadout[static_cast<size_t>(next_weapon(1))].first.name.c_str());
        loadout[knife].second.rounds = 2;
        select(knife);
        std::printf("KNIFE check: with 2 again (an ammunition box): %s\n", hand.name == held ? "refused" : "taken");
        return;
    }
    // ROCKET_CHECK=1: the player mans the first launcher and flies three rockets: one until it comes down, one left by
    // the exit key after 3 s, one ended by its own shot after 3 s.
    if (std::getenv("ROCKET_CHECK")) {
        for (size_t i = 0; i < vehicles.size(); ++i) {
            if (vehicles[i].rocket < 0 || vehicles[i].wrecked) continue;
            const int li = static_cast<int>(i);
            cur = li, seat = 0, vehicles[i].seats[0].who = -1, vehicles[i].team = team;
            phys.set_character_active(player, false);
            const Mat4 lm = phys.transform(vehicles[i].id);
            std::printf("ROCKET check: at %s, rocket %s\n", vehicles[i].name.c_str(), vehicles[static_cast<size_t>(vehicles[i].rocket)].name.c_str());
            for (int round = 0; round < 3; ++round) {
                for (int k = 0; k < 60 * 22 && cur == li; ++k) {  // waits out the reload
                    pose();
                    phys.look(vehicles[i].id, 0, 1, 0);  // ramp up
                    fire(now);
                    tick();
                }
                if (cur == li) { std::printf("ROCKET check: no launch\n"); break; }
                const float t0 = now;
                float top = 0, fastest = 0, far = 0;
                while (cur >= 0 && cur != li && now - t0 < 60) {
                    Veh& r = vehicles[static_cast<size_t>(cur)];
                    const Mat4 m = phys.transform(r.id);
                    top = std::max(top, m.m[13] - lm.m[13]), fastest = std::max(fastest, phys.speed(r.id)), far = std::hypot(m.m[12] - lm.m[12], m.m[14] - lm.m[14]);
                    phys.drive(r.id, rocket_throttle(r, 1.0f / 60), 0, now - t0 > 1.5f ? 0.5f : 0.0f, 0);  // nose down after 1.5 s
                    if (std::fmod(now - t0, 1.0f) < 1.0f / 60) std::printf("ROCKET   %.0f s: %.0f m away, %.0f m up, %.0f m/s, nose %.0f deg\n", static_cast<double>(now - t0), static_cast<double>(far), static_cast<double>(m.m[13] - lm.m[13]), static_cast<double>(phys.speed(r.id)), static_cast<double>(std::asin(std::clamp(m.m[9], -1.0f, 1.0f)) * 57.3f));
                    if (round == 1 && now - t0 > 3) get_in_out();
                    else if (round == 2 && now - t0 > 3) fire_alt(now);
                    if (round == 1 && now - t0 < 0.5f) get_in_out();  // locked for the first second
                    if (cur != li) tick();
                }
                std::printf("ROCKET check %d: %.1f s in the air, fastest %.0f m/s, highest %.0f m over the launcher, ended %.0f m away; the player is %s, %s; fuel used %.0f%%\n", round + 1, static_cast<double>(now - t0),
                            static_cast<double>(fastest), static_cast<double>(top), static_cast<double>(far), cur == li ? "back at the launcher" : cur < 0 ? "on foot" : "still in the rocket", player_dead ? "dead" : "alive",
                            static_cast<double>(std::min(1.0f, rocket_heat_) * 100));
            }
            return;
        }
        std::printf("ROCKET check: no launcher on this map\n");
        return;
    }
    // RUNOVER_CHECK=<m/s>: the first land vehicle is thrown at the player standing 12 m ahead of it.
    if (const char* rc = std::getenv("RUNOVER_CHECK")) {
        const float speed = static_cast<float>(std::atof(rc));
        for (size_t i = 0; i < vehicles.size(); ++i) {
            Veh& v = vehicles[i];
            if (v.plane || v.ship || v.fixed || v.wrecked) continue;
            const Mat4 m = phys.transform(v.id);
            const float x = m.m[12] + m.m[8] * 12, z = m.m[14] + m.m[10] * 12;
            phys.place_character(player, x, ground(x, z) + 0.2f, z);
            for (int k = 0; k < 90; ++k) tick();
            const float before = player_hp;
            for (int k = 0; k < 120 && !player_dead; ++k) {
                phys.set_velocity(v.id, m.m[8] * speed, 0, m.m[10] * speed);
                tick();
                apply_hits();
            }
            std::printf("RUNOVER check: %s at %.0f m/s, the player had %.1f points, has %.1f, %s\n", v.name.c_str(), static_cast<double>(speed), static_cast<double>(before), static_cast<double>(std::max(0.0f, player_hp)), player_dead ? "dead" : "alive");
            return;
        }
        return;
    }
    // TRACK_CHECK=1: each kind of tracked vehicle drives ahead 6 s, then turns on the spot 4 s; how far its tracks ran.
    if (std::getenv("TRACK_CHECK")) {
        std::set<std::string> seen;
        for (size_t i = 0; i < vehicles.size(); ++i) {
            Veh& v = vehicles[i];
            if (v.plane || v.ship || v.fixed || !seen.insert(v.name).second) continue;
            pose();
            auto tk = tracks_.find(v.name);
            if (tk == tracks_.end() || tk->second.empty()) continue;
            for (int phase = 0; phase < 2; ++phase) {
                double run[2] = {}, was[2] = {};
                float p0[3], p1[3];
                const Mat4 m0 = phys.transform(v.id);
                p0[0] = m0.m[12], p0[2] = m0.m[14];
                for (size_t k = 0; k < 2; ++k) was[k] = static_cast<double>(v.track_run[k]);
                for (int k = 0; k < (phase ? 240 : 360); ++k) {
                    phys.drive(v.id, phase ? 0.0f : 1.0f, phase ? 1.0f : 0.0f);
                    tick();
                    pose();
                    for (size_t q = 0; q < 2; ++q) run[q] = static_cast<double>(v.track_run[q]) - was[q];
                }
                const Mat4 m1 = phys.transform(v.id);
                p1[0] = m1.m[12], p1[2] = m1.m[14];
                std::printf("TRACK check %s %s: moved %.1f m, textures ran %.2f and %.2f (%.3f a metre by the mesh)\n", v.name.c_str(), phase ? "turning" : "ahead", static_cast<double>(std::hypot(p1[0] - p0[0], p1[2] - p0[2])), run[0], run[1],
                            static_cast<double>(tk->second[0].per_m));
            }
            phys.drive(v.id, 0, 0);
        }
        return;
    }
    if (std::getenv("DROP_CHECK")) {
        float p[3], q[3];
        phys.character_position(player, p);
        for (int h = 3; h <= 12; ++h) {
            phys.place_character(player, p[0], p[1] + 0.1f, p[2]);
            for (int i = 0; i < 60; ++i) tick();
            fall_damage(player, 0);
            phys.character_position(player, q);
            phys.place_character(player, q[0], q[1] + static_cast<float>(h), q[2], true);  // as off a ledge that high
            float top = 0;
            for (int i = 0; i < 240; ++i) {
                tick();
                float v[3];
                phys.character_velocity(player, v);
                top = std::max(top, -v[1]);
                if (i > 10 && phys.character_on_ground(player)) break;
            }
            for (int i = 0; i < 6; ++i) tick();
            std::printf("DROP %d m: lands at %.1f m/s, %.1f damage\n", h, static_cast<double>(top), static_cast<double>(fall_damage(player, 0)));
        }
        return;
    }
    // JETPACK_CHECK=<held seconds>: stand on the first kit on the ground, take it, hold the trigger that long, and
    // print the flight every 0.2 s until 12 s.
    if (const char* jc = std::getenv("JETPACK_CHECK"); jc && !kit_pickups_.empty()) {
        float home[3];
        phys.character_position(player, home);
        const KitPickup& k = kit_pickups_[0];
        for (auto& [i, m] : k.items) std::printf("JETPACK part %s (%s) bone %s\n", scene[i].owner.c_str(), scene[i].mesh.c_str(), scene[i].bone.c_str());
        std::printf("JETPACK kit %s at %.0f %.1f %.0f, %zu parts, back after %.0f s\n", k.kit.c_str(), k.pos[0], k.pos[1], k.pos[2], k.items.size(), k.delay);
        phys.place_character(player, k.pos[0], k.pos[1] + 0.5f, k.pos[2]);
        for (int i = 0; i < 60; ++i) walk(0, 0, false, false), tick();
        const bool took = pick_up_kit(false);
        pack_step(false, 0);
        std::printf("JETPACK kits lying after the swap: %zu%s\n", kits_lying_.size(), kits_lying_.empty() ? "" : (" (" + kits_lying_[0].kit + (kits_lying_[0].shown ? ", shown)" : ", no model)")).c_str());
        {
            const float a[3] = {k.pos[0], k.pos[1] + 0.6f, k.pos[2]}, b[3] = {k.pos[0], k.pos[1] + 5.5f, k.pos[2]};
            std::printf("JETPACK 5 m clear over the kit: %d\n", phys.line_of_sight(a, b, player, -1, -1));
        }
        if (!std::getenv("JETPACK_STAY")) {  // fly from where the soldier started, in the open
            phys.place_character(player, home[0], home[1] + 0.2f, home[2]);
            for (int i = 0; i < 60; ++i) walk(0, 0, false, false), tick();
        }
        std::printf("JETPACK taken %d, pack %d, weapons %zu, push %.1f / %.1f m/s2, heat +%.4f -%.4f a tick\n", took, pack_.found, loadout.size(), pack_.active[1], pack_.passive[1], pack_.heat_active, pack_.cooling);
        float p[3], y0, top = 0;
        phys.character_position(player, p), y0 = p[1];
        const float held = static_cast<float>(std::atof(jc));
        for (int i = 0; i < 720; ++i) {
            const bool on = i < static_cast<int>(held * 60);
            walk(0, 0, on && i == 0, false);
            pack_step(on, 1.0f / 60);
            const float before = p[1];
            tick();
            phys.character_position(player, p);
            top = std::max(top, p[1] - y0);
            if (i % 30 == 29 && (i < 180 || !phys.character_on_ground(player))) std::printf("JETPACK %.1f s: %.1f m up, %.1f m/s, heat %.2f, state %d%s\n", (i + 1) / 60.0, p[1] - y0, (p[1] - before) * 60, pack_heat_, pack_state_, phys.character_on_ground(player) ? " ground" : "");
            if (float d = fall_damage(player, player_full()); d > 0) std::printf("JETPACK landing: %.1f damage of %.0f\n", d, player_full());
        }
        std::printf("JETPACK top %.1f m\n", top);
        return;
    }
    for (int i = 0; i < 120; ++i) {  // aim at the nearest living enemy within 150 m and fire
        float p[3], best = 150 * 150;
        phys.character_position(player, p);
        const Bot* tgt = nullptr;
        for (const Bot& b : bots) {
            float d = (b.pos[0] - p[0]) * (b.pos[0] - p[0]) + (b.pos[2] - p[2]) * (b.pos[2] - p[2]);
            if (!b.dead && b.team != team && d < best) best = d, tgt = &b;
        }
        if (!tgt) break;
        float dx = tgt->pos[0] - p[0], dy = tgt->pos[1] + 1.2f - (p[1] + 1.5f), dz = tgt->pos[2] - p[2];
        cam.yaw = std::atan2(dx, dz), cam.pitch = std::atan2(dy, std::sqrt(dx * dx + dz * dz));
        walk(0, 0, false, false);
        fire(now);
        tick();
    }
    for (int i = 0; i < 120; ++i) walk(1, 0, false, false), tick();
    walk(0, 0, false, false);
    track("ran 2 s");
    get_in_out();
    for (int i = 0; i < 120 && cur >= 0; ++i) {
        phys.drive(vehicles[static_cast<size_t>(cur)].id, 1, 0);
        fire(now);
        tick();
    }
    get_in_out();
    for (int i = 0; i < 60; ++i) tick();
    track("end");
    for (int i = 0; i < static_cast<int>(sim_seconds * 60) && !game.winner; ++i) walk(0, 0, false, false), tick();
    int alive = 0, running = 0;
    for (const Bot& b : bots) alive += !b.dead, running += !b.dead && b.moving;
    std::printf("after %.0f s: %d of %zu bots alive, %d running for a flag; flags held %d / %d; tickets %.1f / %.1f, score %d / %d, captures %d / %d%s; player %s; "
                "bot deaths %d / %d; stuck sidesteps %d, jumps over %d; grenades %d, mines %d, packs %d, bombs %d; boardings %d, wrecks %d, vehicles back %d\n",
                now, alive, bots.size(), running, game.owned(1), game.owned(2), game.tickets[1], game.tickets[2], game.score[1], game.score[2], game.captures[1], game.captures[2],
                game.winner ? (game.winner == 1 ? ", team 1 won" : game.winner == 2 ? ", team 2 won" : ", draw") : "", player_dead ? "dead" : "alive", deaths[1], deaths[2],
                detours, vaults, grenades_thrown, mines_laid, packs_laid, bombs, boardings, wrecks, respawned_vehicles);
    std::printf("bots on foot: %d shots over %.0f m on average, %d met a soldier (%.1f %%); skill %.2f%s\n", bot_shots_, static_cast<double>(bot_shot_range_ / static_cast<float>(std::max(1, bot_shots_))), bot_hits_,
                100.0 * bot_hits_ / std::max(1, bot_shots_), static_cast<double>(opt.bot_skill), old_bots_ ? ", the rules of before 2026-12-30" : "");
    std::printf("stuck bots left where they were, nowhere to stand at the next point of their way: %d; jammed vehicles turned back by a face of material 99: %d; touches of such a face behind another, not counted: %d\n", no_footing_, phys.turned_back(), phys.shielded_touches());
    for (int k = 0; k < 2; ++k) std::printf("held up %s: %.0f of %.0f s, %d put on\n", k ? "driving" : "on foot", static_cast<double>(progress_.held[k]), static_cast<double>(progress_.going[k]), put);
    std::printf("ship decks: %d routes, %d stepped off, %d steps stood waiting for a route\n", ship_routes, ship_offs, ship_waits);
    if (std::getenv("HELD_LIST")) {
        std::vector<const Bot*> by;
        for (const Bot& b : bots) by.push_back(&b);
        std::sort(by.begin(), by.end(), [](const Bot* a, const Bot* c) { return a->held_s > c->held_s; });
        for (size_t k = 0; k < by.size() && k < 6; ++k)
            std::printf("  held: bot %d %.0f s, last at %.0f %.1f %.0f, in vehicle %d, wants %d, moving %d\n", static_cast<int>(by[k] - bots.data()), static_cast<double>(by[k]->held_s),
                        static_cast<double>(by[k]->held_at[0]), static_cast<double>(by[k]->held_at[1]), static_cast<double>(by[k]->held_at[2]), by[k]->veh, by[k]->want_veh, by[k]->moving);
    }
    std::printf("aircraft: %d take-offs by bots, %d given up on the ground, %.0f s in the air, %d aircraft destroyed\n", sorties, failed_takeoffs, static_cast<double>(air_s), plane_wrecks);
    std::printf("fixed guns: %d manned by bots, %d left idle; held up on foot within 60 s of leaving one %.0f s, walking to one %.0f s\n", gun_mans, gun_leaves, static_cast<double>(gun_held), static_cast<double>(gun_walk_held));
    std::printf("held up driving, by what it did: on its way %.0f, behind a moving one %.0f, round a standing one %.0f, backing %.0f, waiting for a route %.0f, turning %.0f s\n",
                static_cast<double>(progress_.why[0]), static_cast<double>(progress_.why[1]), static_cast<double>(progress_.why[2]), static_cast<double>(progress_.why[3]), static_cast<double>(progress_.why[4]), static_cast<double>(progress_.why[5]));
    // Soldiers who have not left where they came in: alive for 40 s and still within 12 m.
    int stayed = 0, held = 0;
    for (size_t i = 0; i < bots.size(); ++i) {
        const Bot& b = bots[i];
        if (b.dead || now - b.born_at < 40 || std::hypot(b.pos[0] - b.born[0], b.pos[2] - b.born[2]) > 12) continue;
        if (b.veh >= 0 || !b.moving) {  // holds the place it is ordered to, fights there, or has nothing to go to
            ++held;
            continue;
        }
        ++stayed;
        std::printf("  stayed: bot %zu team %d kit %d, %.0f s at %.0f %.1f %.0f (came in at %.0f %.1f %.0f), vehicle %d seat %d, area %d to %.0f %.0f, moving %d, target %d\n", i, b.team, b.kit,
                    static_cast<double>(now - b.born_at), static_cast<double>(b.pos[0]), static_cast<double>(b.pos[1]), static_cast<double>(b.pos[2]), static_cast<double>(b.born[0]),
                    static_cast<double>(b.born[1]), static_cast<double>(b.born[2]), b.veh, b.vseat, b.order_area, static_cast<double>(b.order_at[0]), static_cast<double>(b.order_at[1]), b.moving, b.target);
        if (b.veh >= 0) {
            const Veh& v = vehicles[static_cast<size_t>(b.veh)];
            std::printf("    in %s (fixed %d, plane %d, ship %d), %.1f m/s, airborne %d, jams %d\n", v.name.c_str(), v.fixed, v.plane, v.ship, static_cast<double>(phys.speed(v.id)), b.airborne, b.jams);
        }
    }
    std::printf("stayed at the spawn point: %d (and %d holding it, fighting or waiting there)\n", stayed, held);
    std::printf("vehicle blasts dealt: %d; bot steps waiting for a ride with no way on foot: %d\n", blasts_dealt_, no_way_waits_);
    std::printf("blasts: %d soldiers in reach, mean share %.2f, %d pushes; deaths by material 99: %d\n", blast_soldiers_, blast_soldiers_ ? static_cast<double>(blast_cover_ / static_cast<float>(blast_soldiers_)) : 0.0, blast_pushes_, deadly_touches_);
    if (std::getenv("VEH_LIST")) {
        for (size_t i = 0; i < vehicles.size(); ++i) {
            const Mat4 m = phys.transform(vehicles[i].id);
            std::printf("  vehicle %zu %s at %.0f %.0f %.0f (ground %.0f), plane %d ship %d troop boat %d, team %d, heading %.0f, half length %.0f width %.0f\n", i, vehicles[i].name.c_str(), static_cast<double>(m.m[12]), static_cast<double>(m.m[13]),
                        static_cast<double>(m.m[14]), static_cast<double>(ground(m.m[12], m.m[14])), vehicles[i].plane, vehicles[i].ship, troop_boat(vehicles[i]), vehicles[i].team,
                        static_cast<double>(std::atan2(m.m[8], m.m[10]) * 57.29578f), static_cast<double>(vehicles[i].len), static_cast<double>(vehicles[i].wid));
        }
        if (const char* pr = std::getenv("PROFILE")) {  // "x z0 z1": the top surface every 4 m along z
            float x = 0, z0 = 0, z1 = 0;
            std::sscanf(pr, "%f %f %f", &x, &z0, &z1);
            for (float z = z0; z <= z1; z += 4) {
                float lo = 0, hi = 120;
                const float top[3] = {x, 120, z};
                for (int k = 0; k < 20; ++k) {
                    const float mid = (lo + hi) / 2, at[3] = {x, mid, z};
                    (phys.line_of_sight(top, at, -1, -1, -1) ? hi : lo) = mid;
                }
                std::printf("  profile %.0f %.0f: top %.1f\n", static_cast<double>(x), static_cast<double>(z), static_cast<double>(hi));
            }
        }
        for (const SpawnPt& sp : spawn_points) {
            float lo = sp.pos[1] - 30, hi = sp.pos[1] + 1.5f;  // the first surface under it (binary search on sight lines)
            const float top[3] = {sp.pos[0], hi, sp.pos[2]};
            for (int k = 0; k < 20; ++k) {
                const float mid = (lo + hi) / 2, at[3] = {sp.pos[0], mid, sp.pos[2]};
                (phys.line_of_sight(top, at, -1, -1, -1) ? hi : lo) = mid;
            }
            std::printf("  spawn group %d team %d at %.1f %.1f %.1f (ground %.0f, surface under it %.1f)\n", spawn_key(sp), spawn_team(sp, 1), static_cast<double>(sp.pos[0]), static_cast<double>(sp.pos[1]),
                        static_cast<double>(sp.pos[2]), static_cast<double>(ground(sp.pos[0], sp.pos[2])), static_cast<double>(hi));
        }
    }
    if (std::getenv("SPAWN_CHECK")) {  // a soldier on every ship's spawn point, 5 s left standing: still where it was put?
        std::vector<std::pair<size_t, int>> test;
        for (size_t i = 0; i < spawn_points.size(); ++i)
            if (const SpawnPt& sp = spawn_points[i]; sp.veh >= 0) test.push_back({i, phys.add_character(sp.pos[0], spawn_height(sp) + 0.2f, sp.pos[2])});
        for (int k = 0; k < 150; ++k) phys.step(1.0f / 30);
        move_spawns();
        int kept = 0, ways = 0;
        for (auto [i, c] : test) {
            const SpawnPt& sp = spawn_points[i];
            float p[3];
            phys.character_position(c, p);
            const float off = std::hypot(p[0] - sp.pos[0], p[2] - sp.pos[2]);
            const bool ok = off < 1.5f && std::fabs(p[1] - sp.pos[1]) < 2 && !phys.character_swimming(c);
            kept += ok;
            // A way off the ship on its walk grid, from where the soldier stands (ladders counted).
            std::string way = "no walk grid";
            if (const ShipNav* g = ship_nav_for(vehicles[static_cast<size_t>(sp.veh)])) {
                const Mat4 m = phys.transform(vehicles[static_cast<size_t>(sp.veh)].id);
                const float d[3] = {p[0] - m.m[12], p[1] - m.m[13], p[2] - m.m[14]};
                float l[3];
                for (int k = 0; k < 3; ++k) l[k] = m.m[k * 4] * d[0] + m.m[k * 4 + 1] * d[1] + m.m[k * 4 + 2] * d[2];
                std::vector<float> route;
                float side[2];
                const int n = g->node_at(l[0], l[1], l[2]);
                int climbs = 0;
                if (n < 0) way = "not on a floor of its grid";
                else if (!g->path(n, l[0] + 5000, l[2] + 5000, route, side) || (side[0] == 0 && side[1] == 0)) way = "NO WAY OFF";
                else {
                    for (size_t k = 3; k + 2 < route.size(); k += 3) climbs += std::fabs(route[k + 1] - route[k - 2]) > 0.8f;
                    way = "way off, " + std::to_string(route.size() / 3 / 2) + " m, " + std::to_string(climbs) + " ladders";
                }
                ways += way.rfind("way off", 0) == 0;
            }
            std::printf("  spawn check: %s spawn at %.1f %.1f %.1f: soldier at %.1f %.1f %.1f, %.1f m off, swimming %d%s; %s\n", vehicles[static_cast<size_t>(sp.veh)].name.c_str(), static_cast<double>(sp.pos[0]),
                        static_cast<double>(sp.pos[1]), static_cast<double>(sp.pos[2]), static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]), static_cast<double>(off),
                        phys.character_swimming(c), ok ? "" : "  << moved", way.c_str());
            phys.set_character_active(c, false);
        }
        std::printf("spawn check: %d of %zu ship spawn points keep their soldier, %d have a way off\n", kept, test.size(), ways);
    }
    if (std::getenv("LADDER_CHECK")) {  // each ladder on a ship: a soldier at its foot walks into it for 6 s from each side
        int up = 0, all = 0;
        for (const Veh& v : vehicles) {
            const VehicleDef* d = def_for(v.name);
            if (!d || d->ladders.empty() || v.gone) continue;
            for (size_t k = 0; k + 5 < d->ladders.size(); k += 6) {
                const float* lo = &d->ladders[k];
                const float* hi = lo + 3;
                const float cx = (lo[0] + hi[0]) / 2, cz = (lo[2] + hi[2]) / 2;
                float best = -1e9f;
                for (int side = 0; side < 4; ++side) {
                    const float sx = side == 0 ? hi[0] + 0.45f : side == 1 ? lo[0] - 0.45f : cx, sz = side == 2 ? hi[2] + 0.45f : side == 3 ? lo[2] - 0.45f : cz;
                    const Mat4 m = phys.transform(v.id);
                    auto world = [&](float x, float y, float z, float* o) {
                        for (int r = 0; r < 3; ++r) o[r] = m.m[r] * x + m.m[4 + r] * y + m.m[8 + r] * z + m.m[12 + r];
                    };
                    float p[3], c[3];
                    world(sx, lo[1] + 0.3f, sz, p), world(cx, lo[1], cz, c);
                    const int ch = phys.add_character(p[0], p[1], p[2]);
                    const float y0 = p[1];
                    const float dx = c[0] - p[0], dz = c[2] - p[2], dl = std::max(0.01f, std::hypot(dx, dz));
                    static const char* lt = std::getenv("LADDER_TRACE");  // "<ship> <ladder>": its four tries, every 0.5 s
                    const bool tr = lt && std::string(lt) == lower(v.name) + " " + std::to_string(k / 6);
                    if (tr) std::printf("  ladder %s side %d: box %.1f %.1f %.1f - %.1f %.1f %.1f, start %.1f %.1f %.1f\n", v.name.c_str(), side, static_cast<double>(lo[0]), static_cast<double>(lo[1]),
                                        static_cast<double>(lo[2]), static_cast<double>(hi[0]), static_cast<double>(hi[1]), static_cast<double>(hi[2]), static_cast<double>(sx), static_cast<double>(lo[1] + 0.3f), static_cast<double>(sz));
                    for (int s = 0; s < 240; ++s) {  // straight on, as a player holds forward
                        phys.walk(ch, dx / dl * 2, dz / dl * 2, false), phys.step(1.0f / 30);
                        if (phys.character_on_ground(ch) && phys.character_ladder(ch) == 0) {  // standing on a floor, off the ladder
                            float q[3];
                            phys.character_position(ch, q);
                            best = std::max(best, q[1] - y0);
                        }
                        if (tr && s % 15 == 14) {
                            float q[3];
                            phys.character_position(ch, q);
                            const float e[3] = {q[0] - m.m[12], q[1] - m.m[13], q[2] - m.m[14]};
                            std::printf("    %.1f s: local %.1f %.1f %.1f, ladder %d, ground %d\n", static_cast<double>(s + 1) / 30, static_cast<double>(m.m[0] * e[0] + m.m[1] * e[1] + m.m[2] * e[2]),
                                        static_cast<double>(m.m[4] * e[0] + m.m[5] * e[1] + m.m[6] * e[2]), static_cast<double>(m.m[8] * e[0] + m.m[9] * e[1] + m.m[10] * e[2]), phys.character_ladder(ch), phys.character_on_ground(ch));
                        }
                    }
                    phys.set_character_active(ch, false);
                }
                const bool ok = best > hi[1] - lo[1] - 2.0f;  // up and off near its top (its rails rise up to 1.5 m above the floor there)
                up += ok, ++all;
                std::printf("  ladder check: %s ladder %zu, %.1f m tall: best climb %.1f m%s\n", v.name.c_str(), k / 6, static_cast<double>(hi[1] - lo[1]), static_cast<double>(best), ok ? "" : "  << not climbed");
            }
        }
        std::printf("ladder check: %d of %d ship ladders climbed\n", up, all);
    }
    if (std::getenv("ENTRY_CHECK")) {  // each entry point on a ship: a soldier where he can stand nearest it, in reach?
        int ok_n = 0, all = 0, walk_n = 0;
        if (cur >= 0) get_in_out();  // the test player out of whatever it got into: an entry whose seat is taken is passed over
        for (Veh& v : vehicles)  // and the bots out of theirs (the check ends the run)
            for (Seat& st : v.seats) st.who = -2;
        for (size_t vi = 0; vi < vehicles.size(); ++vi) {
            const Veh& v = vehicles[vi];
            const ShipNav* g = v.gone ? nullptr : ship_nav_for(v);
            if (!g) continue;
            int from = -1;  // a spawn point on this ship, to walk from
            const Mat4 m = phys.transform(v.id);
            for (const SpawnPt& sp : spawn_points)
                if (sp.veh == static_cast<int>(vi) && from < 0) from = g->node_at(sp.local[0], sp.local[1], sp.local[2]);
            for (const Veh::Entry& e : v.entries) {
                int best = -1;
                float bd = 1e9f;
                std::vector<std::pair<float, int>> near;  // floors in reach of the entry, to stand on in turn
                const int cx0 = static_cast<int>((e.pos[0] - e.radius - 1 - g->x0) / g->cell), cx1 = static_cast<int>((e.pos[0] + e.radius + 1 - g->x0) / g->cell);
                const int cz0 = static_cast<int>((e.pos[2] - e.radius - 1 - g->z0) / g->cell), cz1 = static_cast<int>((e.pos[2] + e.radius + 1 - g->z0) / g->cell);
                for (int cz = std::max(0, cz0); cz <= std::min(g->nz - 1, cz1); ++cz)
                    for (int cx = std::max(0, cx0); cx <= std::min(g->nx - 1, cx1); ++cx) {
                        const size_t ci = static_cast<size_t>(cz) * static_cast<size_t>(g->nx) + static_cast<size_t>(cx);
                        const float px = g->x0 + (static_cast<float>(cx) + 0.5f) * g->cell, pz = g->z0 + (static_cast<float>(cz) + 0.5f) * g->cell;
                        for (int n = g->first[ci]; n < g->first[ci + 1]; ++n) {
                            const float d = std::hypot(px - e.pos[0], g->level[static_cast<size_t>(n)] - e.pos[1], pz - e.pos[2]);
                            if (d < bd) bd = d, best = n;
                            if (d < e.radius - 0.3f) near.push_back({d, n});
                        }
                    }
                ++all;
                std::string how = "no floor near it";
                bool walk = false;  // from the ship's spawn: the route's end is where it is tested
                if (from >= 0) {
                    std::vector<float> route;
                    float side[2];
                    if (g->path(from, e.pos[0], e.pos[2], route, side) && route.size() >= 3) {
                        const int end = g->node_at(route[route.size() - 3], route[route.size() - 2], route[route.size() - 1]);
                        if (end >= 0 && std::hypot(route[route.size() - 3] - e.pos[0], route[route.size() - 2] - e.pos[1], route[route.size() - 1] - e.pos[2]) < e.radius) best = end, walk = true;
                    }
                }
                // The nearest floor may lie inside the gun itself (a deck gun's entry sits on its mount): a soldier put
                // there is thrown out. So floors in reach are tried in turn, a metre or more apart, until he stands.
                std::vector<int> spots;
                if (best >= 0) spots.push_back(best);
                std::sort(near.begin(), near.end());
                for (auto& [dn, n] : near) {
                    if (spots.size() >= 8) break;
                    if (std::none_of(spots.begin(), spots.end(), [&](int o) { return std::hypot(g->node_x(o) - g->node_x(n), g->level[static_cast<size_t>(o)] - g->level[static_cast<size_t>(n)], g->node_z(o) - g->node_z(n)) < 1.0f; }))
                        spots.push_back(n);
                }
                bool stood = false;
                for (size_t si = 0; si < spots.size() && !stood; ++si) {
                    best = spots[si];
                    const float lx = g->node_x(best), ly = g->level[static_cast<size_t>(best)], lz = g->node_z(best);
                    float w[3];
                    // The ship drifts (0.9 m/s on Omaha) and only the game carries soldiers with it, not the physics:
                    // the soldier is judged against the ship as it lay when he was put down.
                    phys.drive(v.id, 0, 0), phys.set_velocity(v.id, 0, 0, 0);  // a bot captain may have it under way (5 m/s on Omaha)
                    const Mat4 m2 = phys.transform(v.id);
                    for (int r = 0; r < 3; ++r) w[r] = m2.m[r] * lx + m2.m[4 + r] * (ly + 0.2f) + m2.m[8 + r] * lz + m2.m[12 + r];
                    const int ch = phys.add_character(w[0], w[1], w[2]);
                    for (int s = 0; s < 30; ++s) phys.step(1.0f / 30);
                    float p[3], ew[3];
                    phys.character_position(ch, p);
                    for (int r = 0; r < 3; ++r) ew[r] = m2.m[r] * e.pos[0] + m2.m[4 + r] * e.pos[1] + m2.m[8 + r] * e.pos[2] + m2.m[12 + r];
                    const float d = std::hypot(p[0] - ew[0], p[1] - ew[1], p[2] - ew[2]);
                    phys.set_character_active(ch, false);
                    float put[3];
                    for (int r = 0; r < 3; ++r) put[r] = m2.m[r] * lx + m2.m[4 + r] * ly + m2.m[8 + r] * lz + m2.m[12 + r];
                    const bool in = d < e.radius && std::hypot(p[0] - put[0], p[1] - put[1], p[2] - put[2]) < 1.5f;
                    if (std::getenv("ENTRY_WHERE")) {
                        // where he ended, in the ship's own space
                        float rel[3] = {p[0] - m2.m[12], p[1] - m2.m[13], p[2] - m2.m[14]}, loc[3];
                        for (int r = 0; r < 3; ++r) loc[r] = rel[0] * m2.m[r * 4] + rel[1] * m2.m[r * 4 + 1] + rel[2] * m2.m[r * 4 + 2];
                        std::printf("    try %zu: put at %.1f %.1f %.1f in the ship (entry %.1f %.1f %.1f), ended at %.1f %.1f %.1f; ship now %.1f over the water, on ground %d, swimming %d, ship speed %.1f\n", si, lx, ly, lz, e.pos[0], e.pos[1], e.pos[2], loc[0], loc[1], loc[2],
                                    m2.m[13] - info.water_level, phys.character_on_ground(ch), phys.character_swimming(ch), static_cast<double>(phys.speed(v.id)));
                    }
                    if (!in && si + 1 < spots.size()) continue;
                    stood = in;
                    walk = walk && si == 0;
                    ok_n += in;
                    walk_n += in && walk;
                    char buf[160];
                    if (std::getenv("ENTRY_WHERE")) std::printf("    entry at %.1f %.1f %.1f in the ship, nearest floor %.1f %.1f %.1f, soldier ended %.1f %.1f %.1f from the entry\n", e.pos[0], e.pos[1], e.pos[2], lx, ly, lz, p[0] - ew[0], p[1] - ew[1], p[2] - ew[2]);
                    std::snprintf(buf, sizeof buf, "stands %.1f m from it (radius %.1f)%s, %s", static_cast<double>(d), static_cast<double>(e.radius), in ? "" : " OUT OF REACH",
                                  from < 0 ? "no spawn on this ship" : walk ? "walkable from its spawn" : "NOT WALKABLE from its spawn");
                    how = buf;
                }
                std::printf("  entry check: %s seat %d: %s\n", v.name.c_str(), e.seat + 1, how.c_str());
            }
        }
        std::printf("entry check: %d of %d ship entry points in reach of a floor, %d of those walkable from the ship's spawn\n", ok_n, all, walk_n);
    }
    if (std::getenv("GUN_CHECK")) {  // guns fixed on land: a soldier where he can stand nearest each entry point, in reach?
        struct Try { size_t veh; int seat; float at[3], radius; int ch; bool route; };
        std::vector<Try> tries;
        int guns = 0, no_spot = 0;
        for (size_t vi = 0; vi < vehicles.size(); ++vi) {
            const Veh& v = vehicles[vi];
            if (v.gone || v.wrecked || !v.fixed) continue;
            ++guns;
            {  // its gun: what it fires, and that it turns and lifts on the look inputs
                Veh& vm = vehicles[vi];
                refresh_muzzles(vm);
                const Seat& s0 = vm.seats[0];
                auto aim = [&](float out[2]) {
                    refresh_muzzles(vm);
                    const float* z = vm.seats[0].muzzle.m + 8;
                    out[0] = std::atan2(z[0], z[2]) * 57.29578f, out[1] = std::asin(std::clamp(z[1] / std::max(1e-6f, std::hypot(z[0], z[1], z[2])), -1.0f, 1.0f)) * 57.29578f;
                };
                float a0[2] = {}, a1[2] = {}, a2[2] = {};
                if (s0.has_muzzle) {
                    aim(a0);
                    phys.look(vm.id, 1, 0, 0);
                    for (int k = 0; k < 30; ++k) phys.step(1.0f / 30);
                    aim(a1);
                    phys.look(vm.id, 0, -1, 0);
                    for (int k = 0; k < 30; ++k) phys.step(1.0f / 30);
                    aim(a2);
                    phys.look(vm.id, 0, 0, 0);
                }
                const float turned = std::remainder(a1[0] - a0[0], 360.0f), lifted = a2[1] - a1[1];
                std::printf("  gun check: %s: fires %s (%s), turned %.0f deg in 1 s, lifted %.0f deg in 1 s, %zu seats, hit points %.0f\n", v.name.c_str(),
                            s0.weapon.name.empty() ? "NOTHING" : s0.weapon.name.c_str(), s0.has_muzzle ? "muzzle found" : "NO MUZZLE", static_cast<double>(turned),
                            static_cast<double>(lifted), v.seats.size(), static_cast<double>(v.hp));
            }
            const Mat4 m = phys.transform(v.id);
            std::vector<Veh::Entry> es = v.entries;
            if (es.empty()) {  // none: 4 m from the hull's box; its origin stands in
                Veh::Entry e;
                e.radius = 4;
                es.push_back(e);
            }
            for (const Veh::Entry& e : es) {
                float w[3];
                for (int r = 0; r < 3; ++r) w[r] = m.m[r] * e.pos[0] + m.m[4 + r] * e.pos[1] + m.m[8 + r] * e.pos[2] + m.m[12 + r];
                float spot[3] = {}, bd = 1e9f;
                int why[4] = {};  // rejected: roofed or nothing below, no room, too far, a wall between
                for (float rad = 0.4f; rad < e.radius; rad += 0.25f)
                    for (int a = 0; a < 16; ++a) {
                        const float x = w[0] + rad * std::cos(a * 0.3927f), z = w[2] + rad * std::sin(a * 0.3927f);
                        float lo = w[1] - 4, hi = w[1] + 1;  // the floor under it, from 1 m over the entry (under a bunker's roof)
                        const float top[3] = {x, hi, z}, bottom[3] = {x, lo, z};
                        if (phys.line_of_sight(top, bottom, -1, -1, static_cast<int>(vi))) { ++why[0]; continue; }  // nothing within reach below
                        for (int k = 0; k < 16; ++k) {
                            const float mid = (lo + hi) / 2, at[3] = {x, mid, z};
                            (phys.line_of_sight(top, at, -1, -1, static_cast<int>(vi)) ? hi : lo) = mid;
                        }
                        if (hi > w[1] + 0.9f) { ++why[0]; continue; }  // solid at the top: inside a wall
                        const float eye[3] = {x, hi + 1.0f, z}, head[3] = {x, hi + 1.8f, z}, feet[3] = {x, hi + 0.3f, z};  // our soldier is 1.8 m tall
                        if (!phys.line_of_sight(feet, head, -1, -1, static_cast<int>(vi))) { ++why[1]; continue; }  // no room to stand (the gun itself aside)
                        const float dy = w[1] - hi, d = std::hypot(x - w[0], dy - std::clamp(dy, 0.0f, 1.8f), z - w[2]);
                        if (d >= e.radius || d >= bd) { why[2] += d >= e.radius; continue; }
                        const float to[3] = {w[0], std::max(w[1], ground(w[0], w[2])) + 0.5f, w[2]};  // entries lie at or just under the ground (AA guns)
                        if (!phys.line_of_sight(eye, to, -1, -1, static_cast<int>(vi))) { ++why[3]; continue; }  // a wall between
                        bd = d, spot[0] = x, spot[1] = hi, spot[2] = z;
                    }
                if (bd > 1e8f) {
                    ++no_spot;
                    std::printf("  gun check: %s seat %d at %.0f %.0f %.0f: NO PLACE TO STAND within %.1f m (tried: %d roofed or nothing below, %d no room, %d too far, %d a wall between; ground %.1f)\n", v.name.c_str(), e.seat + 1, static_cast<double>(w[0]), static_cast<double>(w[1]),
                                static_cast<double>(w[2]), static_cast<double>(e.radius), why[0], why[1], why[2], why[3], static_cast<double>(ground(w[0], w[2])));
                    continue;
                }
                bool route = false;  // on the bots' infantry map, from the nearest spawn point
                if (nav.n > 0) {
                    const SpawnPt* near = nullptr;
                    float nd = 1e18f;
                    for (const SpawnPt& sp : spawn_points)
                        if (const float d = (sp.pos[0] - spot[0]) * (sp.pos[0] - spot[0]) + (sp.pos[2] - spot[2]) * (sp.pos[2] - spot[2]); sp.veh < 0 && d < nd) nd = d, near = &sp;
                    if (near) {
                        const std::vector<float> p = nav_path(nav, near->pos[0], near->pos[2], spot[0], spot[2]);
                        route = p.size() >= 2 && std::hypot(p[p.size() - 2] - w[0], p[p.size() - 1] - w[2]) < e.radius + 2;
                    }
                }
                tries.push_back({vi, e.seat, {w[0], w[1], w[2]}, e.radius, phys.add_character(spot[0], spot[1] + 0.2f, spot[2]), route});
            }
        }
        for (int k = 0; k < 30; ++k) phys.step(1.0f / 30);
        int in = 0, routed = 0;
        for (const Try& tr : tries) {
            float p[3];
            phys.character_position(tr.ch, p);
            const float dy = tr.at[1] - p[1], d = std::hypot(p[0] - tr.at[0], dy - std::clamp(dy, 0.0f, 1.8f), p[2] - tr.at[2]);
            const bool ok = d < tr.radius;
            in += ok, routed += ok && tr.route;
            if (!ok || !tr.route)
                std::printf("  gun check: %s seat %d at %.0f %.0f %.0f: stands %.1f m from it (radius %.1f)%s%s\n", vehicles[tr.veh].name.c_str(), tr.seat + 1, static_cast<double>(tr.at[0]),
                            static_cast<double>(tr.at[1]), static_cast<double>(tr.at[2]), static_cast<double>(d), static_cast<double>(tr.radius), ok ? "" : " OUT OF REACH",
                            tr.route ? "" : ", no route on the infantry map");
            phys.set_character_active(tr.ch, false);
        }
        std::printf("gun check: %d fixed guns, %zu entry points tried: %d in reach, %d of those with a route; %d with no place to stand\n", guns, tries.size() + static_cast<size_t>(no_spot), in, routed, no_spot);
    }
    if (std::getenv("BOT_LIST"))
        for (size_t i = 0; i < bots.size(); ++i) {
            const Bot& b = bots[i];
            std::printf("  bot %zu team %d %s: %.0f m from where it came in %.0f s ago, vehicle %d, area %d, %s, target %d, far from its goal %.0f m\n", i, b.team, b.dead ? "dead" : "alive",
                        static_cast<double>(std::hypot(b.pos[0] - b.born[0], b.pos[2] - b.born[2])), static_cast<double>(now - b.born_at), b.veh, b.order_area, b.moving ? "walking" : "standing", b.target,
                        static_cast<double>(std::hypot(b.pos[0] - b.order_at[0], b.pos[2] - b.order_at[1])));
        }
    // Parked vehicles after 5 s: those pushed away (spawned inside something) or tipped over.
    int moved = 0, tipped = 0;
    for (size_t i = 0; i < vehicles.size(); ++i) {
        if (static_cast<int>(i) == cur) continue;
        Mat4 t = phys.transform(vehicles[i].id);
        const Mat4& w = vehicles[i].start;
        float dx = t.m[12] - w.m[12], dy = t.m[13] - w.m[13], dz = t.m[14] - w.m[14];
        if (dx * dx + dy * dy + dz * dz > 4) {
            ++moved;
            const Veh& mv = vehicles[i];
            int crew = 0;
            for (const Seat& st : mv.seats) crew += st.who != -2;
            std::printf("  moved: %s %.1f %.1f %.1f%s\n", mv.name.c_str(), dx, dy, dz, mv.ship ? (" (ship: speed now " + std::to_string(phys.speed(mv.id)) + " m/s, throttle " + std::to_string(phys.engine_throttle(mv.id)) + ", crew " + std::to_string(crew) + ", driver " + std::to_string(mv.seats.empty() ? -9 : mv.seats[0].who) + ")").c_str() : "");
        }
        if (t.m[5] < 0.7f) ++tipped, std::printf("  tipped: %s up %.2f\n", vehicles[i].name.c_str(), t.m[5]);
    }
    std::printf("parked vehicles: %zu, moved > 2 m: %d, tipped: %d\n", vehicles.size(), moved, tipped);
}

// --shot with --drive: settles 2 s, drives 4 s (last 2 s steering right) firing from 2 s; aircraft: 20 s take-off,
// pulling up from 12 s to 16 s. Prints the track.
void Game::demo_vehicle() {
    const Veh& v = vehicles[static_cast<size_t>(cur)];
    int steps = v.plane ? 1200 : 360;
    for (int i = 0; i < steps; ++i) {
        if (v.plane) phys.drive(v.id, i < 120 ? 0.0f : 1.0f, 0, i >= 720 && i < 960 ? -0.4f : 0.0f);
        else phys.drive(v.id, i < 120 ? 0.0f : 1.0f, i < 240 || opt.fire_ahead ? 0.0f : 1.0f);
        if (!opt.fire_ahead) phys.look(v.id, i >= 120 ? 1.0f : 0.0f, i >= 120 ? -1.0f : 0.0f);  // turrets swing round, guns up
        if (i >= 120 && i % 20 == 0) fire(static_cast<float>(i) / 60.0f);
        phys.step(1.0f / 60);
        apply_hits();
        armor_effects();
        effects.step(1.0f / 60);
        Mat4 t = phys.transform(v.id);
        if (i % 30 == 29) std::printf("t %.1f s: pos %.1f %.1f %.1f, up %.2f %.2f %.2f, speed %.1f m/s\n", (i + 1) / 60.0, t.m[12], t.m[13], t.m[14], t.m[4], t.m[5], t.m[6], phys.speed(v.id));
    }
}

// Puts an object's parts at a transform. Without joints their places within it never change, so the template is walked
// once (walking it every frame took 0.2 ms a soldier on a Cortex-A9).
void Game::place(const std::string& tmpl, const Mat4& world, size_t first, size_t count, const std::function<bool(const std::string&)>& hide,
                 char kind, bool wreck) {
    auto found = rest_.try_emplace({tmpl, kind});
    if (found.second)
        for (const DrawItem& d : build_object(con, vfs, tmpl, Mat4::identity(), skipped, nullptr, hide, wreck)) found.first->second.push_back(d.world);
    const std::vector<Mat4>& rest = found.first->second;
    for (size_t i = 0; i < rest.size() && i < count; ++i) scene[first + i].world = world * rest[i];
}

void Game::pose() {
    drawn_ = true;
    // Every vehicle's parts (wheels, turrets, control surfaces, propellers); destroyed ones show their wreck.
    const Mat4 hidden = translate(0, -10000, 0);
    for (const Cloth& c : cloths_) scene[c.item].world = game.flags[c.flag].team == c.team ? c.world : hidden;
    for (size_t k = 0; k < game.ctf.size() && k < ctf_items_.size(); ++k) {
        const CtfFlag& f = game.ctf[k];
        std::vector<DrawItem> parts = build_object(con, vfs, f.tmpl, translate(f.pos[0], f.pos[1], f.pos[2]), skipped);
        for (size_t i = 0; i < parts.size() && i < ctf_items_[k].second; ++i) scene[ctf_items_[k].first + i].world = parts[i].world;
    }
    for (Veh& v : vehicles) {
        const int state = v.wrecked ? 2 : 1;
        const bool parked = phys.parked(v.id);
        if (parked && v.posed == state) continue;
        v.posed = parked ? state : 0;
        Mat4 t = phys.transform(v.id);
        auto found = rigs_.try_emplace(v.name);
        Rig& rig = found.first->second;
        if (found.second) {
            rig = build_rig(con, vfs, v.name, skipped, [&](const std::string& n, int o) { return phys.joint_index(v.id, n, o) >= 0; });
            for (Rig::Node& n : rig.nodes) n.joint = phys.joint_index(v.id, n.name, n.occurrence);
            // Its tracks. The original moves the texture by a fixed step a drawn frame (engine revs x gear ratio x the
            // script's speed), so its pace hangs on the frame rate. Ours: the texture runs with the ground under that
            // track, at the mesh's own texture scale, in the direction the script's sign gives.
            std::vector<Track>& tr = tracks_[v.name];
            for (size_t i = 0; i < rig.parts.size() && i < v.parts; ++i) {
                const ConObject* t = object_template(rig.parts[i].owner);
                if (!t || lower(t->type) != "animatedbundle") continue;
                float sp[3] = {};
                for (auto& [k, a] : t->props)
                    if (k == "setanimatedtexturespeed" && !a.empty()) parse_vec3(a[0], sp);
                if (sp[0] == 0 && sp[1] == 0) continue;
                Track k;
                k.part = i, k.dir[0] = sp[0] > 0 ? 1.0f : sp[0] < 0 ? -1.0f : 0.0f, k.dir[1] = sp[1] > 0 ? 1.0f : sp[1] < 0 ? -1.0f : 0.0f;
                try {
                    const SmMesh m = sm_parse(vfs.read(scene[v.first + i].mesh));
                    for (int c = 0; c < 3; ++c) k.mid[c] = (m.bbox[c] + m.bbox[c + 3]) / 2;
                    double sum = 0, area = 0;  // the texture's gradient along the surface, by area
                    if (!m.lods.empty())
                        for (const SmMaterial& mat : m.lods[0]) {
                            const size_t st = mat.stride / 4;
                            const std::vector<uint32_t> tri = sm_triangles(mat);
                            for (size_t f = 0; f + 2 < tri.size(); f += 3) {
                                const float *a = &mat.vertices[tri[f] * st], *b = &mat.vertices[tri[f + 1] * st], *c = &mat.vertices[tri[f + 2] * st];
                                double e1[3], e2[3];
                                for (int q = 0; q < 3; ++q) e1[q] = static_cast<double>(b[q]) - static_cast<double>(a[q]), e2[q] = static_cast<double>(c[q]) - static_cast<double>(a[q]);
                                const int uv = k.dir[0] != 0 ? 6 : 7;
                                const double d1 = static_cast<double>(b[uv]) - static_cast<double>(a[uv]), d2 = static_cast<double>(c[uv]) - static_cast<double>(a[uv]);
                                const double g11 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], g12 = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2], g22 = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2];
                                const double det = g11 * g22 - g12 * g12;
                                if (det < 1e-12) continue;
                                const double grad2 = (d1 * d1 * g22 - 2 * d1 * d2 * g12 + d2 * d2 * g11) / det, ar = std::sqrt(det) / 2;
                                sum += std::sqrt(std::max(0.0, grad2)) * ar, area += ar;
                            }
                        }
                    k.per_m = area > 0 ? static_cast<float>(sum / area) : 0.0f;
                } catch (const std::exception&) {
                }
                if (std::getenv("TRACK_LIST")) std::printf("TRACK %s part %s: texture runs %.3f a metre, direction %.0f/%.0f, middle x %.2f\n", v.name.c_str(), rig.parts[i].owner.c_str(), static_cast<double>(k.per_m), static_cast<double>(k.dir[0]), static_cast<double>(k.dir[1]), static_cast<double>(k.mid[0]));
                if (k.per_m > 0) tr.push_back(k);
            }
        }
        const Mat4& at = v.wrecked ? hidden : t;
        nodes_.resize(rig.nodes.size());
        for (size_t i = 0; i < rig.nodes.size(); ++i) {
            const Rig::Node& n = rig.nodes[i];
            nodes_[i] = (n.parent < 0 ? at : nodes_[static_cast<size_t>(n.parent)]) * n.local * phys.joint(v.id, n.joint);
        }
        const std::vector<Rig::Part>& parts = rig.parts;
        for (size_t i = 0; i < parts.size() && i < v.parts; ++i) {
            scene[v.first + i].world = (parts[i].node < 0 ? at : nodes_[static_cast<size_t>(parts[i].node)]) * parts[i].local;
            for (Seat& st : v.seats) {
                if (!st.weapon.name.empty() && parts[i].owner == st.weapon.name) st.muzzle = scene[v.first + i].world, st.has_muzzle = true;
                if (!st.alt.name.empty() && parts[i].owner == st.alt.name) st.alt_muzzle = scene[v.first + i].world, st.has_alt_muzzle = true;
            }
        }
        if (v.rocket >= 0)  // a rocket launcher's weapon has no mesh of its own: where the FireArms itself sits on the ramp
            for (const Rig::Part& k : rig.marks)
                for (Seat& st : v.seats)
                    if (k.owner == st.weapon.name && guided(st.weapon)) st.muzzle = (k.node < 0 ? at : nodes_[static_cast<size_t>(k.node)]) * k.local, st.has_muzzle = true;
        if (auto tk = tracks_.find(v.name); tk != tracks_.end() && !tk->second.empty() && !v.wrecked) {
            float lin[3], ang[3];
            phys.velocity(v.id, lin), phys.spin(v.id, ang);
            const float dt = tracks_at_ < 0 ? 0.0f : std::clamp(now - tracks_at_, 0.0f, 0.1f);
            v.track_shift.resize(tk->second.size());
            for (size_t k = 0; k < tk->second.size(); ++k) {
                const Track& tr = tk->second[k];
                if (tr.part >= v.parts) continue;
                // the track's place across the hull: the middle of its mesh, as just placed
                const float* w = scene[v.first + tr.part].world.m;
                float side = 0;
                for (int c = 0; c < 3; ++c) side += (w[c] * tr.mid[0] + w[4 + c] * tr.mid[1] + w[8 + c] * tr.mid[2] + w[12 + c] - t.m[12 + c]) * t.m[c];
                const float along = lin[0] * t.m[8] + lin[1] * t.m[9] + lin[2] * t.m[10] - (ang[0] * t.m[4] + ang[1] * t.m[5] + ang[2] * t.m[6]) * side;
                for (int c = 0; c < 2; ++c) {
                    float& s = v.track_shift[k][static_cast<size_t>(c)];
                    // at most 0.45 of the pattern a frame: beyond half it would seem to run backwards
                    const float step = std::clamp(tr.dir[c] * tr.per_m * along * dt, -0.45f, 0.45f);
                    s = std::remainder(s + step, 1.0f);
                    scene[v.first + tr.part].uv_shift[c] = s;
                    if (c == 0 && k < 2) v.track_run[k] += step;
                }
            }
        }
        place(v.name, v.wrecked && !v.gone ? t : hidden, v.wreck_first, v.wreck_parts, nullptr, 'w', true);
    }
    tracks_at_ = now;
    if (cur >= 0) chase();
    if (now < delay_cam_.until) cam.x = delay_cam_.pos[0], cam.y = delay_cam_.pos[1], cam.z = delay_cam_.pos[2], cam.yaw = delay_cam_.yaw, cam.pitch = delay_cam_.pitch;
    else chase_at_ = -1;
    soldiers.clear();
    if (player >= 0) {
        float p[3];
        phys.character_position(player, p);
        if (player_dead) std::copy(player_died, player_died + 3, p);  // the character itself is parked far below the world
        // The soldier faces the camera direction; hidden far below while in a vehicle or seen in first person.
        bool fp = first_person && cur < 0 && !player_dead && scope.empty();
        const Seat* in_seat = shown_seat(cur, seat);  // seated where the seat shows its soldier (Willys, gunners on top)
        Mat4 w = in_seat ? seated(cur, *in_seat)
                 : cur >= 0 || fp ? translate(0, -10000, 0) : translate(p[0], lived_ ? p[1] : -10000, p[2]) * rotation_ypr(cam.yaw * 57.29578f, 0, 0);
        place(soldier_tmpl, w, sol_first, sol_parts, hide_1p, '3');
        if (phys.character_on_ground(player) || cur >= 0) {  // in the air: keep the last state
            const char* base = posture == 2 ? "lb_lie" : posture == 1 ? "lb_crouch" : "";
            if (*base)
                lower_state = std::string(base) + (move_f > 0.1f ? "forward" : move_f < -0.1f ? "backward"
                                                 : move_r > 0.1f ? "straferight" : move_r < -0.1f ? "strafeleft" : "");
            else
                lower_state = move_f > 0.1f ? "lb_runforward" : move_f < -0.1f ? "lb_runbackward"
                            : move_r > 0.1f ? "lb_straferight" : move_r < -0.1f ? "lb_strafeleft" : "lb_stand";
        }
        // Upper body: the held weapon's state (copyState2 names them by weapon: Ub_StandAimBar1918).
        std::string held = cur < 0 ? hand.name : "";
        std::string upper = posture == 2 ? "ub_lie" + held : posture == 1 ? "ub_crouch" + held
                          : move_f > 0.1f ? "ub_runforward" + held : move_f < -0.1f ? "ub_runbackward" + held
                          : move_r > 0.1f ? "ub_straferight" + held : move_r < -0.1f ? "ub_strafeleft" + held : "ub_standaim" + held;
        SoldierView me;
        me.first = sol_first, me.parts = sol_parts, me.lower = lower_state, me.upper = held.empty() ? "" : upper;
        me.pose = me.upper;
        if (!held.empty()) arm_states(me, held, hand, hand_ammo, last_shot, posture);
        if (in_seat) me.lower = in_seat->lower, me.upper = me.pose = in_seat->upper, me.weapon.clear(), me.act.clear(), me.rest.clear();
        else if (player_dead) me.lower = "lb_diecheststand", me.upper = me.pose = "ub_diecheststand", me.weapon.clear(), me.act.clear(), me.hold = player_died_at;
        else if (cur < 0) motion_states(player, move_f, me);
        if (cur < 0 && slot < loadout_items.size()) me.held_first = loadout_items[slot].first, me.held_parts = now < threw_at_ + hand.hide ? 0 : loadout_items[slot].second;
        // First person: the 1p arms and body hang from the camera at the eye (center1pHands), with the states'
        // first-person animations; the held weapon follows their right hand.
        Mat4 eye = translate(p[0], p[1] + eye_height(), p[2]) * rotation_ypr(cam.yaw * 57.29578f, -cam.pitch * 57.29578f, 0);
        // shortcut: center1pHands' x (-0.12) is left out and the arms' field of view is 0.75 rad, both fitted by eye to
        // an original-client screenshot (El Alamein, Thompson); set1pFov (0.47) drew them nearly twice as large.
        const float zp = aim_sights_ ? 0 : aim_;  // the original's soldierZoomPosition
        Mat4 rig = fp ? eye * translate(zp * aim_pos_[0], hands[1] + zp * aim_pos_[1], hands[2] + zp * aim_pos_[2]) : translate(0, -10000, 0);
        place(soldier_tmpl, rig, fp_first, fp_parts, hide_3p, '1');
        if (fp) {
            SoldierView mine = me;
            mine.first = fp_first, mine.parts = fp_parts, mine.first_person = true, mine.fov = 0.75f;
            mine.muzzle = hand.muzzle, mine.shot = last_shot;
            if (aim_sights_) mine.aim = aim_, std::copy_n(aim_pos_, 3, mine.sight), std::copy_n(aim_turn_, 3, mine.sight + 3);
            std::copy(hand.muzzle_pos, hand.muzzle_pos + 3, mine.muzzle_pos);
            soldiers.push_back(mine);
        } else {
            soldiers.push_back(me);
        }
        if (chute_parts) {
            bool open = cur < 0 && phys.parachute_open(player);
            // The model's origin is its harness: at the shoulders (1.3 m, fitted by eye on a screenshot).
            Mat4 cw = open ? translate(p[0], p[1] + 1.3f, p[2]) * rotation_ypr(cam.yaw * 57.29578f, 0, 0) : translate(0, -10000, 0);
            place("Parachute", cw, chute_first, chute_parts, nullptr, 'p');
        }
        if (fp) {
            cam.x = eye.m[12], cam.y = eye.m[13], cam.z = eye.m[14];
        } else if (cur < 0) {  // third-person camera over the shoulder
            float dx = std::sin(cam.yaw) * std::cos(cam.pitch), dy = std::sin(cam.pitch), dz = std::cos(cam.yaw) * std::cos(cam.pitch);
            cam.x = p[0] - dx * 4.5f, cam.y = p[1] + eye_height() + 0.2f - dy * 4.5f, cam.z = p[2] - dz * 4.5f;
        }
    }
    for (Bot& b : bots) {  // running, standing or fallen, facing where they go or aim; crews are not drawn (shortcut)
        if (!b.dead && b.veh < 0) phys.character_position(b.ch, b.pos);
        const Seat* bseat = b.dead ? nullptr : shown_seat(b.veh, b.vseat);
        Mat4 bw = bseat ? seated(b.veh, *bseat)
                  : b.veh >= 0 ? translate(0, -10000, 0) : translate(b.pos[0], b.pos[1], b.pos[2]) * rotation_ypr(b.yaw, 0, 0);
        place(b.tmpl, bw, b.first, b.parts, hide_1p, '3');
        SoldierView v;
        bool side = on_sidearm(b, now);
        v.first = b.first, v.parts = b.parts, v.held_first = side ? b.side_first : b.held_first, v.held_parts = side ? b.side_parts : b.held_parts;
        if (b.dead) v.lower = "lb_" + fall_state(b), v.upper = v.pose = "ub_" + fall_state(b), v.hold = opt.shot ? -1000.0f : b.died_at, soldiers.push_back(v);
        else {
            const WeaponDef& gun = side ? b.sidearm : b.weapon;
            const std::string& w = gun.name;
            const char* lower_b = b.posture == 2 ? "lb_lie" : b.posture == 1 ? "lb_crouch" : b.moving ? "lb_runforward" : "lb_stand";
            std::string upper = b.posture == 2 ? "ub_lie" + w : b.posture == 1 ? "ub_crouch" + w : b.moving ? "ub_runforward" + w : "ub_standaim" + w;
            v.lower = lower_b, v.upper = w.empty() ? "" : upper;
            if (!w.empty()) arm_states(v, w, gun, side ? b.side_ammo : b.ammo, b.last_shot, b.posture);
            v.pose = upper;
            if (bseat) v.lower = bseat->lower, v.upper = v.pose = bseat->upper, v.weapon.clear(), v.act.clear(), v.rest.clear(), v.held_parts = 0;  // c_AsmHideWeapon
            else if (b.veh < 0) motion_states(b.ch, b.moving ? 1.0f : 0.0f, v);
            // Wounded: the original's flinch (Ub_Hit..., Lb_Hit... standing still). shortcut: shown 0.4 s, not until
            // the animation ends, and never over a reload.
            if (b.veh < 0 && now - b.hit_at < 0.4f && !(side ? b.side_ammo : b.ammo).reloading(now)) {
                const std::string hit = b.posture == 2 ? "hitlie" : std::string(b.hit_back ? "hitback" : "hitchest") + (b.posture == 1 ? "crouch" : "stand");
                v.upper = "ub_" + hit, v.upper_hold = b.hit_at, v.span = 0;
                v.act = v.upper, v.act_at = b.hit_at, v.loop = false;
                if (b.posture != 2 && !b.moving) v.lower = "lb_" + hit, v.lower_hold = b.hit_at;
            }
            soldiers.push_back(v);
        }
    }
}

// --- a battle a server runs: the server's objects take the spare vehicles and soldiers ---
int Game::net_spares(const std::string& tmpl) const {
    return static_cast<int>(std::count_if(vehicles.begin(), vehicles.end(), [&](const Veh& v) { return v.spare && lower(v.name) == lower(tmpl); }));
}

int Game::net_vehicle(const std::string& tmpl, const Mat4& at) {
    int best = -1;
    float near = 1e30f;
    for (size_t i = 0; i < vehicles.size(); ++i) {  // the spare one that was placed nearest: its spawner's own
        const Veh& v = vehicles[i];
        if (!v.spare || lower(v.name) != lower(tmpl)) continue;
        const float dx = v.start.m[12] - at.m[12], dz = v.start.m[14] - at.m[14], d = dx * dx + dz * dz;
        if (d < near) near = d, best = static_cast<int>(i);
    }
    if (best < 0) return -1;
    Veh& v = vehicles[static_cast<size_t>(best)];
    v.spare = v.wrecked = v.gone = false, v.posed = 0;
    phys.reset_vehicle(v.id, at);
    return best;
}

void Game::net_vehicle_move(int i, const Mat4& at) {
    Veh& v = vehicles[static_cast<size_t>(i)];
    phys.reset_vehicle(v.id, at), v.posed = 0;
}

void Game::net_vehicle_gone(int i) {
    Veh& v = vehicles[static_cast<size_t>(i)];
    v.spare = v.wrecked = v.gone = true, v.posed = 0;
    phys.remove_vehicle(v.id);
}

int Game::net_soldier(int tm, int kit) {
    int any = -1;
    for (size_t i = 0; i < bots.size() && any < 0; ++i) {
        if (!bots[i].spare || bots[i].team != tm) continue;
        if (bots[i].kit == kit) any = static_cast<int>(i);
    }
    for (size_t i = 0; i < bots.size() && any < 0; ++i)
        if (bots[i].spare && bots[i].team == tm) any = static_cast<int>(i);
    if (any < 0) return -1;
    Bot& b = bots[static_cast<size_t>(any)];  // comes in alive and whole; the server's first state says otherwise
    b.spare = b.dead = false, b.hp = 30, b.posture = 0, b.hit_at = b.last_shot = -10, b.next_fire = 0, b.net_item = -1;
    b.ammo = Ammo::full(b.weapon), b.side_ammo = Ammo::full(b.sidearm);
    phys.set_character_active(b.ch, true);
    return any;
}

void Game::net_soldier_move(int i, const float pos[3], float heading, bool moving) {
    Bot& b = bots[static_cast<size_t>(i)];
    std::copy(pos, pos + 3, b.pos), b.yaw = heading, b.moving = moving && !b.dead;
    if (!b.dead) phys.place_character(b.ch, pos[0], pos[1], pos[2]);
}

// The weapon models a stand-in soldier can show are its kit's primary and pistol: any other item in the server's
// soldier's hand (knife, grenade, tool) shows the primary. shortcut: ours, until every kit weapon has its model there.
void Game::net_soldier_state(int i, float hp, bool firing, int item) {
    Bot& b = bots[static_cast<size_t>(i)];
    if (hp >= 0) {
        if (hp < b.hp - 0.01f) {
            if (hp > 0) b.hit_at = now;
            voice(b.ch, b.pos, b.tmpl, i, hp <= 0);
        }
        if (hp <= 0 && !b.dead) b.dead = true, b.died_at = now, b.moving = false, phys.set_character_active(b.ch, false);
        else if (hp > 0 && b.dead) b.dead = false, b.posture = 0, phys.set_character_active(b.ch, true);  // a medic cannot do this in bf1942; a new life in the same object
        b.hp = hp;
    }
    if (item >= 0 && item != b.net_item) {
        b.net_item = item;
        const bool side = !b.sidearm.name.empty() && item_index(object_template(b.sidearm.name)) == item;
        b.ammo = Ammo::full(b.weapon);
        if (side && !b.ammo.unlimited) b.ammo.rounds = b.ammo.spare = 0;  // what on_sidearm() looks at
    }
    if (!firing || b.dead || now < b.next_fire) return;
    const bool side = on_sidearm(b, now);
    const WeaponDef& w = side ? b.sidearm : b.weapon;
    if (w.name.empty()) return;
    // shortcut: the shots of a stand-in come at its weapon's own rate while the server's soldier is firing (the
    // server tells that it fires, not each round), along where it faces (its pitch is not carried yet).
    b.next_fire = now + std::max(w.interval, 0.05f), b.last_shot = now;
    const float yaw = b.yaw / 57.29578f, d[3] = {std::sin(yaw), 0, std::cos(yaw)};
    const float pos[3] = {b.pos[0] + d[0] * 0.6f, b.pos[1] + (b.posture == 2 ? 0.3f : b.posture == 1 ? 1.0f : 1.5f), b.pos[2] + d[2] * 0.6f};
    if (!w.heals && w.fire_delay <= 0) effect(w.muzzle, pos, d, false), net_round(w, pos, d);
    sounds.push_back({w.name, {pos[0], pos[1], pos[2]}, i});
}

void Game::net_round(const WeaponDef& w, const float pos[3], const float dir[3]) {
    if (w.tracer <= 0 || tracer_turn_[w.name]++ % w.tracer != 0 || net_shots_.size() >= 64) return;
    NetShot n;
    for (int k = 0; k < 3; ++k) n.pos[k] = pos[k], n.vel[k] = dir[k] * w.velocity;
    n.until = now + 1.5f;
    net_shots_.push_back(n);
}

// The player's own shot, for the eye and the ear: the server fires the round when the action with the fire button
// reaches it. Shots show from the pull of the trigger, and on while the server has the soldier firing: a trigger held
// through an automatic reload fires no more on the server until it is pulled again (measured 2026-12-31: a DP held
// for 70 s after its reload stayed at 47 rounds). shortcut: 0.35 s for the server's word to come, and no recoil on
// the view and no round flying here (so no dust or blood where it strikes).
void Game::net_fire(float t) {
    if (player < 0 || hand.name.empty() || t < hand_next || hand_ammo.reloading(t)) return;
    if (!hand_ammo.unlimited && hand_ammo.rounds <= 0) return;
    if (t - fire_edge_ > 0.35f && t - net_fire_seen_ > 0.35f) return;
    hand_next = t + std::max(hand.interval, hand.fire_delay), last_shot = t;
    float p[3], d[3] = {std::sin(cam.yaw) * std::cos(cam.pitch), std::sin(cam.pitch), std::cos(cam.yaw) * std::cos(cam.pitch)}, pos[3];
    phys.character_position(player, p);
    for (int i = 0; i < 3; ++i) pos[i] = p[i] + (i == 1 ? eye_height() : 0.0f) + d[i] * 0.6f;
    if (!hand.heals && hand.fire_delay <= 0) {
        if (!first_person) effect(hand.muzzle, pos, d, false);
        net_round(hand, pos, d);
    }
    if (hand.fire_delay > 0) threw_at_ = t + hand.fire_delay;  // the hand is empty while the thing flies (hideDuringFireTime)
    sounds.push_back({hand.name, {pos[0], pos[1], pos[2]}, -1});
}

void Game::net_health(float points) {
    if (player < 0 || player_dead) return;
    if (points < player_hp - 0.01f) {
        float p[3];
        phys.character_position(player, p);
        voice(player, p, soldier_tmpl, -1, points <= 0);
    }
    player_hp = points;
}

void Game::net_hurt(int sector, float part) { hurt_from = sector & 7, hurt_part = std::clamp(part, 0.0f, 0.75f), ++hurts; }

void Game::net_ammo(const std::string& weapon, int rounds, int spare) {
    for (size_t i = 0; i < loadout.size(); ++i) {
        if (lower(loadout[i].first.name) != lower(weapon)) continue;
        Ammo& a = i == slot ? hand_ammo : loadout[i].second;
        if (a.unlimited) return;
        if (rounds >= 0) a.rounds = rounds;
        if (rounds >= loadout[i].first.mag_size && i == slot) a.reload_until = -1;  // the server has it full again
        if (spare >= 0) a.spare = spare;
        return;
    }
}

void Game::net_item(int index) {
    if (player < 0 || player_dead || slot >= loadout.size() || index <= 0) return;
    if (item_index(object_template(loadout[slot].first.name)) == index) {
        item_differs_ = -1;
        return;
    }
    if (item_differs_ < 0) item_differs_ = now;
    if (now - item_differs_ < 1) return;  // the choice just made is still on its way to the server
    for (size_t i = 0; i < loadout.size(); ++i)
        if (item_index(object_template(loadout[i].first.name)) == index) select(i);
    item_differs_ = -1;
}

void Game::net_kill(const std::string& killer, const std::string& victim, const std::string& with, bool own_side, bool mine) {
    std::string line;
    if (killer.empty()) line = victim + " " + word("DEATH");
    else if (own_side) line = killer + " " + word("TEAM_KILL");
    else {
        std::string text = word("DEFAULT_KILL_TEXT");
        const std::string key = lower(with);
        for (const auto& [k, t] : words)
            if (!key.empty() && k.size() == key.size() && lower(k) == key) text = t;
        line = killer + " [" + text + "] " + victim;
    }
    if (mine) local_kill = line;
    note(std::move(line));
}

std::vector<Game::NetArmInfo> Game::net_kit_arms(const std::string& kit) const {
    std::vector<NetArmInfo> out;
    const ConObject* k = object_template(kit);
    if (!k) return out;
    for (auto& [m, a] : k->props) {
        const ConObject* w = m == "addtemplate" && !a.empty() ? object_template(a[0]) : nullptr;
        if (!w) continue;
        NetArmInfo arm;
        bool own_object = false;
        for (auto& [wm, wa] : w->props) {
            if (wm == "networkableinfo") own_object = true;
            else if (wm == "magsize" && !wa.empty()) arm.mag = std::atoi(wa[0].c_str());
            else if (wm == "numofmag" && !wa.empty()) arm.mags = std::atoi(wa[0].c_str());
        }
        if (own_object && lower(w->type) == "handfirearms") arm.weapon = a[0], out.push_back(arm);
    }
    return out;
}

void Game::net_soldier_gone(int i) {
    Bot& b = bots[static_cast<size_t>(i)];
    b.spare = b.dead = true, b.pos[1] = -10000, b.died_at = now;
    phys.set_character_active(b.ch, false);
}

void Game::net_player(bool there, const float pos[3]) {
    if (player < 0) return;
    if (there && player_dead) {
        player_dead = false, lived_ = true, first_person = fp_parts > 0, player_hp = player_full();
        local_kill.clear();
        phys.set_character_active(player, true);
        refill_loadout();
        posture = 0, lying = false;
    } else if (!there && !player_dead) {
        player_dead = true, player_died_at = now, deploy_ = false;
        if (lived_) player_hp = 0;  // the server tells no hit points of the dead: the last wound's count would stay on the HUD
        phys.character_position(player, player_died);
        phys.set_character_active(player, false);
    }
    if (there) phys.place_character(player, pos[0], pos[1], pos[2]);
}

void Game::net_flag(size_t i, int tm) {
    if (i < game.flags.size()) game.flags[i].team = tm;
}

void Game::net_tickets(float axis, float allies) { game.tickets[1] = axis, game.tickets[2] = allies; }

// The death to play, from the pose and the side the shot came from (AnimationStatesDie.con).
std::string Game::fall_state(const Bot& b) {
    if (b.posture == 2) return "dielie";
    if (b.hit_head && b.posture == 0) return "diehead";
    return std::string(b.hit_back ? "dieback" : "diechest") + (b.posture == 1 ? "crouch" : "stand");
}

std::string Game::minimap_icon(const std::string& tmpl, float* size) const {
    std::string tex;
    if (const ConObject* t = object_template(tmpl))
        for (auto& [k, a] : t->props) {
            if (a.empty()) continue;
            if (k == "setminimapicon") {
                std::string f = lower(a[0]);
                f.erase(std::remove(f.begin(), f.end(), '"'), f.end());
                if (auto dot = f.rfind('.'); dot != std::string::npos) f.erase(dot);
                tex = "menu/texture/" + f;
                // A map's own pictures lie under its folder and stand before the game's (Battle of Britain's radar
                // and factory icons are nowhere else: they were drawn as white squares).
                if (const std::string own = con.level_dir + "/" + tex; vfs.has(own + ".dds") || vfs.has(own + ".tga")) tex = own;
            } else if (k == "setminimapiconsize" && size) {
                float v = static_cast<float>(std::atof(a[0].c_str()));
                if (std::isfinite(v) && v > 0 && v <= 128) *size = v;
            }
        }
    return tex;
}

HudInfo Game::hud_info() const {
    HudInfo h;
    h.no_cross = aiming();
    if (player < 0) return h;
    float full = std::max(1.0f, player_full());
    h.on = true, h.team = team, h.hp = static_cast<int>(std::ceil(std::max(0.0f, player_hp) * 100 / full));  // percent
    h.winner = game.winner;
    for (int t = 0; t < 2; ++t)  // shortcut: TDM and CTF show the team score there (the original's HUD in them unmeasured)
        h.tickets[t] = game.tickets_count() || game.mode == 5 ? static_cast<int>(game.tickets[t + 1]) : game.mode == 1 ? game.captures[t + 1] : game.score[t + 1],
        h.flags[t] = game.owned(t + 1);
    h.weapon = hand.name;
    if (cur < 0 && !player_dead && hand.charged && heat_ > 0) h.charge = heat_;
    if (cur < 0 && !player_dead && pack_.found && pack_.heat_active + pack_.heat_passive > 0) h.pack_heat = std::min(1.0f, pack_heat_);
    if (!hand_ammo.unlimited) h.rounds = hand_ammo.rounds, h.spare = hand_ammo.spare, h.reloading = hand_ammo.reloading(now);
    // HUD textures: the kit's health bar (by its name: GB_Assault -> assault), the weapon's magazine
    if (const std::string* k = kit_name(team, opt.kit)) {
        std::string kn = lower(*k), cls;
        for (const char* c : {"scout", "assault", "medic", "engineer", "jetpack"})
            if (kn.find(c) != std::string::npos) cls = c;
        if (kn.find("antitank") != std::string::npos || kn.find("_at") != std::string::npos) cls = "at";
        if (!cls.empty()) h.health_empty = "menu/texture/ingame/healthbar_empty_" + cls + "_64x64", h.health_full = "menu/texture/ingame/healthbar_full_" + cls + "_64x64";
    }
    if (const ConObject* w = cur < 0 ? object_template(hand.name) : nullptr)
        for (auto& [k, a] : w->props) {
            if (a.empty()) continue;
            auto path = [](std::string f) {
                f = lower(f);
                f.erase(std::remove(f.begin(), f.end(), '"'), f.end());
                if (auto dot = f.rfind('.'); dot != std::string::npos) f.erase(dot);
                return "menu/texture/" + f;
            };
            if (k == "setammobar") h.ammo_empty = path(a[0]);
            else if (k == "setammobarfill") h.ammo_full = path(a[0]);
            else if (k == "setamombarposx" || k == "setammobarposx") h.ammo_x = std::clamp(static_cast<float>(std::atof(a[0].c_str())), -64.0f, 64.0f);
            else if (k == "setamombarposy" || k == "setammobarposy") h.ammo_y = std::clamp(static_cast<float>(std::atof(a[0].c_str())), -64.0f, 64.0f);
            else if (k == "setammobarsize") h.ammo_rows = std::isfinite(std::atof(a[0].c_str())) ? static_cast<float>(std::atof(a[0].c_str())) : 0.0f;
        }
    if (h.ammo_full.empty()) h.ammo_empty.clear();
    for (int t = 1; t <= 2; ++t)
        if (team_skins.count(t)) h.flag_tex[t - 1] = minimap_icon(team_skins.at(t), nullptr);
    if (cur >= 0) {  // the seat's HUD: setVehicleIcon, setVehicleIconPos, its weapons' icons and bar kinds
        const Veh& v = vehicles[static_cast<size_t>(cur)];
        float full = 0;
        if (const ConObject* t = object_template(v.name))
            for (auto& [k, a] : t->props)
                if ((k == "maxhitpoints" || (k == "hitpoints" && full <= 0)) && !a.empty()) full = static_cast<float>(std::atof(a[0].c_str()));
        h.vehicle_frac = std::clamp(v.hp / (std::isfinite(full) && full > 0 ? full : 100.0f), 0.0f, 1.0f);
        auto path = [](std::string f) {
            f = lower(f);
            f.erase(std::remove(f.begin(), f.end(), '"'), f.end());
            if (auto dot = f.rfind('.'); dot != std::string::npos) f.erase(dot);
            return "menu/texture/" + f;
        };
        int n = 2;
        std::string icon[2], bar[2];
        if (const ConObject* t = object_template(v.seats[static_cast<size_t>(seat)].pco))
            for (auto& [k, a] : t->props) {
                if (a.empty()) continue;
                if (k == "setvehicleicon") h.vehicle_icon = path(a[0]);
                else if (k == "setvehicleiconpos") {
                    float p[3] = {};
                    parse_vec3(a[0], p);
                    h.seat_x = p[0], h.seat_y = p[1];
                } else if (k == "setnumberofweaponicons") n = std::clamp(std::atoi(a[0].c_str()), 0, 2);
                else if (k == "setprimaryammoicon") icon[0] = path(a[0]);
                else if (k == "setsecondaryammoicon") icon[1] = path(a[0]);
                else if (k == "setprimaryammobar") bar[0] = lower(a[0]);
                else if (k == "setsecondaryammobar") bar[1] = lower(a[0]);
            }
        const Seat& st = v.seats[static_cast<size_t>(seat)];
        for (int i = 0; i < n; ++i)
            if (!icon[i].empty()) {
                HudInfo::VehicleWeapon vw{icon[i], bar[i].find("reload") != std::string::npos ? 1 : bar[i].find("heat") != std::string::npos ? 2 : 0};
                // shortcut: a seat fires only its first FireArms, shown as the primary; the secondary's count stays unknown
                if (i == 0 && !st.ammo.unlimited)
                    vw.rounds = st.ammo.rounds, vw.frac = std::clamp(static_cast<float>(st.ammo.rounds) / static_cast<float>(st.weapon.mag_size), 0.0f, 1.0f);
                h.vehicle_weapons.push_back(vw);
            }
    }
    h.mag = hand.mag_size;
    if (cur >= 0) {
        const Veh& v = vehicles[static_cast<size_t>(cur)];
        h.vehicle = v.name, h.vehicle_hp = static_cast<int>(std::ceil(std::max(0.0f, v.hp)));
        h.weapon = v.seats[static_cast<size_t>(seat)].weapon.name, h.rounds = -1, h.reloading = false;
        for (size_t i = 0; i < v.seats.size(); ++i) h.seats.push_back(static_cast<int>(i) == seat ? 2 : v.seats[i].who != -2);
        if (v.seats.size() > 1) h.vehicle += "  seat " + std::to_string(seat + 1) + "/" + std::to_string(v.seats.size());
    }
    // minimap: flags (the owner's national flag, else a grey circle), vehicles with an icon (crew team colour,
    // empty ones grey), teammates on foot, and the player in yellow (shortcut: enemies are never shown)
    h.world = info.world_size, h.map_range = map_range, h.scope = scope;
    const float ally[4] = {0.55f, 0.75f, 1, 1}, axis[4] = {1, 0.55f, 0.45f, 1}, grey[4] = {0.85f, 0.85f, 0.85f, 1}, me[4] = {1, 0.9f, 0.2f, 1}, white[4] = {1, 1, 1, 1};
    auto colour = [&](int t) { return t == 1 ? axis : t == 2 ? ally : grey; };
    auto icon = [&](float x, float z, float yaw, const std::string& tex, float size, const float* c) {
        MapIcon ic;
        ic.x = x, ic.z = z, ic.yaw = yaw, ic.tex = tex, ic.size = size;
        std::copy(c, c + 4, ic.rgba);
        h.icons.push_back(ic);
    };
    for (const ConquestFlag& f : game.flags) {
        float size = 16;
        std::string tex = f.team && team_skins.count(f.team) ? minimap_icon(team_skins.at(f.team), &size) : "";
        if (tex.empty()) icon(f.pos[0], f.pos[2], 0, "menu/texture/minimap/map_circle", 16, colour(f.team));
        else icon(f.pos[0], f.pos[2], 0, tex, 16, white);
    }
    for (size_t vi = 0; vi < vehicles.size(); ++vi) {
        const Veh& v = vehicles[vi];
        float size = 16;
        std::string tex = minimap_icon(v.name, &size);
        if (v.wrecked || tex.empty() || (v.team && v.team != team)) continue;
        Mat4 m = phys.transform(v.id);
        icon(m.m[12], m.m[14], std::atan2(m.m[8], m.m[10]), tex, size, static_cast<int>(vi) == cur ? me : colour(v.team));
    }
    for (const Bot& b : bots)
        if (!b.dead && b.veh < 0 && b.team == team) icon(b.pos[0], b.pos[2], 0, "menu/texture/minimap/map_dot", 8, colour(team));
    float pp[3] = {cam.x, cam.y, cam.z};
    if (cur >= 0) {
        Mat4 m = phys.transform(vehicles[static_cast<size_t>(cur)].id);
        pp[0] = m.m[12], pp[2] = m.m[14];
    } else if (!player_dead) {
        phys.character_position(player, pp);
        icon(pp[0], pp[2], cam.yaw, "menu/texture/minimap/minimap_icon_soldier_16x16", 16, me);
    }
    h.map_x = pp[0], h.map_z = pp[2];
    h.radio_bar = radio_bar_;
    if (radio_menu_ >= 0 && now <= radio_until_) {
        h.radio_open = radio_menu_;
        auto items = radio_items();
        for (size_t i = 0; i < items.size(); ++i) {
            const RadioLine& it = items[i];
            HudInfo::RadioButton b;
            if (!it.text.empty()) {
                b.label = word("RADIO_HEADING_" + it.text) + (it.shown.empty() ? "" : " " + it.shown);
                if (radio_menu_ == 3)  // conquest points: icon_controlpoint_1-3, the closest, 5-7 by key
                    b.label = it.shown, b.icon = std::string("menu/texture/radio/icon_controlpoint_") + (i == 3 ? "closest" : std::to_string(i + 1));
                else b.icon = "menu/texture/radio/" + radio_icon(it.text);
            }
            h.radio_row.push_back(b);
        }
        h.radio_row.push_back({"menu/texture/radio/icon_cancel", word("RADIO_HEADING_CANCEL")});
    } else {
        for (size_t i = 0; i < radio_menus().size(); ++i)
            h.radio_row.push_back({"menu/texture/radio/icon_f" + std::to_string(i + 1), word(std::string("RADIO_HEADING_") + radio_menus()[i].first)});
        h.radio_row.push_back({"menu/texture/radio/icon_f8", word("RADIO_HEADING_ON_OFF")});
    }
    for (const auto& [t, m] : feed)
        if (now - t < 6) h.feed.push_back(m);
    if (h.feed.size() > 5) h.feed.erase(h.feed.begin(), h.feed.end() - 5);
    return h;
}

}  // namespace obf
