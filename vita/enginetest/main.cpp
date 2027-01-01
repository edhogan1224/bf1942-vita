// Runs the engine's real loaders and the Vita renderer on a made-up level (level.h), then the engine's own unit tests.
// Log: ux0:data/bf1942/engine.log. No game data.
#include <malloc.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>

#include "level.h"
#include "physics.h"
#include "render.h"
#include "render_vita.h"
#include "skinning_vita.h"
#include "sm.h"
#include "texture_vita.h"

extern "C" {
int sceAppMgrGrowMemory(SceSize size, int killMiniApps);  // exported, missing from the headers; needs DMR
unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;
}
// newlib's own prints through a stream of its own: name the failed check in the log.
extern "C" [[noreturn]] void __assert_func(const char* file, int line, const char* func, const char* expr) {
    std::fprintf(stderr, "ASSERT FAILED %s:%d %s: %s\n", file, line, func ? func : "", expr);
    std::fflush(stderr);
    sceKernelDelayThread(200000);
    sceKernelExitProcess(1);
    for (;;) {}
}
int engine_tests();  // upstream's test_engine.cpp, its main renamed

using namespace obf;

static float now_ms() {
    static const SceUInt64 t0 = sceKernelGetProcessTimeWide();
    return static_cast<float>(sceKernelGetProcessTimeWide() - t0) * 0.001f;
}
static FILE* g_log;
static void plog(const char* fmt, ...) {
    std::fprintf(g_log, "[%8.3f] ", static_cast<double>(now_ms()) / 1000);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_log, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}
static void log_memory(const char* when) {
    SceKernelFreeMemorySizeInfo f{};
    f.size = sizeof f;
    sceKernelGetFreeMemorySize(&f);
    struct mallinfo m = mallinfo();
    plog("[RAM] %s: engine heap %.1f MiB in use, %.1f peak, of %u | graphics pool %u of %u MiB in use | %d MiB outside | [VMEM] %u of %u MiB in use, %d outside", when,
         static_cast<double>(m.uordblks) / 1048576, static_cast<double>(m.arena) / 1048576, _newlib_heap_size_user >> 20,
         static_cast<unsigned>((vglMemTotal(VGL_MEM_RAM) - vglMemFree(VGL_MEM_RAM)) >> 20), static_cast<unsigned>(vglMemTotal(VGL_MEM_RAM) >> 20), f.size_user >> 20,
         static_cast<unsigned>((vglMemTotal(VGL_MEM_VRAM) - vglMemFree(VGL_MEM_VRAM)) >> 20), static_cast<unsigned>(vglMemTotal(VGL_MEM_VRAM) >> 20), f.size_cdram >> 20);
}
// Loading: keep the console awake and the screen alive.
static void busy() {
    static float last = -1000;
    if (now_ms() - last < 250) return;
    last = now_ms();
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    glClearColor(0.10f, 0.13f, 0.10f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    vglSwapBuffers(GL_FALSE);
}

// Keeps the frame just shown: the bridge's own capture is not always available.
static void save_frame(const char* name) {
    std::vector<uint8_t> px(960 * 544 * 4);
    glReadPixels(0, 0, 960, 544, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    std::string path = std::string("ux0:data/bf1942/") + name + ".rgba";
    if (FILE* f = std::fopen(path.c_str(), "wb")) std::fwrite(px.data(), 1, px.size(), f), std::fclose(f);
}

// One soldier, one core: the engine's own code against the Vita version, and whether they agree.
static void compare_skinning(const Vfs& vfs) {
    SmMesh mesh = sm_parse(vfs.read("standardmesh/man.sm"));
    const auto& mat = mesh.lods[0][0];
    const std::vector<uint32_t> idx = sm_triangles(mat);
    std::vector<float> base;
    for (size_t v = 0; v < mat.vertex_count(); ++v) {
        base.insert(base.end(), &mat.vertices[v * 8], &mat.vertices[v * 8] + 8);
        base.insert(base.end(), {0, 0});
    }
    Skeleton ske = ske_parse(vfs.read("animations/man.ske"));
    Skin skin = skn_parse(vfs.read("animations/man.skn"));
    Animation anim = baf_parse(vfs.read("animations/sway.baf"));
    auto map = skin_map(skin, base, 10);
    auto to_ske = bone_index(skin, ske);
    std::vector<uint32_t> weld(map.size());
    for (size_t v = 0; v < weld.size(); ++v)
        for (size_t w = 0; w <= v; ++w)
            if (!std::memcmp(&base[v * 10], &base[w * 10], 12)) { weld[v] = static_cast<uint32_t>(w); break; }
    FastSkin fast;
    fast.build(skin, map, to_ske, weld, base, idx, ske.size(), 1);
    BonePairs pairs = bone_pairs(ske, anim);
    std::vector<Mat4> local, world;
    std::vector<float> ref;
    float t_pose = 0, t_skin = 0, t_fpose = 0, t_fskin = 0, worst = 0;
    const int n = 50;
    for (int i = 0; i < n; ++i) {
        float frame = static_cast<float>(i) * 0.037f, a = now_ms();
        auto w = pose(ske, {&anim}, frame, false);
        float b = now_ms();
        skin_apply(skin, map, to_ske, w, base, 10, ref);
        float c = now_ms();
        pose_fast(ske, {{&anim, &pairs, frame}}, false, local, world);
        float d = now_ms();
        fast.deform(world);
        float e = now_ms();
        t_pose += b - a, t_skin += c - b, t_fpose += d - c, t_fskin += e - d;
        for (size_t v = 0; v < fast.out.size(); ++v)
            for (size_t k = 0; k < 3; ++k) worst = std::max(worst, std::fabs(fast.out[v].pos[k] - ref[v * 3 + k]));
    }
    // The GPU's version, worked out here as the shader does it.
    std::vector<Mat4> rest;
    pose_fast(ske, {}, false, local, rest);
    fast.deform(rest);
    GpuSkin gpu;
    bool ok = gpu.build(skin, map, to_ske, base, rest, fast.out);
    bool same_map = skin_map_fast(skin, base, 10) == map;
    float g_pos = 0, g_deg = 0, t_rows = 0;
    double sum_deg = 0;
    std::vector<float> rows;
    for (int i = 0; ok && i < n; ++i) {
        pose_fast(ske, {{&anim, &pairs, static_cast<float>(i) * 0.037f}}, false, local, world);
        fast.deform(world);
        float a = now_ms();
        for (int k = 0; k < 20; ++k) gpu.rows(world, rows);
        t_rows += (now_ms() - a) / 20;
        for (size_t v = 0; v < map.size(); ++v) {
            float p[3] = {}, q[3] = {};
            for (int k = 0; k < gpu.influences; ++k) {
                const uint8_t* at = &gpu.vertices[v * gpu.stride() + 8 + static_cast<size_t>(k) * 20];
                float inf[4];
                std::memcpy(inf, at, 16);
                float b = std::floor(inf[3] * 0.5f), w = inf[3] - b * 2;
                const float* m = &rows[static_cast<size_t>(b) * 12];
                const int8_t* nb = reinterpret_cast<const int8_t*>(at + 16);
                for (int c = 0; c < 3; ++c) {
                    p[c] += m[c * 4] * inf[0] + m[c * 4 + 1] * inf[1] + m[c * 4 + 2] * inf[2] + m[c * 4 + 3] * w;
                    q[c] += w * (m[c * 4] * static_cast<float>(nb[0]) + m[c * 4 + 1] * static_cast<float>(nb[1]) + m[c * 4 + 2] * static_cast<float>(nb[2]));
                }
            }
            const SkinVertex& f = fast.out[v];
            float dot = 0, la = 0, lb = 0;
            for (int c = 0; c < 3; ++c) {
                float x = static_cast<float>(f.nrm[c]);
                g_pos = std::max(g_pos, std::fabs(p[c] - f.pos[c])), dot += q[c] * x, la += q[c] * q[c], lb += x * x;
            }
            float deg = std::acos(std::clamp(dot / std::sqrt(std::max(la * lb, 1e-20f)), -1.0f, 1.0f)) * 57.29578f;
            g_deg = std::max(g_deg, deg), sum_deg += static_cast<double>(deg);
        }
    }
    plog("SKINNING on the GPU: %s, %d bone(s) per vertex, %u in use; CPU part %.4f ms; positions within %.6f m, normals within %.1f degrees (mean %.2f); fast matching %s", ok ? "possible" : "NOT POSSIBLE", gpu.influences,
         static_cast<unsigned>(gpu.palette.size()), static_cast<double>(t_rows / n), static_cast<double>(g_pos), static_cast<double>(g_deg), sum_deg / (static_cast<double>(n) * static_cast<double>(map.size())), same_map ? "agrees" : "DIFFERS");
    plog("SKINNING one soldier, one core (%u vertices, %u distinct points, %u triangles, %u bones):", static_cast<unsigned>(map.size()), static_cast<unsigned>(fast.points()), static_cast<unsigned>(idx.size() / 3), static_cast<unsigned>(ske.size()));
    plog("  engine: bones %.3f ms, points %.3f ms (its normals not included); Vita NEON version: bones %.3f ms, points and normals %.3f ms; largest difference %.6f m",
         static_cast<double>(t_pose / n), static_cast<double>(t_skin / n), static_cast<double>(t_fpose / n), static_cast<double>(t_fskin / n), static_cast<double>(worst));
}

// The folder functions the engine's archive loader uses (vfs.cpp), on the memory card.
static void check_files() {
    namespace fs = std::filesystem;
    const std::string root = "ux0:data/bf1942/tmp/files", deep = root + "/Mods/M/Archives/Sub";
    auto say = [](const char* what, bool ok) { plog("FILES %s: %s", what, ok ? "ok" : "FAILED"); };
    try {
        std::error_code ec;
        fs::create_directories(deep, ec);
        plog("FILES create_directories: %s", ec ? ec.message().c_str() : "ok");
        std::ofstream(root + "/Mods/M/Archives/a.rfa") << "12345";
        std::ofstream(deep + "/b.rfa") << "1234567";
        say("is_directory", fs::is_directory(root + "/Mods/M/Archives") && !fs::is_directory(root + "/Mods/M/Archives/a.rfa"));
        say("exists", fs::exists(deep + "/b.rfa") && !fs::exists(deep + "/c.rfa"));
        int n = 0, bytes = 0;
        for (auto& e : fs::recursive_directory_iterator(root + "/Mods/M/Archives")) {
            bool file = e.is_regular_file();
            plog("  found %s %s", e.path().c_str(), file ? "(file)" : "(folder)");
            if (file) ++n, bytes += static_cast<int>(fs::file_size(e.path()));
        }
        say("recursive_directory_iterator, file_size", n == 2 && bytes == 12);
        std::ifstream in(deep + "/b.rfa", std::ios::binary);
        std::string body((std::istreambuf_iterator<char>(in)), {});
        say("ifstream", body == "1234567");
        std::ifstream none(deep + "/c.rfa", std::ios::binary);
        say("a missing file fails to open", !none);
        std::string p = "ux0:data/bf1942/tmp";  // how many names may a path have after ux0:?
        for (int names = 4; names <= 16; ++names) {
            SceUID fd = sceIoOpen((p + "/f").c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
            if (fd >= 0) sceIoClose(fd), sceIoRemove((p + "/f").c_str());
            p += "/d";
            int dir = sceIoMkdir(p.c_str(), 0777);
            plog("  path with %d names: file 0x%08X, folder 0x%08X", names, static_cast<unsigned>(fd), static_cast<unsigned>(dir));
            if (fd < 0) break;
        }
    } catch (const std::exception& e) {
        plog("FILES FAILED: %s", e.what());
    }
}

struct Stage {
    const char* name;
    bool houses, trees;
    int men;
    bool effects, first_person;
};
static const Stage kStages[] = {{"ground, sky, water", false, false, 0, false, false},
                                {"+ 250 houses", true, false, 0, false, false},
                                {"+ 100 fences, 400 trees", true, true, 0, false, false},
                                {"+ 32 animated soldiers", true, true, 32, false, false},
                                {"64 animated soldiers", true, true, 64, false, false},
                                {"+ 60 smoke sprites, flashes, HUD, first person", true, true, 64, true, true}};

static void run() {
    float t = now_ms();
    Vfs vfs;
    testlevel::build(vfs, busy);
    plog("test level generated in %.0f ms (this part does not exist in the game)", static_cast<double>(now_ms() - t));
    log_memory("level files in memory");

    compare_skinning(vfs);
    eglSwapInterval(0, 0);  // the loading screen must not wait for the display
    t = now_ms();
    TerrainInfo info = testlevel::terrain();
    Heightmap hm = load_heightmap(vfs.read(info.heightmap + ".raw"), info.y_scale);
    Con con(vfs);
    testlevel::settings(con);
    std::vector<DrawItem> scene = testlevel::scene(hm);
    const std::vector<DrawItem> placed = scene;
    Renderer renderer(vfs, con, hm, info, scene, true);
    plog("renderer loaded in %.0f ms: %u textures, %.1f MiB; meshes and ground %.1f MiB", static_cast<double>(now_ms() - t), static_cast<unsigned>(g_texture_count),
         static_cast<double>(g_texture_bytes) / 1048576, static_cast<double>(g_render_stats.mesh_bytes) / 1048576);
    const RenderStats& r = g_render_stats;
    plog("  ground %.0f ms, soldiers %.0f, other meshes %.0f, shaders %.0f (%u from the card, %u compiled); textures are %.0f of it, %.0f of that building mips and compressing",
         static_cast<double>(r.load_ground), static_cast<double>(r.load_soldiers), static_cast<double>(r.load_meshes), static_cast<double>(r.load_shaders), r.shaders_cached, r.shaders_compiled,
         static_cast<double>(r.load_textures), static_cast<double>(r.load_encode));
    plog("  %u skinned shapes bent by the GPU", r.gpu_skinned);
    log_memory("after load");

    const size_t houses = testlevel::kHouses, trees = houses + testlevel::kFences + testlevel::kTrees, men = trees + testlevel::kMen, hands = men;
    const std::string smoke = "texture/smoke", flash_mesh = "standardmesh/flash.sm";
    float clock = 0;
    auto height = [&](float x, float z) {
        return hm.height(std::clamp(static_cast<int>(z / 4 + 0.5f), 0, hm.n - 1), std::clamp(static_cast<int>(x / 4 + 0.5f), 0, hm.n - 1));
    };
    const Mat4 away = translate(-1e5f, 0, -1e5f);
    for (const Stage& st : kStages)
        for (int capped = 1; capped >= 0; --capped) {
            eglSwapInterval(0, capped ? 2 : 0);
            clock = 0;  // the same drive for every measurement
            double pose_ms = 0;
            const int warm = 30, frames = 240;
            SceKernelSystemInfo s0{};
            s0.size = sizeof s0;
            SceKernelSystemInfo s1 = s0;
            float start = 0, last = now_ms(), cpu = 0, worst = 0;
            int late = 0;
            double draws = 0, tris = 0, objects = 0;
            for (int f = 0; f < warm + frames; ++f) {
                sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
                float b = now_ms(), dt = std::min((b - last) / 1000, 0.1f);
                if (f == warm) start = b, sceKernelGetSystemInfo(&s0);
                if (f > warm) worst = std::max(worst, b - last), late += b - last > 34.5f;
                last = b, clock += dt;
                // camera: along the road at 12 m/s, turning its head
                Camera cam;
                cam.x = 420 + std::fmod(clock * 12, 900.0f), cam.z = testlevel::road_z(cam.x), cam.y = height(cam.x, cam.z) + 6;
                cam.yaw = 1.5708f + 0.7f * std::sin(clock * 0.25f), cam.pitch = -0.1f;
                for (size_t i = 0; i < scene.size(); ++i) {
                    bool on = i < houses ? st.houses : i < trees ? st.trees : i < men ? static_cast<int>(i - trees) < st.men : st.first_person;
                    if (i < trees) scene[i].world = on ? placed[i].world : away;
                    else if (i < men) {  // soldiers walk ahead of the camera
                        float x = cam.x + 8 + static_cast<float>(i - trees) * 2.2f, z = testlevel::road_z(x) + static_cast<float>((i * 7) % 9) - 4;
                        scene[i].world = on ? translate(x, height(x, z), z) * rotation_ypr(static_cast<float>(i * 37 % 360), 0, 0) : away;
                    }
                }
                const float fx = std::sin(cam.yaw) * std::cos(cam.pitch), fy = std::sin(cam.pitch), fz = std::cos(cam.yaw) * std::cos(cam.pitch);
                std::vector<SoldierView> views;
                scene[hands].world = away;
                if (st.first_person) {  // the arms' stand-in: a body held 1 m ahead, low and to the right
                    const float rx = std::cos(cam.yaw), rz = -std::sin(cam.yaw);
                    scene[hands].world = translate(cam.x + fx * 1.0f + rx * 0.45f, cam.y + fy * 1.0f - 1.9f, cam.z + fz * 1.0f + rz * 0.45f);
                    SoldierView v;
                    v.first = hands, v.parts = 1, v.first_person = true, v.fov = 1.0f;
                    views.push_back(v);
                }
                std::vector<Sprite> sprites;
                std::vector<MeshParticle> flashes;
                std::vector<float> tracers;
                if (st.effects) {
                    for (int i = 0; i < 60; ++i) {
                        float age = std::fmod(clock * 0.4f + static_cast<float>(i) / 20, 1.0f), x = cam.x + 35 + static_cast<float>(i / 20) * 25, z = testlevel::road_z(x) + static_cast<float>(i / 20 * 12) - 12;
                        Sprite s{};
                        s.pos[0] = x + age * 3, s.pos[1] = height(x, z) + age * 14, s.pos[2] = z, s.size = 3 + age * 7, s.ratio = 1, s.rotation = static_cast<float>(i * 40);
                        s.rgba[0] = s.rgba[1] = s.rgba[2] = 0.45f, s.rgba[3] = 0.8f * (1 - age), s.texture = &smoke, s.frames = 1;
                        sprites.push_back(s);
                    }
                    for (int i = 0; i < 4; ++i) {
                        float x = cam.x + 15 + static_cast<float>(i) * 6, z = testlevel::road_z(x) + 3;
                        MeshParticle m{translate(x, height(x, z) + 1.4f, z) * rotation_ypr(90, 0, clock * 200), &flash_mesh, {1, 1, 1, 1}};
                        flashes.push_back(m);
                        tracers.insert(tracers.end(), {x + std::fmod(clock * 60, 40.0f), height(x, z) + 1.6f, z, 150, 0, 0});
                    }
                }
                renderer.draw(scene, cam, 960, 544, clock, false, tracers, views, sprites, flashes);
                if (st.effects) {
                    std::vector<HudQuad> hud;
                    hud.push_back({960 - 144, 16, 128, 128, 0, 0, 1, 1, {1, 1, 1, 0.9f}, "@minimap"});
                    hud.push_back({960 - 144 + cam.x / 16 - 3, 16 + cam.z / 16 - 3, 6, 6, -1, 0, 0, 0, {1, 0.2f, 0.1f, 1}});
                    hud.push_back({24, 500, 200, 18, -1, 0, 0, 0, {0, 0, 0, 0.5f}});
                    hud.push_back({26, 502, 150, 14, -1, 0, 0, 0, {0.3f, 0.8f, 0.3f, 0.9f}});
                    hud.push_back({24, 460, 64, 32, 0, 0, 1, 1, {1, 1, 0.6f, 1}});
                    renderer.hud(hud, 960, 544, "font/test.tga");
                }
                float e = now_ms();
                if (capped && f == warm - 10) save_frame(("shot" + std::to_string(&st - kStages)).c_str());
                vglSwapBuffers(GL_FALSE);
                if (f >= warm) cpu += e - b, draws += g_render_stats.draws, tris += g_render_stats.triangles, objects += g_render_stats.objects, pose_ms += static_cast<double>(g_render_stats.pose_ms);
            }
            float total = now_ms() - start;
            sceKernelGetSystemInfo(&s1);
            int load[4];
            for (int c = 0; c < 4; ++c) load[c] = std::clamp(100 - static_cast<int>(static_cast<float>(s1.cpuInfo[c].idleClock - s0.cpuInfo[c].idleClock) / (total * 10)), 0, 100);
            double avg = static_cast<double>(total) / frames, ac = static_cast<double>(cpu) / frames;
            if (capped) plog("STAGE %s | locked 30: avg %.2f ms, worst %.2f, %d of %d frames late %s", st.name, avg, static_cast<double>(worst), late, frames, late > 4 ? "[OVER BUDGET]" : "[within budget: not CPU-, GPU-, RAM-, VMEM- or bandwidth-bound]");
            else plog("  uncapped: avg %.2f ms, worst %.2f; main thread %.2f ms %s", avg, static_cast<double>(worst), ac, ac > avg * 0.9 ? "[CPU-bound, not GPU-bound: the main thread fills the frame]" : "[GPU-bound, not CPU-bound: the main thread waits for the GPU]");
            plog("  core load %d/%d/%d/%d %%; %.0f triangles, %.0f draws, %.0f objects per frame; posing soldiers %.2f ms", load[0], load[1], load[2], load[3], tris / frames, draws / frames, objects / frames, pose_ms / frames);
        }
    log_memory("after the drive");
}

int main() {
    sceIoMkdir("ux0:data/bf1942", 0777);
    sceIoMkdir("ux0:data/bf1942/tmp", 0777);
    g_log = std::fopen("ux0:data/bf1942/engine.log", "w");
    if (!g_log) sceKernelExitProcess(1);
    std::setvbuf(g_log, nullptr, _IOLBF, 4096);  // a failed assert ends the app without flushing
    // The engine's printf and fprintf(stderr) go to the same log. newlib keeps these pointers twice: per thread, and
    // in the global block that printf itself uses here.
    stdout = stderr = g_log;
    _impure_ptr->_stdout = _impure_ptr->_stderr = g_log;
    setenv("TMPDIR", "ux0:data/bf1942", 1);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000);
    int grow = sceAppMgrGrowMemory(16 << 20, 1);
    scePowerSetArmClockFrequency(444), scePowerSetBusClockFrequency(222), scePowerSetGpuClockFrequency(222), scePowerSetGpuXbarClockFrequency(166);
    plog("clocks: ARM %d, BUS %d, GPU %d, XBAR %d MHz (no overclock); DMR +16 MiB -> 0x%08X", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
         scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency(), static_cast<unsigned>(grow));
    // Left outside vitaGL's pool: claiming graphics memory takes about 1 s per 100 MiB, so take what is needed, not all.
    vglInitExtended(0, 960, 544, 106 * 1024 * 1024, SCE_GXM_MULTISAMPLE_4X);
    set_loading_hook(busy);
    set_shader_cache("ux0:data/bf1942/shaders");
    log_memory("after graphics start");
    check_files();
    log_memory("before the engine tests");
    float t = now_ms();
    try {
        plog("engine tests started: no further line from them means they passed or crashed");
        {
            Heightmap flat;
            flat.n = 32, flat.y_scale = 1, flat.h.assign(32 * 32, 256);
            struct mallinfo a = mallinfo();
            Physics one(flat, 128);
            plog("[RAM] one physics world: %.1f MiB", static_cast<double>(mallinfo().uordblks - a.uordblks) / 1048576);
        }
        int r = engine_tests();
        plog("ENGINE TESTS %s in %.0f ms", r == 0 ? "PASSED" : "FAILED", static_cast<double>(now_ms() - t));
    } catch (const std::exception& e) {
        plog("ENGINE TESTS FAILED: %s", e.what());
    }
    log_memory("after the engine tests");
    try {
        run();
        plog("RENDERER DONE");
    } catch (const std::exception& e) {
        plog("RENDERER FAILED: %s", e.what());
    }
    plog("DONE");
    std::fclose(g_log);
    sceKernelExitProcess(0);
    return 0;
}
