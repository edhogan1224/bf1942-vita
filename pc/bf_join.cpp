// Joins a server as the original's client does, as far as the engine's Session goes: connects, asks for its player,
// answers the challenge, acknowledges its player, the level and the object database, then lists what the server sends.
// The key itself is never sent or printed: its MD5 and an MD5 made with it are.
// usage: bf_join <ip> [game port] [seconds] [dump file] [key file] [objects.rfa] [contentCrc32.con] [name] [team] [kit]
// With a team (1 Axis, 2 Allies) it also takes that team, asks to come in at the team's first open spawn group as
// the kit (0-4), and once it has a soldier walks forward for 5 s, stands 2 s, then jumps.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>

#include "net_session.h"
#include "net_udp.h"

using namespace obf::net;

int main(int argc, char** argv) {
    Address to;
    if (argc < 2 || !Address::parse(argv[1], static_cast<uint16_t>(argc > 2 ? std::atoi(argv[2]) : 14567), to))
        return std::puts("usage: bf_join <ip> [game port] [seconds] [dump file] [key file] [objects.rfa] [contentCrc32.con] [name]"), 2;
    const double wait = argc > 3 ? std::atof(argv[3]) : 6.0;
    FILE* dump = argc > 4 ? std::fopen(argv[4], "wb") : nullptr;
    Udp udp;
    if (!udp.ok()) return std::puts("no socket"), 1;
    const auto t0 = std::chrono::steady_clock::now();
    auto now = [&] { return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()) + 1000; };
    Session s;
    unsigned sent = 0, blocks = 0, bytes = 0;
    std::map<int, int> types, kinds;
    s.link.send = [&](const Bytes& d) { udp.send(to, d.data(), d.size()), ++sent; };
    std::string crcs;
    if (argc > 6) {
        std::ifstream kf(argv[5]);
        std::string line, last;
        while (std::getline(kf, line)) {
            std::string word;
            for (char ch : line)
                if (std::isspace(static_cast<unsigned char>(ch))) word.clear();
                else if (std::isalnum(static_cast<unsigned char>(ch))) word += ch;
            if (!word.empty() && last.empty()) last = word;  // the first line's last word, without its dashes
        }
        s.key = last;
        std::ifstream of(argv[6], std::ios::binary);
        const Bytes file((std::istreambuf_iterator<char>(of)), std::istreambuf_iterator<char>());
        s.objects_crc = file_crc(file.data(), file.size());
        std::printf("key of %zu characters read; objects.rfa %zu bytes, checksum %08x\n", s.key.size(), file.size(), static_cast<unsigned>(s.objects_crc));
        if (s.key.empty() || file.empty()) return std::puts("no key or no objects.rfa"), 2;
    }
    if (argc > 7) {
        std::ifstream cf(argv[7]);
        crcs.assign((std::istreambuf_iterator<char>(cf)), std::istreambuf_iterator<char>());
    }
    if (argc > 8) s.name = argv[8];
    const int team = argc > 9 ? std::atoi(argv[9]) : 0, kit = argc > 10 ? std::atoi(argv[10]) : 1;
    bool team_asked = false, spawn_asked = false, has_soldier = false;
    // PLAN: what to do once there is a soldier, instead of the walk: steps "frames:throttle:look x:look y:buttons(hex):yaw", commas between
    struct Step { int frames = 0; float throttle = 0, lx = 0, ly = 0; uint32_t buttons = 0; float yaw = 0; };
    std::vector<Step> plan;
    if (const char* e = std::getenv("PLAN"))
        for (const char* c = e; *c;) {
            Step st;
            unsigned b = 0;
            int used = 0;
            if (std::sscanf(c, "%d:%f:%f:%f:%x:%f%n", &st.frames, &st.throttle, &st.lx, &st.ly, &b, &st.yaw, &used) < 6) break;
            st.buttons = b, plan.push_back(st), c += used;
            if (*c == ',') ++c;
        }
    size_t step = 0;
    int step_frame = 0;
    uint32_t act_at = 0, spawned_at = 0, place_at = 0;
    s.random = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    unsigned shown = 0;
    s.seen = [&](const Event& e) {
        ++kinds[e.id];
        if (++shown > 400 && e.id != 36 && e.id != 54 && e.id != 52) return;  // the first ones in full, then only the turning points
        std::printf("  %5u ms  %s", now() - 1000, event_name(e.id) ? event_name(e.id) : "?");
        size_t n = 0;
        for (const Field& f : e.f) {
            if (++n > 12) break;
            if (f.kind == Field::kNumber) std::printf(" %lld", static_cast<long long>(f.n));
            else if (f.kind == Field::kFloat) std::printf(" %g", static_cast<double>(f.f));
            else if (e.id == 20 || e.id == 21) std::printf(" (%zu bytes)", f.b.size());  // the challenge is not for the log
            else {
                std::string t = f.b.substr(0, f.b.find('\0'));
                for (char& c : t)
                    if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = '.';
                std::printf(" \"%s\"", t.substr(0, 48).c_str());
            }
        }
        std::printf("\n");
    };
    s.open("", now());
    Session::Stage was = s.stage();
    static const char* const kStage[] = {"idle", "asking", "joining", "loading", "waiting for the level's objects", "in the game", "closed"};
    uint32_t report_at = 0;
    uint32_t load_crc = 0, load_until = 0;
    bool loading = false;
    const int load_mode = std::getenv("LOAD_MODE") ? std::atoi(std::getenv("LOAD_MODE")) : 0;
    unsigned unread = 0;
    while (now() - 1000 < wait * 1000 && s.stage() != Session::kClosed) {
        Address from;
        Bytes d;
        // LOAD_MODE, for the wait of LOAD_SECS: 0 the line served throughout (the Vita's network thread, as built);
        // 1 nothing read and nothing sent (the original loads inside its SetLevel handler); 2 the server's data
        // packets left unread, everything else served
        const bool quiet = loading && load_mode == 1;
        while (!quiet && udp.recv(from, d)) {
            if (!(from == to)) continue;
            Packet p;
            if (loading && load_mode == 2 && read(d, p) && p.type == kData) {
                ++unread;
                continue;
            }
            if (read(d, p)) {
                ++types[p.type];
                if (p.type == kData) ++blocks, bytes += static_cast<unsigned>(p.payload.size());
            } else std::printf("  a packet of %zu bytes not understood, first byte %02x\n", d.size(), d.empty() ? 0 : d[0]), ++types[-1];
            if (dump) {
                const uint32_t t = now(), n = static_cast<uint32_t>(d.size());
                std::fwrite(&t, 4, 1, dump), std::fwrite(&n, 4, 1, dump), std::fwrite(d.data(), 1, d.size(), dump);
            }
            s.got(d.data(), d.size(), now());
        }
        if (!quiet) s.tick(now());
        if (s.stage() != was) {
            was = s.stage();
            std::printf("%5u ms: %s\n", now() - 1000, kStage[was]);
            if (was == Session::kLoading) {
                uint32_t crc = 0;
                const bool known = content_crc(crcs, s.world.level, s.world.mode, crc);
                std::printf("  level \"%s\", mode \"%s\": content checksum %s %08x\n", s.world.level.c_str(), s.world.mode.c_str(), known ? "from contentCrc32.con" : "NOT KNOWN, sending", static_cast<unsigned>(crc));
                // LOAD_SECS: the Vita takes about two minutes over a level; the same wait here, the line kept alive
                load_crc = crc, load_until = now() + (std::getenv("LOAD_SECS") ? static_cast<uint32_t>(std::atoi(std::getenv("LOAD_SECS"))) * 1000u : 0u), loading = true;
            }
        }
        if (loading && now() >= load_until) {
            loading = false;
            if (load_until > 1000 && std::getenv("LOAD_SECS")) std::printf("%5u ms: the load is over (mode %d, %u data packets left unread), its answer goes out\n", now() - 1000, load_mode, unread);
            s.loaded(load_crc);
        }
        if (s.stage() == Session::kIn && team) {
            const uint32_t t = now();
            NetPlayer& me = s.world.players[s.world.me];
            if (!team_asked) {
                team_asked = true, s.team(team), std::printf("%5u ms: asking for team %d\n", t - 1000, team);
                if (const char* e = std::getenv("LINE")) s.line(std::atoi(e)), std::printf("  connection type %s\n", e);
            }
            if (!spawn_asked && me.team == team && !s.world.spawns.empty()) {
                for (const auto& [id, g] : s.world.spawns) std::printf("  spawn group %d: team %d, %s, at %.0f %.0f\n", id + 1, g.team, g.active ? "open" : "closed", static_cast<double>(g.x), static_cast<double>(g.z));
                for (const auto& [id, g] : s.world.spawns)
                    if (g.team == team && g.active && !spawn_asked) spawn_asked = true, s.spawn(id + 1, kit), std::printf("%5u ms: asking to come in at group %d as kit %d\n", t - 1000, id + 1, kit);
            }
            if (!has_soldier && me.soldier >= 0) {
                has_soldier = true, spawned_at = t;
                std::printf("%5u ms: a soldier: networkable %d, at %.1f %.1f %.1f\n", t - 1000, me.soldier, static_cast<double>(s.world.own_pos[0]), static_cast<double>(s.world.own_pos[1]), static_cast<double>(s.world.own_pos[2]));
            }
            if (t - act_at >= 33) {  // one action a frame of 30
                act_at = t;
                Session::Input in;
                if (has_soldier && !plan.empty()) {
                    if (step < plan.size()) {
                        const Step& st = plan[step];
                        in.throttle = st.throttle, in.look_x = st.lx, in.look_y = st.ly, in.buttons = st.buttons, in.yaw = st.yaw;
                        if (++step_frame >= st.frames) {
                            std::printf("%5u ms: step %zu done (frame %d): at %.3f %.3f %.3f; state of frame %d: legs %.2f twist %.3f pitch %.3f\n", t - 1000, step, s.frame(), static_cast<double>(s.world.own_pos[0]), static_cast<double>(s.world.own_pos[1]), static_cast<double>(s.world.own_pos[2]),
                                        s.world.own_frame, static_cast<double>(s.world.own_heading), static_cast<double>(s.world.own_twist), static_cast<double>(s.world.own_pitch));
                            ++step, step_frame = 0;
                        }
                    }
                } else if (has_soldier) {
                    const uint32_t since = t - spawned_at;
                    if (since >= 2000 && since < 7000) in.throttle = 1;
                    if (since >= 9000 && since < 9200) in.buttons |= Session::kAction;
                }
                s.act(in);
            }
            if (has_soldier && t - place_at >= (plan.empty() ? 1000u : 200u)) {
                place_at = t;
                const World& w = s.world;
                std::printf("%5u ms: at %.2f %.2f %.2f (frame %d; state %u of frame %d, %s: legs %.1f twist %.1f pitch %.1f)\n", t - 1000, static_cast<double>(w.own_pos[0]), static_cast<double>(w.own_pos[1]),
                            static_cast<double>(w.own_pos[2]), s.frame(), w.own_states, w.own_frame, w.own_soldier ? "a soldier" : "not a soldier", static_cast<double>(w.own_heading), static_cast<double>(w.own_twist), static_cast<double>(w.own_pitch));
            }
        }
        if (now() - report_at >= 5000) {
            report_at = now();
            std::printf("%5u ms: %zu players, %zu objects, tick %u, updates read %u skipped %u, own place %s %.1f %.1f %.1f\n", now() - 1000, s.world.players.size(), s.world.objects.size(),
                        static_cast<unsigned>(s.world.tick), s.world.updates_read, s.world.updates_skipped, s.world.own_there ? "at" : "unknown", static_cast<double>(s.world.own_pos[0]),
                        static_cast<double>(s.world.own_pos[1]), static_cast<double>(s.world.own_pos[2]));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (s.stage() == Session::kClosed) std::printf("closed: reason %u, \"%s\"\n", s.link.why(), s.link.message().c_str());
    std::printf("stage at the end: %s; my player %d; status %d\n", kStage[s.stage()], s.world.me, s.world.status);
    std::printf("sent %u packets (%u event blocks, %u again); came:", sent, s.blocks_sent(), s.blocks_again());
    for (auto [t, n] : types) std::printf(" type %d x %d", t, n);
    std::printf("; %u data packets, %u bytes; ping %d ms; server packets missing %u; blocks dropped %u\n", blocks, bytes, s.link.ping_ms(), s.link.lost(), s.blocks_dropped());
    std::printf("events:");
    for (auto [id, n] : kinds) std::printf(" %s x %d", event_name(id) ? event_name(id) : "?", n);
    std::printf("\n");
    s.close();
    if (dump) std::fclose(dump);
    return 0;
}
