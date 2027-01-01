// Every land vehicle of a map drives off for 6 s into whatever is there, then backs for 4 s: which ones stay stuck.
// usage: crash_test <BF1942_DIR> <map> [steer] [trace vehicle index]
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "game.h"
#include "terrain.h"

using namespace obf;

int main(int argc, char** argv) {
    const std::string map = argv[2], lvl = "bf1942/levels/" + lower(map) + "/";
    const float steer = argc > 3 ? std::strtof(argv[3], nullptr) : 0;
    const int trace = argc > 4 ? std::atoi(argv[4]) : -1;
    Vfs vfs;
    vfs.mount_mod(argv[1], "bf1942");
    auto text = [](const std::vector<uint8_t>& d) { return std::string(d.begin(), d.end()); };
    const TerrainInfo info = parse_terrain_con(text(vfs.read(lvl + "init/terrain.con")));
    const Heightmap hm = load_heightmap(vfs.read(info.heightmap + ".raw"), info.y_scale);
    Con con(vfs);
    con.load_game();
    con.run("bf1942/game/materialmanagersettings.con");
    con.load_level(map, "conquest");
    std::map<std::string, int> skipped;
    std::vector<SpawnPoint> spawns;
    std::vector<DrawItem> scene = build_scene(con, vfs, skipped, {}, &spawns);
    GameOptions opt;
    opt.play = "2", opt.max_players = 2;
    Camera cam;
    Game game(vfs, con, hm, info, scene, spawns, opt, cam, true);
    Physics& p = game.phys;
    const int n = game.vehicle_count();
    int hit = 0, stuck = 0;
    for (int i = 0; i < n; ++i) {
        if (!game.land_vehicle(i)) continue;
        const Mat4 a = p.transform(i);
        for (int k = 0; k < 60; ++k) p.step(1.0f / 60);
        float top = 0;
        Mat4 m = a;
        auto say = [&](float t) {
            m = p.transform(i);
            if (i == trace) std::printf("   t %.2f: %.2f m/s at %.2f %.2f %.2f up %.2f fwd %.2f\n", t, p.speed(i), m.m[12], m.m[13], m.m[14], m.m[5], m.m[9]);
        };
        p.drive(i, 1, 0);
        for (int k = 0; k < 360; ++k) {
            if (k == 120) p.drive(i, 1, steer);
            p.step(1.0f / 60), top = std::max(top, p.speed(i));
            if (k % 15 == 0) say(k / 60.0f);
        }
        const float end = p.speed(i);
        const Mat4 b = p.transform(i);
        p.drive(i, -1, 0);
        for (int k = 0; k < 240; ++k) {
            p.step(1.0f / 60);
            if (k % 15 == 0) say(6 + k / 60.0f);
        }
        const Mat4 c = p.transform(i);
        const float back = std::hypot(c.m[12] - b.m[12], c.m[14] - b.m[14]), went = std::hypot(b.m[12] - a.m[12], b.m[14] - a.m[14]);
        const bool blocked = end < top * 0.3f;
        hit += blocked, stuck += blocked && back < 2;
        if (blocked || i == trace)
            std::printf("%2d %-12s went %5.1f m, top %4.1f, then %4.1f m/s at %.0f %.0f; back %4.1f m, up %.2f%s\n", i, game.vehicle_name(i).c_str(), went, top, end, b.m[12], b.m[14], back, c.m[5], back < 2 ? "  STUCK" : "");
        p.drive(i, 0, 0);
    }
    std::printf("%s: stopped by something %d, of these stuck %d\n", map.c_str(), hit, stuck);
}
