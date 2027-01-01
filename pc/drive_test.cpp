// Proving ground: the game's own vehicles on flat ground and slopes, through the engine's physics.
// usage: drive_test <BF1942_DIR> <mod> <level> <vehicle>...
#include <cmath>
#include <cstdio>

#include <cstdlib>

#include "con_script.h"
#include "sm.h"
#include "physics.h"
#include "vfs.h"

using namespace obf;

int main(int argc, char** argv) {
    Vfs vfs;
    vfs.mount_mod(argv[1], argv[2]);
    Con con(vfs);
    con.load_game();
    con.load_level(argv[3], "conquest");
    auto ground = [](float slope) {
        Heightmap hm;
        hm.n = 128, hm.y_scale = 64, hm.h.assign(128 * 128, 0);
        for (int j = 0; j < 128; ++j)
            for (int i = 0; i < 128; ++i) hm.h[static_cast<size_t>(j * 128 + i)] = static_cast<decltype(hm.h)::value_type>(std::lround(4 * std::max(0.0f, (j - 64) * 8.0f * std::tan(slope / 57.3f))));
        return hm;
    };
    auto heading = [](const Mat4& t) { return std::atan2(t.m[8], t.m[10]) * 57.29578f; };
    if (std::getenv("WIRE")) {  // a barbed-wire fence (its own collision mesh) across the way: as an Obstacle and as solid
        const SmMesh wire = sm_parse(vfs.read("standardmesh/stebarbwire_m1.sm"));
        for (int soft = 0; soft < 2; ++soft) {
            Heightmap hm = ground(0);
            Physics phys(hm, 1024);
            phys.add_static("wire", wire.collision.back(), translate(512, 0, 120), soft);  // long side along z: across x
            const int ch = phys.add_character(505, 1, 120);
            for (int i = 0; i < 4 * 60; ++i) phys.walk(ch, 3, 0, false), phys.step(1.0f / 60);
            float p[3];
            phys.character_position(ch, p);
            std::printf("wire %s: soldier walking at it from x 505 is at x %.1f after 4 s (wire at 512)\n", soft ? "Obstacle" : "solid", p[0]);
            for (int bounce = 0; bounce < 2; ++bounce) {  // a bullet and a grenade at it, 1 m up
                const float from[3] = {500, 1, 117}, vel[3] = {bounce ? 15.0f : 600.0f, 0, 0};
                const int id = phys.fire(from, vel, 0, -1, 3, -1, -1, 0, 0, bounce, bounce ? 1.0f : 0.0f);
                float at[3] = {};
                for (int i = 0; i < 30 && phys.shot_position(id, at); ++i) phys.step(1.0f / 60);
                const auto hits = phys.take_hits();
                std::printf("wire %s: %s fired at it from x 500: %s x %.1f\n", soft ? "Obstacle" : "solid", bounce ? "grenade" : "bullet",
                            hits.empty() ? "now at" : "hit at", hits.empty() ? at[0] : hits.front().pos[0]);
            }
            for (int a = 4; a < argc; ++a) {
                Physics phys(hm, 1024);
                phys.add_static("wire", wire.collision.back(), translate(512, 0, 120), soft);
                const int v = phys.add_vehicle(vehicle_def(con, vfs, argv[a]), translate(490, 2, 120) * rotation_ypr(90, 0, 0));
                for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
                phys.drive(v, 1, 0);
                for (int i = 0; i < 6 * 60; ++i) phys.step(1.0f / 60);
                std::printf("wire %s: %s from x 490 is at x %.1f after 6 s\n", soft ? "Obstacle" : "solid", argv[a], phys.transform(v).m[12]);
            }
        }
        return 0;
    }
    if (std::getenv("FLY")) {  // aircraft: take-off, top speed, climb, roll, loop, stall (drive pitch > 0: nose down, as the stick pushed forward; up() below is nose up)
        for (int a = 4; a < argc; ++a) {
            const VehicleDef def = vehicle_def(con, vfs, argv[a]);
            Heightmap hm;
            hm.n = 128, hm.y_scale = 64, hm.h.assign(128 * 128, 0);
            const float W = 16384;
            auto attitude = [&](const Mat4& t, float& pitch, float& bank) {  // degrees
                pitch = std::asin(std::clamp(t.m[9], -1.0f, 1.0f)) * 57.29578f;
                bank = std::atan2(-t.m[1], t.m[5]) * 57.29578f;  // right wing down > 0
            };
            float stand = 2;  // origin height that puts the lowest wheel 0.3 m above the ground (the B-17's reach 3.4 m down)
            for (const WheelDef& w : def.wheels)
                if (w.strength > 0) stand = std::max(stand, w.radius - w.pos[1] + 0.3f);
            std::printf("%-10s mass %.0f, thrust %.1f m/s2, %zu wings:", argv[a], def.mass, def.thrust, def.wings.size());
            if (std::getenv("PROBE")) {  // which way the inputs act, from level flight at 60 m/s
                for (const PlaneEngineDef& e : def.plane_engines)
                    std::printf("\n  engine at %.2f %.2f %.2f forward %.3f %.3f %.3f torque %.1f differential %.1f throttle %.0f..%.0f", e.pos[0], e.pos[1], e.pos[2], e.fwd[0], e.fwd[1], e.fwd[2], e.torque, e.differential, e.mn, e.mx);
                for (const WingDef& w : def.wings)
                    std::printf("\n  wing at %.2f %.2f %.2f normal %.2f %.2f %.2f lift %.1f flap %.1f input %d%s", w.pos[0], w.pos[1], w.pos[2], w.ay[0], w.ay[1], w.ay[2], w.wing_lift, w.flap_lift, w.input, w.regulated ? " regulated" : "");
                std::printf("\n  box %.1f %.1f %.1f, inertia modifier %.2f %.2f %.2f, drag %.3f", def.box[0], def.box[1], def.box[2], def.inertia_mod[0], def.inertia_mod[1], def.inertia_mod[2], def.drag);
                for (const WheelDef& w : def.wheels)
                    std::printf("\n  wheel at %.2f %.2f %.2f radius %.2f strength %.0f steer %.0f deg", w.pos[0], w.pos[1], w.pos[2], w.radius, w.strength, w.steer_deg);
                for (int k = 0; k < 5; ++k) {
                    Physics phys(hm, W, -100);
                    if (k >= 3) {  // rudder in the air, then on the ground at a taxi
                        const int v = phys.add_vehicle(def, translate(2000, k == 3 ? 200 : stand, 2000));
                        if (k == 3) phys.set_velocity(v, 0, 0, 60);
                        else {
                            for (int i = 0; i < 240; ++i) phys.step(1.0f / 60);
                            float pitch, bank;
                            attitude(phys.transform(v), pitch, bank);
                            std::printf("\n  at rest: origin %.2f m up, nose %.1f, bank %.2f deg", phys.transform(v).m[13], pitch, bank);
                        }
                        std::printf("\n  yaw +1 %s:", k == 3 ? "in the air" : "taxiing");
                        for (int i = 0; i < (k == 3 ? 360 : 840); ++i) {
                            phys.drive(v, k == 3 ? 1.0f : phys.speed(v) > 5 ? 0.0f : 0.4f, k == 3 || !std::getenv("YAW") ? 1.0f : static_cast<float>(std::atof(std::getenv("YAW"))), 0, 0);
                            phys.step(1.0f / 60);
                            const Mat4 t = phys.transform(v);
                            if (i % 120 == 119) std::printf(" [%.0fs heading %.0f v %.0f]", (i + 1) / 60.0, std::atan2(t.m[8], t.m[10]) * 57.29578f, phys.speed(v));
                        }
                        continue;
                    }
                    const int v = phys.add_vehicle(def, translate(2000, 200, 2000));
                    phys.set_velocity(v, 0, 0, 60);
                    std::printf("\n  %s:", k == 0 ? "hands off" : k == 1 ? "pitch +1" : "roll +1");
                    for (int i = 0; i < 120; ++i) {
                        phys.drive(v, 1, 0, k == 1 ? 1.0f : 0.0f, k == 2 ? 1.0f : 0.0f);
                        phys.step(1.0f / 60);
                        if (i % 20 == 19) {
                            float pitch, bank, p[3];
                            attitude(phys.transform(v), pitch, bank);
                            phys.velocity(v, p);
                            std::printf(" [%.1fs nose %.0f bank %.0f vy %.1f v %.0f]", (i + 1) / 60.0, pitch, bank, p[1], phys.speed(v));
                        }
                    }
                }
                std::printf("\n");
                continue;
            }
            {  // take-off: full throttle, stick back half way from 20 m/s
                Physics phys(hm, W, -100);
                const int v = phys.add_vehicle(def, translate(2000, stand, 2000));
                for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
                const float y0 = phys.transform(v).m[13], z0 = phys.transform(v).m[14];
                float off_t = -1, off_v = 0, off_d = 0, at10 = -1;
                const bool bot = std::getenv("BOT_TAKEOFF") != nullptr;  // the bots' rule: from 25 m/s, nose toward 10 deg
                for (int i = 0; i < 60 * 60; ++i) {
                    float pitch, bank;
                    attitude(phys.transform(v), pitch, bank);
                    if (bot && i % 15 == 0) std::printf("\n   %.2fs h %.1f v %.0f nose %.0f", i / 60.0, phys.transform(v).m[13] - y0, phys.speed(v), pitch);
                    static float last = 0, rate = 0;
                    rate += ((pitch - last) / 57.3f * 60 - rate) * 0.3f, last = pitch;
                    static const float fixed_stick = std::getenv("STICK") ? static_cast<float>(std::atof(std::getenv("STICK"))) : 9;
                    if (bot && fixed_stick < 2) phys.drive(v, 1, 0, phys.speed(v) < 15 ? 0.0f : fixed_stick, 0);
                    else if (bot) {
                        const float slow = (40 / std::max(phys.speed(v), 15.0f)) * (40 / std::max(phys.speed(v), 15.0f));
                        phys.drive(v, 1, 0, phys.speed(v) < 15 ? 0.0f : std::clamp(((pitch - 10) / 57.3f * 1.5f + rate * 0.4f) * slow, -1.0f, 0.5f), 0);
                    }
                    else phys.drive(v, 1, 0, phys.speed(v) > 20 ? -0.5f : 0.0f, 0);
                    phys.step(1.0f / 60);
                    const Mat4 t = phys.transform(v);
                    if (off_t < 0 && t.m[13] > y0 + 1) off_t = i / 60.0f, off_v = phys.speed(v), off_d = t.m[14] - z0;
                    if (t.m[13] > y0 + 10) { at10 = i / 60.0f; break; }
                }
                std::printf(" off the ground %.1f s, %.0f m, %.0f m/s; 10 m up at %.1f s;", off_t, off_d, off_v, at10);
            }
            auto flying = [&](Physics& phys, float speed) {  // level at 200 m, heading +z, at speed
                const int v = phys.add_vehicle(def, translate(2000, 200, 2000));
                phys.set_velocity(v, 0, 0, speed);
                return v;
            };
            {  // level top speed: full throttle 90 s, the stick holding the height
                Physics phys(hm, W, -100);
                const int v = flying(phys, 50);
                float vy = 0;
                for (int i = 0; i < 90 * 60; ++i) {
                    float p[3];
                    phys.velocity(v, p), vy = p[1];
                    const float h = phys.transform(v).m[13];
                    phys.drive(v, 1, 0, -std::clamp((200 - h) * 0.01f - vy * 0.05f, -1.0f, 1.0f), 0);
                    phys.step(1.0f / 60);
                }
                float pitch, bank;
                attitude(phys.transform(v), pitch, bank);
                std::printf(" level top %.0f m/s (%.0f km/h, nose %.0f deg, height %.0f);", phys.speed(v), phys.speed(v) * 3.6f, pitch, phys.transform(v).m[13]);
            }
            {  // climb: full throttle, nose held 20 deg up, rate after 20 s
                Physics phys(hm, W, -100);
                const int v = flying(phys, 60);
                float h20 = 0, h30 = 0;
                for (int i = 0; i < 30 * 60; ++i) {
                    float pitch, bank;
                    attitude(phys.transform(v), pitch, bank);
                    phys.drive(v, 1, 0, -std::clamp((20 - pitch) * 0.05f, -1.0f, 1.0f), std::clamp(-bank * 0.02f, -1.0f, 1.0f));
                    phys.step(1.0f / 60);
                    if (i == 20 * 60) h20 = phys.transform(v).m[13];
                }
                h30 = phys.transform(v).m[13];
                std::printf(" climb at 20 deg %.1f m/s at %.0f m/s;", (h30 - h20) / 10, phys.speed(v));
            }
            {  // roll: full aileron from level at 60 m/s
                Physics phys(hm, W, -100);
                const int v = flying(phys, 60);
                float t90 = -1, rolled = 0, last = 0;
                for (int i = 0; i < 10 * 60 && rolled < 360; ++i) {
                    phys.drive(v, 1, 0, 0, 1);
                    phys.step(1.0f / 60);
                    float pitch, bank;
                    attitude(phys.transform(v), pitch, bank);
                    rolled += std::fabs(std::remainder(bank - last, 360.0f)), last = bank;
                    if (t90 < 0 && rolled >= 90) t90 = i / 60.0f;
                }
                std::printf(" roll 90 deg in %.1f s, 360 in %s;", t90, rolled >= 360 ? "under 10 s" : "over 10 s");
            }
            {  // loop: full back stick from level at 60 m/s
                Physics phys(hm, W, -100);
                const int v = flying(phys, 60);
                float turned = 0, last = 0, vmin = 1e9f, tl = -1;
                for (int i = 0; i < 30 * 60; ++i) {
                    phys.drive(v, 1, 0, -1, 0);
                    phys.step(1.0f / 60);
                    const Mat4 t = phys.transform(v);
                    const float a = std::atan2(t.m[9], t.m[10]) * 57.29578f;  // nose angle in the y-z plane
                    turned += std::remainder(a - last, 360.0f), last = a, vmin = std::min(vmin, phys.speed(v));
                    if (std::fabs(turned) >= 360) { tl = i / 60.0f; break; }
                }
                std::printf(" loop %s%.1f s, slowest %.0f m/s;", tl < 0 ? "not in 30 s, " : "", tl < 0 ? std::fabs(turned) : tl, vmin);
            }
            {  // stall: engine off, nose held 15 deg up, speed when it can no longer hold height
                Physics phys(hm, W, -100);
                const int v = flying(phys, 60);
                float stall = -1;
                for (int i = 0; i < 60 * 60; ++i) {
                    float pitch, bank, p[3];
                    attitude(phys.transform(v), pitch, bank);
                    phys.drive(v, 0, 0, -std::clamp((15 - pitch) * 0.05f, -1.0f, 1.0f), std::clamp(-bank * 0.02f, -1.0f, 1.0f));
                    phys.step(1.0f / 60);
                    phys.velocity(v, p);
                    if (p[1] < -5) { stall = phys.speed(v); break; }
                }
                std::printf(" sinks 5 m/s at %.0f m/s\n", stall);
            }
        }
        return 0;
    }
    for (int a = 4; a < argc; ++a) {
        VehicleDef def = vehicle_def(con, vfs, argv[a]);
        float low = 0, wlow = 0;
        for (size_t i = 1; i < def.hull.size(); i += 3) low = std::min(low, def.hull[i]);
        for (auto& w : def.wheels) if (w.strength > 0) wlow = std::min(wlow, w.pos[1] - w.radius);
        if (argc == 5) {
            size_t from = 0;
            for (size_t to : def.hull_split) {
                float lo = 1e9f;
                for (size_t i = from + 1; i < to; i += 3) lo = std::min(lo, def.hull[i]);
                std::printf("part %.2f ", lo), from = to;
            }
            for (auto& w : def.wheels) std::printf("\nwheel %.2f %.2f %.2f r %.2f s %.0f %d", w.pos[0], w.pos[1], w.pos[2], w.radius, w.strength, w.driven);
        }
        std::printf("[hull bottom %.2f, wheel bottom %.2f] ", low, wlow);
        std::printf("%-12s wheels %zu, mass %.0f, gears %d:", argv[a], def.wheels.size(), def.mass, def.gears);
        {
            Heightmap hm = ground(0);
            Physics phys(hm, 1024);
            int v = phys.add_vehicle(def, translate(512, 2, 100));
            auto run = [&](float s) { for (int i = 0; i < s * 60; ++i) phys.step(1.0f / 60); };
            run(3);
            std::printf(" rest %.2f;", phys.transform(v).m[13]);
            phys.drive(v, 1, 0);
            for (float s : {1.0f, 1.0f, 2.0f, 4.0f, 8.0f}) run(s), std::printf(" %.1f", phys.speed(v));
            phys.drive(v, 0, 0), run(2), std::printf(" m/s; 2 s coasting %.1f", phys.speed(v));
            phys.drive(v, -1, 0), run(2), std::printf(", 2 s braking %.1f", phys.speed(v));
            phys.drive(v, 0, 0), run(5);
            float up = 1, h = heading(phys.transform(v)), turned = 0;
            phys.drive(v, 1, 1);
            for (int i = 0; i < 8 * 60; ++i) {
                phys.step(1.0f / 60);
                Mat4 t = phys.transform(v);
                turned += std::remainder(heading(t) - h, 360.0f), h = heading(t), up = std::min(up, t.m[5]);
                if (i == 2 * 60) std::printf("; full lock: %.0f deg in 2 s at %.1f m/s", turned, phys.speed(v));
            }
            std::printf(", %.0f in 8 s at %.1f, least upright %.2f; after 4 s at speed", turned, phys.speed(v), up);
            for (float lock : {0.25f, 0.5f, 0.75f, 1.0f}) {
                phys.reset_vehicle(v, translate(512, 1.5f, 100));
                phys.drive(v, 1, 0), run(5), phys.drive(v, 1, lock);
                h = heading(phys.transform(v)), turned = 0;
                for (int i = 0; i < 4 * 60; ++i) {
                    phys.step(1.0f / 60);
                    const float now = heading(phys.transform(v));
                    turned += std::remainder(now - h, 360.0f), h = now;
                }
                std::printf(" %.2f:%.0fdeg,%.1f", lock, turned, phys.speed(v));
            }
        }
        std::printf("; climbs");
        for (float s : {10.0f, 15.0f, 20.0f, 25.0f, 30.0f, 35.0f, 40.0f}) {
            Heightmap hm = ground(s);
            Physics phys(hm, 1024);
            int v = phys.add_vehicle(def, translate(512, 2, 480));
            for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
            phys.drive(v, 1, 0);
            for (int i = 0; i < 900; ++i) phys.step(1.0f / 60);
            Mat4 t = phys.transform(v);
            std::printf(" %.0f:%.0fm", s, t.m[13] - 1);
        }
        std::printf("\n");
    }
}
