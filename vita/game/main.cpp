// The playable test: the real engine (soldiers, bots, weapons, conquest, vehicles, sounds) on a made-up battlefield
// (battle.h) or, with the owner's game files in ux0:data/bf1942/Mods, on the real maps; Vita controls and sound. Log: ux0:data/bf1942/play.log; settings: play.cfg.
// A file "selftest" beside it (seconds, soldiers, swap interval) makes the next start play by itself, measure and quit.
#include <malloc.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>

#include <cstring>

#include "app.h"
#include "audio_out.h"
#include "battle.h"
#include "big_battle.h"
#include "big_pad.h"
#include "briefing.h"
#include "game.h"
#include "ingame.h"
#include "jobs.h"
#include "menus.h"
#include "net_game.h"
#include "net_vita.h"
#include "jpeg_i420.h"
#include "pad.h"
#include "render.h"
#include "render_vita.h"
#include "setup_font.h"
#include "sound.h"
#include "texture_vita.h"
#include "background_vita.h"
#include "workers_vita.h"

extern "C" {
int sceAppMgrGrowMemory(SceSize size, int killMiniApps);  // exported, missing from the headers; needs DMR
unsigned int _newlib_heap_size_user = 174 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;
}
extern "C" [[noreturn]] void __assert_func(const char* file, int line, const char* func, const char* expr) {
    std::fprintf(stderr, "ASSERT FAILED %s:%d %s: %s\n", file, line, func ? func : "", expr);
    std::fflush(stderr);
    sceKernelDelayThread(200000);
    sceKernelExitProcess(1);
    for (;;) {}
}

using namespace obf;
#define DATA DATA_DIR "/"

float now_ms() {
    static const SceUInt64 t0 = sceKernelGetProcessTimeWide();
    return static_cast<float>(sceKernelGetProcessTimeWide() - t0) * 0.001f;
}
static FILE* g_log;
// The port's own two switches (not the original's), set in the pause menu, kept in port.cfg: larger textures (from the
// next battle on) and aim down sights (at once).
static bool g_use_hd = true, g_use_sights = true;
static void port_load() {
    if (FILE* f = std::fopen(DATA_DIR "/port.cfg", "r")) {
        int hd = 1, ads = 1;
        if (std::fscanf(f, "hd %d ads %d", &hd, &ads) == 2) g_use_hd = hd != 0, g_use_sights = ads != 0;
        std::fclose(f);
    }
}
static void port_save() {
    if (FILE* f = std::fopen(DATA_DIR "/port.cfg", "w")) std::fprintf(f, "hd %d ads %d\n", g_use_hd ? 1 : 0, g_use_sights ? 1 : 0), std::fclose(f);
}

void plog(const char* fmt, ...) {
    std::fprintf(g_log, "[%8.3f] ", static_cast<double>(now_ms()) / 1000);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_log, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}
void log_memory(const char* when) {
    SceKernelFreeMemorySizeInfo f{};
    f.size = sizeof f;
    sceKernelGetFreeMemorySize(&f);
    struct mallinfo m = mallinfo();
    plog("[RAM] %s: engine heap %.1f MiB in use, %.1f peak, of %u | graphics pool %u of %u MiB in use | %d MiB outside | [VMEM] %u of %u MiB in use, %d outside", when,
         static_cast<double>(m.uordblks) / 1048576, static_cast<double>(m.arena) / 1048576, _newlib_heap_size_user >> 20,
         static_cast<unsigned>((vglMemTotal(VGL_MEM_RAM) - vglMemFree(VGL_MEM_RAM)) >> 20), static_cast<unsigned>(vglMemTotal(VGL_MEM_RAM) >> 20), f.size_user >> 20,
         static_cast<unsigned>((vglMemTotal(VGL_MEM_VRAM) - vglMemFree(VGL_MEM_VRAM)) >> 20), static_cast<unsigned>(vglMemTotal(VGL_MEM_VRAM) >> 20), f.size_cdram >> 20);
}
static std::unique_ptr<LoadingScreen> g_loading_screen;
static void busy() {  // loading: keep the console awake and the screen alive
    if (g_loading_screen) return sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT), g_loading_screen->draw();
    static float last = -1000;
    if (now_ms() - last < 250) return;
    last = now_ms();
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    glClearColor(0.10f, 0.13f, 0.10f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    vglSwapBuffers(GL_FALSE);
}

// ---- settings and menu
struct Config {
    int team = 2, kit = 1, soldiers = 16, campaign = 0;
    std::string map = "-";  // -: the made-up battlefield
    std::string mod = "bf1942";  // or an expansion's folder: XPack1, XPack2
    void load() {
        if (FILE* f = std::fopen(DATA "play.cfg", "r")) {
            char m[64] = "-", g[64] = "bf1942";
            if (std::fscanf(f, "%d %d %d %63s %d %63s", &team, &kit, &soldiers, m, &campaign, g) < 3) *this = Config{};
            else map = m, mod = g;
            std::fclose(f);
        }
        team = std::clamp(team, 1, 2), kit = std::clamp(kit, 0, 4), soldiers = std::clamp(soldiers, 2, 64);
    }
    void save() const {
        if (FILE* f = std::fopen(DATA "play.cfg", "w")) std::fprintf(f, "%d %d %d %s %d %s\n", team, kit, soldiers, map.c_str(), campaign, mod.c_str()), std::fclose(f);
    }
};
static const char* kKits[] = {"Scout: rifle", "Assault: machine gun", "Anti-tank: rocket launcher", "Medic: submachine gun, medkit", "Engineer: submachine gun"};
static const int kSizes[] = {8, 16, 24, 32};

// Keeps the console awake while one long step runs (it suspends an app nobody touches after some 13 s).
static int awake(SceSize, void*) {
    for (;;) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT), sceKernelDelayThread(3000000);
}

// ---- pictures the app takes of itself
static FILE* g_film = nullptr;  // 480 x 272 RGB frames, bottom row first
static void grab(std::vector<uint8_t>& px) {
    px.resize(960 * 544 * 4);
    glReadPixels(0, 0, 960, 544, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}
void save_frame(const std::string& name) {
    std::vector<uint8_t> px;
    grab(px);
    if (FILE* f = std::fopen((DATA + name + ".rgba").c_str(), "wb")) std::fwrite(px.data(), 1, px.size(), f), std::fclose(f);
}
// The trailer's clips: every frame whole, as JPEG (full-range YCbCr 4:2:0, top row first), while the game's clock moves 1/30 s a frame.
static void film_whole(FILE* to) {
    static std::vector<uint8_t> px;
    static std::vector<uint8_t> yuv(960 * 544 * 3 / 2);
    grab(px);
    uint8_t *Y = yuv.data(), *U = Y + 960 * 544, *V = U + 480 * 272;
    for (size_t y = 0; y < 544; ++y) {
        const uint8_t* row = &px[(543 - y) * 960 * 4];
        for (size_t x = 0; x < 960; ++x) Y[y * 960 + x] = static_cast<uint8_t>((77 * row[x * 4] + 150 * row[x * 4 + 1] + 29 * row[x * 4 + 2] + 128) >> 8);
        if (y & 1) continue;
        const uint8_t* under = row - 960 * 4;
        for (size_t x = 0; x < 480; ++x) {
            const uint8_t *a = row + x * 8, *b = under + x * 8;
            const int r = a[0] + a[4] + b[0] + b[4], g = a[1] + a[5] + b[1] + b[5], bl = a[2] + a[6] + b[2] + b[6];
            U[y / 2 * 480 + x] = static_cast<uint8_t>(std::clamp(((-43 * r - 85 * g + 128 * bl + 512) >> 10) + 128, 0, 255));
            V[y / 2 * 480 + x] = static_cast<uint8_t>(std::clamp(((128 * r - 107 * g - 21 * bl + 512) >> 10) + 128, 0, 255));
        }
    }
    static jpeg_i420::Writer jpeg(92);  // whole frames took an hour a clip over the bridge
    const std::vector<uint8_t>& j = jpeg.encode(yuv.data(), 960, 544);
    if (to) std::fwrite(j.data(), 1, j.size(), to);
}
static std::string save_bug_report(const std::string& where);
static void film_frame() {
    static std::vector<uint8_t> px;
    static uint8_t small[480 * 272 * 3];  // straight to the card: the battle needs the memory
    grab(px);
    for (size_t y = 0; y < 272; ++y)
        for (size_t x = 0; x < 480; ++x)
            for (size_t k = 0; k < 3; ++k) {
                const uint8_t* p = &px[(y * 2 * 960 + x * 2) * 4 + k];
                small[(y * 480 + x) * 3 + k] = static_cast<uint8_t>((p[0] + p[4] + p[3840] + p[3844]) / 4);
            }
    if (!g_film) g_film = std::fopen(DATA "film.rgb", "wb");
    if (g_film) std::fwrite(small, 1, sizeof small, g_film);
}

// Plays by itself through the same buttons and sticks a hand would use.
struct SelfTest {
    float seconds = 0;
    float from[5] = {}; // a fixed camera instead of the player's eye: x, y, z, yaw, pitch (degrees), a third of a turn on after each picture
    bool fixed = false;
    float spawned = -1;
    bool chose = false;  // the spawn screen has been up
    float wall = 0;      // ride "hand": everything by touch, by a clock that runs in the menu too
    std::string snap;    // a picture wanted
    int hp = 0, hurts = 0, hits = 0, deaths = 0, dead_frames = 0;
    float weak = 0;  // "weak N": the player is kept at N health points at most, to see what a death shows
    unsigned strikes = 0;
    Pad hand(const HudInfo& h) {
        Pad p;
        wall += 1 / 30.0f;
        const float s = wall;
        auto touch = [&](float from, float len, float x, float y, float x1 = -1) {
            if (s >= from && s < from + len) p.touch = true, p.tx = x1 < 0 ? x : x + (x1 - x) * (s - from) / len, p.ty = y;
        };
        auto take = [&](float at, const char* name) { if (s >= at && s < at + 1 / 30.0f) snap = name; };
        touch(1, 0.12f, 60, 490), touch(2.5f, 0.5f, 400, 250, 700), take(3.3f, "hand-look");  // neither does anything now
        touch(4, 0.12f, 480, 530), take(4.5f, "hand-bar"), touch(4.8f, 0.12f, 367, 530), take(6.2f, "hand-pick");
        touch(7, 0.6f, 850, 110), take(8, "hand-map"), touch(8.5f, 0.12f, 480, 270);
        if (s >= 9.5f && s < 9.6f) p.buttons = SCE_CTRL_START;
        take(10.2f, "hand-pause"), touch(10.5f, 0.12f, 480, 190 + 4 * 40.0f + 15), take(11.2f, "hand-help"), touch(11.6f, 0.12f, 480, 270), touch(12.2f, 0.12f, 480, 206);
        take(15.5f, "hand-prompt"), touch(16, 0.12f, 880, 385), take(17.5f, "hand-jeep"), touch(18, 0.12f, 925, 340), take(19, "hand-seat"), touch(19.5f, 0.12f, 878, 340), take(20.2f, "hand-back");
        touch(21, 0.12f, 880, 385), take(22, "hand-out");
        if (s > 23) p.ly = -1, p.rx = std::fmod(s, 12.0f) < 1 ? 0.4f : 0;  // out into the battle, to be shot at
        return p;
    }
    // ride "arms": stands still, one shot, a reload, then a grenade in an arc, with pictures of each
    float armed = -1;
    Pad arms(const HudInfo& h) {
        Pad p;
        wall += 1 / 30.0f;
        const float s = wall;
        auto take = [&](float at, const char* name) { if (s >= at && s < at + 1 / 30.0f) snap = name; };
        if (s < 1) p.ry = -0.12f;
        if (s > 2 && s < 2.1f) p.buttons = SCE_CTRL_RTRIGGER;
        take(1.8f, "arms-aim"), take(2.15f, "arms-shot"), take(3.5f, "arms-bolt"), take(4.0f, "arms-bolt2");
        if (s > 6 && s < 6.1f) p.buttons = SCE_CTRL_SQUARE;
        take(6.8f, "arms-rel1"), take(7.6f, "arms-rel2"), take(8.4f, "arms-rel3"), take(9.2f, "arms-rel4");
        if ((s > 1.0f && s < 1.1f) || (s > 1.62f && s < 1.7f)) p.buttons = SCE_CTRL_LTRIGGER;  // to the eye and back
        take(1.5f, "arms-sights");
        if (s < 12) return p;
        const bool grenade = lower(h.weapon).find("grenade") != std::string::npos;
        if (armed < 0) {
            if (grenade) armed = s;
            else if (std::fmod(s, 1.0f) < 0.1f) p.buttons = SCE_CTRL_RIGHT;
            return p;
        }
        const float g = s - armed - 1.5f;
        if (g > 0 && g < 1.2f) p.buttons = SCE_CTRL_RTRIGGER;
        auto shot = [&](float at, const char* name) { if (g >= at && g < at + 1 / 30.0f) snap = name; };
        shot(-0.2f, "gren-hold"), shot(0.9f, "gren-back"), shot(1.7f, "gren-fly1"), shot(2.1f, "gren-fly2"), shot(2.6f, "gren-fly3"), shot(3.3f, "gren-fly4"), shot(4.45f, "gren-bang");
        return p;
    }
    // ride "sights": every 2.4 s the next weapon, raised to the eye and pictured ("aim0", "aim1", ...), then lowered
    Pad sights(const HudInfo& h) {
        Pad p;
        wall += 1 / 30.0f;
        const int step = static_cast<int>(wall / 2.4f);
        const float s = wall - step * 2.4f;
        if (step > 0 && s < 0.1f) p.buttons = SCE_CTRL_RIGHT;
        if ((s > 0.8f && s < 0.9f) || (s > 1.6f && s < 1.7f)) p.buttons = SCE_CTRL_LTRIGGER;
        if (step < 6 && s >= 1.4f && s < 1.4f + 1 / 30.0f) snap = "aim" + std::to_string(step), plog("AIM %d: %s", step, h.weapon.c_str());
        return p;
    }
    // ride "report": opens the pause menu, goes down to "Save a bug report" and presses it, with pictures
    Pad report_row() {
        Pad p;
        wall += 1 / 30.0f;
        const float s = wall;
        auto at = [&](float t, unsigned b) { if (s >= t && s < t + 0.07f) p.buttons = b; };
        auto take = [&](float t, const char* name) { if (s >= t && s < t + 1 / 30.0f) snap = name; };
        at(1.0f, SCE_CTRL_START);
        for (int k = 0; k < 5; ++k) at(1.15f + 0.15f * static_cast<float>(k), SCE_CTRL_DOWN);  // the self-test shuts the menu after two seconds
        take(2.0f, "report1"), at(2.2f, SCE_CTRL_CROSS), take(3.6f, "report2"), at(5.0f, SCE_CTRL_START), take(5.5f, "report3");
        return p;
    }
    // ride "pause": opens the pause menu, moves to the larger-textures switch, turns it off and on again, with pictures
    Pad pause_menu() {
        Pad p;
        wall += 1 / 30.0f;
        const float s = wall;
        auto at = [&](float t, unsigned b) { if (s >= t && s < t + 0.07f) p.buttons = b; };
        auto take = [&](float t, const char* name) { if (s >= t && s < t + 1 / 30.0f) snap = name; };
        at(1.0f, SCE_CTRL_START), take(1.4f, "pause1"), at(1.6f, SCE_CTRL_UP), at(1.9f, SCE_CTRL_UP), take(2.2f, "pause2");
        at(2.4f, SCE_CTRL_RIGHT), take(2.7f, "pause3"), at(2.85f, SCE_CTRL_RIGHT);
        return p;
    }
    float film_from = -1, film_len = 0, pan = 0;  // the trailer: from this second on every frame is kept; a fixed camera turns (degrees a second)
    int film_hud = 1;
    float orbit[6] = {};  // a camera circling a place: its x, z, the radius, the camera's height above it, the first angle, degrees a second
    bool circling = false;
    // orbit with x = 0: the camera finds the fighting itself, the place with the most shots within 40 m in the last 4 s, and glides there
    struct Shot { float x, z, at; };
    std::vector<Shot> heard;
    float hot[2] = {0, 0}, want[2] = {0, 0};
    void hear(float x, float z, float now) {
        heard.push_back({x, z, now});
        while (!heard.empty() && heard.front().at < now - 4) heard.erase(heard.begin());
        return;  // the crowd leads now (Game::crowd); the shots are kept for a later use
        size_t best = 0, most = 0;
        for (size_t i = 0; i < heard.size(); ++i) {
            size_t n = 0;
            for (const Shot& o : heard) n += std::hypot(o.x - heard[i].x, o.z - heard[i].z) < 40;
            if (n > most) most = n, best = i;
        }
        float cx = 0, cz = 0, n = 0;
        for (const Shot& o : heard)
            if (std::hypot(o.x - heard[best].x, o.z - heard[best].z) < 40) cx += o.x, cz += o.z, ++n;
        want[0] = cx / n, want[1] = cz / n;
    }
    void glide(float dt) {
        if (want[0] == 0 && want[1] == 0) return;
        const float k = hot[0] == 0 && hot[1] == 0 ? 1.0f : std::min(dt / 3, 1.0f);
        hot[0] += (want[0] - hot[0]) * k, hot[1] += (want[1] - hot[1]) * k;
    }
    char ride[64] = "";  // drives the nearest vehicle of that name instead: straight, round corners, its gun
    int swap = 2;
    bool on() const { return seconds > 0; }
    Pad pad(float t, const HudInfo& h, const Camera& cam, const battle::Site& site, int team) {
        Pad p;
        if (h.bare) chose = true;
        if (h.bare && !std::strcmp(ride, "hand")) {
            const float s = std::fmod(t, 4.0f);
            if (s > 2 && s < 2.12f) p.touch = true, p.tx = 860, p.ty = 517;
            return p;
        }
        if (!std::strcmp(ride, "hand") && chose) return hand(h);
        if (!std::strcmp(ride, "arms") && chose && !h.bare) return arms(h);
        if (!std::strcmp(ride, "sights") && chose && !h.bare) return sights(h);
        if (!std::strcmp(ride, "pause") && chose && !h.bare) return pause_menu();
        if (!std::strcmp(ride, "report") && chose && !h.bare) return report_row();
        if (ride[0] && !h.bare && chose) {
            if (spawned < 0) spawned = t;
            const float s = t - spawned;
            auto stick = [&](float x, float y) { p.lx = x, p.ly = y; };
            if (s > 1 && s < 2 && h.vehicle.empty()) p.buttons = std::fmod(s, 0.4f) < 0.2f ? SCE_CTRL_TRIANGLE : 0;
            else if (s > 2 && s < 8) stick(0, -1);
            else if (s >= 8 && s < 12) stick(0.71f, -0.71f);
            else if (s >= 12 && s < 14) stick(0, -1);
            else if (s >= 14 && s < 18) stick(-0.71f, -0.71f);
            else if (s >= 18 && s < 20) stick(0, 1);
            else if (s >= 20 && s < 26) p.rx = s < 24 ? 0.8f : 0, p.ry = s < 21 ? -0.3f : 0, p.buttons = s > 24 ? SCE_CTRL_RTRIGGER : 0;
            else if (s >= 26 && s < 26.12f) p.buttons = SCE_CTRL_TRIANGLE;
            else if (s > 26) p.buttons = std::fmod(t, 1.0f) < 0.5f ? SCE_CTRL_RTRIGGER : 0;
            return p;
        }
        auto steer = [&](float x, float z) { return std::remainder(std::atan2(x - h.map_x, z - h.map_z) - cam.yaw, 6.2831853f); };
        auto dist = [&](float x, float z) { return std::hypot(x - h.map_x, z - h.map_z); };
        auto press = [&](float at, unsigned b) { if (t >= at && t < at + 0.12f) p.buttons |= b; };
        const battle::Flag &mid = site.flags[1], &enemy = site.flags[team == 1 ? 2 : 0];
        const float* jeep = site.jeep[team - 1];
        const bool riding = !h.vehicle.empty();
        auto go = [&](float x, float z) {
            const float e = steer(x, z);
            p.rx = std::clamp(e * 1.5f, -1.0f, 1.0f), p.ry = std::clamp(cam.pitch * 2 + 0.05f, -0.5f, 0.5f);
            if (std::fabs(e) < 0.8f) p.ly = -1;
        };
        const bool burst = std::fmod(t, 1.0f) < 0.55f;
        if (h.bare) {  // the spawn screen: another class and back, the board, then in
            const float s = std::fmod(t, 8.0f);
            auto at = [&](float from, unsigned b) { if (s >= from && s < from + 0.12f) p.buttons |= b; };
            at(1, SCE_CTRL_DOWN), at(1.5f, SCE_CTRL_RIGHT), at(2.2f, SCE_CTRL_UP), at(3, SCE_CTRL_TRIANGLE), at(4, SCE_CTRL_TRIANGLE), at(5, SCE_CTRL_CROSS);
            return p;
        }
        if (t < 2) p.rx = t < 1 ? 0.5f : -0.5f;
        else if (t < 34 && riding) {
            const float e = steer(mid.x, mid.z);
            p.lx = std::clamp(e * 2, -1.0f, 1.0f), p.ly = dist(mid.x, mid.z) > 45 ? -0.8f : 0;
            if (t > 10 && dist(mid.x, mid.z) < 35) press(std::floor(t) + 0.5f, SCE_CTRL_TRIANGLE);
        } else if (t < 14) {
            go(jeep[0], jeep[1]);
            if (dist(jeep[0], jeep[1]) < 5) p.ly = 0, press(std::floor(t), SCE_CTRL_TRIANGLE);
        } else if (riding) press(std::floor(t) + 0.5f, SCE_CTRL_TRIANGLE);
        else if (t < 44) go(mid.x, mid.z), p.buttons |= burst ? SCE_CTRL_RTRIGGER : 0;
        else if (t < 80) {
            p.rx = std::clamp(steer(enemy.x, enemy.z) * 1.5f, -1.0f, 1.0f);
            press(44.5f, SCE_CTRL_CIRCLE), press(48, SCE_CTRL_DOWN), press(52, SCE_CTRL_DOWN), press(52.6f, SCE_CTRL_CIRCLE), press(55, SCE_CTRL_LTRIGGER), press(61, SCE_CTRL_LTRIGGER), press(65, SCE_CTRL_SELECT), press(67, SCE_CTRL_SELECT);
            press(54, SCE_CTRL_RIGHT), press(58, SCE_CTRL_RIGHT), press(62, SCE_CTRL_LEFT), press(62.4f, SCE_CTRL_LEFT), press(64.5f, SCE_CTRL_SQUARE), press(67.5f, SCE_CTRL_CROSS), press(68.5f, SCE_CTRL_UP), press(69.5f, SCE_CTRL_RIGHT), press(73, SCE_CTRL_CROSS), press(74, SCE_CTRL_UP);
            if (t > 70) go(enemy.x, enemy.z);
            else if (burst && t > 45 && t < 64) p.buttons |= SCE_CTRL_RTRIGGER;
        } else {
            go(enemy.x, enemy.z), p.buttons |= burst ? SCE_CTRL_RTRIGGER : 0;
            press(90, SCE_CTRL_START), press(93, SCE_CTRL_START);
        }
        return p;
    }
};

struct Clock {  // where a frame's time goes
    const char* name;
    float sum = 0, worst = 0, last = 0;
};

// Shown when the player has no game files (and is not a self-test or a server join): the real game needs the owner's
// own Battlefield 1942 data, which the release does not ship. Drawn with the built-in font as solid quads, so it
// needs nothing from the card. This is what a fresh player sees instead of the made-up test rig (a dev rig only).
static void show_setup_screen(const Vfs& vfs) {
    static const char* const lines[] = {
        "BATTLEFIELD 1942",
        "PS VITA",
        "",
        "NO GAME FILES FOUND",
        "",
        "THIS PORT PLAYS YOUR OWN COPY OF",
        "BATTLEFIELD 1942. COPY THE GAME'S",
        "FILES INTO:",
        "",
        "UX0:DATA/BF1942/MODS/BF1942/",
        "",
        "THEN RESTART. PRESS START TO QUIT.",
    };
    const int n = static_cast<int>(sizeof lines / sizeof *lines);
    std::vector<HudQuad> quads;
    auto rect = [&](float x, float y, float w, float h, float r, float g, float b, float a) {
        HudQuad q;
        q.x = x, q.y = y, q.w = w, q.h = h, q.u0 = -1, q.v0 = 0, q.u1 = 0, q.v1 = 0;
        q.rgba[0] = r, q.rgba[1] = g, q.rgba[2] = b, q.rgba[3] = a;
        quads.push_back(q);
    };
    rect(0, 0, 960, 544, 0.07f, 0.09f, 0.07f, 1);  // the game's dark khaki background
    const float s = 3;                              // pixel size: an 8x8 glyph is 24 px tall
    const float adv = 6 * s, lh = 11 * s;           // advance between glyphs and between lines
    float y = (544 - n * lh) / 2;
    for (int li = 0; li < n; ++li, y += lh) {
        const std::string t = lines[li];
        const float x0 = (960 - static_cast<float>(t.size()) * adv) / 2;
        const bool head = li == 0;                  // the title a touch brighter
        for (size_t i = 0; i < t.size(); ++i) {
            int c = static_cast<unsigned char>(t[i]);
            if (c < kSetupFontLo || c >= kSetupFontHi) c = ' ';
            const unsigned char* rows = kSetupFont[c - kSetupFontLo];
            for (int ry = 0; ry < 8; ++ry)
                for (int cx = 0; cx < 8; ++cx)
                    if (rows[ry] & (0x80 >> cx))
                        rect(x0 + i * adv + cx * s, y + ry * s, s, s, head ? 0.95f : 0.86f, head ? 0.86f : 0.82f, head ? 0.55f : 0.70f, 1);
        }
    }
    Screen2D screen(vfs);
    for (;;) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        glClearColor(0.07f, 0.09f, 0.07f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        screen.draw(quads, 960, 544);
        vglSwapBuffers(GL_FALSE);
        SceCtrlData d{};
        sceCtrlPeekBufferPositive(0, &d, 1);
        if (d.buttons & SCE_CTRL_START) return;
        sceKernelDelayThread(16000);
    }
}

static int play() {
    Vfs::on_read = nullptr;
    Config cfg;
    cfg.load();
    Options options;
    SelfTest self;
    int crowd = 0;  // the self-test's number of soldiers, whatever the rules say
    if (FILE* f = std::fopen(DATA "selftest", "r")) {
        int n = 0;
        char m[64] = "-";
        cfg.campaign = 0, cfg.team = 2;
        if (std::fscanf(f, "%f %d %d %63s %d %d", &self.seconds, &n, &self.swap, m, &cfg.campaign, &cfg.team) < 1) self.seconds = 0;
        std::fscanf(f, " kit %d", &cfg.kit);  // 0 scout .. 4 engineer; the saved setting is left as it was
        float* v = self.from;
        self.fixed = std::fscanf(f, " view %f %f %f %f %f", v, v + 1, v + 2, v + 3, v + 4) == 5;
        if (!self.fixed) std::fscanf(f, " ride %63s", self.ride);
        if (float* o = self.orbit; !self.fixed && !self.ride[0] && std::fscanf(f, " orbit %f %f %f %f %f %f", o, o + 1, o + 2, o + 3, o + 4, o + 5) == 6) self.fixed = self.circling = true;
        std::fscanf(f, " film %f %f %d %f", &self.film_from, &self.film_len, &self.film_hud, &self.pan);
        std::fscanf(f, " weak %f", &self.weak);
        cfg.map = m, cfg.mod = "bf1942";
        if (const size_t cut = cfg.map.find('/'); cut != std::string::npos) cfg.mod = cfg.map.substr(0, cut), cfg.map.erase(0, cut + 1);  // XPack1/Anzio
        if (n > 1) cfg.soldiers = crowd = std::min(n, 64);
        cfg.team = std::clamp(cfg.team, 1, 2);
        std::fclose(f), sceIoRemove(DATA "selftest");
        plog("SELF-TEST: %.0f s on %s, %d soldiers, %s", static_cast<double>(self.seconds), cfg.map.c_str(), cfg.soldiers, self.swap ? "locked to 30" : "uncapped");
    }
    // A server to join: the battle is then the server's (GameOptions::net). Nothing in a release sets this: the
    // Multiplay pages' JOIN is closed in 1.0. Test builds only (BF_JOIN_FILE, tools/build.ps1 -JoinFile) read
    // ux0:data/bf1942/join.txt, "address port [team] [kit] [name]", once and remove it like the self-test's file.
    struct {
        bool on = false;
        net::Address to;
        char ip[64] = "", name[32] = "Player", extra[16] = "";
        int port = 14567;
        bool robot = false;  // a sixth word "robot" (tests): nobody at the buttons; see where the pad is read
    } join;
#ifdef BF_JOIN_FILE
    plog("TEST BUILD: join.txt is read (BF_JOIN_FILE); not a build to give out");
    if (FILE* f = std::fopen(DATA "join.txt", "r")) {
        const int n = std::fscanf(f, "%63s %d %d %d %31s %15s", join.ip, &join.port, &cfg.team, &cfg.kit, join.name, join.extra);
        join.robot = n >= 6 && !std::strcmp(join.extra, "robot");
        std::fclose(f), sceIoRemove(DATA "join.txt");
        join.on = n >= 1 && !self.on() && net::Address::parse(join.ip, static_cast<uint16_t>(join.port), join.to);
        cfg.team = std::clamp(cfg.team, 1, 2), cfg.kit = std::clamp(cfg.kit, 0, 4), cfg.campaign = 0, cfg.mod = "bf1942";
        plog("JOIN: %s port %d%s", join.ip, join.port, join.on ? "" : ": not an address (four numbers with dots), or a self-test is on");
    }
    auto join_again = [&join, &cfg] {  // the next start of the app joins the same server
        if (FILE* f = std::fopen(DATA "join.txt", "w")) std::fprintf(f, "%s %d %d %d %s %s\n", join.ip, join.port, cfg.team, cfg.kit, join.name, join.extra), std::fclose(f);
    };
#else
    auto join_again = [] {};  // no way into a server's battle in this build, so none back into it
#endif
    std::unique_ptr<NetLine> wire;  // before the game: it goes last
    std::string net_mode;
    uint32_t net_crc = 0;
    float t0 = now_ms();
    Vfs vfs;
    // QA: a file ux0:data/bf1942/setup-preview (no player would have one) shows the no-game-files screen with the
    // same empty-vfs path the real case uses, so the screen can be checked on-device without moving the owner's files.
    if (FILE* f = std::fopen(DATA "setup-preview", "r")) {
        std::fclose(f);
        plog("setup-preview present: showing the setup screen");
        show_setup_screen(vfs);
        return 0;
    }
    if (FILE* f = std::fopen((DATA "Mods/" + cfg.mod + "/init.con").c_str(), "r")) std::fclose(f);
    else cfg.mod = "bf1942";
    std::map<std::string, std::string> words;
    // A self-test leaves the player's campaign alone; an expansion keeps its own, as in the original.
    const bool extra = lower(cfg.mod) != "bf1942";
    const std::string home = self.on() ? DATA "test" : DATA_DIR, saves = extra ? home + "/" + cfg.mod : home;
    if (self.on()) sceIoMkdir(home.c_str(), 0777);
    if (extra) {  // the first time with the player's settings so far
        sceIoMkdir(saves.c_str(), 0777);
        FILE* to = std::fopen((saves + "/options.cfg").c_str(), "r");
        if (to) std::fclose(to);
        else if (FILE* from = std::fopen((home + "/options.cfg").c_str(), "r")) {
            char part[4096];
            const size_t n = std::fread(part, 1, sizeof part, from);
            std::fclose(from);
            if ((to = std::fopen((saves + "/options.cfg").c_str(), "w"))) std::fwrite(part, 1, n, to), std::fclose(to);
        }
    }
    SingleGame rules;
    Campaign war;
    std::error_code none;
    if (std::filesystem::is_directory(DATA "Mods/bf1942/Archives", none)) {  // the owner's game is there
        vfs.mount_mod(DATA_DIR, cfg.mod);
        // Larger textures (not the original's): the owner's pack made by tools/hd_pack.py, over the game's own.
        port_load();
        if (!g_use_hd) plog("larger textures: switched off in the pause menu");
        else if (std::filesystem::is_directory(DATA "hd/Archives", none)) {
            const size_t before = vfs.size();
            vfs.mount(DATA "hd");
            plog("larger textures: pack mounted (%u new names)", static_cast<unsigned>(vfs.size() - before));
        }
        plog("archives opened in %.0f ms: %u files", static_cast<double>(now_ms() - t0), static_cast<unsigned>(vfs.size()));
        words = lexicon_load(vfs);
        const bool again = sceIoRemove(DATA "again") >= 0, lists = self.on() && cfg.map == "lists", tour = self.on() && (cfg.map == "menu" || lists), begin = self.on() && (cfg.map == "start" || cfg.map == "war");  // again: the same battle, straight away
        if (tour || begin || (!self.on() && !again && !join.on)) {
            const MenuResult m = run_menu(vfs, words, saves, cfg.mod, options, begin ? (cfg.map == "war" ? 3 : 2) : lists ? 4 : tour);
            if (!m.mod.empty() && !self.on()) {  // another game: a fresh start with it, as the original
                cfg.mod = m.mod, cfg.map = "-", cfg.campaign = 0, cfg.save();
                return 1;
            }
            if (m.map.empty() || tour) return 0;
            cfg.map = m.map, cfg.team = std::clamp(m.team, 1, 2), cfg.campaign = m.campaign;
            if (!self.on()) cfg.save();
            eglSwapInterval(0, 0);
            log_memory("menu closed");
            t0 = now_ms();
        }
        Menu menu(vfs, words, "optionsnavigation");  // the options as saved
        menu.set("Campaign/Team", cfg.team);
        const Front front(menu, vfs, DATA_DIR, saves, cfg.mod);
        options = Options::from(front), rules = front.rules(cfg.campaign), war = front.current();
        if (cfg.campaign && war.team != cfg.team) war = Campaign::load(vfs, saves, cfg.team);
        if (cfg.campaign && !self.on()) {
            if (war.order.empty() || war.over()) return 1;  // nothing left to fight: the menu
            cfg.map = war.map();
        }
    }
    // No game files and nothing else to do: tell the player where to put them, never fall into the made-up test rig
    // (a dev rig only; a self-test or a server join is allowed to run without the owner's maps).
    if (!std::filesystem::is_directory(DATA "Mods/bf1942/Archives", none) && !self.on() && !join.on) {
        plog("no game files in " DATA "Mods/bf1942/Archives: showing the setup screen");
        show_setup_screen(vfs);
        return 0;
    }
    if (join.on) {
        const float j0 = now_ms();
        auto file = [](const char* path) {
            std::string d;
            if (FILE* f = std::fopen(path, "rb")) {
                char part[16384];
                for (size_t n; (n = std::fread(part, 1, sizeof part, f)) > 0;) d.append(part, n);
                std::fclose(f);
            }
            return d;
        };
        wire = std::make_unique<NetLine>(join.to);
        if (!wire->ready()) return plog("JOIN: %s", wire->why.c_str()), 1;
        const std::string key = net::key_from_text(file(DATA "cdkey.txt"));  // the owner's own, on the card; never logged
        std::string archive = file(DATA "Mods/bf1942/Archives/objects.rfa");
        if (key.empty() || archive.empty()) return plog("JOIN: %s", key.empty() ? "no key: the owner's key belongs in " DATA "cdkey.txt" : "objects.rfa could not be read"), 1;
        const uint32_t objects_crc = net::file_crc(reinterpret_cast<const uint8_t*>(archive.data()), archive.size());
        archive = std::string();
        if (!wire->open(join.name, key, objects_crc)) return plog("JOIN: %s", wire->why.c_str()), 1;
        plog("JOIN: asking %s as \"%s\" from %s", join.to.text().c_str(), join.name, net::net_own_address().c_str());
        while (wire->stage() != net::Session::kLoading && wire->stage() != net::Session::kClosed && now_ms() - j0 < 15000) busy(), sceKernelDelayThread(50000);
        // The levels' checksums the server compares: its own list, copied to the card. shortcut: the original works
        // them out from its level files; that routine is unread.
        const std::string list = file(DATA "contentCrc32.con");
        NetLine::Hold h(*wire);
        if (wire->s.stage() != net::Session::kLoading) return plog("JOIN: no level named after %.1f s: %s (%u packets out, %u in)", static_cast<double>(now_ms() - j0) / 1000, wire->s.link.message().c_str(), wire->sent, wire->got), 1;
        net::level_names(wire->s.world.level, wire->s.world.mode, cfg.map, net_mode);
        const bool known = net::content_crc(list, wire->s.world.level, wire->s.world.mode, net_crc);
        plog("JOIN: \"%s\" plays %s %s after %.1f s; ping %d ms%s", wire->s.world.server.c_str(), cfg.map.c_str(), net_mode.c_str(), static_cast<double>(now_ms() - j0) / 1000, wire->s.link.ping_ms(),
             known ? "" : "; no checksum for it in " DATA "contentCrc32.con: a server that checks will refuse");
        // shortcut: ours. The load's answer goes out now, not after the load as the original's does: the Vita takes
        // about two minutes over a level, and not every server program waits that long for the answer (measured
        // locally 2026-12-31); answered at once the client is let in and the server runs on. The number sent is
        // from the server's own list either way. The session then stands in the game, unspawned, while the
        // level loads here.
        wire->s.loaded(net_crc);
    }
    // The scripts write BattleAxe, the archive is Battleaxe.rfa: the card's own spelling counts.
    std::vector<std::string> levels = vfs.levels();
    levels.push_back("-");
    if (const auto at = std::find_if(levels.begin(), levels.end(), [&](const std::string& l) { return lower(l) == lower(cfg.map); }); at != levels.end()) cfg.map = *at;
    else {
        plog("map %s is not on the card", cfg.map.c_str());
        if (cfg.campaign || wire) return 1;  // the menu again, not another battle
        cfg.map = "-";
    }
    const bool real = cfg.map != "-";
    if (real) {  // the stages' seconds as measured with Omaha Beach
        g_loading_screen = std::make_unique<LoadingScreen>(vfs, words, cfg.map, cfg.team, cfg.campaign, self.on() || wire);
        if (!g_loading_screen->ask_load()) return g_loading_screen.reset(), 1;
        t0 = now_ms();
        g_loading_screen->stage(32, 15);
    }
    auto stage = [](float percent, float seconds) { if (g_loading_screen) g_loading_screen->stage(percent, seconds); };
    const std::string playing = cfg.map, lvl = "bf1942/levels/" + lower(cfg.map) + "/";
    auto text = [](const std::vector<uint8_t>& d) { return std::string(d.begin(), d.end()); };
    Font font;
    TerrainInfo info;
    if (real) {
        font = font_parse(text(vfs.read("font/bf1942.font")));
        info = parse_terrain_con(text(vfs.read(lvl + "init/terrain.con")));
    } else {
        testlevel::g_arena = true;
        testlevel::build(vfs, busy);
        font = battle::font(vfs);
        info = testlevel::terrain();
    }
    Heightmap hm = load_heightmap(vfs.read(info.heightmap + ".raw"), info.y_scale);
    Con con(vfs);
    battle::Site site;
    if (real) {  // as upstream's mapview.cpp
        con.load_game();
        busy();
        con.run("bf1942/game/materialmanagersettings.con");
        con.run("animations/animationstates.con");
        const std::string single = std::string("singleplayer") + (cfg.team == 1 ? "axis" : "allied");
        con.load_level(cfg.map, wire ? net_mode : vfs.has(lvl + single + ".con") ? single : "conquest");  // four of the levels have no single player
    } else {
        testlevel::settings(con);
        site = battle::build(vfs, con, hm);
    }
    plog("%s: scripts read by %.0f ms", real ? cfg.map.c_str() : "made-up battlefield", static_cast<double>(now_ms() - t0));
    log_memory("scripts");
    stage(45, 6);
    busy();
    t0 = now_ms();
    std::map<std::string, int> skipped;
    std::vector<SpawnPoint> spawns;
    std::vector<DrawItem> scene = build_scene(con, vfs, skipped, [](const std::string& n) { return n == "parachute" || n.rfind("1p", 0) == 0 || n.find("1pbody") != std::string::npos; }, &spawns);
    plog("scene built by %.0f ms", static_cast<double>(now_ms() - t0));
    scene.insert(scene.end(), site.far.begin(), site.far.end());
    GameOptions opt;
    opt.play = std::to_string(cfg.team), opt.kit = cfg.kit, opt.max_players = cfg.soldiers, opt.choose_spawn = real;
    if (wire) opt.net = true, opt.max_players = 32;  // soldiers standing by a side for the server's (a full 64-player server); beyond that the nearest are shown (NetGame)
    else if (real) opt.single_player(rules, cfg.team, con);
    if (real && crowd > 1) opt.max_players = crowd;
    if (real) plog("%s, %s: %d soldiers, sides %.2f : %.2f, bots' skill %.2f, %d tickets a death", con.mode.c_str(), cfg.campaign ? "campaign" : "instant battle", opt.max_players, static_cast<double>(opt.share[1]), static_cast<double>(opt.share[2]), static_cast<double>(opt.bot_skill), opt.death_tickets);
    Camera cam0;
    cam0.yaw = 0, cam0.pitch = 0;
    Game game(vfs, con, hm, info, scene, spawns, opt, cam0, true);
    // Aim down sights: on when the table made from the owner's WWII Reality download (tools/sights.py) is there.
    auto load_sights = [&game] {
        game.sights.clear();
        if (!g_use_sights) return plog("aim down sights: switched off in the pause menu");
        if (FILE* f = std::fopen(DATA "sights.txt", "r")) {
            char name[64];
            std::array<float, 6> v{};
            while (std::fscanf(f, "%63s %f %f %f %f %f %f", name, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 7) game.sights[name] = v;
            std::fclose(f);
            plog("aim down sights: %u weapons", static_cast<unsigned>(game.sights.size()));
        }
    };
    load_sights();
    game.print_weapon();
    game.words = words;
    std::unique_ptr<Menu> field_menu;
    std::unique_ptr<Ingame> field;  // the original's spawn screen, scoreboard and weapon bar
    if (real) {
        game.name_soldiers(cfg.map);
        field_menu = std::make_unique<Menu>(vfs, words, "ingame");
        field = std::make_unique<Ingame>(*field_menu, game, field_menu->level_name(cfg.map));
        const char* const part[3] = {"CrossHair/CrossHairRed", "CrossHair/CrossHairGreen", "CrossHair/CrossHairBlue"};
        for (int i = 0; i < 3; ++i) field_menu->set(part[i], options.cross[i] * 255.0);
        field->one_side = !wire, field->team = cfg.team, field->kit = cfg.kit;
        if (wire) game.player_name = join.name;
    }
    // The larger pages (the user, 2026-12-21): the spawn screen and the scoreboard over the original's, and the pause
    // menu, in the same style as the front end's. They need the in-battle menu's fonts: on the real maps only.
    std::unique_ptr<BigMenu> big_field, big_pause;
    std::unique_ptr<BigBattle> battle_pages;
    std::vector<HudQuad> field_drawn;  // what the original's in-battle menu drew this frame (menu units)
    if (field) {
        big_field = std::make_unique<BigMenu>(*field_menu);
        battle_pages = std::make_unique<BigBattle>(*big_field, field.get());
        big_field->page = [&](BigMenu&) { battle_pages->build(field_drawn); };
        big_pause = std::make_unique<BigMenu>(*field_menu);
    }
    BigMenu::Input field_in;  // the pad for the spawn screen while it is up
    log_memory("engine");
    // Larger textures may take what this map left free the last time it was loaded, less 32 MiB, and no more than keeps the main pool under 100 MiB; a map never
    // loaded before gets none (it is measured now, for the next time).
    const std::string hd_note = std::string(DATA "hdmem_") + cfg.mod + "_" + cfg.map + ".txt";
    g_hd_budget = g_hd_extra = g_hd_whole = g_hd_cut = 0;
    if (FILE* f = std::fopen(hd_note.c_str(), "r")) {
        // spare: free in both stores; pool: the main pool's use; vmem: free video memory. Larger textures fill the
        // video memory first and then the pool, which they may bring to 100 MiB (see texture_vita.h).
        unsigned long long spare = 0, pool = 0, vmem = 0;
        if (std::fscanf(f, "%llu %llu %llu", &spare, &pool, &vmem) == 3 && spare > (32ull << 20) && pool < (100ull << 20))
            g_hd_budget = static_cast<size_t>(std::min(spare - (32ull << 20), (100ull << 20) - pool + vmem));
        std::fclose(f);
    }
    busy();
    const size_t cloth = scene.size();  // three cloths a flag: nobody's, red, blue
    for (const battle::Flag& f : site.flags)
        for (const char* c : {"grey", "red", "blue"}) {
            DrawItem d;
            d.mesh = std::string("standardmesh/cloth_") + c + ".sm", d.world = translate(f.x, battle::height(hm, f.x, f.z), f.z);
            scene.push_back(d);
        }
    for (auto& [what, n] : skipped) plog("skipped %d x %s", n, what.c_str());
    for (auto& [what, n] : game.skipped) plog("game skipped %d x %s", n, what.c_str());
    plog("engine set up in %.0f ms: %u parts in the scene", static_cast<double>(now_ms() - t0), static_cast<unsigned>(scene.size()));
    stage(70, 11.5f);
    t0 = now_ms();
    if (FILE* f = std::fopen(DATA "view.cfg", "r")) {  // for measuring: how much farther than the original one sees, and sees detail
        if (std::fscanf(f, "%f %f %f", &g_view.haze, &g_view.detail, &g_view.lift) >= 2) g_view.lift = std::clamp(g_view.lift, 0.0f, 1.0f), g_view.haze = std::clamp(g_view.haze, 0.5f, 4.0f), g_view.detail = std::clamp(g_view.detail, 0.5f, 4.0f);
        std::fclose(f);
    }
    if (!real) g_view.haze = g_view.detail = 1, g_view.lift = 0;
    plog("view: haze x%.2f, detail x%.2f of the original's distances", static_cast<double>(g_view.haze), static_cast<double>(g_view.detail));
    Renderer renderer(vfs, con, hm, info, scene, true);
    plog("renderer loaded in %.0f ms: %u shaders from the card, %u compiled; %u skinned shapes bent by the GPU", static_cast<double>(now_ms() - t0), g_render_stats.shaders_cached, g_render_stats.shaders_compiled,
         g_render_stats.gpu_skinned);
    log_memory("renderer");
    plog("textures after the renderer: %u, %.1f MiB with their smaller levels", static_cast<unsigned>(g_texture_count), static_cast<double>(g_texture_bytes) / 1048576);

    // The physics step runs beside the drawing of the frame posed before it (Game::step_physics): on core 1, with two
    // more threads on cores 2 and 3 for the soldiers and the vehicles' forces. Measured with 64 soldiers: bots, physics
    // and rules were 14 to 19 ms of a 37 to 43 ms frame, all on the main thread while the other cores stood at 25-40 %.
    Workers crew(2, 2, -8);
    Aside beside(1, -8, 1024 * 1024);
    if (!beside.live()) plog("[CPU-bound] no thread for the physics: it runs on the main thread");
    game.phys.parallel = [&](int n, const std::function<void(int)>& fn) { crew.run(n, [&fn](int i) { fn(i); }); };
    game.phys.soldiers_once = true;  // see physics.h
    Background planner;  // the bots' routes: up to seconds of work when a flag changes hands
    if (!planner.live()) plog("[CPU-bound] no thread for the bots' routes: the main thread plans them");
    game.background = [&](std::function<void()> job) { planner.add(std::move(job)); };
    game.ship_cache = DATA_DIR "/decks";  // a carrier's grid took 10 s and more of every loading (Midway: 37 s for four ships)
    game.phys.jobs = physics_jobs();
    AudioOut::rate(options.sound_hz), sound_rate(options.sound_hz);
    plog("sound: %d Hz (Sound Quality %s), blocks of %d", AudioOut::hz, AudioOut::hz == 11025 ? "low" : AudioOut::hz == 22050 ? "medium" : "high", AudioOut::frames);
    Sounds sounds(vfs, con, AudioOut::hz);
    sounds.mixer.audible = 32;
    if (real) {  // everything the battle can ask for, read now rather than in the middle of it
        stage(90, 9);
        t0 = now_ms();
        const std::vector<std::string> cast = game.cast();
        const size_t bytes = sounds.preload(cast, game.cast_soldiers(), 40u << 20, busy);
        plog("sounds read in %.0f ms: %.1f MiB", static_cast<double>(now_ms() - t0), static_cast<double>(bytes) / 1048576);
        stage(100, 4);
        t0 = now_ms();
        Effects look(con);
        std::vector<std::string> pictures, shapes;
        for (const std::string& n : Sounds::reachable(con, cast))
            if (const EffectDef* e = look.lookup(n))
                for (const EmitterDef& m : e->emitters)
                    if (m.particle) {
                        if (!m.particle->texture.empty()) pictures.push_back(m.particle->texture);
                        if (!m.particle->mesh.empty()) shapes.push_back(m.particle->mesh);
                    }
        for (const char* part : {"radio/", "weapon/", "kits/", "ingame/", "minimap/", "voting/", "menu/serverinfo/", "menu/knapp", "menu/buttons/", "flag_ticket_", "icon_flag_"})  // the HUD's and the spawn screen's
            for (std::string n : vfs.paths(std::string("menu/texture/") + part))
                if (const size_t dot = n.rfind('.'); dot != std::string::npos) pictures.push_back(n.substr(0, dot));
        for (std::string& n : game.projectile_shapes()) shapes.push_back(std::move(n));
        const size_t anims = renderer.preload(game.cast_weapons(), pictures, shapes);
        plog("effects and movements read in %.0f ms: %u animations", static_cast<double>(now_ms() - t0), static_cast<unsigned>(anims));
        log_memory("ready");
        plog("textures in all: %u, %.1f MiB", static_cast<unsigned>(g_texture_count), static_cast<double>(g_texture_bytes) / 1048576);
        if (g_hd_whole + g_hd_cut) {
            const unsigned long long spare = vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_VRAM);  // free now
            plog("larger textures: %u taken whole (charged %.1f MiB), %u at the original's size; budget %.1f MiB, %.1f MiB of graphics memory free now",
                 static_cast<unsigned>(g_hd_whole), static_cast<double>(g_hd_extra) / 1048576, static_cast<unsigned>(g_hd_cut), static_cast<double>(g_hd_budget) / 1048576, static_cast<double>(spare) / 1048576);
            // Only a load without any of them measures the map itself.
            if (!g_hd_extra)
                if (FILE* f = std::fopen(hd_note.c_str(), "w"))
                    std::fprintf(f, "%llu %llu %llu\n", spare, static_cast<unsigned long long>(vglMemTotal(VGL_MEM_RAM) - vglMemFree(VGL_MEM_RAM)), static_cast<unsigned long long>(vglMemFree(VGL_MEM_VRAM))), std::fclose(f);
        }
    }
    // What a battle still reads after loading stops it for a moment (0.4 to 1 s at the first spawn, measured): the running sounds of
    // every vehicle part and the spawn screen's fonts are asked for once now, and whatever else a battle on this map read late is
    // remembered in a list beside the settings and read here the next time.
    static std::vector<std::string> read_late;
    read_late.clear();
    const std::string warm_list = std::string(DATA "warm_") + cfg.mod + "_" + cfg.map + ".txt";
    std::set<std::string> known;
    if (real) {
        t0 = now_ms();
        if (FILE* f = std::fopen(warm_list.c_str(), "r")) {
            char line[256];
            while (std::fgets(line, sizeof line, f)) {
                std::string p = line;
                while (!p.empty() && (p.back() == '\n' || p.back() == '\r')) p.pop_back();
                // A sample noted at another Sound Quality: this one's file of the same name (the three folders hold the same 1409)
                if (p.rfind("sound/", 0) == 0 && p.size() > 12 && p.compare(8, 4, "khz/") == 0) p.replace(6, 2, AudioOut::hz == 11025 ? "11" : AudioOut::hz == 22050 ? "22" : "44");
                if (!p.empty() && known.insert(p).second) sounds.warm(p), renderer.warm(p), busy();
            }
            std::fclose(f);
        }
        // Fonts and HUD pictures: the menu's own table and the renderer's texture, by a quad nobody sees.
        std::vector<HudQuad> unseen;
        std::set<std::string> pages = known;
        for (const char* f : {"trebuchet ms8", "trebuchet ms14", "trebuchet ms18", "standard6"})
            for (const char* v : {"", " - latin"})
                for (const char* e : {".dif", ".tga"}) pages.insert(std::string("font/") + f + v + e);
        for (const std::string& p : pages) {
            if (p.size() < 5) continue;
            const std::string ext = p.substr(p.size() - 4), stem = p.substr(0, p.size() - 4);
            if (p.rfind("font/", 0) == 0 && ext == ".dif" && field_menu) field_menu->font(p.substr(5));
            else if (p.rfind("font/", 0) == 0 && ext == ".tga") unseen.push_back({0, 0, 1, 1, 0, 0, 1, 1, {1, 1, 1, 0.01f}, stem, 0, true});
            else if (p.rfind("menu/texture/", 0) == 0 && (ext == ".dds" || ext == ".tga")) unseen.push_back({0, 0, 1, 1, 0, 0, 1, 1, {1, 1, 1, 0.01f}, stem});
        }
        if (!unseen.empty()) renderer.hud(unseen, 960, 544, font.texture);
        if (field) {
            std::vector<HudQuad> q = hud_layout(font, game.hud_info(), 960, 544);
            const bool was = field->spawning;  // every page once: the spawn screen, the battle's own display with the weapon bar, the score board
            field->weapon_shown(0.1f);
            for (int k = 0; k < 4; ++k) field->spawning = k < 2, field->board = k & 1, field->draw(q);
            field->spawning = was, field->board = false;
            renderer.hud(q, 960, 544, font.texture);
        }
        {
            const float w0 = now_ms();
            game.warm_ships(busy);
            if (now_ms() - w0 > 50) plog("ships' deck grids built in %.0f ms", static_cast<double>(now_ms() - w0));
        }
        // The first step and the first posing do work no later one does (every soldier's first route, every animation's first
        // use: 0.13 s measured): two steps now, under the loading picture.
        for (int k = 0; k < 2; ++k) game.step(0, 1 / 30.0f, GameInput{}), game.pose(), busy();
        {  // the running sounds where they are (out of earshot nothing is read); nobody hears them, the speaker is not on yet
            std::vector<Sounds::Running> running;
            for (const Game::LoopSound& e : game.loop_sounds(1 / 30.0f)) {
                running.push_back({e.key, e.tmpl, {e.pos[0], e.pos[1], e.pos[2]}, e.control, e.speed, e.accel, e.patch, e.script});
                sounds.mixer.listen(Listener{{e.pos[0], e.pos[1], e.pos[2]}, {1, 0, 0}});
                sounds.loops(running), busy();
            }
            sounds.loops({});
        }
        plog("running sounds, fonts and %u remembered files read in %.0f ms", static_cast<unsigned>(known.size()), static_cast<double>(now_ms() - t0));
    }
    static std::vector<float> read_late_at;
    read_late_at.clear();
    Vfs::on_read = [](const std::string& path) { read_late.push_back(path), read_late_at.push_back(now_ms()); };
    const float nowhere[3] = {1e7f, 0, 1e7f};  // every sound once, out of earshot: read now, not in the first fight
    if (!real) {
    for (const battle::Gun& g : battle::kGuns) sounds.shot(lower(g.name), nowhere, -50, 0), sounds.reload(lower(g.name), nowhere), sounds.tick(1);
    sounds.shot("jeepgun", nowhere, -50, 0), sounds.tick(1), sounds.effect("e_blast", nowhere);
    for (const char* s : {"run", "walk", "crouchmove", "crawlmove", "stop", "jumpland", "tocrawl", "standup", "tocrouch", "fromcrouch", "hitdamage", "killed"})
        for (int k = 0; k < 2; ++k) sounds.soldier(std::string("soldier") + s + ".ssc", 0, nowhere, "redsoldier");
    }
    std::unique_ptr<net::NetGame> online;  // the server's battle into the game, the pad out to the server
    if (wire) {  // everything is loaded; the load's answer went out at the start, so the server has let us in meanwhile
        const float l0 = now_ms();
        {
            NetLine::Hold h(*wire);
            if (wire->s.stage() == net::Session::kLoading) {  // the server went on to another level while this one loaded
                join_again();
                return plog("JOIN: the server changed its level during the load: starting again to join anew"), g_loading_screen.reset(), 1;
            }
        }
        while (wire->stage() != net::Session::kIn && wire->stage() != net::Session::kClosed && now_ms() - l0 < 40000) busy(), sceKernelDelayThread(50000);
        NetLine::Hold h(*wire);
        if (wire->s.stage() != net::Session::kIn) return plog("JOIN: not let in after the load: %s", wire->s.link.message().c_str()), g_loading_screen.reset(), 1;
        plog("JOIN: in the game as player %d, %.1f s after the load; %u packets out, %u in, %u of the server's missing", wire->s.world.me, static_cast<double>(now_ms() - l0) / 1000, wire->sent, wire->got, wire->s.link.lost());
        online = std::make_unique<net::NetGame>(wire->s, game, con);
    }
    if (g_loading_screen && !g_loading_screen->ask_play()) return g_loading_screen.reset(), 1;
    AudioOut audio;
    audio.volume = options.volume;
    audio.adapt = true;
    audio.start(sounds.mixer);
    g_loading_screen.reset();
    set_loading_hook(nullptr);  // it swaps the screen: not while a frame is being drawn

    Clock clocks[] = {{"bots, rules, waiting for physics"}, {"placing parts"}, {"sounds"}, {"drawing the world"}, {"HUD"}};
    auto timed = [&](int k, float& from) { const float n = now_ms(); clocks[k].last = n - from, from = n; };
    eglSwapInterval(0, self.swap);
    float clock = 0, last = now_ms(), span = 0, worst = 0, cpu = 0, won_at = -1;
    float net_due = 0, net_said = 0;  // actions owed to the server (30 a second whatever the frame rate); the last line in the log
    float think = 0, physics = 0, step_dt = 0, hud_sent = 0, hud_quads = 0, hud_part[3] = {};
    std::vector<HudQuad> field_kept;  // the large battle pages as last laid out
    float field_dt = 0;
    int field_wait = 0, field_hands = 0, field_page = -1;
    bool stepping = false;  // this frame's step is begun: its physics and its end follow the drawing
    int frames = 0, late = 0, total = 0, total_late = 0, row = 0, film = 0, shots = 0, filmed = 0;
    FILE *film_to = nullptr, *film_sound = nullptr;
    float total_worst = 0;
    std::string worst_parts;
    bool crouch = false, prone = false, paused = false, map_big = false, quit = false, restart = false, finished = false, first = true, skip = true;
    unsigned was = 0;
    int radio_pick = -1;
    TapHold square, circle, down_key, select_key;
    Finger finger;
    float bar_for = 0;  // seconds the weapon bar answers to a finger
    auto seat_x = [](size_t i, size_t n) { return 946 - 46 * static_cast<float>(n - i) + 4; };
    auto seat_at = [&](float x, float y, size_t n) {
        for (size_t i = 0; i < n && n > 1; ++i)
            if (x >= seat_x(i, n) - 2 && x < seat_x(i, n) + 44 && y >= 316 && y < 364) return static_cast<int>(i);
        return -1;
    };
    bool help = false;
    bool report_wanted = false;  // the pause menu's row: taken when the next picture of the battle is drawn
    std::string report_name;     // the last one kept
    float report_note = 0;       // seconds its name stays on the screen
    SceKernelSystemInfo s0{};
    s0.size = sizeof s0;
    sceKernelGetSystemInfo(&s0);
    HudInfo hud = game.hud_info();
    const float shot_at[] = {2, 3.6f, 16, 22, 40, 47, 50.5f, 56, 59.4f, 65.5f, 72, 91.5f};
    const float kPauseTop = 190, pause_step = real ? 40 : 30;
    while (!quit && !restart && !finished) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        if (self.film_from >= 1000) {  // counted from the test player's own start: the grenade in hand ("arms"), else the seat taken
            if (!std::strcmp(self.ride, "arms")) self.film_from = self.armed >= 0 ? clock : self.film_from;
            else if (self.spawned >= 0) self.film_from = self.spawned + self.film_from - 1000;
        }
        const bool filming = self.on() && self.film_from >= 0 && clock >= self.film_from && clock < self.film_from + self.film_len;
        if (filming && !film_to) {
            film_to = std::fopen(DATA "film.mjpg", "wb"), film_sound = std::fopen(DATA "film.pcm", "wb");
            audio.hold = true, sceKernelDelayThread(60000);  // the sound thread lets go of the mixer
            plog("FILM: from %.2f s", static_cast<double>(clock));
        }
        const float begin = now_ms(), took = begin - last, dt = filming ? 1 / 30.0f : std::min(took / 1000, 0.1f);
        last = begin;
        static size_t files_seen = 0;
        static int hitches = 0;
        if (!skip && took > 80 && hitches < 60) {  // a frame of three or more: when, and what it did (the first 60)
            ++hitches;
            std::string what, files;
            char b[64];
            for (const Clock& c : clocks) std::snprintf(b, sizeof b, " %.1f", static_cast<double>(c.last)), what += b;
            what += "; draw";
            for (float g : g_render_stats.stage) std::snprintf(b, sizeof b, " %.1f", static_cast<double>(g)), what += b;
            for (size_t i = std::min(files_seen, read_late.size()); i < read_late.size() && i < files_seen + 4; ++i) files += " " + read_late[i];
            plog("%s a frame of %.0f ms at %.1f s (parts%s); files read in it:%s. Not GPU-, RAM-, VMEM- or bandwidth-bound unless the parts say so", files.empty() ? "[hitch, cause not in the main thread's file reads]" : "[CPU-bound: a file read in the frame]",
                 static_cast<double>(took), static_cast<double>(clock), what.c_str(), files.empty() ? " none" : files.c_str());
        }
        files_seen = read_late.size();
        if (!skip) {
            span += took, ++frames, worst = std::max(worst, took), late += took > 34.5f;
            if (took >= worst) {
                worst_parts.clear();
                char b[64];
                for (const Clock& c : clocks) std::snprintf(b, sizeof b, " %.1f", static_cast<double>(c.last)), worst_parts += b;
                std::snprintf(b, sizeof b, "; bots %.1f, physics %.1f; draw", static_cast<double>(game.think_ms), static_cast<double>(game.physics_ms)), worst_parts += b;
                for (float g : g_render_stats.stage) std::snprintf(b, sizeof b, " %.1f", static_cast<double>(g)), worst_parts += b;
            }
        }
        skip = false;
        Pad read = self.on() ? self.pad(clock, hud, game.cam, site, cfg.team) : read_pad();
        if (float at[3]; self.on() && !self.ride[0] && !hud.bare && hud.vehicle.empty() && !paused && game.enemy_in_sight(at)) {  // the test player aims and fires
            const float dx = at[0] - game.cam.x, dy = at[1] - game.cam.y, dz = at[2] - game.cam.z;
            const float side = std::remainder(std::atan2(dx, dz) - game.cam.yaw, 6.2831853f), up = std::atan2(dy, std::hypot(dx, dz)) - game.cam.pitch;
            read = {}, read.rx = std::clamp(side * 3, -1.0f, 1.0f), read.ry = std::clamp(-up * 3, -1.0f, 1.0f);
            if (std::fabs(side) < 0.04f && std::fabs(up) < 0.04f && std::fmod(clock, 0.6f) < 0.3f) read.buttons = SCE_CTRL_RTRIGGER;
        }
        if (join.robot && !paused) {  // tests of a server's battle: Done on the spawn screen, then turn about, aim at an enemy in sight and fire
            read = {};
            if (float at[3]; hud.bare) {
                if (const float s = std::fmod(clock, 4.0f); s > 2 && s < 2.12f) read.touch = true, read.tx = 860, read.ty = 517;
            } else if (game.alive() && game.enemy_in_sight(at)) {
                const float dx = at[0] - game.cam.x, dy = at[1] - game.cam.y, dz = at[2] - game.cam.z;
                const float side = std::remainder(std::atan2(dx, dz) - game.cam.yaw, 6.2831853f), up = std::atan2(dy, std::hypot(dx, dz)) - game.cam.pitch;
                read.rx = std::clamp(side * 3, -1.0f, 1.0f), read.ry = std::clamp(-up * 3, -1.0f, 1.0f);
                if (std::fabs(side) < 0.05f && std::fmod(clock, 1.2f) < 0.9f) read.buttons = SCE_CTRL_RTRIGGER;
            } else if (game.alive() && game.enemy_in_sight(at, true)) {  // none in sight: towards the nearest
                const float side = std::remainder(std::atan2(at[0] - game.cam.x, at[2] - game.cam.z) - game.cam.yaw, 6.2831853f);
                read.rx = std::clamp(side * 3, -1.0f, 1.0f);
                if (std::fabs(side) < 0.5f) read.ly = -1;
                if (std::fmod(clock, 3.0f) < 0.1f) read.buttons = SCE_CTRL_CROSS;  // a jump now and then, over what is in the way
            } else if (game.alive()) read.rx = 0.25f;
        }
        const Pad& pad = read;
        static float menu_clock = 0;  // the self-test's clock stands still in the menu: close it from here
        unsigned pressed = pad.buttons & ~was;
        was = pad.buttons;
        finger.step(pad, dt);
        square.step(pad.buttons & SCE_CTRL_SQUARE, dt), circle.step(pad.buttons & SCE_CTRL_CIRCLE, dt), down_key.step(pad.buttons & SCE_CTRL_DOWN, dt), select_key.step(pad.buttons & SCE_CTRL_SELECT, dt);
        if (self.on() && paused && (menu_clock += dt) > 2) pressed |= SCE_CTRL_START;
        if ((pressed & SCE_CTRL_START) && help) help = false;
        else if (pressed & SCE_CTRL_START) {
            paused = !paused, row = 0, menu_clock = 0, radio_pick = -1;
            if (big_pause) big_pause->focus.clear();  // opens on its first row
        }
        const float ux = finger.x0 / 1.2f, uy = finger.y0 * 600 / 544;  // where the finger went down, in the screens' 800 x 600
        const HudInfo::Place place = hud.touched(ux, uy);
        const bool choosing = field && field->spawning && !paused;
        const bool big_up = big_field && choosing;  // the large spawn screen (and its scoreboard) takes the pad and the finger
        field_in = big_up ? big_input(pad) : BigMenu::Input{};
        if (field && !paused && !choosing) field->board = select_key.held || (finger.down && finger.time > 0.2f && place == HudInfo::Board);  // c_GIShowScoreboard
        if (field && !paused && down_key.began) field->open();
        if (!choosing && !paused && (select_key.tapped || (finger.tapped && map_big) || (finger.held && place == HudInfo::Minimap))) map_big = !map_big;
        else if (finger.tapped && place == HudInfo::Minimap && !paused && !choosing) game.map_range = game.map_range > 150 ? 100 : game.map_range > 70 ? 50 : 200;  // c_PIZoomMap; shortcut: the original's steps are unread
        float from = now_ms();
        if (paused && help) {
            if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE) || finger.tapped) help = false;
            for (Clock& c : clocks) c.last = 0;
        } else if (paused && big_pause) {  // the large pause menu: the real battles' rows
            const std::vector<PauseRow> rows = {
                {"Back to the battle", "", [&] { paused = false; }, {}},
                {"Start this battle again", "", [&] {
                     if (FILE* f = std::fopen(DATA "again", "w")) std::fclose(f);
                     restart = true;
                 }, {}},
                {"Leave the battle: main menu", "", [&] { restart = true; }, {}},
                {"Quit the game", "", [&] { quit = true; }, {}},
                {"Buttons and touch", "", [&] { help = true; }, {}},
                {"Save a bug report", report_name.empty() ? "" : report_name.substr(8), [&] { report_wanted = true, paused = false; }, {}},  // the picture is of the battle, not of this menu
                {"Larger textures (next battle)", g_use_hd ? "On" : "Off", [&] { g_use_hd = !g_use_hd, port_save(); }, [&](int) { g_use_hd = !g_use_hd, port_save(); }},
                {"Aim down sights", g_use_sights ? "On" : "Off", [&] { g_use_sights = !g_use_sights, port_save(), load_sights(); }, [&](int) { g_use_sights = !g_use_sights, port_save(), load_sights(); }},
            };
            big_pause->page = [&](BigMenu& b) {
                pause_page(b, "PAUSED", rows);
                b.back = [&] { paused = false; };
            };
            big_pause->update(big_input(pad), dt);
            for (Clock& c : clocks) c.last = 0;
        } else if (paused) {  // rows 1 to 3 are the made-up battlefield's: the real battles are set in the menus
            auto there = [&](int r) { return !real || r < 1 || r > 3; };
            if (pressed & SCE_CTRL_UP) do row = (row + 9) % 10; while (!there(row));
            if (pressed & SCE_CTRL_DOWN) do row = (row + 1) % 10; while (!there(row));
            if (int d = ((pressed & SCE_CTRL_RIGHT) != 0) - ((pressed & SCE_CTRL_LEFT) != 0)) {
                if (row == 1) cfg.team = 3 - cfg.team;
                if (row == 2) cfg.kit = (cfg.kit + 5 + d) % 5;
                if (row == 8) g_use_hd = !g_use_hd, port_save();
                if (row == 9) g_use_sights = !g_use_sights, port_save(), load_sights();
                if (row == 3) {
                    int k = 0;
                    while (k < 3 && kSizes[k] < cfg.soldiers) ++k;
                    cfg.soldiers = kSizes[(k + 4 + d) % 4];
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) paused = false;
            if (finger.began || finger.tapped) {  // a finger on a row chooses it, letting go does it
                float y = kPauseTop;
                for (int r = 0; r < 10; ++r)
                    if (there(r)) {
                        if (finger.x0 > 230 && finger.x0 < 730 && finger.y0 >= y - 12 && finger.y0 < y + pause_step - 12) {
                            row = r;
                            if (finger.tapped) pressed |= SCE_CTRL_CROSS;
                        }
                        y += pause_step;
                    }
            }
            if (pressed & SCE_CTRL_CROSS) {
                if (row == 0) paused = false;
                if (row == 7) help = true;
                if (row == 8) g_use_hd = !g_use_hd, port_save();
                if (row == 9) g_use_sights = !g_use_sights, port_save(), load_sights();
                if (row == 4) {
                    if (FILE* f = std::fopen(DATA "again", "w")) std::fclose(f);
                    restart = true;
                }
                if (row == 5) restart = true;
                if (row == 6) quit = true;
            }
            if (online) {  // the server's battle goes on behind the menu: nothing pressed, its world kept up
                NetLine::Hold h(*wire);
                net_due = std::min(net_due + dt * 30, 3.0f);
                for (; net_due >= 1; net_due -= 1) online->input(GameInput{});
                online->sync();
            }
            for (Clock& c : clocks) c.last = 0;
        } else {
            clock += dt;
            const bool riding = !hud.vehicle.empty(), steady = pad.buttons & SCE_CTRL_LTRIGGER;
            GameInput in;
            if (first && game.alive()) in.radio = 7, first = false;  // the radio row opens with Up (the dead have no radio)
            // Radio: Up opens the row, Left and Right choose, Cross sends, Circle or Up closes; or touch a button.
            unsigned keys = pressed;
            Pad pad = read;
            if (big_up) {  // the large spawn screen has the pad (field_in, used where it is drawn); the soldier stands still
                if (keys & SCE_CTRL_TRIANGLE) field->board = !field->board;
                if (field->board && (keys & (SCE_CTRL_UP | SCE_CTRL_DOWN))) field->scroll(keys & SCE_CTRL_DOWN ? 1 : -1);
                keys = pressed = 0, pad = Pad{}, square = circle = {};
            } else if (choosing) {  // the spawn screen has the buttons; the soldier stands still
                if (keys & SCE_CTRL_TRIANGLE) field->board = !field->board;
                if (field->board) {
                    if (keys & (SCE_CTRL_UP | SCE_CTRL_DOWN)) field->scroll(keys & SCE_CTRL_DOWN ? 1 : -1);
                    if (keys & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) field->board = false;
                } else {
                    if (keys & (SCE_CTRL_UP | SCE_CTRL_DOWN)) field->kit_by(keys & SCE_CTRL_DOWN ? 1 : -1);
                    if (keys & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) field->spawn_by(keys & SCE_CTRL_RIGHT ? 1 : -1);
                    if (keys & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) field->team_by();
                    if (keys & SCE_CTRL_CROSS) field->done(), cfg.team = field->team, cfg.kit = field->kit;
                    if (keys & SCE_CTRL_CIRCLE) field->done(), cfg.team = field->team, cfg.kit = field->kit;  // as CLOSE: dead, in at the next wave
                    if ((keys & SCE_CTRL_SQUARE) && game.alive()) field->suicide();
                }
                if (finger.tapped) field->tap(ux, uy);
                keys = pressed = 0, pad = Pad{}, square = circle = {};
            }
            if (hud.radio_bar || hud.radio_open >= 0) {
                const int n = static_cast<int>(hud.radio_row.size());
                auto usable = [&](int k) { return k >= 0 && k < n && !hud.radio_row[static_cast<size_t>(k)].icon.empty(); };
                auto next = [&](int k, int d) { for (int i = 0; i < 8; ++i) if (usable(k = (k + d + 8) % 8)) break; return k; };
                if (radio_pick < 0 || !usable(radio_pick)) radio_pick = next(7, 1);
                if (keys & SCE_CTRL_RIGHT) radio_pick = next(radio_pick, 1);
                if (keys & SCE_CTRL_LEFT) radio_pick = next(radio_pick, -1);
                if (keys & SCE_CTRL_CROSS) in.radio = radio_pick, radio_pick = -1;
                if (keys & (SCE_CTRL_CIRCLE | SCE_CTRL_UP)) in.radio = 7, radio_pick = -1;
                if (finger.tapped && uy < 112 && ux < 4 + 8 * HudInfo::kRadioStep)
                    if (const int k = static_cast<int>((ux - 4) / HudInfo::kRadioStep); usable(std::clamp(k, 0, 7))) in.radio = std::clamp(k, 0, 7), radio_pick = -1;
                keys &= ~static_cast<unsigned>(SCE_CTRL_RIGHT | SCE_CTRL_LEFT | SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_UP);
                circle = {};
            } else if (keys & SCE_CTRL_UP) in.radio = 7, radio_pick = -1;
            in.view = (down_key.tapped && !choosing) || (self.fixed && game.alive() && game.own_eyes());  // a camera of its own: the player's soldier is seen
            const int slot_was = in.select;
            // Touch is for menus, weapons and the crew (the user, 2026-12-17): looking, stance and reloading stay on the buttons.
            const int seat_hit = finger.tapped && !choosing && !map_big && riding ? seat_at(finger.x0, finger.y0, hud.seats.size()) : -1;
            const bool at_use = finger.tapped && !choosing && ux > 560 && ux < 800 && uy > 400 && uy < 450;
            bar_for = std::max(0.0f, bar_for - dt);
            if (riding) {
                const bool air = game.flying();
                const size_t kind = air ? 2 : 1;
                const float rx = std::clamp(pad.rx * options.look[kind], -1.0f, 1.0f), ry = std::clamp(pad.ry * options.look[kind], -1.0f, 1.0f) * (options.invert[kind] ? -1.0f : 1.0f);
                float gas = pad.ly, wheel = pad.lx;
                if (air) in.throttle = std::clamp(-gas * 1.15f, -1.0f, 1.0f), in.yaw = std::clamp(wheel * 1.15f, -1.0f, 1.0f);
                else drive_stick(wheel, gas), in.throttle = -gas, in.yaw = wheel;
                if (air && !(pad.buttons & SCE_CTRL_SQUARE)) in.pitch = ry, in.roll = rx;  // pulled back (with the original's inverted default): nose up
                else in.look_x = std::clamp(rx, -1.0f, 1.0f), in.look_y = ry;                                       // Square held in the air: look around (c_PIMouseLook)
                if (seat_hit >= 0) in.seat = seat_hit;
                if (!air) in.pitch = static_cast<float>(((pad.buttons & SCE_CTRL_CROSS) != 0) - ((pad.buttons & SCE_CTRL_SQUARE) != 0));  // submarines, boat ramps
                if (const size_t at = hud.vehicle.find("seat "); at != std::string::npos && ((keys & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) || (finger.tapped && place == HudInfo::Vehicle))) {
                    int cur = 1, all = 1;
                    std::sscanf(hud.vehicle.c_str() + at, "seat %d/%d", &cur, &all);
                    const int way = keys & SCE_CTRL_LEFT ? all - 1 : 1;  // the next free one
                    in.seat = cur - 1;
                    do in.seat = (in.seat + way) % std::max(all, 1);
                    while (in.seat != cur - 1 && static_cast<size_t>(in.seat) < hud.seats.size() && hud.seats[static_cast<size_t>(in.seat)] == 1);
                }
                crouch = false;
            } else {
                const float k = options.look[0] * std::clamp(game.zoom(), 0.12f, 1.0f);  // zoomed in: as much slower as things are larger
                game.cam.yaw = std::remainder(game.cam.yaw + pad.rx * 2.9f * k * dt, 6.2831853f);
                game.cam.pitch = std::clamp(game.cam.pitch - (pad.ry * 1.9f * k * dt) * (options.invert[0] ? -1.0f : 1.0f), -1.4f, 1.4f);
                in.forward = -pad.ly, in.right = pad.lx;
                in.slow = std::hypot(pad.lx, pad.ly) < 0.45f;  // the stick pushed gently: walk (c_PIWalk)
                if (std::fabs(in.forward) > 0.1f || std::fabs(in.right) > 0.1f) {
                    const float l = std::hypot(in.forward, in.right);  // the engine runs at full speed from 1 up
                    if (l > 0.85f) in.forward /= l, in.right /= l;
                } else in.forward = in.right = 0;
                in.jump = keys & SCE_CTRL_CROSS, in.reload = square.tapped;
                if (circle.tapped) prone ? (in.prone = true, prone = false) : (crouch = !crouch);  // lying: up again
                if (circle.began) in.prone = true, prone = !prone, crouch = false;
                in.zoom = pressed & SCE_CTRL_LTRIGGER;                    // right mouse button: zoom
                in.detonate = square.began || (steady && hud.weapon.find("xpPack") != std::string::npos);  // own packs
                if (keys & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) in.select = game.next_weapon(keys & SCE_CTRL_RIGHT ? 1 : -1);
                if (finger.tapped && !choosing && !map_big && field && uy > 515 && ux > 205 && ux < 725) {  // the weapon bar: up, then pick
                    if (bar_for > 0) {
                        if (const int s = game.weapon_at(static_cast<int>((ux - 210) / 64)); s >= 0) in.select = s;
                    }
                    if (bar_for > 0 || place == HudInfo::Weapons) bar_for = 2.5f, field->weapon_shown(2.5f);
                }
                if ((keys & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) && field) bar_for = 1.5f, field->weapon_shown(1.5f);
                if (hud.hp <= 0) crouch = prone = false;
            }
            in.crouch = crouch;
            in.fire = pad.buttons & SCE_CTRL_RTRIGGER, in.alt_fire = steady /* on foot: the weapon's second action where it has one (the Secret Weapons knives stab) */, in.use = (keys & SCE_CTRL_TRIANGLE) || (at_use && (riding || !hud.reach.empty()));
            if (online) {  // before the step: it leaves the camera where the server will have it
                NetLine::Hold h(*wire);
                net_due = std::min(net_due + dt * 30, 3.0f);
                for (; net_due >= 1; net_due -= 1) online->input(in);
            }
            game.step_begin(clock, dt, in);
            if (field) field->tick(dt);
            if (online) {
                NetLine::Hold h(*wire);
                online->sync();
            }
            think += game.think_ms;
            timed(0, from);
            game.pose();
            timed(1, from);
            stepping = true, step_dt = dt;
        }
        Camera cam = game.cam;
        if (float c[2]; self.circling && self.orbit[0] == 0 && game.crowd(c)) {  // the camera keeps to where the two sides meet; a far jump only before filming
            const bool far = std::hypot(c[0] - self.want[0], c[1] - self.want[1]) > 60;
            if (!far || clock < self.film_from - 6 || (self.want[0] == 0 && self.want[1] == 0)) self.want[0] = c[0], self.want[1] = c[1];
            if (far && clock < self.film_from - 6) self.hot[0] = c[0], self.hot[1] = c[1];
        }
        if (self.circling) self.glide(dt);
        if (self.circling) {
            float o[6];
            std::copy_n(self.orbit, 6, o);
            if (o[0] == 0) o[0] = self.hot[0], o[1] = self.hot[1];
            if (o[0] == 0) o[0] = cam.x, o[1] = cam.z;  // nothing heard yet: round the player
            const float y0 = battle::height(hm, o[0], o[1]);
            auto place = [&](float deg, float p[3]) {
                const float a = deg * 3.14159265f / 180;
                p[0] = o[0] + std::sin(a) * o[2], p[2] = o[1] + std::cos(a) * o[2], p[1] = std::max(y0 + o[3], battle::height(hm, p[0], p[2]) + 2);
            };
            // It turns at its own pace while it sees the place; behind a wall or a roof it hurries to the nearest angle that does.
            static float turn = -1e9f, pace = 0;
            if (turn < -1e8f) turn = o[4];
            const float aim[3] = {o[0], y0 + 1.5f, o[1]};
            float p[3], want = o[5];
            place(turn, p);
            if (!game.clear_view(p, aim)) {
                want = o[5] >= 0 ? 45.0f : -45.0f;
                for (int i = 1; i <= 12; ++i) {
                    float q[3];
                    place(turn + static_cast<float>(i) * 15, q);
                    if (game.clear_view(q, aim)) { want = 45; break; }
                    place(turn - static_cast<float>(i) * 15, q);
                    if (game.clear_view(q, aim)) { want = -45; break; }
                }
            }
            pace += (want - pace) * std::min(dt * 2, 1.0f), turn += pace * dt;
            place(turn, p);
            cam.x = p[0], cam.y = p[1], cam.z = p[2], cam.fov = 1;
            cam.yaw = std::atan2(o[0] - cam.x, o[1] - cam.z), cam.pitch = -std::atan2(cam.y - y0 - 1, o[2]);
        } else if (self.fixed) {
            constexpr float kRad = 3.14159265f / 180;
            cam.x = self.from[0], cam.y = self.from[1], cam.z = self.from[2], cam.fov = 1;
            cam.yaw = (self.from[3] + static_cast<float>(shots) * 120 + (self.film_from >= 0 ? self.pan * std::max(clock - self.film_from, 0.0f) : 0.0f)) * kRad, cam.pitch = self.from[4] * kRad;
        }
        if (!paused) {
            sounds.mixer.listen(Listener{{cam.x, cam.y, cam.z}, {std::cos(cam.yaw), 0, -std::sin(cam.yaw)}});
            for (auto& e : game.sounds) {
                if (!e.script.empty()) sounds.soldier(e.script, e.patch, e.pos, e.tmpl);
                else if (e.effect) sounds.effect(e.tmpl, e.pos);
                else if (e.reload) sounds.reload(e.tmpl, e.pos);
                else sounds.shot(e.tmpl, e.pos, e.source, clock), self.hear(e.pos[0], e.pos[2], clock);
            }
            game.sounds.clear();  // step_begin() leaves them: the last step's end and this one's beginning are both in
            sounds.tick(clock);
            std::vector<Sounds::Running> running;
            for (const Game::LoopSound& e : game.loop_sounds(dt)) running.push_back({e.key, e.tmpl, {e.pos[0], e.pos[1], e.pos[2]}, e.control, e.speed, e.accel, e.patch, e.script});
            sounds.loops(running);
            timed(2, from);
        } else sounds.tick(clock + 1), sounds.loops({});  // guns and engines fall silent
        if (self.ride[0] && !paused) {
            static bool sent = false;
            static float said = 0;
            if (self.wall > 14 && self.wall < 15 && hud.vehicle.empty()) game.beside("willy");
            if (!sent && self.spawned >= 0 && game.alive()) sent = true, plog("RIDE: %s", game.beside(self.ride) ? "beside it" : "NONE FOUND");
            if (sent && clock < self.spawned + 2 && hud.vehicle.empty()) game.beside(self.ride);
            if (sent && clock - said >= 0.5f) {
                said = clock;
                float at[3], speed = 0, heading = 0;
                if (game.riding(at, speed, heading)) plog("RIDE t %.1f: %.1f m/s, heading %.0f, at %.0f %.1f %.0f", static_cast<double>(clock), static_cast<double>(speed), static_cast<double>(heading), static_cast<double>(at[0]), static_cast<double>(at[1]), static_cast<double>(at[2]));
            }
        }
        hud = game.hud_info();
        std::copy_n(options.cross, 3, hud.cross);
        hud.pad = true, hud.reach = game.in_reach_name();
        hud.map_big = map_big, hud.map_alpha = options.map_alpha, hud.radio_pick = radio_pick;
        if (field) field->hud(hud);
        if (real && self.on()) {  // where it runs to: the flags not its own, as the minimap shows them
            site.flags.assign(3, {"", hud.map_x, hud.map_z, 0, false});
            size_t k = 0;
            for (const MapIcon& i : hud.icons)
                if (k < 3 && static_cast<int>(&i - hud.icons.data()) < 8 && i.tex != hud.flag_tex[cfg.team - 1]) site.flags[k].x = i.x, site.flags[k].z = i.z, ++k;
            std::rotate(site.flags.begin(), site.flags.begin() + 2, site.flags.end());
            site.jeep[0][0] = site.jeep[1][0] = site.flags[1].x, site.jeep[0][1] = site.jeep[1][1] = site.flags[1].z;
        }
        for (size_t f = 0; !real && f < site.flags.size() && f < hud.icons.size(); ++f) {
            const size_t owner = hud.icons[f].tex.find("flag_red") != std::string::npos ? 1 : hud.icons[f].tex.find("flag_blue") != std::string::npos ? 2 : 0;
            for (size_t k = 0; k < 3; ++k) scene[cloth + f * 3 + k].world.m[13] = k == owner ? battle::height(hm, site.flags[f].x, site.flags[f].z) : -10000.0f;
        }
        const std::vector<float> tracers = game.tracers();
        std::vector<Sprite> sprites = game.effect_sprites();
        static const std::string warm[] = {"texture/smoke", "texture/flash"};
        if (total < 2 && !real)
            for (const std::string& w : warm) {  // loads them before the first shot
                Sprite s{};
                s.pos[0] = cam.x, s.pos[1] = cam.y - 5000, s.pos[2] = cam.z, s.size = 1, s.ratio = 1, s.rgba[3] = 1, s.texture = &w, s.frames = 1;
                sprites.push_back(s);
            }
        const std::vector<MeshParticle> fx_shapes = game.effect_meshes();
        // From here to wait() nothing on this thread may touch game.phys: the draw reads the scene, the soldiers' views
        // and the copies made above, none of which the physics writes.
        auto physics_job = [&] { game.step_physics(step_dt); };
        if (stepping) beside.start(physics_job);
        renderer.draw(scene, cam, 960, 544, clock, false, tracers, game.soldiers, sprites, fx_shapes);
        timed(3, from);
        if (stepping) {  // what is left of the physics once the frame is drawn, and what came of the step
            beside.wait();
            physics += game.physics_ms;
            game.step_end(clock, step_dt);
            const float n = now_ms();
            clocks[0].last += n - from, from = n;
            stepping = false;
        }
        std::vector<HudQuad> quads = hud_layout(font, hud, 960, 544);
        const float white[4] = {1, 1, 1, 1}, yellow[4] = {1, 0.88f, 0.3f, 1}, dim[4] = {0.85f, 0.88f, 0.85f, 1};
        auto panel = [&](float x, float y, float w, float h, float a) { quads.push_back({x, y, w, h, -1, 0, 0, 0, {0.03f, 0.05f, 0.04f, a}}); };
        auto line = [&](const std::string& s, float y, const float* c, float scale = 1) { hud_text(font, s, std::round(480 - text_width(font, s, scale) / 2), y, scale, c, quads); };
        if (total < 2 && !real)
            for (const char* t : {"map_circle", "map_dot", "minimap_icon_soldier_16x16", "flag_red", "flag_blue"}) quads.push_back({0, 0, 1, 1, 0, 0, 1, 1, {1, 1, 1, 0.01f}, std::string("menu/texture/minimap/") + t});
        if (field) {
            // The pages are laid out anew in every third picture while nobody touches them (their clocks and counts
            // then move 10 times a second), in every picture while a button or a finger is down or was a moment ago:
            // the spawn screen cost 3.7 ms of a frame's 33.3 in a fight that left 0.1 over (Kbely Airfield).
            const bool hands = field_in.held || field_in.touch;
            const int page_now = (field->spawning ? 1 : 0) | (field->board ? 2 : 0) | (battle_pages->laid_out ? 4 : 0);
            field_dt += dt;
            if (hands || field_hands > 0 || page_now != field_page || ++field_wait >= 3 || !battle_pages->laid_out) {
                field_hands = hands ? 6 : field_hands - (field_hands > 0), field_page = page_now, field_wait = 0;
                field_drawn.clear(), field_kept.clear();
                float h0 = now_ms(), h1;
                field->draw(field_drawn);
                h1 = now_ms(), hud_part[0] += h1 - h0, h0 = h1;
                big_field->update(field_in, field_dt);  // the larger spawn screen and scoreboard over the original's; the battle's own display as it is
                field_dt = 0;
                h1 = now_ms(), hud_part[1] += h1 - h0, h0 = h1;
                if (battle_pages->laid_out) big_field->draw(field_kept), hud_part[2] += now_ms() - h0;
            }
            if (battle_pages->laid_out) quads.insert(quads.end(), field_kept.begin(), field_kept.end());
            else
                for (HudQuad q : field_drawn) q.x *= 1.2f, q.w *= 1.2f, q.y *= 544 / 600.0f, q.h *= 544 / 600.0f, quads.push_back(q);
            if (!hud.winner && !field->board && !battle_pages->laid_out) line(field->status(), field->spawning ? 440 : 180, white);
            if (!hud.winner && !game.alive() && !field->spawning) line("Down: class and spawn point", 214, dim);  // waiting for the wave
            if (field->spawning && !paused && !battle_pages->laid_out)
                line(field->board ? "Triangle: back    Up, Down: scroll" : "Cross: done   Up, Down: class   Left, Right: spawn point   Triangle: score board", 528, dim);
        } else if (hud.hp <= 0 && !hud.winner) line("YOU ARE DOWN", 180, white, 2), line("Back with the next wave of reinforcements", 222, dim);
        if (!hud.bare && !hud.winner && !paused && !map_big && (!hud.reach.empty() || !hud.vehicle.empty())) {  // the use button, to touch or to learn
            const std::string s = hud.vehicle.empty() ? "Triangle: " + hud.reach : "Triangle: get out";
            const float tw = text_width(font, s, 1);
            panel(946 - tw - 20, 368, tw + 20, 34, 0.55f), hud_text(font, s, std::round(946 - tw - 10), 377, 1, white, quads);
            for (size_t i = 0; i < hud.seats.size() && hud.seats.size() > 1; ++i) {  // the seats: mine, free, taken
                const float x = seat_x(i, hud.seats.size()), y = 322;
                const std::string n = std::to_string(i + 1);
                const bool mine = hud.seats[i] == 2, taken = hud.seats[i] == 1;
                quads.push_back({x, y, 42, 38, -1, 0, 0, 0, {mine ? 0.28f : 0, mine ? 0.36f : 0, mine ? 0.1f : 0, mine ? 0.85f : taken ? 0.25f : 0.55f}});
                hud_text(font, n, std::round(x + 21 - text_width(font, n, 1) / 2), y + 11, 1, mine ? yellow : taken ? dim : white, quads);
            }
        }
        if (hud.winner && !real) line("New battle in " + std::to_string(std::max(0, static_cast<int>(won_at + 11 - clock))) + " s", 230, dim);
        const size_t under = quads.size();
        if (paused && big_pause && !help) big_pause->draw(quads);
        else if (paused) {
            if (!help) panel(0, 0, 960, 544, 0.45f), panel(230, 110, 500, real ? 370 : 400, 0.8f);
            line("PAUSED", 140, white, 2);
            const std::string rows[] = {"Back to the battle", std::string("Team:  < ") + (cfg.team == 1 ? "Axis" : "Allied") + " >", std::string("Class:  < ") + kKits[cfg.kit] + " >", "Soldiers:  < " + std::to_string(cfg.soldiers) + " >", real ? "Start this battle again" : "Start this battle again with these", "Leave the battle: main menu", "Quit the game", "Buttons and touch",
                                       std::string("Larger textures:  < ") + (g_use_hd ? "On" : "Off") + " >  (next battle)", std::string("Aim down sights:  < ") + (g_use_sights ? "On" : "Off") + " >"};
            float y = kPauseTop;
            for (int i = 0; i < 10; ++i)
                if (!real || i < 1 || i > 3) {
                    if (i == row) quads.push_back({250, y - 8, 460, pause_step - 8, -1, 0, 0, 0, {0.71f, 0.82f, 0.47f, 0.3f}});
                    line(rows[i], y, i == row ? yellow : dim), y += pause_step;
                }
            if (help) {
                quads.resize(under), panel(0, 0, 960, 544, 0.88f);
                static const char* const kHelp[][2] = {
                    {"ON FOOT", "IN A VEHICLE"},
                    {"Left stick: move (gently: walk)", "Left stick: gas, brake, steer"},
                    {"Right stick: look", "Right stick: turret, look around"},
                    {"R: fire     L: zoom", "R: fire     L: second weapon, bombs"},
                    {"Cross: jump, open the parachute", "Cross, Square: dive, rise, landing ramp"},
                    {"Square: reload     held: set off charges", "Left, Right: change seat"},
                    {"Circle: crouch     held: lie down", "Triangle: get out"},
                    {"Left, Right: weapon     Triangle: get in", "Aircraft: left stick throttle and rudder,"},
                    {"Down: view     held: class and spawn point", "right stick climb, dive and roll; Square: look around"},
                    {"Select: map     held: score board", "Up: radio     Start: this menu"},
                    {"TOUCH", ""},
                    {"Menus, radio, \"Triangle\" sign: touch them", "Numbers: take that seat"},
                    {"Middle of the lower edge: weapon bar, then pick", "Vehicle picture: next free seat"},
                    {"Small map: zoom     held: large map", "Tickets, held: score board"}};
                float hy = 34;
                for (const auto& h : kHelp) {
                    const bool head = h == kHelp[0] || h == kHelp[10];
                    hud_text(font, h[0], 40, hy, 1, head ? yellow : dim, quads), hud_text(font, h[1], 500, hy, 1, head ? yellow : dim, quads), hy += 34;
                }
                line("Cross or a touch: back", 515, white);
            }
        }
        if (report_note > 0 && !paused) {
            report_note -= dt;
            const std::string said = report_name.empty() ? "The bug report could not be saved" : "Bug report saved: " DATA_DIR "/" + report_name + ".log and .jpg";
            const float tw = text_width(font, said, 1);
            panel(480 - tw / 2 - 14, 64, tw + 28, 34, 0.7f), line(said, 73, white);
        }
        if (filming && !self.film_hud) quads.clear();
        const float hud_from = now_ms();
        renderer.hud(quads, 960, 544, font.texture);
        hud_sent += now_ms() - hud_from, hud_quads += static_cast<float>(quads.size());
        timed(4, from);
        if (!paused)
            for (Clock& c : clocks) c.sum += c.last, c.worst = std::max(c.worst, c.last);
        cpu += now_ms() - begin;
        if (!paused && !skip) g_view.ease(now_ms() - begin, took > 34.5f && took < 100, dt);
        if (self.on()) {
            if (self.on() && !hud.bare) {  // the player hit, or an enemy hit by the player
                if (hud.hp < self.hp && hud.hp > 0 && self.hurts < 4) self.snap = "hurt" + std::to_string(self.hurts++), plog("HURT: %d to %d", self.hp, hud.hp);
                else if (game.strikes != self.strikes && self.hits < 3) self.snap = "strike" + std::to_string(self.hits++), plog("STRIKE %u", game.strikes);
                self.hp = hud.hp, self.strikes = game.strikes;
            }
            if (self.weak > 0 && game.alive()) game.wound_for_test(self.weak);
            self.dead_frames = game.local_kill.empty() ? 0 : self.dead_frames + 1;  // killed: what the screen says of it
            if (self.dead_frames == 20 && self.deaths < 3) self.snap = "dead" + std::to_string(self.deaths++), plog("DEAD: %s", game.local_kill.c_str());
            if (self.dead_frames == 120 && self.deaths == 1) self.snap = "deadlate";  // four seconds on: the spawn page, if it is up
            if (self.film_from >= 0) self.snap.clear();
            if (!self.snap.empty()) save_frame(self.snap), self.snap.clear(), skip = true;
            if (filming) film_whole(film_to), audio.film(film_sound), ++filmed, skip = true;
            else if (film_to && self.film_from >= 0) quit = true;  // the clip is in
            if (self.film_from < 0 && shots < 12 && (clock >= shot_at[shots] && (shots != 11 || paused))) save_frame("play" + std::to_string(shots)), ++shots, skip = true;
            if (self.film_from < 0 && clock >= 70.5f + static_cast<float>(film) * 0.125f && film < 48) film_frame(), ++film, skip = true;
            if (clock >= self.seconds) quit = true;
        }
        if (report_wanted && !paused) {  // the picture just drawn, and the log up to it
            report_wanted = false;
            report_name = save_bug_report("map " + cfg.map + ", " + std::to_string(static_cast<int>(clock)) + " s into the battle");
            report_note = 6;
            for (Clock& c : clocks) c.last = 0;  // the card's time is not the battle's
        }
        vglSwapBuffers(GL_FALSE);
        ++total;
        if (hud.winner && won_at < 0) won_at = clock, plog("battle over: %s wins, tickets %d / %d", hud.winner == 1 ? "red" : hud.winner == 2 ? "blue" : "nobody", hud.tickets[0], hud.tickets[1]);
        if (won_at >= 0 && clock > won_at + 10 && !self.on() && !online) finished = true;  // a server's round ends when the server says so
        if (online) {
            NetLine::Hold h(*wire);
            const net::Session& s = wire->s;
            if (s.stage() == net::Session::kClosed) {
                plog("[bandwidth-bound] the line to the server closed: %s; %u packets out, %u in, %u of the server's missing. CPU, GPU and memory are not the cause", s.link.message().c_str(), wire->sent, wire->got, s.link.lost());
                restart = true;
            } else if (s.stage() == net::Session::kLoading) {  // shortcut: the original loads the next level and stays; here the app starts again and joins anew
                plog("the server goes to %s %s: starting again into it", s.world.level.c_str(), s.world.mode.c_str());
                join_again(), restart = true;
            } else if (clock - net_said >= 10) {
                net_said = clock;
                plog("net: %d vehicles and %d soldiers of the server's shown, %d soldiers waiting for a stand-in (%d changes of place for a nearer one), %d vehicles without one; ping %d ms, %u of the server's packets missing, %u blocks sent again; view put right %d times (%.1f deg)", online->counts.vehicles,
                     online->counts.soldiers, online->counts.waiting, online->counts.swaps, online->counts.no_spare, s.link.ping_ms(), s.link.lost(), s.blocks_again(), online->counts.corrections, static_cast<double>(online->counts.corrected));
                const HudInfo hi = game.hud_info();
                plog("net fight: %s, health %d %%, %s with %d rounds and %d magazines more (the server's count, taken %d times); %d wounds marked, %d kill list lines; updates read %u, not read %u", game.alive() ? "alive" : "not in",
                     hi.hp, hi.weapon.c_str(), hi.rounds, hi.spare, online->counts.ammo_told, online->counts.wounds, online->counts.kill_lines, s.world.updates_read, s.world.updates_skipped);
                std::string kinds;
                for (unsigned n : s.world.skipped_of) kinds += " " + std::to_string(n);
                plog("net: updates not read by kind (none, created, soldier, player, spawns, scores, vehicle, kit, projectile, flag, parts, weapon):%s", kinds.c_str());
            }
        }
        if (span >= 10000) {  // every 10 s: the figures
            SceKernelSystemInfo s1{};
            s1.size = sizeof s1;
            sceKernelGetSystemInfo(&s1);
            int load[4];
            for (int c = 0; c < 4; ++c) load[c] = std::clamp(100 - static_cast<int>(static_cast<float>(s1.cpuInfo[c].idleClock - s0.cpuInfo[c].idleClock) / (span * 10)), 0, 100);
            const double n = frames, avg = static_cast<double>(span) / n, main = static_cast<double>(cpu) / n;
            const char* bound = late > frames / 60 ? (main > 30 ? "[CPU-bound: the main thread overran, not the GPU]" : "[GPU-bound or a hitch: the main thread was done in time]")
                              : self.swap ? "[within budget: not CPU-, GPU-, RAM-, VMEM- or bandwidth-bound]" : main > avg * 0.9 ? "[CPU-bound, not GPU-bound]" : "[GPU-bound, not CPU-bound]";
            const unsigned blocks = audio.blocks.exchange(0), us = audio.busy_us.exchange(0), top = audio.worst_us.exchange(0), voices = audio.voices.exchange(0);
            plog("  seen: haze x%.2f, detail x%.2f", static_cast<double>(g_view.now(g_view.haze)), static_cast<double>(g_view.now(g_view.detail)));
            plog("t %.0f s: avg %.2f ms, worst %.1f (its parts%s), %d of %d late %s", static_cast<double>(clock), avg, static_cast<double>(worst), worst_parts.c_str(), late, frames, bound);
            plog("  main thread %.1f ms: %s %.2f (worst %.1f), %s %.2f (%.1f), %s %.2f (%.1f), %s %.2f (%.1f), %s %.2f (%.1f)", main, clocks[0].name, static_cast<double>(clocks[0].sum) / n, static_cast<double>(clocks[0].worst), clocks[1].name,
                 static_cast<double>(clocks[1].sum) / n, static_cast<double>(clocks[1].worst), clocks[2].name, static_cast<double>(clocks[2].sum) / n, static_cast<double>(clocks[2].worst), clocks[3].name, static_cast<double>(clocks[3].sum) / n,
                 static_cast<double>(clocks[3].worst), clocks[4].name, static_cast<double>(clocks[4].sum) / n, static_cast<double>(clocks[4].worst));
            plog("  cores %d/%d/%d/%d %%; %u draws, %u triangles; posing %.2f ms; sound %.3f ms per 33.3 ms frame (%.3f ms a block, worst %.3f, up to %u voices, at least %u loud ones heard); hp %d, tickets %d / %d, flags %d / %d", load[0], load[1], load[2], load[3],
                 static_cast<unsigned>(g_render_stats.draws), static_cast<unsigned>(g_render_stats.triangles), static_cast<double>(g_render_stats.pose_ms), blocks ? static_cast<double>(us) / blocks / 1000 * (1000.0 / 30 * AudioOut::hz / 1000 / AudioOut::frames) : 0.0,
                 blocks ? static_cast<double>(us) / blocks / 1000 : 0.0, static_cast<double>(top) / 1000, voices, audio.fewest.exchange(32), hud.hp, hud.tickets[0], hud.tickets[1], hud.flags[0], hud.flags[1]);
            std::string by;
            std::sort(game.spent.begin(), game.spent.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            for (size_t i = 0; i < game.spent.size() && i < 6; ++i) {
                char b[64];
                std::snprintf(b, sizeof b, "%s%s %.2f", i ? ", " : "", game.spent[i].first, static_cast<double>(game.spent[i].second) / n);
                by += b;
            }
            game.spent.clear();
            plog("  dearest single piece: %s, %.1f ms", game.longest.first, static_cast<double>(game.longest.second)), game.longest = {"", 0.0f};
            plog("  of the first: bots %.2f (%s); physics beside the drawing %.2f", static_cast<double>(think) / n, by.c_str(), static_cast<double>(physics) / n);
            const Physics::Cost& pc = game.phys.cost;
            const double st = std::max(1, pc.steps);
            int parked = 0;
            for (int v = 0; v < static_cast<int>(game.phys.vehicles()); ++v) parked += game.phys.parked(v);
            plog("  a physics step (%.1f a frame): vehicle forces %.2f ms, moving parts %.2f, soldiers %.2f, shots %.2f, rigid bodies %.2f; %d of %d vehicles parked", st / n, static_cast<double>(pc.forces) / st,
                 static_cast<double>(pc.animate) / st, static_cast<double>(pc.soldiers) / st, static_cast<double>(pc.shots) / st, static_cast<double>(pc.bodies) / st, parked, static_cast<int>(game.phys.vehicles()));
            plog("  dearest physics step %.1f ms: vehicle forces %.1f, moving parts %.1f, soldiers %.1f, shots %.1f, rigid bodies %.1f", static_cast<double>(pc.top), static_cast<double>(pc.top_parts[0]),
                 static_cast<double>(pc.top_parts[1]), static_cast<double>(pc.top_parts[2]), static_cast<double>(pc.top_parts[3]), static_cast<double>(pc.top_parts[4]));
            {
                auto& rs = g_render_stats.sum;
                const double f = std::max(1u, rs.frames);
                plog("  drawing, ms a frame: sky and ground %.2f, animation states %.2f, bones %.2f (choosing %.2f, bending on the cores %.2f, uploads %.2f), held weapons %.2f, objects %.2f (choosing %.2f, draw calls %.2f), effects and first person %.2f",
                     rs.stage[0] / f, rs.stage[1] / f, rs.stage[2] / f, rs.pose[0] / f, rs.pose[1] / f, rs.pose[2] / f, rs.stage[3] / f, rs.stage[4] / f, rs.collect / f, rs.submit / f, rs.stage[5] / f);
                plog("  skeletons a frame: %.0f posed for %.0f shapes, %.0f bent on the CPU (%.0f points); %.0f skinned draw calls, %.0f triangles; %.0f parts in view", rs.posed / f, rs.shapes / f, rs.cpu / f, rs.cpu_points / f, rs.skin_draws / f, rs.skin_triangles / f, rs.items / f);
                plog("  effects and first person, ms a frame: sea %.2f, far trees %.2f, see-through surfaces %.2f, tracers and effect shapes %.2f, %.0f sprites %.2f, first person %.2f", rs.fx[0] / f, rs.fx[1] / f, rs.fx[2] / f, rs.fx[3] / f,
                     rs.sprites / f, rs.fx[4] / f, rs.fx[5] / f);
                {
                    float* sp = sounds.mixer.spent;
                    plog("  sound's parts, ms a frame: waiting for the lock %.2f, weighing voices %.2f, mixing %.2f, clearing up %.2f", static_cast<double>(sp[0]) / n, static_cast<double>(sp[1]) / n,
                         static_cast<double>(sp[2]) / n, static_cast<double>(sp[3]) / n);
                    sp[0] = sp[1] = sp[2] = sp[3] = 0;
                    unsigned* ct = sounds.mixer.counted;
                    const double blocks = ct[0] ? ct[0] : 1;
                    plog("  sound, a block: %.0f voices weighed, %.1f mixed (%.1f with two channels), %.0f samples one at a time", ct[1] / blocks, ct[2] / blocks, ct[3] / blocks, ct[4] / blocks);
                    ct[0] = ct[1] = ct[2] = ct[3] = ct[4] = 0;
                }
                plog("  HUD: %.0f quads a frame, %.2f ms of its time sending them", static_cast<double>(hud_quads) / n, static_cast<double>(hud_sent) / n);
                plog("  HUD's parts, ms a frame: the original's page %.2f, laying out the large one %.2f, drawing it %.2f", static_cast<double>(hud_part[0]) / n, static_cast<double>(hud_part[1]) / n, static_cast<double>(hud_part[2]) / n);
                hud_sent = hud_quads = hud_part[0] = hud_part[1] = hud_part[2] = 0;
                rs = {};
            }
            game.phys.cost = {};
            think = physics = 0;
            total_late += late, total_worst = std::max(total_worst, worst);
            span = worst = cpu = 0, frames = late = 0, s0 = s1, skip = true;  // the log line's own time is not a frame's
            for (Clock& c : clocks) c.sum = c.worst = 0;
        }
    }
    audio.stop();
    plog("played %.0f s, %d frames, %d late, worst %.1f ms", static_cast<double>(clock), total, total_late, static_cast<double>(total_worst));
    {
        const int s1 = game.stayed_at_spawn(1), h1 = game.held_there_, s2 = game.stayed_at_spawn(2), h2 = game.held_there_;
        plog("stayed at the spawn point (alive 40 s+, within 12 m): team 1 %d, team 2 %d; holding it, fighting or waiting there: %d, %d", s1, s2, h1, h2);
    }
    log_memory("after the battle");
    Vfs::on_read = nullptr;
    if (real && !read_late.empty()) {
        unsigned fresh = 0;
        if (FILE* f = std::fopen(warm_list.c_str(), "a")) {
            for (const std::string& p : read_late)
                if (known.insert(p).second) std::fprintf(f, "%s\n", p.c_str()), ++fresh;
            std::fclose(f);
        }
        plog("read during the battle: %u files, %u new to the list (first: %s)", static_cast<unsigned>(read_late.size()), fresh, read_late[0].c_str());
        for (size_t i = 0; i < read_late.size(); ++i) plog("  late read at %.1f s: %s", static_cast<double>(read_late_at[i]) / 1000, read_late[i].c_str());
    }
    if (g_film) std::fclose(g_film);
    if (film_to) std::fclose(film_to), plog("FILM: %d frames", filmed);
    if (film_sound) std::fclose(film_sound);
    if (!self.on() && !wire) cfg.save();  // a server's level and side are not the player's settings
    if (real && (finished || self.on())) {  // the original's page; then the menu, or the same battle again
        eglSwapInterval(0, 1);
        auto again = [] { if (FILE* f = std::fopen(DATA "again", "w")) std::fclose(f); };
        Campaign after = war;
        if (cfg.campaign) {
            after.fought(grade_of(game), tally_of(game));
            plog("campaign: grade %d, score %d -> %d, mission %d -> %d, ending %d", grade_of(game), war.score, after.score, war.mission + 1, after.mission + 1, after.ending);
        }
        const After choice = run_result(vfs, words, playing, game, sounds.mixer, cfg.campaign ? &after : nullptr, self.on());
        if (cfg.campaign && choice != After::Replay) plog("campaign %s", after.save(saves) ? "saved" : "NOT SAVED");
        if (choice == After::Replay) again();
        else if (choice == After::Next && cfg.campaign) {
            if (after.over()) run_ending(vfs, words, after);
            else if (!self.on()) again();
        }
    }
    return restart || finished;
}

std::string g_last_report;

// A report the player asks for (the pause menu's row): the log so far, at most its last megabyte, and the picture on
// the screen, numbered with the crash reports (twenty in all, the oldest written over). Returns its name.
static std::string save_bug_report(const std::string& where) {
    char first[300] = "\n", line[300] = "";
    int number = 0;
    long start = 0;
    if (FILE* f = std::fopen(DATA "reports/seen.txt", "r")) {
        if (!std::fgets(first, sizeof first, f)) std::strcpy(first, "\n");
        if (std::fgets(line, sizeof line, f)) number = std::atoi(line);
        if (std::fgets(line, sizeof line, f)) start = std::atol(line);
        std::fclose(f);
    }
    number = number % 20 + 1;
    if (FILE* f = std::fopen(DATA "reports/seen.txt", "w")) std::fprintf(f, "%s%d\n%ld\n", first, number, start), std::fclose(f);
    char name[64];
    std::snprintf(name, sizeof name, "reports/report_%02d", number);
    const std::string to = std::string(DATA) + name;
    sceIoRemove((to + ".log").c_str()), sceIoRemove((to + ".jpg").c_str());
    std::fflush(g_log);
    bool kept = false;
    if (FILE* in = std::fopen(DATA "play.log", "rb")) {
        if (FILE* out = std::fopen((to + ".log").c_str(), "wb")) {
            std::fseek(in, 0, SEEK_END);
            const long n = std::ftell(in), from = n > (1 << 20) ? n - (1 << 20) : 0;
            std::fseek(in, from, SEEK_SET);
            static char part[16384];
            for (size_t got; (got = std::fread(part, 1, sizeof part, in)) > 0;) std::fwrite(part, 1, got, out);
            std::fprintf(out, "\n==== BF1942 Vita bug report ====\n");
            std::fprintf(out, "build:  %s %s   version " PORT_VERSION "   title: BFVG00001\n", __DATE__, __TIME__);
            std::fprintf(out, "reason: the player asked for this report (pause menu); %s\n", where.c_str());
            std::fprintf(out, "picture: %s.jpg, the screen at that moment\n", name);
            std::fprintf(out, "share:  post this file and the picture at " REPORT_TO " (a public page), with a line on what went wrong\n");
            kept = std::fclose(out) == 0;
        }
        std::fclose(in);
    }
    if (FILE* f = std::fopen((to + ".jpg").c_str(), "wb")) film_whole(f), std::fclose(f);
    plog("REPORT: asked for by the player, %s as " DATA "%s.log and .jpg", kept ? "kept" : "NOT kept (the card did not take it)", name);
    return kept ? name : std::string();
}

// The last session's log is kept as a report when that session ended badly: it logged a failure, or it did not end
// by itself and the system has written a crash file (ux0:data/psp2core-*.psp2dmp) since. Twenty are kept, the oldest
// written over. Closing the game from the home screen leaves neither and keeps nothing. Returns the report's name.
static std::string keep_last_report() {
    std::string tail;
    if (FILE* f = std::fopen(DATA "play.log", "rb")) {
        std::fseek(f, 0, SEEK_END);
        const long n = std::ftell(f), from = n > 4096 ? n - 4096 : 0;
        std::fseek(f, from, SEEK_SET);
        tail.resize(static_cast<size_t>(n - from));
        tail.resize(std::fread(tail.data(), 1, tail.size(), f));
        std::fclose(f);
    }
    // Pair a system crash dump to this app's own previous session. The Vita writes every homebrew's dump into the
    // shared ux0:data, and this console runs other ports too, so "the newest dump" need not be ours. Only one app
    // runs at a time, so the dump whose embedded Unix time lands where our previous session's log fell quiet is ours.
    const long wall = sceKernelLibcTime(nullptr);  // now, in Unix seconds
    long prev_start = 0;       // Unix time the session that wrote the current play.log began (0: unknown)
    int number = 0;
    sceIoMkdir(DATA "reports", 0777);
    if (FILE* f = std::fopen(DATA "reports/README.txt", "w")) {  // so a player who finds the folder knows what it is
        std::fprintf(f,
            "Battlefield 1942 - PS Vita port: crash reports\n\n"
            "If the game closes unexpectedly or reports a failure, the last session's log is\n"
            "saved here as report_01.log .. report_20.log (the oldest is written over).\n"
            "Each file ends with a short summary: the build, and whether it crashed or failed.\n\n"
            "A report can also be made by hand: pause the battle (Start) and choose\n"
            "\"Save a bug report\". That keeps the log so far and a picture of the screen\n"
            "(report_NN.log and report_NN.jpg).\n\n"
            "To help get it fixed, open an issue at\n"
            "  " REPORT_TO "\n"
            "with a line on what you were doing, and attach the report's .log and .jpg.\n"
            "That page is public: anyone can read what you post there.\n\n"
            "For a crash the report also names a file in ux0:data (psp2core-*.psp2dmp). Keep\n"
            "it, but do not post it: it is a copy of the game's memory. Say that you have it.\n\n"
            "Nothing is sent by the game itself. These logs hold the engine's own diagnostic\n"
            "output: the maps played, frame times, memory, and for a network game the\n"
            "server's address and the player name you chose. No CD key, no game files.\n");
        std::fclose(f);
    }
    if (FILE* f = std::fopen(DATA "reports/seen.txt", "r")) {
        char line[300] = "";
        std::fgets(line, sizeof line, f);                       // line 1: newest-dump watermark (reference only)
        if (std::fgets(line, sizeof line, f)) number = std::atoi(line);
        if (std::fgets(line, sizeof line, f)) prev_start = std::atol(line);
        std::fclose(f);
    }
    // The wall-clock moment the previous session last logged: its start plus the last elapsed stamp in the log.
    double last_elapsed = 0;
    if (const size_t e = tail.find_last_not_of("\r\n"); e != std::string::npos) {
        const size_t ls = tail.rfind('\n', e);
        std::sscanf(tail.c_str() + (ls == std::string::npos ? 0 : ls + 1), "[%lf]", &last_elapsed);
    }
    const long quiet = prev_start > 0 ? prev_start + static_cast<long>(last_elapsed) : 0;
    std::string core, newest;  // our matched dump (if any), and the newest dump of any app (watermark)
    if (const SceUID d = sceIoDopen("ux0:data"); d >= 0) {
        SceIoDirent de{};
        while (sceIoDread(d, &de) > 0) {
            const std::string n = de.d_name;
            if (n.rfind("psp2core-", 0) != 0) continue;
            if (n > newest) newest = n;
            long t = 0;  // the Unix time the kernel wrote the dump, read from its file name
            if (std::sscanf(n.c_str(), "psp2core-%ld", &t) == 1 && quiet > 0 && t >= prev_start && t <= wall && std::labs(t - quiet) <= 30 && n > core) core = n;
        }
        sceIoDclose(d);
    }
    const bool failed = tail.find("] FAILED:") != std::string::npos || tail.find("ASSERT FAILED") != std::string::npos;
    const bool ended = failed || tail.find("] DONE") != std::string::npos;
    const bool crashed = !tail.empty() && !ended && !core.empty();  // a crash dump of ours, timed to this session
    std::string kept;
    if (failed || crashed) {
        number = number % 20 + 1;
        char name[64];
        std::snprintf(name, sizeof name, "reports/report_%02d.log", number);
        const std::string to = std::string(DATA) + name;
        sceIoRemove(to.c_str());
        sceIoRemove((to.substr(0, to.size() - 4) + ".jpg").c_str());  // a picture of a report asked for under this number before
        if (sceIoRename(DATA "play.log", to.c_str()) >= 0) {
            kept = name;
            if (FILE* f = std::fopen(to.c_str(), "a")) {
                std::fprintf(f, "\n==== BF1942 Vita crash report ====\n");
                std::fprintf(f, "build:  %s %s   version " PORT_VERSION "   title: BFVG00001 (the build that kept this; the session's own is in its first line)\n", __DATE__, __TIME__);
                if (crashed) std::fprintf(f, "reason: the app crashed; system dump timed to this session: ux0:data/%s\n", core.c_str());
                else std::fprintf(f, "reason: the session logged the failure above (FAILED / ASSERT)\n");
                std::fprintf(f, "share:  post this file at " REPORT_TO " (a public page; see README.txt here)%s\n",
                             crashed ? "; keep the crash file named above, do not post it" : "");
                std::fclose(f);
            }
        }
    }
    // Remember this session's start so the next one can time-match a dump to it, the watermark, and the report count.
    if (FILE* f = std::fopen(DATA "reports/seen.txt", "w")) std::fprintf(f, "%s\n%d\n%ld\n", newest.c_str(), number, wall), std::fclose(f);
    return kept;
}

int main() {
    sceIoMkdir(DATA_DIR, 0777);
    sceIoMkdir(DATA_DIR "/decks", 0777);
    const std::string report = g_last_report = keep_last_report();
    // A session that asked a server in is kept as join.log: when the server says no the app starts again for the
    // menu, and the reason was written over with the log (seen 2026-12-29: "no key" could not be read back).
    if (FILE* f = std::fopen(DATA "play.log", "rb")) {
        std::string head(8192, '\0');
        head.resize(std::fread(head.data(), 1, head.size(), f));
        std::fclose(f);
        if (head.find("] JOIN: ") != std::string::npos) sceIoRemove(DATA "join.log"), sceIoRename(DATA "play.log", DATA "join.log");
    }
    g_log = std::fopen(DATA "play.log", "w");
    if (!g_log) sceKernelExitProcess(1);
    static char buffer[32 * 1024];  // the engine prints a lot in a fight: written out by plog, not line by line
    std::setvbuf(g_log, buffer, _IOFBF, sizeof buffer);
    stdout = stderr = g_log;  // newlib keeps these twice
    _impure_ptr->_stdout = _impure_ptr->_stderr = g_log;
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000);
    const SceUID waker = sceKernelCreateThread("bf_awake", awake, 0x10000100, 4096, 0, 0, nullptr);
    if (waker >= 0) sceKernelStartThread(waker, 0, nullptr);
    const int grow = sceAppMgrGrowMemory(16 << 20, 1);
    plog("version " PORT_VERSION ", build of %s %s", __DATE__, __TIME__);
#ifdef BF_TEST_DATA
    plog("TEST BUILD: the data folder is " DATA_DIR "; not a build to give out");
#endif
    if (!report.empty()) plog("the last session ended badly: its log is kept as " DATA "%s", report.c_str());
    scePowerSetArmClockFrequency(444), scePowerSetBusClockFrequency(222), scePowerSetGpuClockFrequency(222), scePowerSetGpuXbarClockFrequency(166);
    plog("clocks: ARM %d, BUS %d, GPU %d, XBAR %d MHz (no overclock); DMR +16 MiB -> 0x%08X", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency(),
         static_cast<unsigned>(grow));
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    vglInitExtended(0, 960, 544, 26 * 1024 * 1024, SCE_GXM_MULTISAMPLE_4X);
    eglSwapInterval(0, 0);
    set_loading_hook(busy);
    set_shader_cache(DATA_DIR "/shaders");
    int restart = 0;
    try {
        restart = play();
        plog("DONE");
    } catch (const std::exception& e) {
        plog("FAILED: %s", e.what());
    }
    std::fclose(g_log);
    if (restart) sceAppMgrLoadExec("app0:eboot.bin", nullptr, nullptr);  // a fresh start frees everything
    sceKernelExitProcess(0);
    return 0;
}
