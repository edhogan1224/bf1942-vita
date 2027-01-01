// The port as a client of a 1.61 server, without graphics: joins, loads the level the server names, shows the
// server's battle in the game (GameOptions::net), comes in and moves by a script, and saves the HUD as pictures.
//   bf_client <BF1942_DIR> <ip> <port> <key file> <contentCrc32.con> <team> <kit> <seconds> <picture folder> [name]
// SCRIPT: steps "frames:forward:right:turn degrees a frame:buttons" (buttons: j jump, c crouch, f fire, r reload, - none), commas between;
// with the button g the step walks towards the point x = forward, z = right for at most that many frames.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>

#include "game.h"
#include "ingame.h"
#include "menu.h"
#include "net_game.h"
#include "net_udp.h"
#include "shot.h"
#include "terrain.h"

using namespace obf::net;

int main(int argc, char** argv) {
    if (argc < 10) return std::fprintf(stderr, "usage: bf_client <BF1942_DIR> <ip> <port> <key file> <contentCrc32.con> <team> <kit> <seconds> <picture folder> [name]\n"), 1;
    const std::string dir = argv[1], out = argv[9];
    const int team = std::atoi(argv[6]), kit = std::atoi(argv[7]);
    const float seconds = static_cast<float>(std::atof(argv[8]));
    Address to;
    if (!Address::parse(argv[2], static_cast<uint16_t>(std::atoi(argv[3])), to)) return std::puts("address not understood"), 1;
    Udp udp;
    if (!udp.ok()) return std::puts("no socket"), 1;
    const auto t0 = std::chrono::steady_clock::now();
    auto now = [&] { return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()) + 1000; };
    Session s;
    s.name = argc > 10 ? argv[10] : "VitaPort";
    // NETDUMP=<file>: every packet as tools/bfnet.py reads them (one JSON object a line), for working out the protocol
    FILE* dump = std::getenv("NETDUMP") ? std::fopen(std::getenv("NETDUMP"), "w") : nullptr;
    auto dumped = [&](const char* dir, const uint8_t* d, size_t n) {
        if (!dump) return;
        std::fprintf(dump, "{\"t\": %.3f, \"dir\": \"%s\", \"hex\": \"", (now() - 1000) / 1000.0, dir);
        for (size_t i = 0; i < n; ++i) std::fprintf(dump, "%02x", d[i]);
        std::fprintf(dump, "\"}\n");
    };
    s.link.send = [&](const Bytes& d) { dumped("c2s", d.data(), d.size()), udp.send(to, d.data(), d.size()); };
    {
        std::ifstream kf(argv[4]);
        s.key = key_from_text(std::string((std::istreambuf_iterator<char>(kf)), std::istreambuf_iterator<char>()));
        std::ifstream of(dir + "/Mods/BF1942/Archives/objects.rfa", std::ios::binary);
        const Bytes file((std::istreambuf_iterator<char>(of)), std::istreambuf_iterator<char>());
        s.objects_crc = file_crc(file.data(), file.size());
        if (s.key.empty() || file.empty()) return std::puts("no key or no objects.rfa"), 2;
    }
    std::ifstream cf(argv[5]);
    const std::string crcs((std::istreambuf_iterator<char>(cf)), std::istreambuf_iterator<char>());
    s.random = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    unsigned seen = 0;
    s.seen = [&](const Event& e) {
        if (e.id == 36 || (++seen > 60 && e.id != 54 && e.id != 52 && e.id != 57 && e.id != 8 && e.id != 6)) return;  // the first ones, then the turning points
        std::printf("  %5u ms  %s", now() - 1000, event_name(e.id) ? event_name(e.id) : "?");
        size_t n = 0;
        for (const Field& f : e.f) {
            if (++n > 5) break;
            if (f.kind == Field::kNumber) std::printf(" %lld", static_cast<long long>(f.n));
            else if (f.kind == Field::kFloat) std::printf(" %g", static_cast<double>(f.f));
            else if (e.id != 20 && e.id != 21) std::printf(" \"%.24s\"", f.b.substr(0, f.b.find('\0')).c_str());
        }
        std::printf("\n");
    };
    // The line is kept up by its own thread: loading the level takes seconds, and the server must hear from us meanwhile.
    std::mutex lock;
    bool stop = false, said_closed = false;
    s.open("", now());
    std::thread pump([&] {
        while (true) {
            {
                std::lock_guard<std::mutex> g(lock);
                if (stop) return;
                Address from;
                Bytes d;
                while (udp.recv(from, d))
                    if (from == to) dumped("s2c", d.data(), d.size()), s.got(d.data(), d.size(), now());
                s.tick(now());
                if (s.stage() == Session::kClosed && !said_closed) said_closed = true, std::printf("  %5u ms  the line closed: reason %u \"%s\"\n", now() - 1000, s.link.why(), s.link.message().c_str());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
    });
    auto finish = [&](int code) {
        {
            std::lock_guard<std::mutex> g(lock);
            stop = true, s.close();
        }
        pump.join();
        if (dump) std::fclose(dump);
        return code;
    };
    auto stage = [&] {
        std::lock_guard<std::mutex> g(lock);
        return s.stage();
    };
    while (stage() != Session::kLoading && stage() != Session::kClosed && now() < 16000) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (stage() != Session::kLoading) return std::printf("no level named by the server: stage %d, reason %u\n", static_cast<int>(stage()), s.link.why()), finish(3);
    std::string map, mode;
    {
        std::lock_guard<std::mutex> g(lock);
        level_names(s.world.level, s.world.mode, map, mode);
        std::printf("%5u ms: the server plays \"%s\" (%s), mode \"%s\" (%s)\n", now() - 1000, s.world.level.c_str(), map.c_str(), s.world.mode.c_str(), mode.c_str());
    }
    // the level, as the single-player battle loads it
    const uint32_t load0 = now();
    Vfs vfs;
    vfs.mount_mod(dir, "bf1942");
    auto text = [](const std::vector<uint8_t>& d) { return std::string(d.begin(), d.end()); };
    const std::string lvl = "bf1942/levels/" + map + "/";
    const auto words = lexicon_load(vfs);
    const Font font = font_parse(text(vfs.read("font/bf1942.font")));
    const TerrainInfo info = parse_terrain_con(text(vfs.read(lvl + "init/terrain.con")));
    const Heightmap hm = load_heightmap(vfs.read(info.heightmap + ".raw"), info.y_scale);
    Con con(vfs);
    con.load_game();
    con.run("bf1942/game/materialmanagersettings.con");
    con.run("animations/animationstates.con");
    con.load_level(map, mode);
    std::map<std::string, int> skipped;
    std::vector<SpawnPoint> spawns;
    std::vector<DrawItem> scene = build_scene(con, vfs, skipped, {}, &spawns);
    GameOptions opt;
    opt.play = std::to_string(team), opt.kit = kit, opt.choose_spawn = true, opt.net = true;
    opt.max_players = std::getenv("SOLDIERS") ? std::atoi(std::getenv("SOLDIERS")) : 8;  // soldiers standing by, a side
    Camera cam;
    Game game(vfs, con, hm, info, scene, spawns, opt, cam, true);
    game.words = words;
    game.player_name = s.name;
    std::printf("%5u ms: level loaded in %u ms: %zu parts in the scene, %d vehicles standing by, %zu templates numbered\n", now() - 1000, now() - load0, scene.size(), game.vehicle_count(), con.server_templates().size() - 1);
    if (const char* w = std::getenv("LOAD_WAIT")) {  // as long as the Vita takes to load: does the server wait?
        std::printf("%5u ms: waiting %s s more, as a slow load\n", now() - 1000, w);
        std::this_thread::sleep_for(std::chrono::seconds(std::atoi(w)));
    }
    uint32_t crc = 0;
    {
        std::lock_guard<std::mutex> g(lock);
        const bool known = content_crc(crcs, s.world.level, s.world.mode, crc);
        if (!known) std::printf("  no content checksum for this level and mode\n");
        s.loaded(crc);
    }
    const uint32_t answered = now();
    while (stage() != Session::kIn && stage() != Session::kClosed && now() - answered < 40000) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (stage() != Session::kIn) return std::printf("not in the game: stage %d, reason %u \"%s\"\n", static_cast<int>(stage()), s.link.why(), s.link.message().c_str()), finish(4);
    std::printf("%5u ms: in the game as player %d\n", now() - 1000, s.world.me);
    std::unique_lock<std::mutex> making(lock);  // it reads the world for the kits handed out so far
    NetGame ng(s, game, con);
    making.unlock();
    ng.correct = !std::getenv("NO_CORRECT");
    Menu menu(vfs, words, "ingame");
    Ingame screens(menu, game, map);  // the game's own spawn screen, score board and map, as in a single-player battle
    struct Step {
        int frames = 0;
        float forward = 0, right = 0, turn = 0;
        char buttons[8] = "-";
    };
    std::vector<Step> script;
    if (const char* e = std::getenv("SCRIPT"))
        for (const char* c = e; *c;) {
            Step st;
            int used = 0;
            if (std::sscanf(c, "%d:%f:%f:%f:%7[^,]%n", &st.frames, &st.forward, &st.right, &st.turn, st.buttons, &used) < 5) break;
            script.push_back(st), c += used;
            if (*c == ',') ++c;
        }
    auto picture = [&](const std::string& name) {
        std::vector<HudQuad> over;
        screens.draw(over);
        HudInfo h = game.hud_info();
        h.pad = true, h.cross[2] = 0;
        screens.hud(h);
        std::vector<HudQuad> quads = hud_layout(font, h, 960, 544);
        over.clear(), screens.draw(over);
        for (HudQuad& q : over) q.x *= 1.2f, q.w *= 1.2f, q.y *= 544 / 600.0f, q.h *= 544 / 600.0f, quads.push_back(q);
        save(vfs, quads, out + "/" + name + ".ppm", 960, 544, font.texture.substr(0, font.texture.rfind('.')));
    };
    size_t step = 0;
    int step_frame = 0, frame = 0, pictures = 0;
    bool was_alive = false;
    float t = 0, report = 0, came_in = -1;
    auto next = std::chrono::steady_clock::now();
    float start[3] = {}, stuck_at[3] = {};
    int stuck_frames = 0, dodge = 0, dodge_side = 1;
    bool asked = false;
    int waited = 0, hp_was = -1, rounds_was = -1;
    unsigned hurts_was = 0;
    size_t feed_was = 0;
    std::string feed_last, kill_was;
    std::map<std::string, int> heard;
    int feed_lines = 0;
    size_t sounds_heard = 0, game_sounds = 0;
    while (t < seconds && stage() == Session::kIn) {
        next += std::chrono::microseconds(33333);
        std::this_thread::sleep_until(next);
        t += 1 / 30.0f, ++frame;
        std::lock_guard<std::mutex> g(lock);
        GameInput in;
        // RAWSPAWN "group kit" (a test): that spawn group asked of the server as it is, whoever holds it; NOSPAWN: nothing asked at all
        static const char* const raw = std::getenv("RAWSPAWN");
        static const bool no_spawn = std::getenv("NOSPAWN") != nullptr;
        static int said_group = 0;
        auto groups = [&] {
            std::printf("%6.2f s: the server's spawn groups (number: team, in use):", static_cast<double>(t));
            for (const auto& [id, sg] : s.world.spawns) std::printf(" %d: %d %s,", id + 1, sg.team, sg.active ? "yes" : "no");
            std::printf("\n");
        };
        if (raw && frame == 75) groups(), s.team(team), std::printf("%6.2f s: asked for team %d\n", static_cast<double>(t), team);
        static int rg = 0, rk = 0, rf = 105;  // RAWSPAWN "group kit [frame]": group 0 is the game's own choice, the first its team holds
        if (raw && frame == 74) std::sscanf(raw, "%d %d %d", &rg, &rk, &rf);
        if (raw && frame == rf) {
            groups();
            if (rg == 0)
                for (const auto& [id, sg] : s.world.spawns)
                    if (sg.team == team && sg.active && rg == 0) rg = id + 1;
            if (rg > 0) s.spawn(rg, rk), std::printf("%6.2f s: asked to spawn at group %d with kit %d (forced)\n", static_cast<double>(t), rg, rk);
            else std::printf("%6.2f s: no spawn group of team %d in use: nothing asked\n", static_cast<double>(t), team);
        }
        if (no_spawn && frame == 150) groups();
        if (!raw && !no_spawn) {
        if (!asked && frame == 75) asked = true, screens.team = team, screens.kit = kit, screens.done();  // the spawn screen's Done, with this team and class
        if (asked && !game.alive() && !game.deploying() && ++waited > 90) waited = 0, screens.team = team, screens.kit = kit, screens.done();  // and again after each death
        }
        if (ng.asked_group != said_group) said_group = ng.asked_group, groups(), std::printf("%6.2f s: asked to spawn at group %d with kit %d\n", static_cast<double>(t), ng.asked_group, ng.asked_kit);
        if (game.alive()) waited = 0;
        if (game.alive() && step < script.size()) {
            const Step& st = script[step];
            bool there = false;
            if (std::strchr(st.buttons, 'g')) {
                const float dx = st.forward - game.cam.x, dz = st.right - game.cam.z;
                const float turn = std::remainder(std::atan2(dx, dz) - game.cam.yaw, 6.2831853f);
                game.cam.yaw += std::clamp(turn, -0.1047f, 0.1047f);
                in.forward = std::fabs(turn) < 0.5f ? 1.0f : 0.0f;
                there = std::hypot(dx, dz) < 3;
                if (++stuck_frames >= 45) {  // no way on: a step aside, the other side next time
                    if (std::hypot(game.cam.x - stuck_at[0], game.cam.z - stuck_at[2]) < 1.0f) dodge = 40, dodge_side = -dodge_side;
                    stuck_frames = 0, stuck_at[0] = game.cam.x, stuck_at[2] = game.cam.z;
                }
                if (dodge > 0) --dodge, in.right = static_cast<float>(dodge_side), in.forward = dodge > 20 ? 0.0f : 1.0f;
            } else {
                in.forward = st.forward, in.right = st.right;
                game.cam.yaw += st.turn / 57.29578f;
            }
            for (const char* b = st.buttons; *b; ++b) in.jump |= *b == 'j', in.crouch |= *b == 'c', in.fire |= *b == 'f', in.reload |= *b == 'r';
            if (++step_frame >= st.frames || there) {
                float p[3] = {game.cam.x, game.cam.y, game.cam.z};
                std::printf("%6.2f s: step %zu done: eye at %.2f %.2f %.2f, view %.2f deg; server has legs %.2f twist %.2f\n", static_cast<double>(t), step, static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]),
                            static_cast<double>(ng.view_heading()), static_cast<double>(s.world.own_heading), static_cast<double>(s.world.own_twist));
                ++step, step_frame = 0;
            }
        }
        ng.input(in);
        game.step(t, 1 / 30.0f, in);
        ng.sync();
        game.pose();
        screens.tick(1 / 30.0f);
        game_sounds = game.sounds.size();
        if (std::getenv("SOUNDS"))
            for (const auto& so : game.sounds)
                if (so.source != -1 || !so.script.empty()) ++heard[so.tmpl + (so.script.empty() ? "" : " " + so.script)];
                else ++heard["own " + so.tmpl + (so.reload ? " reload" : "")];
        game.sounds.clear();
        if (game.alive() && !was_alive) {
            came_in = t, start[0] = game.cam.x, start[1] = game.cam.y, start[2] = game.cam.z;
            std::printf("%6.2f s: in the battle: eye at %.2f %.2f %.2f, looking %.1f deg\n", static_cast<double>(t), static_cast<double>(start[0]), static_cast<double>(start[1]), static_cast<double>(start[2]), static_cast<double>(ng.view_heading()));
        }
        if (!game.alive() && was_alive) std::printf("%6.2f s: out of the battle\n", static_cast<double>(t));
        was_alive = game.alive();
        {  // the fighting, as the HUD will show it: each change is a line
            const HudInfo h = game.hud_info();
            if (game.alive() && (h.hp != hp_was || h.rounds != rounds_was))
                std::printf("%6.2f s: health %d %%, %s: %d rounds, %d magazines more\n", static_cast<double>(t), h.hp, h.weapon.c_str(), h.rounds, h.spare), hp_was = h.hp, rounds_was = h.rounds;
            static bool mark_was = false;
            if (const bool mark = menu.number("HitFromDir/HitFromDirAlpha") > 0; mark != mark_was) mark_was = mark, std::printf("%6.2f s: the wound's mark %s\n", static_cast<double>(t), mark ? "shows" : "is gone");
            if (game.hurts != hurts_was) hurts_was = game.hurts, std::printf("%6.2f s: wounded from direction %d of 8, strength %.2f\n", static_cast<double>(t), game.hurt_from, static_cast<double>(game.hurt_part));
            if (!h.feed.empty() && (h.feed.size() > feed_was || h.feed.back() != feed_last)) {
                feed_last = h.feed.back();
                if (++feed_lines <= 60) std::printf("%6.2f s: kill list: %s\n", static_cast<double>(t), feed_last.c_str());
            }
            if (!game.local_kill.empty() && game.local_kill != kill_was) std::printf("%6.2f s: own death: %s\n", static_cast<double>(t), game.local_kill.c_str());
            kill_was = game.local_kill, feed_was = h.feed.size();
            sounds_heard += game_sounds;
        }
        if (t - report >= 2) {
            report = t;
            const World& w = s.world;
            std::printf("%6.2f s: %s; %d vehicles and %d soldiers of the server's shown, %d without a spare; tickets %.0f : %.0f; flags", static_cast<double>(t), game.alive() ? "alive" : game.deploying() ? "waiting to come in" : "choosing",
                        ng.counts.vehicles, ng.counts.soldiers, ng.counts.waiting, static_cast<double>(game.rules().tickets[1]), static_cast<double>(game.rules().tickets[2]));
            for (size_t i = 0; i < game.flags(); ++i) std::printf(" %d", game.flag(i).team);
            std::printf("; wait %.0f s; updates read %u skipped %u; view corrected %d times, %.2f deg\n", static_cast<double>(game.spawn_wait()), w.updates_read, w.updates_skipped, ng.counts.corrections, static_cast<double>(ng.counts.corrected));
        }
        if ((frame == 60 || (came_in >= 0 && (frame % 300) == 0)) && pictures < 8) picture("client-" + std::to_string(++pictures));
    }
    {
        std::lock_guard<std::mutex> g(lock);
        picture("client-end");
        std::printf("the fighting: %d kill list lines, %d wounds marked, the server's ammunition count taken %d times; weapon objects known %zu; sounds %zu\n", ng.counts.kill_lines, ng.counts.wounds, ng.counts.ammo_told,
                    s.world.arms.size(), sounds_heard);
        std::printf("  updates skipped by kind (none, created, soldier, player, spawns, scores, vehicle, kit, projectile, flag, parts, weapon):");
        for (unsigned n : s.world.skipped_of) std::printf(" %u", n);
        std::vector<std::pair<unsigned, int>> most;
        for (const auto& [id, n] : s.world.skipped_at) most.push_back({n, id});
        std::sort(most.rbegin(), most.rend());
        std::printf("\n  the objects skipped most:");
        for (size_t i = 0; i < most.size() && i < 8; ++i) {
            const auto o = s.world.objects.find(most[i].second);
            const uint32_t t = o == s.world.objects.end() ? 0 : o->second.tmpl;
            const auto kd = s.world.kinds.find(most[i].second);
            std::printf(" %d x%u (kind %d, %s)", most[i].second, most[i].first, kd == s.world.kinds.end() ? -1 : static_cast<int>(kd->second.kind), o == s.world.objects.end() ? "gone" : t < con.server_templates().size() ? con.server_templates()[t].c_str() : "?");
        }
        std::printf("\n  the last kills' weapons:");
        for (const NetKill& k : s.world.scores)
            if (k.kind == 3 || k.kind == 6) std::printf(" %u=%s", k.weapon, k.weapon < con.server_templates().size() ? con.server_templates()[k.weapon].c_str() : "?");
        std::printf("\n");
        for (auto& [n, c] : heard) std::printf("  heard %s x %d\n", n.c_str(), c);
        for (int tm = 1; tm <= 2; ++tm) {
            int shown = 0;
            for (const Game::Score& sc : game.scores(tm))
                if (++shown <= 4 || sc.me) std::printf("  score board, team %d: %-20s %3d points, %2d kills, %2d deaths%s\n", tm, sc.name.c_str(), sc.points, sc.kills, sc.deaths, sc.me ? " (me)" : "");
        }
        std::printf("end: stage %d; shown %d vehicles, %d soldiers; soldiers waiting for a stand-in %d, %d changes of place for a nearer one, farthest shown less nearest waiting at worst %.0f m; vehicles without a spare %d;", static_cast<int>(s.stage()), ng.counts.vehicles, ng.counts.soldiers, ng.counts.waiting, ng.counts.swaps, static_cast<double>(ng.counts.order_gap), ng.counts.no_spare);
        for (auto& [n, c] : ng.lacking) std::printf(" %s x %d", n.c_str(), c);
        std::printf("; not shown yet:");
        for (auto& [n, c] : ng.other) std::printf(" %s x %d", n.c_str(), c);
        std::printf("\n  view fit over %d states while turning: %d %d %d %d %d (2 before .. 2 after)\n", ng.fit_of, ng.fit[0], ng.fit[1], ng.fit[2], ng.fit[3], ng.fit[4]);
        for (const std::string& l : ng.log) std::printf("  %s\n", l.c_str());
        for (const std::string& l : ng.trace) std::printf("  %s\n", l.c_str());
        std::printf("  %d vehicles in the game:", game.vehicle_count());
        for (int i = 0; i < game.vehicle_count(); ++i) std::printf(" %s%s", game.vehicle_name(i).c_str(), game.net_spares(game.vehicle_name(i)) ? "" : "*");
        std::printf("\n  blocks sent %u, again %u; ping %d ms; server packets missing %u; view corrected %d times, %.2f deg in all\n", s.blocks_sent(), s.blocks_again(), s.link.ping_ms(), s.link.lost(), ng.counts.corrections, static_cast<double>(ng.counts.corrected));
    }
    return finish(0);
}
