// Engine unit tests on synthetic data (no game files). Run via ctest.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "anim.h"
#include "anim_states.h"
#include "audio.h"
#include "hud.h"
#include "con_script.h"
#include "conquest.h"
#include "damage.h"
#include "effects.h"
#include "controls.h"
#include "fog.h"
#include "game.h"
#include "ground_light.h"
#include "sai.h"
#include "dds.h"
#include "mat.h"
#include "nav.h"
#include "physics.h"
#include "scene.h"
#include "sm.h"
#include "rfa.h"
#include "terrain.h"
#include "tm.h"
#include "vfs.h"
#include "net.h"
#include "net_events.h"
#include "net_ghosts.h"
#include "net_game.h"
#include "net_session.h"
#ifndef __vita__
#include "net_udp.h"
#endif
#include "water.h"

using namespace obf;

template <class F>
static bool throws(F f) {
    try {
        f();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static std::vector<uint8_t> lzo(std::vector<uint8_t> s, size_t n) { return lzo1x_decompress(s.data(), s.size(), n); }

int main() {
    // Same streams as tools/test_rfa.py.
    auto a = lzo({20, 'a', 'b', 'c', 0x11, 0, 0}, 3);
    assert(std::string(a.begin(), a.end()) == "abc");
    auto b = lzo({21, 'a', 'b', 'c', 'd', (7 << 5) | (3 << 2), 0, 0x11, 0, 0}, 12);
    assert(std::string(b.begin(), b.end()) == "abcdabcdabcd");
    assert(throws([] { lzo({20, 'a', 'b', 'c', 0x11, 0, 0}, 4); }));
    assert(throws([] { lzo({20, 'a', 'b'}, 3); }));                   // truncated input
    assert(throws([] { lzo({18, 'a', 0x40 | (7 << 5), 9, 0x11, 0, 0}, 9); }));  // match before start

    // DXT1: c0 = white, c1 = black, indices 0,1,2,3 in the first row.
    uint8_t block[8] = {0xff, 0xff, 0x00, 0x00, 0xe4, 0, 0, 0};
    uint8_t px[16][4];
    dxt1_block(block, px);
    assert(px[0][0] == 255 && px[1][0] == 0 && px[2][0] == 170 && px[3][0] == 85 && px[4][0] == 255);

    {
        TerrainInfo q = parse_terrain_con("GeometryTemplate.file a\\h\nGeometryTemplate.worldSize 2048\nGeometryTemplate.yScale 1\n"
                                          "GeometryTemplate.texBaseName \"a b\\Textures\\Tx\" rem\n");
        assert(q.tex_base == "a b\\Textures\\Tx" && q.heightmap == "a\\h");
    }
    auto t = parse_terrain_con(
        "rem x\nGeometryTemplate.worldSize 2048\ngeometrytemplate.yScale 0.6`\n"
        "GeometryTemplate.file bf1942\\levels\\X\\Heightmap\nGeometryTemplate.waterLevel 95\n");
    assert(t.world_size == 2048 && t.y_scale > 0.59f && t.y_scale < 0.61f && t.water_level == 95);
    assert(Vfs::key(t.heightmap) == "bf1942/levels/x/heightmap");
    assert(throws([] { parse_terrain_con("GeometryTemplate.yScale 1\n"); }));

    std::vector<uint8_t> raw(2 * 2 * 2, 0);
    raw[6] = 0x00, raw[7] = 0x01;  // row 1, col 1 = 256
    Heightmap h = load_heightmap(raw, 0.6f);
    assert(h.n == 2 && h.height(1, 1) > 0.59f && h.height(1, 1) < 0.61f && h.height(0, 1) == 0);
    assert(throws([] { load_heightmap(std::vector<uint8_t>(6), 1); }));

    // CON interpreter: same cases as tools/test_con.py.
    auto bytes = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
    {
        Vfs v;
        v.add("lvl/q.con", bytes("if v_arg1 == \"host\"\nObject.create Q\nendIf\n"));
        Con quoted(v);  // Santo Croce's way
        quoted.run("lvl/q", {"host"});
        assert(quoted.instances.size() == 1);
        v.add("lvl/sub/a.con", bytes("if v_arg1 == host\nObject.create A\nelse\nObject.create B\nendIf\n"));
        v.add("lvl/conquest/cp.con", bytes("Object.create Level"));
        v.add("x/y/cp.con", bytes("Object.create Script"));
        v.add("common/z.inc", bytes("Object.create Root"));
        Con c(v);
        Con::Scope sc;
        c.execute("ObjectTemplate.create Bundle Jeep\nObjectTemplate.addTemplate Wheel\nObjectTemplate.active jeep\n"
                  "ObjectTemplate.setPosition 1/2/3\nrem x\nremObject.create Z\nbeginrem\nObject.create Z\nendrem\n"
                  "run sub/a host\nrun sub/a.con client\nif a == b\nif c == c\nObject.create X\nendIf\nendIf\n",
                  sc, "lvl");
        auto& jeep = c.templates["objecttemplate"]["jeep"];
        assert(jeep.type == "Bundle" && jeep.props.size() == 2 && jeep.props[1].first == "setposition");
        assert(c.instances.size() == 2 && c.instances[0].name == "A" && c.instances[1].name == "B");
        c.level_dir = "lvl";
        c.run("x/y/gametypes.con");
        Con::Scope s2;
        c.execute("run conquest/cp\nrun ../y/cp\ninclude common/z.inc\n", s2, "x/y");
        assert(c.instances.size() == 5 && c.instances[2].name == "Level" && c.instances[3].name == "Script" &&
               c.instances[4].name == "Root");
        assert(c.missing["x/y/gametypes.con"] == 1);
        Con::Scope s3{{"v_arg1", "Tiger"}};
        c.execute("var v_name\necho v_arg1 -> v_name\nObject.create v_name\nTextureManager.alternativePath t/p\n", s3);
        assert(c.instances.back().name == "Tiger" && c.settings["texturemanager"][0].second[0] == "t/p");
    }

    // SM: minimal v10 file with one collision block, one LOD, one 3-vertex triangle list.
    {
        std::vector<uint8_t> d;
        auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i))); };
        auto f32 = [&](float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); };
        u32(10), u32(0);
        for (int i = 0; i < 6; ++i) f32(0);
        d.push_back(0);                         // v10 byte
        // One collision block: 3 vertices (16 bytes each), 1 face, then a 4-byte "tree" the parser ignores.
        u32(1), u32(12 + 48 + 4 + 8 + 4), u32(0xEB97C2FA), u32(5), u32(3);
        for (int v = 0; v < 3; ++v) f32(static_cast<float>(v)), f32(0), f32(0), u32(50);
        u32(1), d.insert(d.end(), {0, 0, 1, 0, 2, 0, 50, 0}), u32(0);
        u32(1), u32(1), u32(4), d.insert(d.end(), {'M', 'a', 't', '0'});
        u32(0), u32(0), u32(0), u32(4), u32(0x411), u32(32), u32(3), u32(3), u32(0);
        for (int v = 0; v < 3; ++v)
            for (int k = 0; k < 8; ++k) f32(k == 0 ? static_cast<float>(v) : 0.0f);
        d.insert(d.end(), {0, 0, 1, 0, 2, 0});
        SmMesh m = sm_parse(d);
        assert(m.lods.size() == 1 && m.lods[0][0].name == "Mat0" && m.lods[0][0].vertex_count() == 3);
        assert(m.collision.size() == 1 && m.collision[0].faces.size() == 3 && m.collision[0].material[0] == 50);
        assert(m.collision[0].vertices[6] == 2.0f);
        uint8_t bad[] = {0xfa, 0xc2, 0x97, 0xeb, 5, 0, 0, 0, 1, 0, 0, 0};
        assert(throws([&] { collision_parse(bad, sizeof bad); }));  // vertex data missing
        assert(m.lods[0][0].vertices[16] == 2.0f && sm_triangles(m.lods[0][0]).size() == 3);
        d[d.size() - 2] = 7;  // index out of range
        assert(throws([&] { sm_parse(d); }));
        SmMaterial strip;
        strip.prim = 5;
        strip.indices = {0, 1, 2, 3, 3, 4};
        auto tris = sm_triangles(strip);
        assert((tris == std::vector<uint32_t>{0, 1, 2, 2, 1, 3}));
        auto rs = rs_parse("subshader \"Mat0\" \"StandardMesh/Default\"\n{\n\tlighting true;\n\ttexture \"texture/x_s\";\n}\n");
        assert(rs["mat0"]["texture"] == "texture/x_s" && rs["mat0"]["shader"] == "StandardMesh/Default");
    }

    // Rotation: yaw 90 maps +x to -z (left-handed, D3DXMatrixRotationY); vec parsing tolerates junk.
    {
        Mat4 r = rotation_ypr(90, 0, 0);
        assert(std::fabs(r.m[0]) < 1e-6f && std::fabs(r.m[2] + 1) < 1e-6f);
        float v[3];
        parse_vec3("1315.69`/2/", v);
        assert(std::fabs(v[0] - 1315.69f) < 1e-3f && v[1] == 2 && v[2] == 0);
    }

    // TM: one triangle in group 2, an unsized "collision" block before the geometry (same as tools/test_tm.py).
    {
        std::vector<uint8_t> d;
        auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i))); };
        auto f32 = [&](float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); };
        u32(3), u32(0), u32(8);
        for (int i = 0; i < 6; ++i) f32(0);
        d.resize(d.size() + 24, 0);
        u32(0), u32(1), u32(0), u32(1), u32(9);
        for (char c : std::string("texture/x")) d.push_back(static_cast<uint8_t>(c));
        u32(0), u32(0);
        d.insert(d.end(), {0xfa, 0xc2, 0x97, 0xeb, 7, 7, 7, 7, 7});
        u32(4);
        for (int v = 0; v < 4; ++v) {
            f32(static_cast<float>(v)), f32(0), f32(0), f32(0), f32(1), f32(0), u32(0x80808080);
            f32(0), f32(0), f32(0), f32(v == 3 ? 1.5f : 0.0f);
        }
        u32(3), d.insert(d.end(), {0, 0, 1, 0, 2, 0});
        TmMesh tm = tm_parse(d);
        assert(tm.groups[1].size() == 1 && tm.groups[1][0].texture == "texture/x" && tm.indices.size() == 3);
        assert(tm.vertices.size() == 40 && tm.vertices[30] == 3.0f && tm.vertices[39] == 1.5f);
        d[d.size() - 10] = 4;  // stored index count no longer matches the groups
        assert(throws([&] { tm_parse(d); }));
    }

    // Animation: same synthetic files as tools/test_anim.py.
    {
        std::vector<uint8_t> d;
        auto put = [&](const void* p, size_t n) { d.insert(d.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
        auto u16 = [&](uint16_t v) { put(&v, 2); };
        auto u32 = [&](uint32_t v) { put(&v, 4); };
        auto f32 = [&](float v) { put(&v, 4); };
        auto nm = [&](const std::string& s) { u16(static_cast<uint16_t>(s.size() + 1)); put(s.c_str(), s.size() + 1); };
        // Skeleton: Root at origin, Tip 1 m along x.
        u32(1), u32(2), nm("Root"), u16(0xffff);
        for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f}) f32(f);
        nm("Tip"), u16(0);
        for (float f : {1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f}) f32(f);
        Skeleton ske = ske_parse(d);
        assert(ske.size() == 2 && ske[1].parent == 0 && ske[1].local.m[12] == 1.0f);
        // Skin: one vertex at (1, 0.5, 0) on Tip with offset (0, 0.5, 0).
        d.clear();
        u32(1), u32(1), f32(1), f32(0.5f), f32(0), d.push_back(1), u16(0), f32(1), f32(0), f32(0.5f), f32(0), u16(1), nm("Tip");
        Skin skin = skn_parse(d);
        assert(skin.bones.size() == 1 && skin.bones[0] == "Tip");
        // Weights as the original keeps them: under 0.01 dropped, heaviest first, more than two cut to two.
        auto infs = [](std::initializer_list<float> w) {
            std::vector<SkinInfluence> v;
            uint16_t b = 0;
            for (float x : w) v.push_back({b++, x, {0, 0, 0}});
            return v;
        };
        std::vector<SkinInfluence> w3 = infs({0.2f, 0.5f, 0.3f, 0.005f});
        skin_weights(w3);
        assert(w3.size() == 2 && w3[0].bone == 1 && w3[1].bone == 2 && std::fabs(w3[0].weight - 0.7f) < 1e-6f && w3[1].weight == 0.3f);
        std::vector<SkinInfluence> w0 = infs({0.001f, 0.002f});
        skin_weights(w0);
        assert(w0.size() == 2 && w0[0].weight == 0.5f && w0[1].weight == 0.5f);
        // Animation: Tip, 2 frames, 90 deg about z then identity, x = 2 m (prec 10).
        d.clear();
        u32(3), u16(1), nm("Tip"), u32(2), d.push_back(10), u16(17);
        auto lit = [&](int16_t a, int16_t b) { u16(3), d.push_back(2), d.push_back(0), put(&a, 2), put(&b, 2); };
        auto rep = [&](int16_t a) { u16(2), d.push_back(0x82), d.push_back(0), put(&a, 2); };
        lit(0, 0), rep(0), lit(23170, 0), lit(23170, 32767), rep(2 << 10), rep(0), rep(0);
        Animation a = baf_parse(d);
        assert(a.frames == 2 && std::fabs(a.channel(0, 4)[0] - 2.0f) < 1e-6f);
        std::vector<float> verts = {1, 0.5f, 0};
        auto map = skin_map(skin, verts, 3);
        std::vector<float> out;
        skin_apply(skin, map, bone_index(skin, ske), pose(ske, {}, 0), verts, 3, out);
        assert(std::fabs(out[0] - 1) < 1e-5f && std::fabs(out[1] - 0.5f) < 1e-5f);  // rest: unchanged
        skin_apply(skin, map, bone_index(skin, ske), pose(ske, {&a}, 0), verts, 3, out);
        assert(std::fabs(out[0] - 2.5f) < 1e-3f && std::fabs(out[1]) < 1e-3f);    // frame 0: rotated (conjugated), moved
        d.resize(d.size() - 2);
        assert(throws([&] { baf_parse(d); }));
    }

    // Regressions from the code review: malformed input must not crash.
    {
        std::string unclosed = "subshader \"a\" \"b\" {" + std::string(300000, 'x');
        assert(rs_parse(unclosed).empty());  // std::regex used to overflow the stack here
        auto rs = rs_parse("subshader \"M\" \"S\" { texture \"t/x\" ; }");
        assert(rs["m"]["texture"] == "t/x");  // trailing space before ';' (matches tools/sm.py)
        Vfs v;
        v.add("loop.con", std::vector<uint8_t>{'r', 'u', 'n', ' ', 'l', 'o', 'o', 'p', '\n'});
        Con c(v);
        c.run("loop.con");  // self-recursion stops instead of overflowing the stack
        assert(!c.unknown.empty());
        Skeleton one{{"Root", -1, Mat4::identity()}};
        Animation a1;
        a1.bones = {"Root"};
        a1.frames = 1;
        a1.channels.assign(7, std::vector<float>{0});
        a1.channels[3][0] = 1;
        auto w = pose(one, {&a1}, std::nanf(""));  // NaN frame (speed "nan" in a script) is clamped
        assert(w.size() == 1 && w[0].m[15] == 1);
        {  // backwards (negative speed): frame -0.5 of a 4-frame move is frame 3.5, between the last and the first
            Animation mv;
            mv.bones = {"Root"};
            mv.frames = 4;
            mv.channels.assign(7, std::vector<float>(4, 0));
            for (int f = 0; f < 4; ++f) mv.channels[3][static_cast<size_t>(f)] = 1, mv.channels[4][static_cast<size_t>(f)] = static_cast<float>(f);
            assert(std::fabs(pose(one, {&mv}, -0.5f)[0].m[12] - 1.5f) < 1e-4f);  // x: 3 and 0 halved
            assert(std::fabs(pose(one, {&mv}, -1.0f)[0].m[12] - 3.0f) < 1e-4f && std::fabs(pose(one, {&mv}, 2.0f)[0].m[12] - 2.0f) < 1e-4f);
        }
        assert(throws([] { parse_terrain_con("GeometryTemplate.worldSize nan\nGeometryTemplate.yScale 1\nGeometryTemplate.file h\n"); }));
    }

    // TGA type 1: 2x1 image, 8-bit indices into a 2-entry BGR palette, bottom-up rows.
    {
        std::vector<uint8_t> tga = {0, 1, 1, 0, 0, 2, 0, 24, 0, 0, 0, 0, 2, 0, 1, 0, 8, 0,
                                    255, 0, 0,  0, 0, 255,  1, 0};  // palette: blue, red; pixels: red, blue
        Image img = tga_decode(tga);
        assert(img.w == 2 && img.h == 1 && img.rgba[0] == 255 && img.rgba[2] == 0 && img.rgba[6] == 255);
        std::vector<uint8_t> pal = {'R', 'I', 'F', 'F', 24, 0, 0, 0, 'P', 'A', 'L', ' ', 'd', 'a', 't', 'a', 12, 0, 0, 0, 0, 3, 2, 0, 17, 18, 22, 0, 245, 232, 204, 0};
        img = tga_decode(tga, &pal);  // a level's palette: r g b, instead of the file's
        {  // round a tree: 0 at +z, on towards +x; turned with the tree
            assert(tm_view(Mat4::identity(), 0, 5) == 0 && std::fabs(tm_view(Mat4::identity(), 5, 0) - 2) < 1e-4f && std::fabs(tm_view(Mat4::identity(), -5, 0) - 6) < 1e-4f);
            assert(std::fabs(tm_view(translate(10, 0, 0) * rotation_ypr(90, 0, 0), 15, 0) - std::fmod(tm_view(rotation_ypr(90, 0, 0), 5, 0), 8.0f)) < 1e-4f);
        }
        {  // detail by distance
            DrawItem d;
            assert(shown_at(d, 1e5f, 0, 0) && level_at(d, 500) == 0);
            d.lods = {0, 15, 30}, d.from = 70, d.centre[0] = 100;
            assert(level_at(d, 14) == 0 && level_at(d, 15) == 1 && level_at(d, 900) == 2 && level_at(d, 40, 0.5f) == 1);
            assert(!shown_at(d, 100, 69, 0) && shown_at(d, 30, 0, 0) && !shown_at(d, 20, 0, 0, 0.5f));
            d.from = 0, d.to = 70;
            assert(shown_at(d, 100, 69, 0) && !shown_at(d, 30, 0, 0));
        }
        assert(img.rgba[0] == 245 && img.rgba[2] == 204 && img.rgba[4] == 17 && img.rgba[6] == 22 && img.rgba[7] == 255);
        pal.pop_back();  // truncated: the file's own again
        assert(tga_decode(tga, &pal).rgba[0] == 255 && tga_decode(tga, &pal).rgba[2] == 0);
        tga[24] = 9;  // index outside the palette -> black, no read past the palette
        assert(tga_decode(tga).rgba[0] == 0);
        tga.pop_back();
        assert(throws([&] { tga_decode(tga); }));
    }

    // Collision reports: a car thrown at 15 m/s meets a standing soldier (run over: the car's speed, once), then a
    // parked car (one report for each of the two, the relative speed); under 8 m/s a soldier is not reported.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        VehicleDef car;
        car.mass = 1000, car.drag = 1.5f;
        for (int i = 0; i < 8; ++i) car.hull.insert(car.hull.end(), {i & 1 ? 0.7f : -0.7f, i & 2 ? 0.8f : -0.3f, i & 4 ? 1.4f : -1.4f});
        for (float speed : {15.0f, 5.0f}) {
            int v = phys.add_vehicle(car, translate(speed > 10 ? 40.0f : 80.0f, 0.5f, 30));
            int ch = phys.add_character(speed > 10 ? 40.0f : 80.0f, 0.1f, 36);
            for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
            phys.take_run_overs(), phys.take_crashes();
            std::vector<Physics::RunOver> met;
            for (int i = 0; i < 60; ++i) {
                phys.set_velocity(v, 0, 0, speed);
                phys.step(1.0f / 60);
                for (auto& r : phys.take_run_overs()) met.push_back(r);
            }
            if (speed > 10) assert(!met.empty() && met[0].character == ch && met[0].vehicle == v && met[0].speed > 12 && met[0].speed < 16 && met[0].cos > 0.8f);
            else assert(met.empty());
        }
        int a = phys.add_vehicle(car, translate(100, 0.5f, 30)), b = phys.add_vehicle(car, translate(100, 0.5f, 40));
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        phys.take_crashes();
        std::vector<Physics::Crash> hit;
        for (int i = 0; i < 60 && hit.empty(); ++i) {
            phys.set_velocity(a, 0, 0, 12);
            phys.step(1.0f / 60);
            for (auto& c : phys.take_crashes())
                if (c.other >= 0) hit.push_back(c);
        }
        assert(hit.size() == 2 && hit[0].vehicle + hit[0].other == a + b && hit[0].vehicle != hit[1].vehicle && hit[0].speed > 9 && hit[0].speed < 13 && hit[0].cos > 0.8f);
    }

    // Physics: a 4-wheel car settles on its springs (Willys values 25 / 5), drives forward, steers right (+x).
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128);
        VehicleDef car;
        car.mass = 1000, car.drag = 1.5f, car.torque = 10, car.differential = 7;
        for (int i = 0; i < 4; ++i) {
            WheelDef w;
            w.pos[0] = i & 1 ? 0.6f : -0.6f, w.pos[1] = -0.5f, w.pos[2] = i & 2 ? 1.0f : -1.0f;
            w.radius = 0.3f, w.driven = !(i & 2), w.steer_deg = i & 2 ? 30.0f : 0.0f, w.steer_rate = 200;
            car.wheels.push_back(w);
        }
        for (int i = 0; i < 8; ++i) car.hull.insert(car.hull.end(), {i & 1 ? 0.7f : -0.7f, i & 2 ? 0.4f : -0.3f, i & 4 ? 1.4f : -1.4f});
        int v = phys.add_vehicle(car, translate(64, 2, 30));
        for (int i = 0; i < 180; ++i) phys.step(1.0f / 60);
        Mat4 t = phys.transform(v);
        assert(std::fabs(t.m[13] - 0.702f) < 0.03f && phys.speed(v) < 0.1f);  // four springs of 25 x 1.5 hold 14.73 m/s^2: 9.8 cm in
        phys.drive(v, 1, 0);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        t = phys.transform(v);
        assert(t.m[14] > 33 && std::fabs(t.m[12] - 64) < 0.5f && phys.speed(v) > 3);
        phys.drive(v, 1, 1);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        assert(phys.transform(v).m[12] > 65);
        // Moving parts: a steering hub (yaw input, +-30 deg at 200 deg/s, auto reset), an unlimited mouse-look turret,
        // and wheel 0 rolling.
        VehicleDef rig = car;
        JointDef hub, turret, wheel;
        hub.input[0] = JointDef::Yaw, hub.mn[0] = -30, hub.mx[0] = 30, hub.speed[0] = 200, hub.reset = true;
        turret.input[0] = JointDef::LookX, turret.speed[0] = 35;
        wheel.wheel = 0;
        JointDef mg = turret;  // a gunner's machine gun: moves with seat 1's look only
        mg.seat = 1;
        rig.joints[{"hub", 0}] = hub, rig.joints[{"turret", 0}] = turret, rig.joints[{"wheel", 0}] = wheel, rig.joints[{"mg", 0}] = mg;
        int r = phys.add_vehicle(rig, translate(100, 2, 30));
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        phys.drive(r, 1, 1);
        phys.look(r, 1, 0);
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        assert(std::fabs(phys.joint(r, "hub", 0).m[8] - 0.5f) < 0.01f);            // sin 30: clamped at the limit
        assert(std::fabs(phys.joint(r, "turret", 0).m[8] - 0.5736f) < 0.02f);     // sin 35: 1 s at 35 deg/s
        assert(phys.joint(r, "wheel", 0).m[5] < 0.999f);                           // rolled
        assert(phys.joint(r, "other", 0).m[0] == 1 && phys.joint(r, "hub", 1).m[0] == 1);  // not a joint: identity
        assert(phys.joint(r, "mg", 0).m[0] == 1);                                   // the driver's look leaves seat 1 alone
        phys.look(r, 0, 0), phys.look(r, -1, 0, 1);
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        assert(std::fabs(phys.joint(r, "mg", 0).m[8] + 0.5736f) < 0.02f && std::fabs(phys.joint(r, "turret", 0).m[8] - 0.5736f) < 0.02f);
        phys.drive(r, 0, 0);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        assert(std::fabs(phys.joint(r, "hub", 0).m[8]) < 0.01f);                  // automatic reset
        // Tracked: zero-strength rollers carry nothing; steering sets one track faster than the other, so it needs the pedal.
        VehicleDef tank = car;
        tank.tracked = true, tank.turn_rate = 4, tank.mass = 20000;
        for (auto& w : tank.wheels) w.driven = true;
        for (auto& w : tank.wheels) w.steer_deg = 0;
        WheelDef dummy = tank.wheels[0];
        dummy.strength = dummy.damping = 0, dummy.pos[2] = 0;
        tank.wheels.push_back(dummy);
        int k = phys.add_vehicle(tank, translate(30, 2, 90));
        for (int i = 0; i < 180; ++i) phys.step(1.0f / 60);
        assert(std::fabs(phys.transform(k).m[13] - 0.702f) < 0.03f);
        phys.drive(k, 0, 1);
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        t = phys.transform(k);
        assert(std::fabs(std::atan2(t.m[8], t.m[10])) < 0.02f);
        phys.drive(k, 1, 1);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        t = phys.transform(k);
        float heading = std::atan2(t.m[8], t.m[10]) * 57.29578f;  // +z forward, positive = turned right
        std::printf("tank turned %.0f deg in 2 s\n", heading);
        assert(heading > 20);
    }
    // Aircraft: regulated main wings hold 1 g at speed; controls move the nose the documented way.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        VehicleDef plane;
        plane.mass = 2500, plane.drag = 0.07f, plane.plane = true, plane.thrust = 3.75f;
        for (int i = 0; i < 8; ++i) plane.hull.insert(plane.hull.end(), {i & 1 ? 5.0f : -5.0f, i & 2 ? 0.6f : -0.6f, i & 4 ? 4.0f : -5.0f});
        auto wing = [&](float x, float y, float z, float nx, float lift, float flap, float reg, int input, float sign) {
            WingDef w;
            w.pos[0] = x, w.pos[1] = y, w.pos[2] = z, w.normal[0] = nx, w.normal[1] = nx != 0 ? 0.0f : 1.0f;
            w.lift = lift, w.flap = flap, w.regulate = reg, w.input = input, w.sign = sign;
            plane.wings.push_back(w);
        };
        wing(0, 0, 0, 0, 0, 3, 4.91f, 0, 1), wing(0, 0, 0, 0, 0, 3, 4.91f, 0, 1);    // main wings, lift at the centre
        wing(-4, 0, 0.3f, 0, 2.5f, 2, 0, 2, -1), wing(4, 0, 0.3f, 0, 2.5f, 2, 0, 2, 1);  // ailerons
        wing(-1, 0.9f, -4, 0, 0.5f, 0.5f, 0, 1, -1), wing(1, 0.9f, -4, 0, 0.5f, 0.5f, 0, 1, -1);  // elevators
        wing(0, 1.3f, -4.7f, 1, 1.5f, 1.5f, 0, 3, 1);  // rudder (vertical: normal +x)
        auto fly = [&](float yaw, float pitch, float roll) {
            Physics phys(hm, 4096);
            int v = phys.add_vehicle(plane, translate(2048, 500, 500));
            phys.set_velocity(v, 0, 0, 60);
            phys.drive(v, 0.7f, yaw, pitch, roll);
            for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
            return phys.transform(v);
        };
        Mat4 level = fly(0, 0, 0);
        assert(std::fabs(level.m[13] - 500) < 1 && std::fabs(level.m[9]) < 0.02f);  // altitude and pitch held
        assert(fly(0, -1, 0).m[9] > 0.1f);   // pitch -1: nose (z axis) up
        assert(fly(0, 0, 1).m[1] < -0.1f);   // roll +1: right wing (x axis) down
        assert(fly(1, 0, 0).m[8] > 0.05f);   // yaw +1: nose towards +x
    }
    // Boat (LCVP floats): 4 x lift 6 (x g / 9.82) hold g with 9.82 / 24 of each 2.8 m column under water, so the origin rests
    // 0.3 + 0.409 x 2.8 = 1.444 m below the surface (retail spawns LCVPs 1.44 m below waterLevel).
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 4096, 30);
        VehicleDef boat;
        boat.mass = 30000, boat.drag = 0.488f, boat.ship = true, boat.thrust = 1.25f;
        for (int i = 0; i < 8; ++i) boat.hull.insert(boat.hull.end(), {i & 1 ? 1.8f : -1.8f, i & 2 ? 3.0f : -0.2f, i & 4 ? 5.0f : -5.0f});
        for (int i = 0; i < 4; ++i) {
            FloatDef f;
            f.pos[0] = i & 1 ? 1.7f : -1.7f, f.pos[1] = 3.1f, f.pos[2] = i & 2 ? 4.5f : -4.5f, f.height = 2.8f, f.lift = 6;
            boat.floats.push_back(f);
        }
        for (float z : {4.5f, -4.5f}) {  // water rudders, as the LCVP's
            WingDef w;
            w.pos[2] = z, w.normal[0] = 1, w.normal[1] = 0, w.flap = 2, w.input = 3, w.sign = z > 0 ? -1.0f : 1.0f;
            boat.wings.push_back(w);
        }
        int b = phys.add_vehicle(boat, translate(2048, 31, 2048));
        for (int i = 0; i < 600; ++i) phys.step(1.0f / 60);
        Mat4 t = phys.transform(b);
        assert(std::fabs(t.m[13] - 30 + 1.444f) < 0.05f && t.m[5] > 0.99f && phys.speed(b) < 0.1f);
        phys.drive(b, 1, 0);
        for (int i = 0; i < 300; ++i) phys.step(1.0f / 60);
        assert(phys.transform(b).m[14] > 2048 + 15);
        phys.drive(b, 1, 1);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        assert(phys.transform(b).m[8] > 0.05f);  // yaw +1: bow towards +x
    }

    // Postures: a shot at chest height passes over a prone soldier and hits a standing one.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        int ch = phys.add_character(64, 0.1f, 64);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        assert(phys.set_posture(ch, 1) && phys.set_posture(ch, 2));
        for (int i = 0; i < 10; ++i) phys.step(1.0f / 60);
        float from[3] = {64, 1.0f, 54}, at[3] = {0, 0.2f, 300};  // nearly flat, through the chest of a standing man
        phys.fire(from, at, 220, -1, 1);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        auto hits = phys.take_hits();
        assert(std::none_of(hits.begin(), hits.end(), [&](const Physics::Hit& h) { return h.character == ch; }));
        assert(phys.set_posture(ch, 0));
        for (int i = 0; i < 10; ++i) phys.step(1.0f / 60);
        phys.fire(from, at, 220, -1, 1);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        hits = phys.take_hits();
        // (the first shot, over the prone soldier, lands in the water 200 m on meanwhile)
        assert(std::count_if(hits.begin(), hits.end(), [&](const Physics::Hit& h) { return h.character == ch; }) == 1);
    }

    // Parachute: falls freely, then settles near sqrt(g / k) = 7.83 m/s for k = 24 / 100; landing speed reported once.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        int ch = phys.add_character(64, 300, 64);
        float p0[3], p1[3];
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        phys.open_parachute(ch, 0.24f);
        assert(phys.parachute_open(ch));
        for (int i = 0; i < 600; ++i) phys.step(1.0f / 60);
        phys.character_position(ch, p0);
        phys.step(1.0f / 30);
        phys.character_position(ch, p1);
        assert(std::fabs((p0[1] - p1[1]) * 30 - 7.7f) < 0.4f);  // 7.6 measured: the explicit drag step
        for (int i = 0; i < 60 * 40 && !phys.character_on_ground(ch); ++i) phys.step(1.0f / 60);
        phys.step(1.0f / 30);
        float land = phys.take_landing(ch);
        assert(phys.character_on_ground(ch) && !phys.parachute_open(ch) && land > 7 && land < 8.5f && phys.take_landing(ch) == 0);
    }

    // Soldier: lands on the ground, walks 5 m in 1 s, jumps, and swims with the head above water.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        int ch = phys.add_character(64, 2, 64);
        float p[3];
        for (int i = 0; i < 90; ++i) phys.step(1.0f / 60);
        phys.character_position(ch, p);
        assert(std::fabs(p[1]) < 0.05f && phys.character_on_ground(ch));
        phys.walk(ch, 0, 5, false);
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        phys.character_position(ch, p);
        assert(std::fabs(p[2] - 69) < 0.3f && std::fabs(p[0] - 64) < 0.05f);
        phys.walk(ch, 0, 0, true);
        for (int i = 0; i < 18; ++i) phys.step(1.0f / 60);
        phys.character_position(ch, p);
        assert(p[1] > 0.5f && !phys.character_on_ground(ch));
        // Sound counts: the 2 m drop at the start and the jump's touch-down are landings, the jump is one jump.
        unsigned jumps, landings;
        phys.character_steps(ch, jumps, landings);
        assert(jumps == 1 && landings == 1);
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        phys.character_steps(ch, jumps, landings);
        assert(phys.character_on_ground(ch) && jumps == 1 && landings == 2);
        {  // Ladder: a 5 m box 1 m ahead; walking into it climbs (2.5 m/s), stopping holds on, backing off climbs down
            Physics lad(hm, 128, -1);
            float lo[3] = {63.5f, 0, 66}, hi[3] = {64.5f, 5, 66.1f};
            lad.add_ladder(lo, hi);
            int cl = lad.add_character(64, 0.1f, 65.2f);
            for (int i = 0; i < 30; ++i) lad.step(1.0f / 60);
            lad.walk(cl, 0, 1, false);
            for (int i = 0; i < 60; ++i) lad.step(1.0f / 60);
            lad.character_position(cl, p);
            assert(lad.character_climbing(cl) && p[1] > 1.5f && p[1] < 3);
            float held = p[1];
            lad.walk(cl, 0, 0, false);
            for (int i = 0; i < 30; ++i) lad.step(1.0f / 60);
            lad.character_position(cl, p);
            assert(std::fabs(p[1] - held) < 0.05f && !lad.character_climbing(cl));
            lad.walk(cl, 0, -1, false);
            for (int i = 0; i < 90; ++i) lad.step(1.0f / 60);
            lad.character_position(cl, p);
            assert(p[1] < 0.1f && lad.ladders() == 1);
        }
        {  // Swimming: dropped into 5 m of water, the soldier floats with its feet about 1.4 m under the surface
            Physics wet(hm, 128, 5);
            int sw = wet.add_character(64, 6, 64);
            for (int i = 0; i < 300; ++i) wet.step(1.0f / 60);
            wet.character_position(sw, p);
            assert(wet.character_swimming(sw) && p[1] > 3.3f && p[1] < 3.9f);
            assert(!phys.character_swimming(ch));
        }
        // Hull parts: a 20 x 20 m deck 1 m high with a 10 m tower is a compound; a soldier lands on the deck, not on the
        // single convex hull's slope up to the tower top.
        VehicleDef ship;
        ship.mass = 100000;
        auto box = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
            for (int i = 0; i < 8; ++i) ship.hull.insert(ship.hull.end(), {i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0});
            ship.hull_split.push_back(ship.hull.size());
        };
        box(-10, 0, -10, 10, 1, 10), box(5, 1, -1, 7, 10, 1);
        phys.add_vehicle(ship, translate(30, 0.1f, 30));
        int on_deck = phys.add_character(25, 3, 30);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        phys.character_position(on_deck, p);
        assert(std::fabs(p[1] - 1.1f) < 0.15f);
        // Shots hit a soldier's body at the right height, not the one firing, and pass a dead one.
        int target = phys.add_character(80, 0.1f, 80);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        phys.take_hits();
        float from[3] = {80, 1.2f, 60}, at[3] = {0, 0, 400}, own[3] = {80, 1.2f, 80.5f};
        phys.fire(from, at, 220, -1, 2);
        phys.fire(own, at, 220, -1, 2, -1, target);  // its own shot, from inside its capsule
        for (int i = 0; i < 20; ++i) phys.step(1.0f / 60);
        auto hits = phys.take_hits();
        int on_target = 0;
        for (auto& h : hits)
            if (h.character == target) ++on_target, assert(std::fabs(h.height - 1.2f) < 0.3f && h.vehicle < 0);
        assert(on_target == 1);
        float far_eye[3] = {80, 1.5f, 40}, chest[3] = {80, 1.2f, 80};
        assert(phys.line_of_sight(far_eye, chest, -1, target, -1));
        int wall = phys.add_character(80, 0.1f, 60);  // another soldier between them blocks the view
        for (int i = 0; i < 10; ++i) phys.step(1.0f / 60);
        assert(!phys.line_of_sight(far_eye, chest, -1, target, -1) && phys.line_of_sight(far_eye, chest, wall, target, -1));
        phys.kill_character(wall);
        phys.kill_character(target);
        phys.fire(from, at, 220, -1, 2);
        for (int i = 0; i < 20; ++i) phys.step(1.0f / 60);
        for (auto& h : phys.take_hits()) assert(h.character < 0);
        Physics sea(hm, 128, 10);  // ground 10 m under the surface
        int sw = sea.add_character(64, 12, 64);
        for (int i = 0; i < 300; ++i) sea.step(1.0f / 60);
        sea.character_position(sw, p);
        assert(std::fabs(p[1] - 8.6f) < 0.3f);
    }

    // Crashes: a wheel-less box dropped 20 m hits the terrain head-on at ~24.3 m/s (sqrt(2 g h)); one dropped into water reports a
    // splash once; resting on the ground reports nothing more.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        VehicleDef box;
        box.mass = 1000;
        for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : 0.0f, i & 4 ? 1.5f : -1.5f});
        int v = phys.add_vehicle(box, translate(64, 20, 64));
        for (int i = 0; i < 150; ++i) phys.step(1.0f / 60);
        auto crashes = phys.take_crashes();
        assert(!crashes.empty() && crashes[0].vehicle == v && !crashes[0].water && crashes[0].material == -1);
        assert(std::fabs(crashes[0].speed - 24.3f) < 0.7f && crashes[0].cos > 0.98f);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        assert(phys.take_crashes().empty());
        phys.reset_vehicle(v, translate(70, 30, 64));  // back on its spawner, at rest
        assert(phys.transform(v).m[12] == 70 && phys.transform(v).m[13] == 30 && phys.speed(v) == 0);
        Physics sea(hm, 128, 30);
        int w = sea.add_vehicle(box, translate(64, 40, 64));
        for (int i = 0; i < 120; ++i) sea.step(1.0f / 60);
        auto splash = sea.take_crashes();
        assert(splash.size() == 1 && splash[0].vehicle == w && splash[0].water && splash[0].cos > 0.98f && splash[0].speed > 10);
    }

    // Projectiles: hit the armour face they meet (front 52, rear 50), the ground, never the vehicle that fired.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        VehicleDef box;
        box.mass = 1000, box.material = 45;
        for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 1.0f : -1.0f, i & 2 ? 2.0f : 0.0f, i & 4 ? 1.5f : -1.5f});
        for (float z : {1.4f, -1.4f}) {  // a quad across each end, just inside the hull
            box.armor.insert(box.armor.end(), {-1, 0, z, 1, 0, z, 1, 2, z, -1, 0, z, 1, 2, z, -1, 2, z});
            box.armor_material.insert(box.armor_material.end(), 2, z > 0 ? 52 : 50);
        }
        int v = phys.add_vehicle(box, translate(64, 0.1f, 64));
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        float front[3] = {64, 1, 84}, back[3] = {64, 1, 44}, south[3] = {0, 0, -100}, north[3] = {0, 0, 100}, down[3] = {0, -100, 0};
        phys.fire(front, south, 236, 206, 5);
        phys.fire(back, north, 236, 206, 5);
        float above[3] = {80, 5, 80};
        phys.fire(above, down, 220, -1, 5);
        float inside[3] = {64, 1, 64}, up[3] = {0, 50, -20};
        phys.fire(inside, up, 236, -1, 5, v);  // fired from the vehicle itself: passes out of it, still rising after 1 s
        for (int i = 0; i < 60; ++i) phys.step(1.0f / 60);
        auto hits = phys.take_hits();
        assert(hits.size() == 3 && phys.take_hits().empty());
        int seen = 0;
        for (auto& h : hits) {
            if (h.vehicle == v && h.armor == 52 && h.pos[2] > 65) seen |= 1;
            if (h.vehicle == v && h.armor == 50 && h.pos[2] < 63) seen |= 2;
            if (h.vehicle == -1 && h.material == 220 && std::fabs(h.pos[1]) < 0.2f) seen |= 4;
        }
        assert(seen == 7);
        std::vector<float> live;
        phys.projectiles(live);
        assert(live.size() == 6);  // the shot from inside is still flying
        float high[3] = {20, 40, 20}, still[3] = {0, 0, 0};
        phys.fire(high, still, 70, 205, 0.5f, -1, -1, 2, 15);  // a grenade: its fuse runs out in the air
        phys.fire(high, still, 220, -1, 0.5f);                  // a bullet without radius: just gone
        for (int i = 0; i < 40; ++i) phys.step(1.0f / 60);
        hits = phys.take_hits();
        assert(hits.size() == 1 && hits[0].radius == 15 && hits[0].material2 == 205 && hits[0].tag == 2 && hits[0].pos[1] > 35);
        float toss[3] = {30, 3, 30}, fwd[3] = {4, 2, 0};
        int g = phys.fire(toss, fwd, 70, 205, 300, -1, -1, 2, 15, true);  // bounces, comes to rest, waits
        for (int i = 0; i < 300; ++i) phys.step(1.0f / 60);
        float rest[3];
        assert(phys.take_hits().empty() && phys.shot_position(g, rest) && rest[1] < 0.3f && rest[1] > -0.1f && rest[0] > 31);
        phys.explode(g);
        phys.step(1.0f / 30);
        hits = phys.take_hits();
        assert(hits.size() == 1 && hits[0].radius == 15 && !phys.shot_position(g, rest));
    }

    // Navigation: level-0 map tiles (free, blocked, bits), coarse grid, A* around a wall with string pulling.
    {
        std::vector<uint8_t> d(32, 0);
        uint32_t hdr[8] = {1, 1, 5, 0, 0, 2, 0, 0xFFFFFFFFu};
        std::memcpy(d.data(), hdr, 32);
        auto put = [&](uint32_t w) { d.insert(d.end(), reinterpret_cast<uint8_t*>(&w), reinterpret_cast<uint8_t*>(&w) + 4); };
        put(0), put(1), put(0xFFFFFFFFu);  // tiles: free, blocked, bits
        for (int r = 0; r < 32; ++r) put(r == 5 ? 1u : 0u);  // row 5, cell 0
        put(0);
        NavGrid g = nav_parse(d, 128);
        assert(g.n == 64 && g.cell == 2 && !g.at(0, 0) && g.at(32, 0) && g.at(0, 37) && !g.at(1, 37) && g.at(-1, 0));
        assert(throws([&] { auto e = d; e.push_back(0); nav_parse(e, 128); }));
        assert(throws([&] { auto e = d; e[36] = 7; nav_parse(e, 128); }));
        NavGrid c = nav_coarse(g, 2);
        assert(c.n == 32 && c.cell == 4 && c.at(16, 0) && !c.at(0, 0));
        NavGrid wall;  // a one-cell wall survives at half resolution, one blocked cell of four does not
        wall.n = 4, wall.blocked = {0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        NavGrid wc = nav_coarse(wall, 2);
        assert(wc.at(0, 0) && !wc.at(1, 0) && !wc.at(0, 1) && !wc.at(1, 1));
        assert(!nav_coarse(wall, 2, false).at(0, 0));  // the majority rule opens it
        NavGrid split;  // a wall right across: two areas, no path between them, one within each
        split.n = 8, split.blocked.assign(64, 0);
        for (int z = 0; z < 8; ++z) split.blocked[static_cast<size_t>(z) * 8 + 4] = 1;
        NavGrid sc = nav_coarse(split, 1);
        assert(sc.area[0] == sc.area[59] && sc.area[0] != sc.area[7] && sc.area[4] == 0);
        assert(!nav_path(sc, 0.5f, 0.5f, 2.5f, 7.5f).empty());
        // across the wall: it starts at the nearest cell on the goal's side (a doorway the coarse map closed)
        const std::vector<float> over = nav_path(sc, 0.5f, 0.5f, 7.5f, 7.5f);
        assert(!over.empty() && over[over.size() - 2] == 7.5f && over[0] > 4);
        // A wall across x = 20 from z = 0 to z = 50 on an open 64 x 64 grid: the way round passes its end.
        NavGrid open;
        open.n = 64, open.cell = 1, open.blocked.assign(64 * 64, 0);
        for (int z = 0; z <= 50; ++z) open.blocked[static_cast<size_t>(z) * 64 + 20] = 1;
        std::vector<float> p = nav_path(open, 10.5f, 10.5f, 30.5f, 10.5f);
        assert(p.size() >= 4 && p.size() <= 8);  // two or three straight legs
        bool round = false;
        for (size_t i = 0; i + 1 < p.size(); i += 2) round |= p[i + 1] > 50;
        assert(round && std::fabs(p[p.size() - 2] - 30.5f) < 0.01f && std::fabs(p.back() - 10.5f) < 0.01f);
        for (int z = 0; z < 64; ++z) open.blocked[static_cast<size_t>(z) * 64 + 20] = 1;  // wall closed: no path
        assert(nav_path(open, 10.5f, 10.5f, 30.5f, 10.5f).empty());
    }

    // CON: a bare run keeps the caller's arguments (control points are guarded by "if v_arg1 == host" twice).
    {
        Vfs vfs;
        std::string cp = "if v_arg1 == host\nObject.create CP\nendIf\n", mode = "run cp\nrun cp client\n";
        vfs.add("cp.con", std::vector<uint8_t>(cp.begin(), cp.end()));
        vfs.add("mode.con", std::vector<uint8_t>(mode.begin(), mode.end()));
        Con con(vfs);
        con.run("mode.con", {"host"});
        assert(con.instances.size() == 1 && con.instances[0].name == "CP");
        std::string jeep = "ObjectTemplate.create Bundle Jeep\n";
        vfs.add("objects/jeep/objects.con", std::vector<uint8_t>(jeep.begin(), jeep.end()));
        con.run("objects/jeep/objects.con");
        assert(con.templates["objecttemplate"]["jeep"].dir == "objects/jeep");  // relative paths (sound scripts) start here
    }

    // Weapons: a bomb rack (setInputFire c_PIAltFire, velocity 0) is a weapon of its own; a velocity-0 gun is none.
    // dieAfterColl 0 bounces only without a collision effect: grenades rest until their fuse, bombs burst on contact.
    {
        Vfs vfs;
        std::string w = "ObjectTemplate.create Projectile Bomb\nObjectTemplate.material 230\nObjectTemplate.dieAfterColl 0\n"
                        "ObjectTemplate.hasCollisionEffect 1\n"
                        "ObjectTemplate.create Projectile Nade\nObjectTemplate.dieAfterColl 0\nObjectTemplate.hasCollisionEffect 0\n"
                        "ObjectTemplate.create FireArms Thrower\nObjectTemplate.projectileTemplate Nade\nObjectTemplate.velocity 10\n"
                        "ObjectTemplate.create FireArms Rack\nObjectTemplate.projectileTemplate Bomb\nObjectTemplate.velocity 0\n"
                        "ObjectTemplate.setInputFire c_PIAltFire\nObjectTemplate.magSize 2\n"
                        "ObjectTemplate.create FireArms Dud\nObjectTemplate.projectileTemplate Bomb\nObjectTemplate.velocity 0\n";
        vfs.add("w.con", std::vector<uint8_t>(w.begin(), w.end()));
        Con con(vfs);
        con.run("w.con");
        WeaponDef rack = weapon_def(con, "Rack");
        assert(rack.name == "rack" && rack.alt && rack.velocity == 0 && rack.mag_size == 2 && rack.material == 230 && !rack.bounce);
        assert(weapon_def(con, "Thrower").bounce);
        assert(weapon_def(con, "Dud").name.empty());
        // A blast's push is the projectile's (forceOnExplosion, yModOnExplosion; 150 and 1 unset); the two
        // no-ammunition rules are the weapon's.
        assert(rack.blast_force == 150 && rack.blast_ymod == 1 && !rack.change_empty && !rack.no_select_empty);
    }
    {
        Vfs vfs;
        std::string w = "ObjectTemplate.create Projectile Blade\nObjectTemplate.ForceOnExplosion 10\nObjectTemplate.YModOnExplosion 2.0\n"
                        "ObjectTemplate.create FireArms Knife\nObjectTemplate.projectileTemplate Blade\nObjectTemplate.velocity 30\n"
                        "ObjectTemplate.cantSelectWhenNoAmmo 1\nObjectTemplate.changeWeaponWhenNoAmmo 1\n";
        vfs.add("w.con", std::vector<uint8_t>(w.begin(), w.end()));
        Con con(vfs);
        con.run("w.con");
        const WeaponDef k = weapon_def(con, "Knife");
        assert(k.change_empty && k.no_select_empty && k.blast_force == 10 && k.blast_ymod == 2);
    }

    // A blast's push on a vehicle: a change of velocity; off its middle it turns the vehicle too.
    // A fall counts from the highest point since the last footing; a fall into deep water is a landing on water.
    // Material 99: the soldier that touches such a face is reported, one standing 5 cm above it is not.
    {
        Heightmap hm;
        hm.n = 32, hm.y_scale = 1, hm.h.assign(32 * 32, 0);
        Physics phys(hm, 128, -1);
        VehicleDef box;
        box.mass = 1000;
        for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : 0.0f, i & 4 ? 1.5f : -1.5f});
        const int v = phys.add_vehicle(box, translate(40, 0.05f, 40));
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        float vel[3], spin[3];
        const Mat4 at_rest = phys.transform(v);
        const float mid[3] = {at_rest.m[12], at_rest.m[13] + 0.5f, at_rest.m[14]}, up[3] = {0, 4, 0};
        phys.push(v, mid, up);
        phys.velocity(v, vel), phys.spin(v, spin);
        assert(std::fabs(vel[1] - 4) < 0.05f && std::fabs(spin[0]) + std::fabs(spin[1]) + std::fabs(spin[2]) < 0.05f);
        for (int i = 0; i < 180; ++i) phys.step(1.0f / 60);
        const Mat4 again = phys.transform(v);
        const float nose[3] = {again.m[12], again.m[13] + 0.5f, again.m[14] + 1.4f}, side[3] = {3, 0, 0};
        phys.push(v, nose, side);
        phys.velocity(v, vel), phys.spin(v, spin);
        assert(std::fabs(vel[0] - 3) < 0.05f && std::fabs(spin[1]) > 0.3f);

        const int thrown = phys.add_character(90, 0.1f, 90);
        for (int i = 0; i < 30; ++i) phys.step(1.0f / 60);
        phys.take_landing(thrown);
        phys.character_push(thrown, 0, 15, 0);
        float top = 0, p[3];
        for (int i = 0; i < 240; ++i) phys.step(1.0f / 60), phys.character_position(thrown, p), top = std::max(top, p[1]);
        float speed, cos, drop;
        bool water = true;
        phys.landing_info(thrown, speed, cos, drop, &water);
        std::printf("thrown up at 15 m/s: top %.1f m, lands at %.1f m/s, counted drop %.1f m\n", top, speed, drop), std::fflush(stdout);
        assert(top > 5 && phys.take_landing(thrown) > 8 && std::fabs(drop - top) < 0.5f && !water);

        Physics sea(hm, 128, 10);  // 10 m of water
        const int diver = sea.add_character(64, 40, 64);
        for (int i = 0; i < 300; ++i) sea.step(1.0f / 60);
        sea.landing_info(diver, speed, cos, drop, &water);
        std::printf("into water from 30 m: %.1f m/s, cos %.2f, drop %.1f m, on water %d\n", speed, cos, drop, water), std::fflush(stdout);
        assert(water && sea.take_landing(diver) > 15 && cos > 0.95f && sea.character_swimming(diver));  // never stood: no height to count

        // Two floors 6 m apart, each a 4 x 4 m square 1 m up: one of material 99, one of material 100 lying 5 cm
        // above a square of material 99.
        auto square = [](CollisionMesh& m, float y, uint16_t material) {
            const uint16_t at = static_cast<uint16_t>(m.vertices.size() / 3);
            m.vertices.insert(m.vertices.end(), {-2, y, -2, 2, y, -2, 2, y, 2, -2, y, 2});
            // wound as the game's files wind a face that looks up: clockwise seen from above
            m.faces.insert(m.faces.end(), {at, static_cast<uint16_t>(at + 1), static_cast<uint16_t>(at + 2), at, static_cast<uint16_t>(at + 2), static_cast<uint16_t>(at + 3)});
            m.material.insert(m.material.end(), 2, material);
        };
        CollisionMesh deadly, covered;
        square(deadly, 1.0f, 99);
        square(covered, 1.0f, 99), square(covered, 1.05f, 100);
        phys.add_static("deadly", deadly, translate(20, 0, 100));
        phys.add_static("covered", covered, translate(26, 0, 100));
        const int doomed = phys.add_character(20, 1.6f, 100), safe = phys.add_character(26, 1.6f, 100);
        for (int i = 0; i < 120; ++i) phys.step(1.0f / 60);
        float a[3], b[3];
        phys.character_position(doomed, a), phys.character_position(safe, b);
        const std::vector<int> touched = phys.take_deadly_touches();
        {  // A wall wound as the files wind one that looks towards -z: a vehicle meets it from that side (outside) and
           // not from behind, as Jolt's bodies meet a triangle from one side only.
            CollisionMesh wall;
            wall.vertices = {-4, 0, 0, 4, 0, 0, 4, 4, 0, -4, 4, 0};
            wall.faces = {0, 1, 2, 0, 2, 3};
            wall.material = {100, 100};
            phys.add_static("wall", wall, translate(60, 0, 100));
            VehicleDef box;
            box.mass = 1000, box.drag = 1.5f;
            for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 0.7f : -0.7f, i & 2 ? 0.8f : -0.3f, i & 4 ? 1.4f : -1.4f});
            const int outside = phys.add_vehicle(box, translate(58, 0.5f, 90)), inside = phys.add_vehicle(box, translate(62, 0.5f, 110));
            phys.take_crashes();
            bool met = false;
            for (int i = 0; i < 180; ++i) {
                phys.set_velocity(outside, 0, 0, 6), phys.set_velocity(inside, 0, 0, -6);
                phys.step(1.0f / 60);
                for (auto& c : phys.take_crashes()) met = met || (c.vehicle == outside && c.material == 100);
            }
            const Mat4 o = phys.transform(outside), in = phys.transform(inside);
            std::printf("wall at z 100: the vehicle from outside stands at %.1f (met it: %d), the one from behind at %.1f\n", static_cast<double>(o.m[14]), met, static_cast<double>(in.m[14]));
            std::fflush(stdout);
            assert(met && o.m[14] < 99 && in.m[14] < 96);
        }
        {  // A wall with a face of material 99 5 cm behind its outer side (as italianhouse08's): ramming it at 16 m/s
           // or walking into it does not count as touching that face, which lies behind the wall's own.
            CollisionMesh wall;
            wall.vertices = {-4, 0, 0, 4, 0, 0, 4, 4, 0, -4, 4, 0, -4, 0, 0.05f, 4, 0, 0.05f, 4, 4, 0.05f, -4, 4, 0.05f};
            wall.faces = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
            wall.material = {100, 100, 99, 99};
            phys.add_static("sandwich", wall, translate(80, 0, 100));
            VehicleDef box;
            box.mass = 1000, box.drag = 1.5f;
            for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 0.7f : -0.7f, i & 2 ? 0.8f : -0.3f, i & 4 ? 1.4f : -1.4f});
            const int ram = phys.add_vehicle(box, translate(79, 0.5f, 86));
            const int walker = phys.add_character(82, 0.1f, 97);
            for (int i = 0; i < 20; ++i) phys.step(1.0f / 60);
            phys.take_crashes(), phys.take_deadly_touches();
            int behind = 0, open = 0;
            size_t soldier = 0;
            for (int i = 0; i < 150; ++i) {
                if (i < 45) phys.set_velocity(ram, 0, 0, 16);  // then on its own: 16 m/s into the wall
                phys.walk(walker, 0, 4, false);
                phys.step(1.0f / 60);
                for (auto& c : phys.take_crashes())
                    if (c.vehicle == ram && c.material == 99) ++(phys.shielded(c.face, c.normal) ? behind : open);
                for (const int who : phys.take_deadly_touches()) soldier += who == walker;  // (the one on the floor of material 99 still stands there)
            }
            float at[3];
            phys.character_position(walker, at);
            std::printf("wall with material 99 behind it: the vehicle stands at %.1f, touches of the face behind the wall %d, open %d; the soldier at %.2f, counted %zu, set aside %d\n",
                        static_cast<double>(phys.transform(ram).m[14]), behind, open, static_cast<double>(at[2]), soldier, phys.shielded_touches());
            std::fflush(stdout);
            assert(open == 0 && soldier == 0 && phys.transform(ram).m[14] < 99 && at[2] > 99 && at[2] < 100);
        }
        {  // A hull lying on a face of material 99 is reported once it has lain there half a second, not at the bump.
            phys.add_static("deadly floor", deadly, translate(40, 0, 110));
            VehicleDef box;
            box.mass = 1000, box.drag = 1.5f;
            for (int i = 0; i < 8; ++i) box.hull.insert(box.hull.end(), {i & 1 ? 0.7f : -0.7f, i & 2 ? 0.8f : -0.3f, i & 4 ? 1.4f : -1.4f});
            const int lying = phys.add_vehicle(box, translate(40, 1.6f, 110));
            phys.take_crashes();
            int first = -1;
            for (int i = 0; i < 120 && first < 0; ++i) {
                phys.step(1.0f / 60);
                for (auto& c : phys.take_crashes())
                    if (c.vehicle == lying && c.material == 99) first = i;
            }
            std::printf("a hull on a face of material 99: reported after %.2f s (it lies at %.2f m)\n", static_cast<double>(first + 1) / 60, static_cast<double>(phys.transform(lying).m[13]));
            std::fflush(stdout);
            assert(first >= 30 && first < 90);
        }
        {  // Where to stand: not on the face of material 99 (nothing else there but the terrain under it), on the other floor yes
            float on = -1, under = -1;
            const float low = -5;  // well under both
            const int sealed = phys.footing(20, 100, 2.0f, low, on), open = phys.footing(26, 100, 2.0f, low, under), bare = phys.footing(40, 100, 30.0f, low, on);
            std::printf("footing: over the face of material 99 %d, over the covered one %d at %.2f m, on bare terrain %d\n", sealed, open, static_cast<double>(under), bare);
            std::fflush(stdout);
            assert(sealed == -1 && open == 1 && std::fabs(under - 1.05f) < 0.01f && bare == 1);
        }
        std::printf("material 99: stands at %.2f m (the other at %.2f m), %zu reported\n", a[1], b[1], touched.size()), std::fflush(stdout);
        assert(std::fabs(a[1] - 1.0f) < 0.1f && std::fabs(b[1] - 1.05f) < 0.1f);
        assert(std::find(touched.begin(), touched.end(), doomed) != touched.end() && std::find(touched.begin(), touched.end(), safe) == touched.end());
    }

    // Strategic AI: areas (corner and centre), side, a control point linked by the ControlPoint type, a strategy
    // chosen by its prerequisite, attackers sent to the area next to their own, defenders to their own.
    {
        Vfs vfs;
        std::string w = "aiStrategicArea.create Home 0/0 50/50 10\naiStrategicArea.create Mid 100/0 150/50 20\n"
                        "aiStrategicArea.create Far 300/0 350/50 30\n"
                        "aiStrategicArea.setActive Home\nAIStrategicArea.addNeighbour Mid\naiStrategicArea.addObjectTypeFlag Base\naiStrategicArea.setSide 1\n"
                        "aiStrategicArea.setActive Mid\nAIStrategicArea.addNeighbour Home\nAIStrategicArea.addNeighbour Far\n"
                        "aiStrategicArea.addObjectTypeFlag ControlPoint\nAIStrategicArea.setOrderPosition Infantry 160/60\n"
                        "aiStrategicArea.setActive Far\nAIStrategicArea.addNeighbour Mid\naiStrategicArea.setSide 2\n"
                        "aiStrategy.createConstantCondition never Crisp EqualGreater Friendly ControlPoint 5\naiStrategy.setConditionStrength Required\n"
                        "aiStrategy.createConstantCondition oneBase Crisp Equal Friendly Base 1\naiStrategy.setConditionStrength Required\n"
                        "aiStrategy.createPrerequisite noPre\naiStrategy.addCondition never 5\n"
                        "aiStrategy.createPrerequisite goPre\naiStrategy.addCondition oneBase 5\n"
                        "aiStrategy.createStrategy hold\naiStrategy.setPrerequisite noPre\n"
                        "aiStrategy.createStrategy go\naiStrategy.Aggression 0.5\naiStrategy.NumberOfAttacks 1\naiStrategy.NumberOfDefences 1\n"
                        "aiStrategy.setPrerequisite goPre\naiStrategy.setStrategicObjectsModifier Base 2.0 Owned\n"
                        "ai.addSAIStrategy 1 hold\nai.addSAIStrategy 1 go\n";
        vfs.add("w.con", std::vector<uint8_t>(w.begin(), w.end()));
        Con con(vfs);
        con.run("w.con");
        Sai sai;
        assert(sai.load(con) && sai.areas.size() == 3 && sai.side[1].list.size() == 2);
        const Sai::Area& mid = sai.areas[1];
        assert(mid.centre[0] == 150 && mid.half[0] == 50 && mid.inside(105, 5) && !mid.inside(95, 5) && mid.neighbours.size() == 2);
        assert(sai.areas[0].status[1] == Sai::Owned && sai.areas[0].status[2] == Sai::Hostile && mid.status[1] == Sai::Neutral);
        float p[2];
        sai.order_position(1, "infantry", p);
        assert(p[0] == 160 && p[1] == 60);
        sai.order_position(0, "infantry", p);
        assert(p[0] == 50 && p[1] == 50);  // no order position: the centre
        std::mt19937 rng(1);
        float tickets[3] = {0, 100, 100};
        std::vector<Sai::Unit> units = {{0, 1, 40, 40}, {1, 1, 45, 40}, {2, 1, 30, 30}, {3, 2, 320, 20}};
        std::vector<Sai::ControlPoint> cps = {{150, 50, 0}};  // neutral, inside Mid
        sai.update(0, units, cps, tickets, rng);
        assert(sai.strategy(1) == "go" && sai.strategy(2).empty());  // "hold" scores 0
        assert(sai.areas[1].cp == 0 && sai.side[1].attack_areas == std::vector<int>{1} && sai.side[1].defence_areas == std::vector<int>{0});
        int att = 0, def = 0;
        for (int id = 0; id < 3; ++id) (sai.order(id) == 1 ? att : def) += 1, assert(sai.order(id) >= 0);
        assert(att == 2 && def == 1 && sai.order(3) == -1);  // attackers while their share <= 0.5: two of three
        cps[0].team = 1;  // taken: Mid is team 1's, Far is next to attack
        sai.update(1, units, cps, tickets, rng);  // under the 2 s period: nothing yet
        assert(sai.areas[1].status[1] == Sai::Neutral);
        sai.update(2, units, cps, tickets, rng);
        assert(sai.areas[1].status[1] == Sai::Owned && sai.areas[1].status[2] == Sai::Hostile && sai.side[1].attack_areas == std::vector<int>{2});
    }

    // Controls: ControlMap scripts bind keys to axes and triggers per map; Settings/Controls.con runs the profile's
    // files, taken from Profiles/Default when the named profile lacks one.
    {
        Controls c;
        std::map<std::string, bool> keys;
        Controls::Down down = [&](const std::string& k) { return keys[k]; };
        keys["w"] = true;
        assert(c.axis("defaultplayerinputcontrolmap", "c_pithrottle", down) == 1 && !c.held("airplayerinputcontrolmap", "c_pifire", down));
        // The mouse: 5 x sensitivity + 0.1; in the air it pitches (y inverted) and rolls, the further of two bindings wins.
        const float motion[2] = {0.4f, 0.3f};
        assert(c.axis("airplayerinputcontrolmap", "c_piroll", down, motion) == 0.4f && c.axis("airplayerinputcontrolmap", "c_pipitch", down, motion) == -0.3f);
        assert(c.axis("airplayerinputcontrolmap", "c_pipitch", down) == 0 && c.axis("defaultplayerinputcontrolmap", "c_pimouselooky", down, motion) == 0.3f);
        assert(std::fabs(c.scale("airplayerinputcontrolmap") - 3.85f) < 1e-5f && std::fabs(c.scale("defaultplayerinputcontrolmap") - 1.35f) < 1e-5f);
        keys["arrowup"] = true;
        assert(c.axis("airplayerinputcontrolmap", "c_pipitch", down, motion) == 1);
        keys["arrowup"] = false;
        Controls inv;
        inv.parse("ControlMap.create defaultPlayerInputControlMap\ngame.setInfMouseInvert 1\ngame.setInfMouseSensitivity nan\ngame.setInfMouseSensitivity 0.5\n");
        assert(inv.axis("defaultplayerinputcontrolmap", "c_pimouselooky", down, motion) == -0.3f && inv.axis("defaultplayerinputcontrolmap", "c_pimouselookx", down, motion) == 0.4f);
        assert(std::fabs(inv.scale("defaultplayerinputcontrolmap") - 2.6f) < 1e-5f && !inv.held("defaultplayerinputcontrolmap", "c_pimouselookx", down));
        namespace fs = std::filesystem;
        fs::path root = fs::temp_directory_path() / "obf_controls_test", st = root / "Mods" / "m" / "Settings";
        fs::remove_all(root);
        fs::create_directories(st / "Profiles" / "Default" / "Controls");
        std::ofstream(st / "Controls.con") << "run Profiles/Custom/Controls/Infantry.con\n";
        std::ofstream(st / "Profiles" / "Default" / "Controls" / "Infantry.con")
            << "ControlMap.create defaultPlayerInputControlMap\n"
               "ControlMap.addKeysToAxisMapping c_PIThrottle IDFKeyboard IDKey_ArrowUp IDKey_ArrowDown\n"
               "ControlMap.addButtonToTriggerMapping c_PIFire IDFMouse IDButton_1 c_CMPushAndHold\n"
               "ControlMap.addKeyToTriggerMapping c_PIFire IDFKeyboard IDKey_Numpad0 c_CMPushAndHold 1\n";
        assert(c.load(root.string(), "m") && !c.load(root.string(), "none"));
        assert(c.axis("defaultplayerinputcontrolmap", "c_pithrottle", down) == 0);
        keys["arrowdown"] = true;
        assert(c.axis("defaultplayerinputcontrolmap", "c_pithrottle", down) == -1);
        keys["numpad0"] = true;
        assert(c.held("defaultplayerinputcontrolmap", "c_pifire", down) && c.maps.size() == 1);
        fs::remove_all(root);
    }

    // Deviation (HandFireArms::updateDeviation), BAR values: shots build to setFireDev's max and decay per tick;
    // moving grows to setSpeedDev's max x the pose's setDevMod; the air adds setMiscDev at once; setMinDev always.
    {
        Vfs vfs;
        std::string w = "ObjectTemplate.create Projectile B\nObjectTemplate.create HandFireArms Gun\nObjectTemplate.projectileTemplate B\n"
                        "ObjectTemplate.velocity 1000\nObjectTemplate.setFireDev 3.5 0.25 0.03\nObjectTemplate.setDevMod 1.0 0.85 0.5\n"
                        "ObjectTemplate.setMinDev 0.75\nObjectTemplate.setSpeedDev 2.25 0.2 0.2 0.1\nObjectTemplate.setMiscDev 2.5 2.5 0.1\n";
        vfs.add("w.con", std::vector<uint8_t>(w.begin(), w.end()));
        Con con(vfs);
        con.run("w.con");
        WeaponDef g = weapon_def(con, "Gun");
        assert(g.fire_dev[0] == 3.5f && g.dev_mod[1] == 0.85f && g.min_dev == 0.75f && g.speed_dev[3] == 0.1f && g.misc_dev[1] == 2.5f);
        auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        Deviation d;
        assert(near(d.update(g, 0, false, false, false, 1), 0.75f));
        for (int i = 0; i < 20; ++i) d.shot(g);
        assert(near(d.fire, 3.5f));
        for (int i = 0; i < 10; ++i) d.update(g, 0, false, false, false, 1);
        assert(near(d.total, 3.2f + 0.75f));
        d.update(g, 1, true, false, false, 1);  // crouched: + 0.2 x 0.85^2 - 0.1 / 0.85
        assert(near(d.speed, 0.2f * 0.85f * 0.85f - 0.1f / 0.85f));
        for (int i = 0; i < 300; ++i) d.update(g, 1, true, true, false, 1);
        assert(near(d.speed, 2.25f * 0.85f));
        d.update(g, 0, false, false, true, 1);
        assert(near(d.misc, 2.4f));
        g = WeaponDef{};  // a vehicle's FireArms (Coaxial_browning): shots and the base only
        g.fire_dev[0] = 1.9f, g.fire_dev[1] = 0.26f, g.fire_dev[2] = 0.05f, g.min_dev = 0.75f;
        Deviation v;
        for (int i = 0; i < 4; ++i) v.shot(g);
        assert(near(v.update(g, 0, false, false, false, 2), 0.75f + 4 * 0.26f - 0.1f));
    }

    // Bots join the team under its share; the coin decides a tie.
    assert(team_to_add(0, 0, 1, 1, true) == 1 && team_to_add(1, 0, 1, 1, false) == 2 && team_to_add(3, 4, 1, 1, false) == 1);
    assert(team_to_add(4, 4, 1, 1, false) == 1 && team_to_add(4, 4, 1, 1, true) == 2 && team_to_add(4, 3, 2, 1, false) == 1 && team_to_add(5, 2, 2, 1, false) == 2);

    // Conquest: neutralise then capture when alone; contested freezes; bases stay; flags worth 100 areaValue bleed the
    // enemy, a whole ticket at a time.
    {
        Conquest q;
        ConquestFlag base, mid;
        base.team = 1, base.locked = true, mid.team = 1, mid.to_lose = 5, mid.to_get = 10, mid.name = "Mid";
        q.flags = {base, mid};
        q.tickets = {0, 10, 10};
        std::vector<std::array<int, 3>> attack = {{0, 0, 3}, {0, 0, 1}}, both = {{0, 0, 0}, {0, 1, 1}};
        std::vector<std::string> ev;
        for (int i = 0; i < 51; ++i) ev = q.update(0.1f, attack);  // 5 s
        assert(q.flags[1].team == 0 && q.flags[0].team == 1 && q.tickets[1] == 10);
        for (int i = 0; i < 95; ++i) q.update(0.1f, attack);
        assert(q.flags[1].team == 0);
        for (int i = 0; i < 20; ++i) q.update(0.1f, both);  // contested: frozen
        assert(q.flags[1].progress > 0.9f);
        for (int i = 0; i < 6; ++i) q.update(0.1f, attack);
        assert(q.flags[1].team == 2 && q.owned(2) == 1 && q.owned(1) == 1);
        std::vector<std::array<int, 3>> retake = {{0, 0, 0}, {0, 2, 0}}, none = {{0, 0, 0}, {0, 0, 0}};
        for (int i = 0; i < 30; ++i) q.update(0.1f, retake);  // team 1 3 s of 5 on it, then leaves: starts over
        q.update(0.1f, none);
        assert(q.flags[1].team == 2 && q.flags[1].progress == 0);
        q.bleed = {0, 60, 60};  // team 2 holds Mid, worth 100: team 1 loses a ticket a second
        q.flags[1].area_value = 100, q.flags[0].area_value = 50;  // team 1's base alone, 50: no bleed of team 2
        for (int i = 0; i < 51; ++i) q.update(0.1f, both);  // 5.1 s
        assert(q.tickets[1] == 5 && q.tickets[2] == 10 && !q.winner);
        q.flags[1].area_value = 99;  // under 100: none, and the countdown starts over
        for (int i = 0; i < 50; ++i) q.update(0.1f, both);
        assert(q.tickets[1] == 5);
        for (int i = 0; i < 5; ++i) q.death(1);
        ev = q.update(0.1f, both);
        assert(q.winner == 2 && !ev.empty() && ev.back() == "team 2 wins");
    }

    // TDM: no tickets lost (deaths or fewer flags); kill +3 to the killer's team, death -1; first at the score limit wins.
    {
        Conquest q;
        ConquestFlag f;
        f.team = 1;
        q.flags = {f}, q.tickets = {0, 10, 10}, q.bleed = {0, 60, 60}, q.mode = 3, q.score_limit = 5;
        std::vector<std::array<int, 3>> none = {{0, 0, 0}};
        q.death(1, 2), q.death(2, 0);
        for (int i = 0; i < 50; ++i) q.update(0.1f, none);
        assert(q.tickets[1] == 10 && q.tickets[2] == 10 && q.score[1] == -1 && q.score[2] == 2 && !q.winner);
        q.death(1, 2);
        std::vector<std::string> ev = q.update(0.1f, none);
        assert(q.score[2] == 5 && q.winner == 2 && ev.back() == "team 2 wins");
    }

    // Team kill: the victim's team loses a ticket and 1 (the death), the killer's (the same) 3 more.
    {
        Conquest q;
        q.flags = {ConquestFlag{}}, q.tickets = {0, 10, 10};
        q.death(1, 1);
        assert(q.tickets[1] == 9 && q.score[1] == -4 && q.score[2] == 0);
    }

    // Time limit: tickets compare as a share of the start (conquest), scores elsewhere; equal is a draw.
    {
        Conquest q;
        q.flags = {ConquestFlag{}}, q.tickets = {0, 40, 90}, q.start_tickets = {0, 50, 100}, q.time_limit = 1;
        std::vector<std::array<int, 3>> none = {{0, 0, 0}};
        q.update(0.5f, none);
        assert(!q.winner);
        std::vector<std::string> ev = q.update(0.5f, none);
        assert(q.winner == 2 && ev.back() == "time up: team 2 wins");  // 0.8 against 0.9
        Conquest t;
        t.mode = 3, t.time_limit = 1, t.flags = q.flags;
        t.update(1, none);
        assert(t.winner == -1);
    }

    // Objective mode: a destroy objective holds once its target is gone, a composite once all its children are done,
    // each after its delay; tickets are the start x (1 - the enemy root's progress); a done root wins.
    {
        Conquest q;
        q.mode = 5, q.start_tickets = {0, 100, 100};
        Objective d1, d2, all, timer;
        d1.spawner = "o1", d1.target = "t1", d1.delay = 1;
        d2.spawner = "o2", d2.target = "t2", d2.delay = 1;
        all.spawner = "allied", all.kind = 1, all.children = {"o1", "o2"}, all.delay = 3;
        timer.spawner = "axis", timer.kind = 2, timer.time_limit = 100, timer.delay = 3;
        q.objectives = {d1, d2, all, timer}, q.root = {"", "axis", "allied"};
        q.update_objectives(10, {{"t1", 0.5f}, {"t2", 1.0f}});
        assert(q.tickets[1] == 75 && q.tickets[2] == 90 && !q.winner);  // allied half of one target; axis 10 of 100 s
        q.update_objectives(0.5f, {{"t1", 0.0f}, {"t2", 1.0f}}), q.update_objectives(1, {{"t1", 0.0f}, {"t2", 1.0f}});
        assert(q.objectives[0].done && !q.objectives[1].done && q.tickets[1] == 50);
        for (int i = 0; i < 5; ++i) q.update_objectives(1, {{"t1", 0.0f}});  // t2 gone: destroyed
        assert(q.objectives[1].done && q.objectives[2].done && q.winner == 2);
    }

    // CTF: an enemy on foot takes the flag at its base; dropped, it goes home on its team's touch (+5) or the timer;
    // a carrier at its own base with its own flag home captures (+20); the score limit counts captures.
    {
        Conquest q;
        q.mode = 1, q.score_limit = 1;
        CtfFlag a1, a2;
        a1.team = 1, a2.team = 2, a2.base[0] = 100, a1.respawn = a2.respawn = 10, a1.offset[1] = a2.offset[1] = 7.6f;
        q.ctf = {a1, a2};
        auto at = [](int id, int team, float x, bool foot = true) { return CtfSoldier{id, team, {x, 0, 0}, foot}; };
        q.update_ctf(0.1f, {at(7, 1, 100, false)});  // in a vehicle: no
        assert(q.ctf[1].home && q.carrying(7) < 0);
        q.update_ctf(0.1f, {at(7, 1, 98)});
        assert(!q.ctf[1].home && q.carrying(7) == 1);
        q.update_ctf(0.1f, {at(7, 1, 50)});
        assert(q.ctf[1].pos[0] == 50);
        q.update_ctf(0.1f, {});  // carrier died: dropped at x 50
        assert(q.carrying(7) < 0 && !q.ctf[1].home && q.ctf[1].pos[0] == 50);
        q.update_ctf(0.1f, {at(3, 2, 52)});  // its own team returns it
        assert(q.ctf[1].home && q.score[2] == 5 && q.ctf[1].pos[1] == 7.6f);
        q.update_ctf(0.1f, {at(7, 1, 100)}), q.update_ctf(0.1f, {at(7, 1, 30)}), q.update_ctf(0.1f, {});
        for (int i = 0; i < 101; ++i) q.update_ctf(0.1f, {});  // nobody: home after TimeToReSpawn
        assert(q.ctf[1].home);
        q.update_ctf(0.1f, {at(7, 1, 100)});
        std::vector<std::string> ev = q.update_ctf(0.1f, {at(7, 1, 2)});
        assert(q.ctf[1].home && q.captures[1] == 1 && q.score[1] == 20 && q.winner == 1 && ev.back() == "team 1 wins");
    }

    // Damage: materialDamage x damageMod(attGroup, defGroup), material groups default to the material number.
    {
        Vfs vfs;
        std::string mm = "MaterialManager.material 236\nMaterialManager.materialDamage 10\n"
                               "MaterialManager.material 52\nMaterialManager.materialDefGroup 52\nMaterialManager.materialDamage 1\n"
                               "MaterialManager.material 7\nMaterialManager.materialAttGroup 236\nMaterialManager.materialDamage 0.1.0\n"
                               "MaterialManager.attGroup 236\nMaterialManager.defGroup 52\nMaterialManager.damageMod 4\n"
                               "MaterialManager.setEffectTemplate e_ExplSmall2\n";
        vfs.add("game/mm.con", std::vector<uint8_t>(mm.begin(), mm.end()));
        Con con(vfs);
        con.run("game/mm.con");
        DamageTable t = damage_table(con.settings["materialmanager"]);
        assert(t.damage(236, 52) == 40 && t.damage(52, 236) == 0 && t.damage(999, 52) == 0);
        assert(std::fabs(t.damage(7, 52) - 0.4f) < 1e-6f);  // shared attGroup; "0.1.0" reads as 0.1
        assert(t.effect(236, 52) == "e_explsmall2" && t.effect(7, 52) == "e_explsmall2" && t.effect(52, 236).empty());
    }

    {  // effects: CRD values, curves, a bundle's emitter spawning sprite particles that rise, grow and fade
        std::mt19937 rng(1);
        Crd c = crd_parse("CRD_UNIFORM/2/0.8/0");
        for (int i = 0; i < 50; ++i) {
            float v = c.sample(rng);
            assert(v >= 0.8f && v <= 2);
        }
        assert(crd_parse("CRD_NONE/1.5/9/0").sample(rng) == 1.5f);
        Curve k = curve_parse("0/1|50/3|100/2");
        assert(k.at(0) == 1 && std::fabs(k.at(0.25f) - 2) < 1e-5f && k.at(1) == 2 && Curve{}.at(0.3f) == 1);
        Vfs vfs;
        std::string fx = "ObjectTemplate.create EffectBundle e_T\nObjectTemplate.addTemplate em_T\nObjectTemplate.setPosition 0/1/0\n"
                         "ObjectTemplate.timeToLive CRD_NONE/1/0/0\n"
                         "ObjectTemplate.create Emitter em_T\nObjectTemplate.template fx_T\nObjectTemplate.timeToLive CRD_NONE/0.1/0/0\n"
                         "ObjectTemplate.intensity CRD_NONE/20/0/0\n"
                         "ObjectTemplate.create SpriteParticle fx_T\nObjectTemplate.timeToLive CRD_NONE/0.5/0/0\n"
                         "ObjectTemplate.size CRD_NONE/2/0/0\nObjectTemplate.sizeOverTime 0/1|100/3\nObjectTemplate.gravityModifier CRD_NONE/-1/0/0\n"
                         "ObjectTemplate.texture e_Smoke5\nObjectTemplate.destBlendMode BMOne\n"
                         "ObjectTemplate.colorRGBAOverTime 0/255/255/255/255|100/255/255/255/0\n"
                         "ObjectTemplate.create Emitter em_Mesh\nObjectTemplate.template fx_Mesh\n"
                         "ObjectTemplate.create Particle fx_Mesh\nObjectTemplate.geometry m\n"
                         "GeometryTemplate.create StandardMesh g_M\nGeometryTemplate.file M_m1\n"
                         "ObjectTemplate.create EffectBundle e_P\nObjectTemplate.addTemplate em_P1\n"
                         "ObjectTemplate.create Emitter em_P1\nObjectTemplate.template fx_P\nObjectTemplate.timeToLive CRD_NONE/0.1/0/0\n"
                         "ObjectTemplate.intensity CRD_NONE/10/0/0\nObjectTemplate.showInFirstPerson 1\n"
                         "ObjectTemplate.create Particle fx_P\nObjectTemplate.geometry g_M\nObjectTemplate.size CRD_NONE/0.2/0/0\n";
        vfs.add("objects/effects/t/effects.con", std::vector<uint8_t>(fx.begin(), fx.end()));
        Con con(vfs);
        con.run("objects/effects/t/effects.con");
        Effects e(con);
        assert(e.spawn("em_Mesh", Mat4::identity()) < 0 && e.spawn("nothing", Mat4::identity()) < 0);  // mesh particles: none
        int id = e.spawn("e_T", translate(10, 0, 0));
        assert(id >= 0);
        for (int i = 0; i < 6; ++i) e.step(1 / 60.0f);
        std::vector<Sprite> sp = e.sprites();
        assert(e.particles() >= 2 && e.particles() <= 3 && sp.size() == e.particles());  // one at once, then 0.1 s x 20 per s
        assert(std::fabs(sp[0].pos[0] - 10) < 1e-4f && sp[0].pos[1] > 1 && sp[0].additive && *sp[0].texture == "texture/e_smoke5");
        float y0 = sp[0].pos[1], s0 = sp[0].size, a0 = sp[0].rgba[3];
        for (int i = 0; i < 12; ++i) e.step(1 / 60.0f);
        sp = e.sprites();
        assert(!sp.empty() && sp[0].pos[1] > y0 && sp[0].size > s0 && sp[0].rgba[3] < a0);  // rises, grows, fades
        for (int i = 0; i < 120; ++i) e.step(1 / 60.0f);
        assert(e.particles() == 0 && e.running() == 0);  // the bundle's 1 s and the particles' 0.5 s are over
        // a first-person-only emitter of mesh particles: none in the world's view; in the 1p view, its geometry's file
        assert(e.spawn("e_P", Mat4::identity()) < 0 && e.spawn("e_P", translate(0, 2, 0), nullptr, 1) >= 0);
        e.step(1 / 60.0f);  // the first particle leaves at once
        std::vector<MeshParticle> mp = e.meshes();
        assert(mp.size() == 1 && e.sprites().empty() && *mp[0].mesh == "standardmesh/m_m1.sm");
        assert(std::fabs(mp[0].world.m[13] - 2) < 1e-4f && std::fabs(std::sqrt(mp[0].world.m[8] * mp[0].world.m[8] + mp[0].world.m[9] * mp[0].world.m[9] + mp[0].world.m[10] * mp[0].world.m[10]) - 0.2f) < 1e-4f);
    }

    {  // audio: wav, sound script, mixer
        std::vector<uint8_t> w = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                                  0x44, 0xAC, 0, 0, 0x88, 0x58, 1, 0, 2, 0, 16, 0, 'L', 'I', 'S', 'T', 2, 0, 0, 0, 0, 0,
                                  'd', 'a', 't', 'a', 4, 0, 0, 0, 0, 0x40, 0, 0xC0};
        Wav wav = wav_parse(w);  // skips the LIST chunk
        assert(wav.rate == 44100 && wav.channels == 1 && wav.frames() == 2 && wav.samples[0] == 16384 && wav.samples[1] == -16384);
        bool threw = false;
        try {
            w[40] = 200;  // LIST chunk runs past the end
            wav_parse(w);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        assert(threw);

        std::map<std::string, std::string> files = {
            {"objects/gun/sounds/gun.ssc", "#templateLevel HIGH\r\n\t#include High/Gun.ssc\r\n#templateLevel LOW\r\n\t#include Low/Gun.ssc\r\n"},
            {"objects/gun/sounds/high/gun.ssc",
             "newPatch\nload @ROOT/Sound/@RTD/Shot.wav\nminDistance 4\nvolume .5\n*** Distance Volume ***\nbeginEffect\n"
             "controlDestination Volume\ncontrolSource Distance\nenvelope Ramp\nparam 100\nparam 200\nparam 1\nparam -1\nendEffect\n"
             "/*\nload @ROOT/Sound/@RTD/Unused.wav\n*/\nload @ROOT/Sound/@RTD/Loop.wav\nloop\nstereo\n"},
            {"objects/gun/sounds/low/gun.ssc", "load @ROOT/Sound/@RTD/Low.wav\n"}};
        auto read = [&](const std::string& f) { return files.count(f) ? files[f] : std::string(); };
        SoundPatch sp = ssc_parse("Objects/Gun/Sounds/../Sounds/Gun.ssc", read);
        assert(sp.layers.size() == 2 && sp.layers[0].wav == "sound/44khz/shot.wav" && sp.layers[0].min_distance == 4);
        sound_rate(22050);  // Sound Quality medium, low, and something unknown: the samples' folder follows
        assert(ssc_parse("Objects/Gun/Sounds/../Sounds/Gun.ssc", read).layers[0].wav == "sound/22khz/shot.wav");
        sound_rate(11025);
        assert(ssc_parse("Objects/Gun/Sounds/../Sounds/Gun.ssc", read).layers[0].wav == "sound/11khz/shot.wav");
        sound_rate(8000);
        assert(sound_rate() == 44100 && ssc_parse("Objects/Gun/Sounds/../Sounds/Gun.ssc", read).layers[0].wav == "sound/44khz/shot.wav");
        assert(sp.layers[0].volume == 0.5f && sp.layers[0].effects.size() == 1 && sp.layers[1].loop && sp.layers[1].stereo);
        const SoundEffect& fx = sp.layers[0].effects[0];
        assert(fx.source == SoundEffect::Distance && fx.eval(50) == 1 && fx.eval(150) == 0.5f && fx.eval(300) == 0);
        assert(ssc_parse("objects/gun/sounds/gun.ssc", read, "LOW").layers.size() == 1);
        files["objects/mg/mg.ssc"] = "newPatch\nload @ROOT/Sound/@RTD/Single.wav\nnewPatch\nload @ROOT/Sound/@RTD/Reload.wav\n"
                                     "newPatch\nnewPatch\nnewPatch\nnewPatch\nload @ROOT/Sound/@RTD/Burst.wav\nloop\nstop FinishSample\n";
        auto ps = ssc_patches("objects/mg/mg.ssc", read);
        assert(ps.size() == 6 && ps[1].layers[0].wav == "sound/44khz/reload.wav" && ps[3].layers.empty());
        assert(ps[5].layers[0].loop && ps[5].layers[0].finish && ssc_parse("objects/mg/mg.ssc", read).layers.size() == 3);

        auto tone = std::make_shared<Wav>();  // 0.1 s at 44.1 kHz, constant
        tone->rate = 44100, tone->samples.assign(4410, 16384);
        SoundPatch one;
        one.layers.push_back(sp.layers[0]);
        Mixer mixer(44100);
        float right_of_listener[3] = {8, 0, 0};  // 8 m: half the level of minDistance 4
        mixer.play(one, {tone}, right_of_listener);
        std::vector<float> out(2 * 4410, 0.0f);  // the longest block mixed below (it was 2 * 2048: the 4410 wrote past its end, and the tests aborted once in 30 runs)
        mixer.mix(out.data(), 2048, Listener{});
        assert(out[1] > 0.17f && out[1] < 0.18f && std::fabs(out[0]) < 1e-6f);  // 0.5 sample * 0.5 volume * 0.5 distance * sqrt(2) pan, all right
        mixer.mix(out.data(), 4096 - 2048, Listener{});
        mixer.mix(out.data(), 2048, Listener{});
        assert(mixer.voices() == 0);  // the one-shot ended
        {  // trigger Volume: silent and unread until its time step (0.05 s), then from its first sample
            files["objects/knife/knife.ssc"] = "newPatch\nload @ROOT/Sound/@RTD/knf1.wav\ntrigger Volume\nbeginEffect\n"
                                               "controlDestination Volume\ncontrolSource Time\nenvelope Ramp\nparam 0.05\nparam 0.05\n"
                                               "param 0\nparam 1\nendEffect\n";
            SoundPatch knife = ssc_parse("objects/knife/knife.ssc", read);
            assert(knife.layers.size() == 1 && knife.layers[0].trigger);
            auto ramp = std::make_shared<Wav>();  // rising samples: shows where reading started
            ramp->rate = 44100;
            for (int i = 0; i < 4410; ++i) ramp->samples.push_back(static_cast<int16_t>(i + 1));
            Mixer m2(44100);
            float here[3] = {0, 0, 0};
            m2.play(knife, {ramp}, here);
            std::vector<float> o(2 * 2048, 0.0f);
            m2.mix(o.data(), 1024, Listener{});  // 0-23 ms: before its step
            assert(std::fabs(o[0]) < 1e-9f && std::fabs(o[2 * 1023]) < 1e-9f);
            m2.mix(o.data(), 1024, Listener{}), m2.mix(o.data(), 1024, Listener{});  // up to 70 ms: started at the block after 50 ms
            std::fill(o.begin(), o.end(), 0.0f);
            m2.mix(o.data(), 1, Listener{});
            assert(o[0] > 0 && o[0] < 1024.0f / 32768.0f);  // early in the sample, not 3 blocks in
        }
        {  // trigger Release: silent until the patch is released (landing gear's stop clunk), then plays once
            files["objects/gear/gear.ssc"] = "newPatch\nload @ROOT/Sound/@RTD/stop.wav\ntrigger Release\n";
            SoundPatch gear = ssc_parse("objects/gear/gear.ssc", read);
            assert(gear.layers.size() == 1 && gear.layers[0].on_release && !gear.layers[0].trigger);
            Mixer m4(44100);
            float here[3] = {0, 0, 0};
            int h4 = m4.play(gear, {tone}, here);
            std::vector<float> o(2 * 64, 0.0f);
            m4.mix(o.data(), 64, Listener{});
            assert(std::fabs(o[0]) < 1e-9f && m4.voices() == 1);
            m4.release(h4);
            m4.mix(o.data(), 64, Listener{});
            assert(std::fabs(o[2 * 63]) > 1e-6f);
        }
        {  // Speed curve: a track loop is silent at rest and full at 10 m/s
            files["objects/track/track.ssc"] = "newPatch\nload @ROOT/Sound/@RTD/track.wav\nloop\nbeginEffect\ncontrolDestination Volume\n"
                                               "controlSource Speed\nenvelope Ramp\nparam 0\nparam 10\nparam 0\nparam 1\nendEffect\n";
            SoundPatch track = ssc_parse("objects/track/track.ssc", read);
            assert(track.layers[0].effects[0].source == SoundEffect::Speed);
            Mixer m3(44100);
            float here[3] = {0, 0, 0};
            int h3 = m3.play(track, {tone}, here);
            std::vector<float> o(2 * 64, 0.0f);
            m3.mix(o.data(), 64, Listener{});
            assert(std::fabs(o[0]) < 1e-9f);
            m3.update(h3, here, 0, 10, 0);
            o.assign(2 * 1024, 0.0f), m3.mix(o.data(), 1024, Listener{});  // slides there within the block
            assert(o[0] < 0.1f && o[2 * 1000] > 0.4f);
            std::fill(o.begin(), o.end(), 0.0f), m3.mix(o.data(), 64, Listener{});
            assert(o[0] > 0.4f);
        }
        {  // randomPlay: one of the layers at a time, with its own start pitch
            files["objects/bang/bang.ssc"] = "newPatch\nrandomPlay 1\nload @ROOT/Sound/@RTD/a.wav\nrandomStartPitch 0.3 / 0.1\nload @ROOT/Sound/@RTD/b.wav\n";
            SoundPatch bang = ssc_parse("objects/bang/bang.ssc", read);
            assert(bang.random && bang.layers.size() == 2 && bang.layers[0].lower == 0.3f && bang.layers[0].higher == 0.1f);
            Mixer m5(44100);
            const float here[3] = {0, 0, 0};
            m5.play(bang, {tone, tone}, here);
            assert(m5.voices() == 1);
        }
        SoundPatch loop;
        loop.layers.push_back(sp.layers[1]);
        int h = mixer.play(loop, {tone}, right_of_listener);
        for (int i = 0; i < 10; ++i) mixer.mix(out.data(), 2048, Listener{});
        assert(mixer.voices() == 1);
        mixer.release(h);  // no TimeRelease effect: stops at once
        mixer.mix(out.data(), 2048, Listener{});
        assert(mixer.voices() == 0);
        loop.layers[0].finish = true;  // stop FinishSample: the pass under way plays to its end (0.1 s), then stops
        h = mixer.play(loop, {tone}, right_of_listener);
        for (int i = 0; i < 3; ++i) mixer.mix(out.data(), 2048, Listener{});
        mixer.release(h);
        mixer.mix(out.data(), 1000, Listener{});
        assert(mixer.voices() == 1);
        mixer.mix(out.data(), 4410, Listener{});
        assert(mixer.voices() == 0);
    }
    {  // animation states: speeds in passes per second, copies per weapon, a rifle's shot followed by its bolt
        ConCalls calls = {{"createstate", {"Ub_StandAimNo4"}}, {"addanimation", {"a/3pAimNo4.baf", "0.8", "1"}}, {"addanimation", {"a/1pAimNo4.baf", "0.1", "1"}},
                          {"copystate", {"K98", "No4", "No4", "1.0", "K98", "1.0"}},
                          {"createstate", {"WeaponReloadNo4"}}, {"addanimation", {"w/No4Reload.baf", "0.4", "c_AsmPlayOnce"}}, {"setmorphfactor", {"10000"}},
                          {"createstate", {"Ub_StandReloadNo4"}}, {"addanimation", {"a/3pReloadNo4.baf", "0.5", "c_AsmPlayOnce"}}, {"addanimation", {"a/1pReloadNo4.baf", "0.6", "c_AsmPlayOnce"}},
                          {"setotherstate", {"c_AsmWeaponState", "WeaponReloadNo4"}}, {"addtransitionwhendone", {"_POSE_"}},
                          {"createstate", {"Ub_FireNo4"}}, {"addanimation", {"a/3pFireNo4.baf", "1.0", "c_AsmPlayOnce"}}, {"addanimation", {"a/1pFireNo4.baf", "1.0", "c_AsmPlayOnce"}},
                          {"setmorphfactor", {"10000"}}, {"addtransitionwhendone", {"Ub_StandReloadNo4"}},
                          {"set1panimationspeed", {"Ub_StandAimK98", "0.25"}}, {"set3panimationspeed", {"WeaponReloadNo4", "0.6"}}};
        const AnimStates all = anim_states(calls, [](const std::string& f) { return f.find("missing") == std::string::npos; });
        const AnimState& k = all.at("ub_standaimk98");
        assert(k.clips == 2 && k.clip[0].baf == "a/3paimno4.baf" && k.clip[1].baf == "a/1paimk98.baf" && k.clip[1].speed == 0.25f && !k.clip[1].once);
        assert(all.at("weaponreloadno4").clip[0].speed == 0.6f && all.at("ub_standreloadno4").weapon == "weaponreloadno4");
        assert(anim_frame({"x", 1, true}, 1, 11) > 9.9f && anim_frame({"x", 1, false}, 1.25f, 8) == 2);
        SoldierAnim s;
        const std::string legs = "lb_stand", aim = "ub_standaimno4", fire = "ub_fireno4", gun = "no4", none;
        auto at = [&](float now, float shot) { s.update(all, {legs, aim, fire, gun, none, -1, shot, -1, false, true}, now); };
        at(0, -10);
        assert(s.upper.name == aim);
        for (int i = 1; i < 100; ++i) {
            const float t = static_cast<float>(i) * 0.05f;
            at(t, t >= 1 ? 1.0f : -10.0f);  // a shot at 1 s
            if (t > 1.1f && t < 1.9f) assert(s.upper.name == fire && !s.weapon.state);
            if (t > 2.15f && t < 3.5f) assert(s.upper.name == "ub_standreloadno4" && s.weapon.name == "weaponreloadno4");  // the bolt: 1 / 0.6 s
            if (t > 3.9f) assert(s.upper.name == aim && !s.weapon.state);
        }
    }
    {  // Lexicon: records of a key and one text per language, UTF-16LE; Latin-1 kept, others become '?'
        std::vector<uint8_t> lex = {2, 0, 0, 0, 3, 0, 0, 0};
        auto put = [&](const std::u16string& s) {
            for (char16_t c : s) lex.push_back(static_cast<uint8_t>(c & 0xff)), lex.push_back(static_cast<uint8_t>(c >> 8));
            lex.push_back(0), lex.push_back(0);
        };
        for (auto s : {u"LANGUAGE", u"English", u"Spanish", u"RADIO_HEADING_ROGER", u"ROGER", u"RECIBIDO \u00c9\u4e86"}) put(s);
        auto en = lexicon_parse(lex), es = lexicon_parse(lex, 1);
        assert(en.size() == 1 && en["RADIO_HEADING_ROGER"] == "ROGER" && es["RADIO_HEADING_ROGER"] == "RECIBIDO \xc9?");
        lex.resize(lex.size() - 3);  // cut short: the last record is dropped, no overrun
        assert(lexicon_parse(lex).empty() && lexicon_parse({1, 2}).empty());
    }
    {  // HUD: .font, layout, gray TGA
        Font f = font_parse("Texture = font/BF1942.tga\r\nTextureWidth = 128\r\nTextureHeight = 128\r\nBetweenWidth = 1\r\nSpaceWidth = 1\r\n"
                            "Height = 11\r\n-------\r\n  0 0 0\r\n! 0 0 1\r\nA 31 12 36\r\nZ 120 125 127\r\n");
        assert(f.texture == "font/bf1942.tga" && f.height == 11 && f.glyphs['A'].x0 == 31 && f.glyphs['A'].y == 12);
        assert(f.glyphs['Z'].x1 < f.glyphs['Z'].x0);  // runs off the texture: dropped
        assert(text_width(f, "A!", 1) == 6 + 1 + 2 + 1);  // glyph widths (x1 inclusive) plus BetweenWidth each
        std::vector<HudQuad> q;
        const float white[4] = {1, 1, 1, 1};
        hud_text(f, "A A", 10, 20, 2, white, q);
        assert(q.size() == 2 && q[0].w == 12 && q[0].h == 22 && q[0].u0 == 31.0f / 128 && q[1].x == 10 + 2 * (7 + 4.0f));
        bool threw = false;
        try {
            font_parse("Height = 11\n");
        } catch (const std::runtime_error&) {
            threw = true;
        }
        assert(threw);
        HudInfo info;
        assert(hud_layout(f, info, 640, 480).empty());  // no player, no HUD
        info.on = true, info.hp = 50, info.feed = {"A"};
        assert(hud_layout(f, info, 640, 480).size() == 10);  // crosshair 4, ticket boxes 3, health panel and bar, feed "A" (no digit glyphs)
        {  // original textures: the health bar filled from the bottom, the magazine by rounds / magSize over setAmmoBarSize rows
            HudInfo t = info;
            t.hp = 50, t.health_empty = "he", t.health_full = "hf", t.weapon = "w", t.rounds = 5, t.spare = 2, t.mag = 10;
            t.ammo_empty = "ae", t.ammo_full = "af", t.ammo_rows = 40;
            std::vector<HudQuad> tq = hud_layout(f, t, 640, 480);
            auto find = [&](const char* n) { return *std::find_if(tq.begin(), tq.end(), [&](const HudQuad& q) { return q.tex == n; }); };
            HudQuad hf = find("hf"), af = find("af");
            // laid out in 800 x 600 units, stretched: at 640 x 480 a unit is 0.8 px on each axis
            assert(std::fabs(hf.v0 - (2 + 0.5f * 59) / 64) < 1e-5f && hf.v1 == 1 && std::fabs(hf.h - (64 - 31.5f) * 0.8f) < 1e-4f);
            assert(std::fabs(hf.x - 47.5f * 0.8f) < 1e-4f);
            assert(std::fabs(af.h - 20 * 0.8f) < 1e-4f && std::fabs(af.v0 - 44.0f / 64) < 1e-5f);  // half of 40 rows
            assert(std::fabs(af.x - (691 + 5) * 0.8f) < 1e-4f && std::fabs(af.y + af.h - (600 - 11) * 0.8f) < 1e-3f);  // setAmomBarPosX / Y
        }
        {  // vehicle: health bar filled by hit points, the picture with the seat dot, one weapon icon in the right slot
            HudInfo v = info;
            v.vehicle_icon = "vi", v.seat_x = 54, v.seat_y = 103, v.vehicle_frac = 0.5f, v.vehicle_weapons = {{"wi", 1, 15, 0.25f}};
            std::vector<HudQuad> vq = hud_layout(f, v, 800, 600);
            auto find = [&](const std::string& n) { return *std::find_if(vq.begin(), vq.end(), [&](const HudQuad& q) { return q.tex == n; }); };
            assert(find("vi").x == 199 && find("vi").w == 128);
            assert(find("menu/texture/minimap/map_dot").x == 199 + 54 - 3);
            assert(find("menu/texture/ingame/vehicle_healthbar_full_32x64").h == 32);  // half of 64 rows (the first: health)
            assert(find("wi").x == 710);
            assert(find("menu/texture/ingame/ammobar_full_32x64").h == 16);  // a quarter of the magazine
        }
        {  // radio bar: closed, a button per key in its slot; open, the category above and the row below (empty keys skipped)
            HudInfo r = info;
            r.radio_bar = true;
            for (int k = 0; k < 8; ++k) r.radio_row.push_back({"menu/texture/radio/icon_f" + std::to_string(k + 1), ""});
            auto buttons = [](const std::vector<HudQuad>& qs) {
                std::vector<HudQuad> b;
                for (const HudQuad& q : qs) if (q.tex.rfind("menu/texture/radio/", 0) == 0) b.push_back(q);
                return b;
            };
            std::vector<HudQuad> closed = buttons(hud_layout(f, r, 800, 600));
            assert(closed.size() == 8 && closed[0].x == 31 && closed[4].x == 331 && std::fabs(closed[0].y - 4.4f) < 1e-4f);
            r.radio_open = 5, r.radio_row[2].icon.clear();
            std::vector<HudQuad> open = buttons(hud_layout(f, r, 800, 600));
            assert(open.size() == 8 && open[0].x == 396 && open[0].tex == "menu/texture/radio/icon_f6" && open[1].y == 29);
        }
        // minimap: frame, map (centred on the player, north up), grid lines every world / 8, markers inside its 2 x 200 m only
        info.world = 1000, info.map_x = 500, info.map_z = 400;
        MapIcon near, far;
        near.x = 625, near.z = 400, near.tex = "menu/texture/minimap/map_dot", far.x = 900, far.z = 400;
        info.icons = {near, far};
        std::vector<HudQuad> mq = hud_layout(f, info, 640, 480);
        assert(mq.size() == 19);  // 10 + frame + map + 3 + 3 grid lines + the near marker
        auto map = std::find_if(mq.begin(), mq.end(), [](const HudQuad& q) { return q.tex == "@minimap"; });
        assert(map != mq.end() && std::fabs(map->u0 - 0.3f) < 1e-6f && std::fabs(map->u1 - 0.7f) < 1e-6f && map->v0 > map->v1);
        const HudQuad& dot = *std::find_if(mq.begin(), mq.end(), [&](const HudQuad& q) { return q.tex == near.tex; });  // 125 m east of 200
        assert(dot.tex == near.tex && std::fabs(dot.x + dot.w / 2 - (map->x + map->w * 0.8125f)) < 1e-3f);
        std::vector<uint8_t> gray(18 + 4, 0);
        gray[2] = 3, gray[12] = 2, gray[14] = 2, gray[16] = 8, gray[17] = 0x20, gray[18] = 200;
        assert(tga_decode(gray).rgba[3] == 200 && tga_decode(gray).rgba[0] == 200);
    }
    {  // magazines and reload
        WeaponDef w;
        w.mag_size = 2, w.mags = 2, w.reload = 3;
        Ammo a = Ammo::full(w);
        assert(!a.unlimited && a.rounds == 2 && a.spare == 1);
        assert(a.take(0) && a.take(0) && !a.take(0));  // empty
        a.tick(0, w);                                  // starts the reload
        assert(a.reloading(1) && !a.take(1));
        a.tick(3, w);
        assert(a.rounds == 2 && a.spare == 0 && a.take(3) && a.take(3));
        a.tick(3, w);
        assert(!a.reloading(3) && !a.take(4));  // no spare left
        assert(Ammo::full(WeaponDef{}).take(0));  // magSize 0: unlimited
        assert(!a.supply(1.5f, w));  // numOfMag 2: one spare at most; true only when a magazine is added
        assert(a.spare == 0 && a.refill == 1.5f);
        assert(a.supply(0.5f, w));
        assert(a.spare == 1 && a.refill == 0);
        assert(!a.supply(5, w));
        assert(a.spare == 1);
        WeaponDef gun;  // a vehicle gun: one magazine, no reload; a depot puts rounds back one by one
        gun.mag_size = 30, gun.mags = 1;
        Ammo g = Ammo::full(gun);
        g.rounds = 0;
        g.tick(0, gun);
        assert(!g.reloading(0) && !g.take(0));
        g.supply(2.5f, gun);
        assert(g.rounds == 2 && g.take(0));
        g.supply(100, gun);
        assert(g.rounds == 30);
    }
    {  // the campaign: score, next mission, the end, what is saved
        Campaign c;
        c.order = {"A", "B", "C"}, c.battles.resize(3), c.team = 1, c.settings = {3, 1, 4, 1, 150};
        Tally t;
        t.fired = 10, t.hits = 4, t.kills = 2, t.destroyed[Tally::Tank] = 1;
        c.fought(3, t);
        assert(c.score == 5 && c.mission == 1 && !c.over() && c.map() == "B");
        c.fought(-1, t);
        assert(c.score == 3 && c.mission == 2 && c.total().fired == 20 && c.total().all_destroyed() == 2);
        assert(c.save("."));
        std::ifstream in("campaign1.cfg");
        assert(in.good());
        in.close();
        Campaign lost = c;
        c.fought(0, t);
        assert(c.ending == 11 && c.ending_key() == "DEBRIEFING_AXIS_MAJOR_DEFEAT" && c.score == 3);  // 3: not enough
        lost.mission = 1;
        lost.fought(-3, t), assert(!lost.over() && lost.score == -3);
        lost.mission = 1;
        lost.fought(-3, t), assert(lost.ending == 10);  // given up early
        Campaign won = lost;
        won.ending = 0, won.team = 2, won.score = 22, won.mission = 2;
        won.fought(3, t), assert(won.ending == 1 && won.ending_key() == "DEBRIEFING_ALLIED_TOTAL_VICTORY");
        Campaign::erase(".", 1);
        assert(!std::ifstream("campaign1.cfg"));
        assert(result_key(0) == "DEBRIEFING_DRAW" && result_key(-2) == "DEBRIEFING_MAJOR_DEFEAT");
        const SingleGame g = SingleGame::from(3, 3, 4, 150);
        assert(g.skill == 0.75f && g.enemy == 2 && g.death_tickets == 20 && g.players(18) == 27 && g.players(60) == 64);
        Conquest q;
        q.tickets = {0, 60, 100}, q.scale_tickets(18);
        assert(q.tickets[1] == 67 && q.tickets[2] == 112 && q.start_tickets[2] == 112);
        q.death(1, 2, 5), assert(q.tickets[1] == 62);
        q.winner = 2, q.tickets = {0, 0, 112}, assert(q.grade() == 3);
        q.tickets = {0, 0, 45}, assert(q.grade() == 2);
        q.tickets = {0, 0, 44}, assert(q.grade() == 1);
        q.winner = 0, q.tickets = {0, 0, 0}, q.update(1, {});
        assert(q.winner == -1 && q.grade() == 0);
    }
    {
        Vfs none;
        Con c(none);
        Con::Scope scope;
        c.execute("renderer.setFogColorVec 1/0/0\nrenderer.fogStart 300\nGame.setViewDistance 500\n", scope);
        Fog f = level_fog(c);
        assert(f.start == 75 && f.end == 450 && f.color == "1/0/0");  // the start given before the view distance is lost
        c.execute("Game.setViewDistance 100\nrenderer.fogstart 0\nrenderer.fogend 100\n", scope);  // Berlin
        f = level_fog(c);
        assert(f.start == 0 && f.end == 100);
    }
    {  // the sea: Midway's settings in short
        Vfs none;
        Con c(none);
        auto& w = c.settings["water"];
        w = {{"color", {"0.75/0.8/0.8"}}, {"deepcolor", {"0.5"}}, {"wateralphadepth", {"2"}}, {"watershallowalpha", {"0.2"}}, {"specularenable", {"1"}},
             {"scrolldirection1", {"3/4"}}, {"scrolllayer1", {"0.5"}}, {"lightdirection", {"-3/5/4"}}, {"specularstreakfactor", {"0"}}};
        TerrainInfo ti;
        ti.water_level = 10;
        const Water s(c, ti);
        uint8_t p[4];
        s.color(-1, p), assert(p[0] == 191 && p[1] == 204 && p[3] == 51);  // on land
        s.color(1, p), assert(p[0] == static_cast<int>(0.7f * 255) && p[3] == 127);
        s.color(9, p), assert(p[0] == 127 && p[2] == 127 && p[3] == 255);
        float o[2];
        s.layer[0].offset(1001, o), assert(std::fabs(o[0] - 0.3f) < 1e-4f && std::fabs(o[1] - 0.4f) < 1e-4f);
        assert(s.specular && std::fabs(s.light[0] + 0.6f) < 1e-5f && s.light[1] == 0);
        Heightmap h;
        h.n = 128, h.y_scale = 1, h.h.assign(128 * 128, 20 * 256);
        assert(s.cell(h, 512, 0, 0).empty());
        h.h[(64 + 4) * 128 + 8] = 8 * 256;  // 2 m of water at x 32, z 272
        const std::vector<uint8_t> k = s.cell(h, 512, 0, 1);
        assert(k.size() == 17 * 17 * 4 && k[(17 + 2) * 4 + 3] == 255 && k[(17 + 3) * 4 + 3] == 51 && k == s.cell(h, 512, -2, 3));
    }
    {  // the ground's shadow: four tiles of 4 x 4; the second (x from 8 m on, z under 8 m) is half in shade
        std::vector<uint8_t> f;
        auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) f.push_back(static_cast<uint8_t>(v >> (8 * k))); };
        auto u16 = [&](uint32_t v) { f.push_back(static_cast<uint8_t>(v)), f.push_back(static_cast<uint8_t>(v >> 8)); };
        for (int t = 0; t < 4; ++t) {
            u32(4), u32(4);
            for (int r = 0; r < 4; ++r) u32(t == 1 ? 1 : 0);
            for (int r = 0; r < 4; ++r)
                if (t == 1) u16(0x2002), u16(2);
                else u16(4);
        }
        GroundLight g;
        g.load(f, 16, 8, [](float, float) { return 100.0f; });
        assert(g.at(9, 3) == 100 && g.at(14, 3) == 255 && g.at(3, 3) == 255 && g.at(9, 11) == 255 && g.at(-5, 3) == 255);
        assert(g.at(12, 3) > 170 && g.at(12, 3) < 185);
        f.pop_back();
        bool threw = false;
        try { g.load(f, 16, 8, [](float, float) { return 1.0f; }); } catch (const std::exception&) { threw = true; }
        assert(threw);
    }
    {  // the original's network protocol (docs/formats/network.md): bits, the query, the transport, a connection
        using namespace obf::net;
        BitWriter w;
        w.u(1, 6), w.u(3, 4), w.s(-5, 32), w.f32(1.5f), w.string("abc"), w.sfloat(-1, 16), w.ufloat(1, 12);
        BitReader r(w.bytes());
        assert(r.u(6) == 1 && r.u(4) == 3 && r.s(32) == -5 && r.f32() == 1.5f && r.string() == "abc" && r.sfloat(16) == -1 && r.ufloat(12) == 1 && r.ok());
        r.u(32);
        assert(!r.ok());
        assert(w.bytes()[0] == (1 | 3 << 6 & 255) && (w.bytes()[1] & 3) == 0);  // least-significant bit first

        ServerInfo si;
        assert(read_answer("\\gamename\\bfield1942\\gamever\\v1.61\\hostname\\Test\\hostport\\14567\\mapname\\berlin\\gametype\\conquest\\numplayers\\2\\maxplayers\\32"
                           "\\tickets1\\150\\tickets2\\120\\password\\1\\dedicated\\1\\gameId\\bf1942\\queryid\\7.1", si));
        assert(si.name == "Test" && si.game_port == 14567 && si.map == "berlin" && si.mode == "conquest" && si.players == 2 && si.most == 32 && si.version == "v1.61");
        assert(si.tickets[0] == 150 && si.tickets[1] == 120 && si.password && si.dedicated && si.mod == "bf1942" && !si.final);
        assert(read_answer("\\playername_0\\Anna\\team_0\\1\\score_0\\12\\kills_0\\5\\deaths_0\\2\\ping_0\\40\\playername_1\\Ben\\team_1\\2\\teamname_0\\Axis\\final\\\\queryid\\7.2", si));
        assert(si.final && si.list.size() == 2 && si.list[0].name == "Anna" && si.list[0].kills == 5 && si.list[1].team == 2 && si.keys.at("teamname_0") == "Axis");
        assert(!read_answer("junk", si));

        assert(md5_hex("", 0) == "d41d8cd98f00b204e9800998ecf8427e" && md5_hex("abc", 3) == "900150983cd24fb0d6963f7d28e17f72");
        assert(md5_hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890", 80) == "57edf4a22be3c955ac49da2e2107b67a");
        assert(file_crc(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xFC891918);  // CRC-32/BZIP2's check value
        {  // a server's first payload as one sent it (2026-12-28, its random word changed), and the answer's layout
            BitWriter first;
            first.u(2, 6), first.u(3, 8), first.u(0, 5), first.u(0, 1);
            first.u(26, 7), first.string("BF1942"), first.string("bf1942"), first.string("BF1942");
            first.u(27, 7), first.string("Our Server");
            first.u(20, 7);
            for (char ch : std::string("abcdefghi") + '\0') first.u(static_cast<uint8_t>(ch), 8);
            first.s(-1, 32), first.string("bf1942");
            for (int i = 0; i < 8; ++i) first.u(0, 8);
            assert(first.bytes().size() == 67);
            Challenge ch;
            assert(read_challenge(first.bytes(), ch) && ch.server == "Our Server" && ch.mod == "bf1942" && ch.xpack == -1 && ch.word[0] == 'a' && ch.word[8] == 'i' && ch.mod_name == "bf1942");
            const Bytes ans = write_challenge_answer(ch, "1234", 0x00010005, 0x11111111, 0);
            BitReader ar(ans);
            assert(ar.u(6) == 2 && ar.u(8) == 1 && ar.u(5) == 0 && ar.u(1) == 0 && ar.u(7) == 21);
            std::string said;
            for (int i = 0; i < 73; ++i) said += static_cast<char>(ar.u(8));
            assert(said.substr(0, 32) == md5_hex("1234", 4) && said.substr(32, 8) == "00010005" && said.substr(40, 32) == md5_hex("12346abcdefghi", 14) && said[72] == 0);
            const uint32_t mix = 'a' | 'b' << 8 | 'c' << 16 | 'd' << 24;
            assert(ar.u(32) == (kProgramCrc ^ mix) && ar.u(32) == (0x11111111u ^ mix) && ar.u(32) == 0 && ar.s(32) == -1);
            ar.skip(256);
            assert(ar.u(1) == 0 && ar.ok() && ar.left() < 8);
        }

        {  // game events: a community server's real first payload (2026-12-28; its name replaced by one as long), then
           // a made-up start of a game
            const Bytes real = {0xc2, 0x00, 0xa0, 0x31, 0x10, 0x32, 0x8a, 0xc9, 0xa1, 0x91, 0x31, 0x10, 0x33, 0x8b, 0xc9, 0xa1, 0x91, 0x31, 0x10, 0x32, 0x8a, 0xc9, 0xa1, 0x91, 0xd9, 0x28, 0x3c, 0xd5, 0xc9, 0x81, 0x4c, 0x95, 0xc9, 0xd9, 0x95, 0xc9, 0x51, 0xe0, 0xe6, 0xda, 0xde, 0xde, 0xf2, 0xcc, 0xea, 0xec, 0x00, 0x06, 0x00, 0x00, 0x00, 0x0c, 0xc4, 0xcc, 0x62, 0x72, 0x68, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            Payload p;
            size_t end = 0;
            assert(read_payload(real, p, &end) && p.mask == 2 && p.events.size() == 3 && real.size() * 8 - end < 8);
            assert(p.events[0].id == 26 && p.events[1].id == 27 && p.events[2].id == 20 && p.events[2].n(1) == -1 && p.events[2].text(2) == "bf1942");
            assert(std::string(event_name(20)) == "Challenge" && !event_name(1) && !event_name(63));
            World world;
            world.apply(p);
            assert(world.game == "BF1942" && world.mod == "bf1942" && world.server == "Our Server" && world.unknown == 1);
            Challenge ch;
            assert(read_challenge(real, ch) && ch.server == "Our Server");

            Payload up;  // what a client sends: three actions and two events, written and read back
            up.first_frame = 4711, up.actions.resize(3);
            up.actions[1].v[2] = 0xABC, up.actions[2].w = 0xDEADBEEF;
            up.block = 7;
            up.events.push_back(Event(47).num(1).num(3));  // SpawnRequest: team 1, kit 3
            up.events.push_back(Event(15).num(5));
            const Bytes sent = write_payload(up);
            Payload got;
            assert(read_payload(sent, got) && got.mask == 3 && got.first_frame == 4711 && got.actions.size() == 3 && got.actions[1].v[2] == 0xABC && got.actions[2].w == 0xDEADBEEF);
            assert(got.block == 7 && got.events.size() == 2 && got.events[0].id == 47 && got.events[0].n(1) == 3 && got.events[1].n(0) == 5);
            BitWriter none;
            assert(!write_event(none, Event(47).num(1)) && !write_event(none, Event(47).num(1).num(300)) && !write_event(none, Event(1)) && none.bits() == 0);

            Payload down;  // a server's: level, two players, a tank, one enters it, one leaves the game
            down.events.push_back(Event(54).bytes("bf1942/levels/berlin/").bytes("conquest.con").num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0));
            down.events.push_back(Event(36).num(1));
            down.events.push_back(Event(8).num(0).num(0).num(0).num(4).num(0).num(0).num(0).num(0).num(0).bytes("Anna"));
            down.events.push_back(Event(8).num(0).num(0).num(0).num(9).num(0).num(0).num(0).num(0).num(0).bytes("Ben"));
            down.events.push_back(Event(17).num(4));
            down.events.push_back(Event(7).num(2949).num(600).num(1).real(10).real(20).real(30).real(0).real(90).real(0));
            down.events.push_back(Event(9).num(4).num(700));
            down.events.push_back(Event(10).num(4).num(600));
            down.events.push_back(Event(42).num(3).num(4).num(9).num(1741).num(0));
            down.events.push_back(Event(12).num(9));
            const Bytes wire = write_payload(down);
            assert(read_payload(wire, got) && got.events.size() == 10);
            world.apply(got);
            assert(world.level == "bf1942/levels/berlin/" && world.mode == "conquest.con" && world.status == 1 && world.me == 4);
            assert(world.players.size() == 1 && world.players[4].name == "Anna" && world.players[4].soldier == 700 && world.players[4].vehicle == 600);
            assert(world.objects.size() == 1 && world.objects[600].tmpl == 2949 && world.objects[600].pos[1] == 20 && world.objects[600].rot[1] == 90);
            assert(world.scores.size() == 1 && world.scores[0].victim == 9 && world.scores[0].weapon == 1741);
            world.apply(Event(11).num(0).num(4)), world.apply(Event(6).num(600));
            assert(world.players[4].vehicle == -1 && world.objects.empty());
            world.apply(Event(57).num(2).num(4));  // SetTeam: the team first, then the player
            assert(world.players[4].team == 2);
            world.apply(Event(5).num(77).num(900).num(3));
            assert(world.objects.size() == 3 && world.objects[902].tmpl == 77);
            world.apply(Event(40).num(1).num(0).num(0).num(0).num(4).num(20).bytes("need a medic "));  // a line of 20 in two pieces
            assert(world.chat.empty());
            world.apply(Event(40).num(0).bytes("at once"));
            assert(world.chat.size() == 1 && world.chat[0].player == 4 && world.chat[0].text == "need a medic at once");
            {  // object updates: the player's own state, a soldier 1, -2, 3 m from it, a player's score, a removal
                world.apply(Event(8).num(0).num(0).num(0).num(4).num(1).num(0).num(0).num(0).num(0).bytes("Anna"));  // the server's echo: networkable 1
                world.apply(Event(9).num(4).num(700));
                BitWriter g;
                g.u(4, 6), g.u(900, 32), g.u(3, 8), g.u(1, 1);
                g.u(131, 12), g.s(55, 32), g.u(0, 1), g.u(0, 2), g.f32(100), g.f32(20), g.f32(-300);
                g.u(1, 2), g.u(700, 16), g.u(0, 1), g.u(65, 11);
                g.u(0x1, 14), g.u(0, 1), g.u(2, 2), g.s(1000, 16), g.s(-2000, 16), g.s(3000, 16);
                g.u(1, 2), g.u(1, 16), g.u(0, 1), g.u(50, 11);
                g.u(0x808, 24), g.u(3, 9), g.s(-7, 16), g.u(1, 1);  // a count of 0-255 takes 9 bits (the original's ranges)
                g.u(3, 2), g.u(901, 16);
                Payload gp;
                size_t gend = 0;
                assert(read_payload(g.bytes(), gp, &gend) && gp.ghosts.size() == 3 && gp.control && gp.control_bits == 131 && g.bytes().size() * 8 - gend < 8);
                world.apply(gp, g.bytes());
                assert(world.tick == 900 && world.own_there && world.own_pos[0] == 100 && world.own_pos[2] == -300);
                const NetObject& so = world.objects[700];
                assert(so.moved && std::fabs(so.pos[0] - 101) < 1e-4f && std::fabs(so.pos[1] - 18) < 1e-4f && std::fabs(so.pos[2] + 297) < 1e-4f);
                assert(world.players[4].score == -7 && world.players[4].deaths == 3 && world.objects.count(901) && world.objects[901].hidden);
                assert(world.updates_read == 2 && world.updates_skipped == 0);
                GhostUpdate gu;
                BitWriter fa;
                fa.u(3, 2), fa.u(17, 6), fa.u(1, 2);  // a gun of 30 rounds and one magazine: 6 bits and 2
                BitReader fr(fa.bytes());
                assert(read_firearm(fr, 30, 1, gu) && gu.find(1)->v[0] == 17 && gu.find(2)->v[0] == 1 && fr.at() == 10);
                assert(known_parts("t34-85")->size() == 10 && !known_parts("tiger"));
            }
            Bytes cut(wire.begin(), wire.begin() + 20);
            assert(!read_payload(cut, got));  // a payload cut short is refused, not half believed
        }

        {  // the master's list: the greeting's word, the request's shape, a plain list with an entry that looks like the end
            assert(master_challenge("\\basic\\\\secure\\ABCDEF") == "ABCDEF" && master_challenge("\\basic\\").empty());
            const std::string v = master_validate("ABCDEF", "HpWx9z");
            assert(v.size() == 8 && v == master_validate("ABCDEF", "HpWx9z") && v != master_validate("ABCDEG", "HpWx9z") && v != master_validate("ABCDEF", "HpWx9y"));
            for (char ch : v) assert(std::isalnum(static_cast<unsigned char>(ch)) || ch == '+' || ch == '/');
            assert(master_request("ABCDEF") == "\\gamename\\bfield1942\\enctype\\0\\validate\\" + v + "\\final\\\\queryid\\1.1\\\\list\\cmp\\gamename\\bfield1942\\final\\");
            std::string list("\xC0\x00\x02\x01\x59\xD8", 6);  // 192.0.2.1:23000, an address kept for examples
            list += std::string("\\fina\x01", 6);               // an entry whose bytes begin like the end mark
            std::vector<MasterEntry> ms;
            assert(!read_master_list(list, ms) && ms.empty());
            list += "\\final\\";
            assert(read_master_list(list, ms) && ms.size() == 2 && ms[0].ip == 0xC0000201 && ms[0].port == 23000);
        }

        // the transport's layouts, byte for byte as tools/test_bfnet.py builds them
        Packet p;
        p.seq = 5, p.ack = 9, p.type = kData, p.ackbits = 0xFFFFFFFF, p.payload = {'a', 'b', 'c'};
        const unsigned h = 5 | 9 << 6 | 15 << 12;
        assert((write(p) == Bytes{0, static_cast<uint8_t>(h), static_cast<uint8_t>(h >> 8), 255, 255, 255, 255, 3, 0, 'a', 'b', 'c'}));
        Bytes bad = write(p);
        bad[7] = 4;
        Packet q;
        assert(read(write(p), q) && q.seq == 5 && q.ack == 9 && q.payload == p.payload && !read(bad, q));
        p = Packet{}, p.type = kPing, p.seq = 1, p.ack = 2, p.clock = 3032, p.flag = 1;
        assert(write(p).size() == 13 && read(write(p), q) && q.clock == 3032 && q.flag == 1);
        p = Packet{}, p.type = kPong, p.echo = 3032, p.clock = 81303;
        assert(write(p).size() == 17 && read(write(p), q) && q.echo == 3032 && q.clock == 81303);
        p = Packet{}, p.type = kConnect, p.text = "secret";
        const Bytes ask = write(p);
        assert(ask.size() == 84 && ask[0] == 1 && ask[8] == 0x02 && ask[9] == 0x10 && ask[12] == 0x4a && ask[16] == 's' && read(ask, q) && q.type == kConnect && q.text == "secret");
        p = Packet{}, p.type = kDisconnect, p.reason = 13;
        assert(write(p).size() == 524 && read(write(p), q) && q.reason == 13);
        p = Packet{}, p.type = kAccepted, p.given = 3, p.clock = 12650;
        assert(write(p).size() == 13 && read(write(p), q) && q.given == 3 && q.clock == 12650);
        p = Packet{}, p.type = kDenied, p.reason = 17;
        assert(write(p).size() == 16 && read(write(p), q) && q.reason == 17 && std::string(denied(17)) == "wrong password");

        {  // joining, against a stand-in server with no socket: the order of the original's client, a lost packet, blocks out of order
            Session s;
            std::vector<Bytes> wire;
            s.link.send = [&](const Bytes& d) { wire.push_back(d); };
            s.name = "Tester", s.key = "ABCDEFGHIJKLMNOPQRSTUV", s.objects_crc = 0x11111111, s.random = 0x00012345;
            uint32_t now = 1000;
            uint8_t sseq = 0;
            auto serve = [&](const std::vector<Event>& ev, int block, uint8_t ack, uint32_t bits) {
                Packet d;
                d.id = 3, d.type = kData, d.seq = ++sseq, d.ack = ack, d.ackbits = bits;
                Payload pl;
                pl.block = block, pl.events = ev;
                d.payload = write_payload(pl);
                const Bytes b = write(d);
                s.got(b.data(), b.size(), now);
            };
            auto last = [&](Payload& pl) {  // the client's newest data packet
                Packet k;
                assert(!wire.empty() && read(wire.back(), k) && k.type == kData);
                pl = Payload{};
                assert(read_payload(k.payload, pl));
                return k.seq;
            };
            s.open("", now);
            assert(s.stage() == Session::kAsking && wire.size() == 1);
            p = Packet{}, p.type = kAccepted, p.given = 3, p.clock = 500;
            const Bytes acc = write(p);
            s.got(acc.data(), acc.size(), now);
            assert(s.stage() == Session::kJoining && wire.size() == 2);
            Payload pl;
            s.tick(now += 40);  // first: the connection type (0), then the player is asked for, by name, in block 0
            assert(last(pl) == 1 && pl.block == 0 && pl.events.size() == 2 && pl.events[0].id == 15 && pl.events[0].n(0) == 0);
            assert(pl.events[1].id == 8 && pl.events[1].text(9) == "Tester" && pl.events[1].n(3) == 0);
            serve({Event(26).bytes("bf1942").bytes("bf1942").bytes("bf1942"), Event(27).bytes("Stand-in"), Event(20).bytes("abcdefghi").num(-1).bytes("bf1942").bytes("")}, 0, 1, 1);
            assert(s.challenge().there && s.world.server == "Stand-in");
            s.tick(now += 40);  // the answer, in block 1
            const uint32_t mix = 'a' | 'b' << 8 | 'c' << 16 | static_cast<uint32_t>('d') << 24;
            assert(last(pl) == 2 && pl.block == 1 && pl.events.size() == 1 && pl.events[0].id == 21 && pl.events[0].text(0).size() == 72);
            assert(pl.events[0].text(0).substr(32, 8) == "00012345" && pl.events[0].n(1) == (kProgramCrc ^ mix) && pl.events[0].n(2) == (0x11111111u ^ mix) && pl.events[0].n(4) == -1);
            Event mine(8), level(54);
            mine.num(0).num(0).num(0).num(5).num(77).num(0).num(0).num(0).num(0).bytes("Tester");
            level.bytes("bf1942/levels/berlin/").bytes("conquest.con").num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0).num(0);
            Event other(8);
            other.num(0).num(0).num(1).num(2).num(78).num(0).num(0).num(0).num(0).bytes("Someone");
            serve({other, mine, level, Event(36).num(9)}, 1, 2, 3);
            assert(s.world.me == 5 && s.stage() == Session::kLoading && s.world.players.size() == 2 && s.world.level == "bf1942/levels/berlin/");
            assert(s.world.status != 9);  // what the server says after SetLevel waits for the load, as in the original
            s.tick(now += 40);  // only its own player is acknowledged
            assert(last(pl) == 3 && pl.block == 2 && pl.events.size() == 1 && pl.events[0].id == 17 && pl.events[0].n(0) == 5);
            uint32_t crc = 0;
            const std::string list = "game.addContentCrc32 BF1942 Midway GPM_CQ 1893336546\r\ngame.addContentCrc32 BF1942 berlin GPM_COOP 1561466945\r\ngame.addContentCrc32 BF1942 berlin GPM_CQ 3012360078\r\n";
            assert(content_crc(list, s.world.level, s.world.mode, crc) && crc == 3012360078u && content_crc(list, "Berlin", "GPM_COOP", crc) && crc == 1561466945u);
            assert(!content_crc(list, "berlin", "ctf.con", crc));
            s.loaded(3012360078u);
            assert(s.stage() == Session::kWaiting && s.world.status == 9);
            s.tick(now += 40);  // the level's acknowledgement: its checksum mixed with the word
            assert(last(pl) == 4 && pl.block == 3 && pl.events[0].id == 2 && pl.events[0].n(0) == (mix ^ 3012360078u));
            // the server has packets 1, 2 and 4, not 3: block 2 goes again under its own number, before anything new
            s.say(Event(51));
            now += 300;
            serve({Event(36).num(3)}, 2, 4, 0xD);
            assert(s.world.status == 3);
            const size_t before = wire.size();
            s.tick(now += 40);
            assert(wire.size() == before + 1 && last(pl) == 5 && pl.block == 2 && pl.events[0].id == 17 && s.blocks_again() == 1);
            s.tick(now += 40);
            assert(last(pl) == 6 && pl.block == 4 && pl.events[0].id == 51);
            // the server's block 4 before its block 3: taken in the server's order
            std::vector<int> order;
            s.seen = [&](const Event& e) { order.push_back(e.id); };
            serve({Event(52).num(600).num(601)}, 4, 6, 0x3F);
            assert(order.empty() && s.stage() == Session::kWaiting);
            serve({Event(24).num(1)}, 3, 6, 0x3F);
            assert(order.size() == 2 && order[0] == 24 && order[1] == 52 && s.stage() == Session::kIn && s.world.rounds == 1);
            serve({Event(24).num(1)}, 3, 6, 0x3F);  // the same block again: not taken twice
            assert(s.blocks_dropped() == 1 && s.world.rounds == 1);
            s.tick(now += 40);
            assert(last(pl) == 7 && pl.block == 5 && pl.events.size() == 1 && pl.events[0].id == 53);
            // in the game: the team, the spawn request, and the last three actions in every packet
            s.team(2), s.spawn(3, 1);
            s.tick(now += 40);
            assert(last(pl) == 8 && pl.events.size() == 2 && pl.events[0].id == 57 && pl.events[0].n(0) == 2 && pl.events[1].id == 47 && pl.events[1].n(0) == 3 && pl.events[1].n(1) == 1 && pl.actions.empty());
            Session::Input in;
            s.act(in);
            s.tick(now += 40);
            assert(last(pl) == 9 && pl.events.empty() && pl.actions.size() == 1 && pl.first_frame == 0 && pl.actions[0].v[3] == 2047 && pl.actions[0].w == 0);
            in.throttle = 1, in.look_x = -16, in.yaw = 99, in.buttons = Session::kFire | Session::kAltFire | Session::kCrouch;
            for (int i = 0; i < 4; ++i) s.act(in), s.tick(now += 40);
            assert(last(pl) == 13 && pl.actions.size() == 3 && pl.first_frame == 2 && pl.actions[2].v[3] == 2175 && pl.actions[2].v[4] == 0 && pl.actions[2].v[0] == 4095 && pl.actions[2].w == 0x208001u);
            const size_t quiet = wire.size();
            s.tick(now += 40);  // nothing new: nothing sent
            assert(wire.size() == quiet);
        }

#ifndef __vita__  // sockets: the PC only (the Vita's own are not written yet)
        // a client against a stand-in server over real UDP on this machine: accepted, pinged, data both ways, a lost
        // and a late packet, then the server's goodbye
        Udp server, client;
        assert(server.ok() && client.ok());
        Address to, from;
        assert(Address::parse("127.0.0.1", server.port(), to) && to.text() == "127.0.0.1:" + std::to_string(server.port()));
        Connection c;
        std::vector<Bytes> came;
        c.send = [&](const Bytes& d) { client.send(to, d.data(), d.size()); };
        c.data = [&](const Bytes& d) { came.push_back(d); };
        uint32_t now = 1000;
        auto pump = [&](std::vector<Packet>* at_server) {  // what is on the wire, both ways, until it is quiet
            Bytes d;
            for (int idle = 0; idle < 3;) {
                bool any = false;
                while (server.recv(from, d)) {
                    Packet in;
                    assert(read(d, in));
                    if (at_server) at_server->push_back(in);
                    any = true;
                }
                Address f2;
                while (client.recv(f2, d)) c.got(d.data(), d.size(), now), any = true;
                idle = any ? 0 : idle + 1;
                if (!any) usleep(2000);
            }
        };
        auto serve = [&](const Packet& out) {
            const Bytes d = write(out);
            server.send(from, d.data(), d.size());
        };
        std::vector<Packet> got;
        assert(!c.write_data({1}));
        c.open("", now);
        pump(&got);
        assert(c.state() == Connection::kAsking && got.size() == 1 && got[0].type == kConnect);
        now += 1000, c.tick(now), pump(&got);  // no answer: it asks again
        assert(got.size() == 2 && got[1].type == kConnect);
        p = Packet{}, p.type = kAccepted, p.given = 4, p.clock = 500;
        got.clear(), serve(p), pump(&got);
        assert(c.state() == Connection::kOpen && c.id() == 4 && got.size() == 1 && got[0].type == kAcknowledge && got[0].id == 4);
        got.clear(), c.tick(now), pump(&got);  // its first ping
        assert(got.size() == 1 && got[0].type == kPing && got[0].clock == now && got[0].flag == 0);
        p = Packet{}, p.id = 4, p.type = kPong, p.echo = now, p.clock = 600;
        now += 35, serve(p), pump(nullptr);
        assert(c.ping_ms() == 35);
        p = Packet{}, p.id = 4, p.type = kPing, p.clock = 777;
        got.clear(), serve(p), pump(&got);
        assert(got.size() == 1 && got[0].type == kPong && got[0].echo == 777 && got[0].clock == now);
        auto block = [&](uint8_t seq, uint8_t value) {
            Packet d;
            d.id = 4, d.type = kData, d.seq = seq, d.payload = {value};
            serve(d), pump(nullptr);
        };
        block(1, 10), block(2, 20), block(2, 20), block(4, 40), block(3, 30);  // one twice, one late
        assert(came.size() == 4 && came[2] == Bytes{40} && came[3] == Bytes{30} && c.lost() == 0);
        got.clear();
        assert(c.write_data({7, 8}) && c.write_data({9}));
        pump(&got);
        assert(got.size() == 2 && got[0].seq == 1 && got[1].seq == 2 && got[1].ack == 4 && got[1].ackbits == 0xF && got[0].payload == (Bytes{7, 8}) && got[1].id == 4);
        for (int k = 5; k <= 64; ++k) block(static_cast<uint8_t>(k & 63), 1);  // the sequence wraps at 64
        assert(came.size() == 64 && c.lost() == 0);
        block(3, 1);  // three missing
        assert(came.size() == 65 && c.lost() == 2);
        p = Packet{}, p.id = 4, p.type = kDisconnect, p.reason = 22, p.text = "bye";
        serve(p), pump(nullptr);
        assert(c.state() == Connection::kClosed && c.why() == 22 && c.message() == "bye" && !c.write_data({1}));
        // refused, and no answer at all
        c.open("x", now), pump(&got);
        p = Packet{}, p.type = kDenied, p.reason = 2;
        serve(p), pump(nullptr);
        assert(c.state() == Connection::kClosed && c.why() == 2 && c.message() == "the server is full");
        c.open("", now);
        for (int i = 0; i < 6; ++i) now += 1000, c.tick(now);
        assert(c.state() == Connection::kClosed && c.message() == "no answer from the server");
        pump(nullptr);
#endif
    }
    // The server's template numbers: from 1, the level's Init.con first, then objects/ by whole path; a second
    // create of a name gets no number and changes nothing, except the level's own, which takes the first's place.
    {
        Vfs vfs;
        auto file = [&](const char* path, const std::string& text) { vfs.add(path, std::vector<uint8_t>(text.begin(), text.end())); };
        file("bf1942/game/init.con", "\n");
        file("objects/b/objects.con", "ObjectTemplate.create Bundle Bb\nObjectTemplate.create Bundle Shared\nObjectTemplate.setHasCollisionPhysics 1\n");
        file("objects/a/objects.con", "ObjectTemplate.create Bundle Aa\nObjectTemplate.create SimpleObject Shared\n");
        file("objects/a/readme.txt", "ObjectTemplate.create Bundle Never\n");
        file("bf1942/levels/t/init.con", "ObjectTemplate.create Bundle Sun\nObjectTemplate.create Bundle Bb\n");
        file("bf1942/levels/t/conquest.con", "\n");
        file("bf1942/levels/t/staticobjects.con", "\n");
        Con con(vfs);
        con.load_game();
        assert(con.numbered.size() == 3 && con.recreated.size() == 1 && lower(con.templates["objecttemplate"]["shared"].type) == "simpleobject");
        assert(con.templates["objecttemplate"]["shared"].props.empty());  // the refused create's lines changed nothing
        con.load_level("t", "conquest");
        const std::vector<std::string>& names = con.server_templates();
        assert(names.size() == 5 && names[1] == "sun" && names[2] == "bb" && names[3] == "aa" && names[4] == "shared");
        assert(con.number_of("Shared") == 4 && con.number_of("nothing") < 1);
        std::string map, mode;
        net::level_names("bf1942/levels/Berlin/", "conquest.con", map, mode);
        assert(map == "berlin" && mode == "conquest");
        assert(net::key_from_text("\r\n  key: ABCD-1234-efgh \r\nnext line\n") == "ABCD1234efgh" && net::key_from_text(" \n").empty());
        net::level_names("BF1942/Levels/Wake", "GPM_COOP", map, mode);
        assert(map == "wake" && mode == "coop");
    }

    // An object the server stops telling about is switched off, not forgotten; its next update switches it on.
    {
        net::World w;
        w.apply(net::Event(7).num(40).num(700).num(1).real(10).real(20).real(30).real(0).real(0).real(0));
        net::Payload p;
        p.mask = 4;
        p.ghosts.push_back({3, 700, false, 0, 0});
        w.apply(p, net::Bytes(8, 0));
        assert(w.objects.count(700) && w.objects[700].hidden && w.objects[700].tmpl == 40 && w.objects[700].pos[1] == 20);
        p.ghosts[0] = {1, 700, false, 0, 0};
        w.apply(p, net::Bytes(8, 0));
        assert(!w.objects[700].hidden);
    }

    std::puts("engine tests ok");
    return 0;
}
