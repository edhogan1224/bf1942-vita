// BF1942-Vita hardware probe: a synthetic battlefield with the shape of a retail map (2048 m, 4 m height grid, 4 x 4
// ground textures), no game data. Each stage runs locked to 30 FPS, then uncapped to find the real cost.
#include "jobs_vita.h"
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <vitaGL.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
extern "C" {
int sceAppMgrGrowMemory(SceSize size, int killMiniApps);  // exported, missing from the headers; needs DMR
unsigned int _newlib_heap_size_user = 96 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;
}
using namespace JPH;

static SceUID g_log = -1;
static void plog(const char* fmt, ...) {
    char b[512];
    unsigned ms = static_cast<unsigned>(sceKernelGetProcessTimeWide() / 1000);
    int n = std::snprintf(b, sizeof b, "[%4u.%03u] ", ms / 1000, ms % 1000);
    va_list ap; va_start(ap, fmt);
    n += std::vsnprintf(b + n, sizeof b - static_cast<size_t>(n) - 1, fmt, ap);
    va_end(ap);
    n = std::min<int>(n, sizeof b - 2);
    b[n++] = '\n';
    if (g_log >= 0) sceIoWrite(g_log, b, static_cast<SceSize>(n));
}
static void tick() { sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); }
static float now_ms() { static const SceUInt64 t0 = sceKernelGetProcessTimeWide(); return static_cast<float>(sceKernelGetProcessTimeWide() - t0) * 0.001f; }
static void log_memory(const char* when) {
    SceKernelFreeMemorySizeInfo f{}; f.size = sizeof f; sceKernelGetFreeMemorySize(&f);
    plog("[RAM] %s: %d MiB outside pools, vitaGL RAM pool %u of %u MiB free | [VMEM] %d MiB outside pools, vitaGL pool %u of %u MiB free", when,
         f.size_user >> 20, vglMemFree(VGL_MEM_RAM) >> 20, vglMemTotal(VGL_MEM_RAM) >> 20, f.size_cdram >> 20,
         vglMemFree(VGL_MEM_VRAM) >> 20, vglMemTotal(VGL_MEM_VRAM) >> 20);
}

// ---- generated world
constexpr int kN = 513, kChunks = 16, kCells = 32, kTiles = 4, kTex = 1024;
constexpr float kStep = 4.0f, kWorld = 2048.0f;
static std::vector<float> g_h;
static uint32_t hash2(int x, int y) { uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
static float vnoise(float x, float y) {
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    auto v = [&](int a, int b) { return static_cast<float>(hash2(ix + a, iy + b) & 0xffff) / 65535.0f; };
    float a = v(0, 0) + (v(1, 0) - v(0, 0)) * fx, b = v(0, 1) + (v(1, 1) - v(0, 1)) * fx;
    return a + (b - a) * fy;
}
static float height_at(float x, float z) {
    float fx = std::clamp(x / kStep, 0.0f, kN - 1.01f), fz = std::clamp(z / kStep, 0.0f, kN - 1.01f);
    int i = static_cast<int>(fx), j = static_cast<int>(fz); fx -= static_cast<float>(i); fz -= static_cast<float>(j);
    const float* p = &g_h[static_cast<size_t>(j * kN + i)];
    return (p[0] * (1 - fx) + p[1] * fx) * (1 - fz) + (p[kN] * (1 - fx) + p[kN + 1] * fx) * fz;
}
static uint16_t rgb565(float r, float g, float b) {
    auto q = [](float v, float m) { return static_cast<uint16_t>(std::clamp(v, 0.0f, 1.0f) * m + 0.5f); };
    return static_cast<uint16_t>(q(r, 31) << 11 | q(g, 63) << 5 | q(b, 31));
}
// One 4 x 4 DXT1 block: two shades of one colour with a noise pattern.
static void dxt_block(uint8_t* o, float r, float g, float b, uint32_t pat) {
    uint16_t c0 = rgb565(r * 1.12f + 0.02f, g * 1.12f + 0.02f, b * 1.12f + 0.02f), c1 = rgb565(r * 0.85f, g * 0.85f, b * 0.85f);
    if (c0 < c1) std::swap(c0, c1);
    std::memcpy(o, &c0, 2); std::memcpy(o + 2, &c1, 2); std::memcpy(o + 4, &pat, 4);
}
static GLuint ground_texture(int tx, int tz) {
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    std::vector<uint8_t> d;
    int level = 0;
    for (int s = kTex; s >= 4; s /= 2, ++level) {
        int nb = s / 4; d.resize(static_cast<size_t>(nb * nb * 8));
        float m = kWorld / kTiles / static_cast<float>(nb);
        for (int j = 0; j < nb; ++j) for (int i = 0; i < nb; ++i) {
            float x = (static_cast<float>(i) + 0.5f) * m + static_cast<float>(tx) * kWorld / kTiles, z = (static_cast<float>(j) + 0.5f) * m + static_cast<float>(tz) * kWorld / kTiles;
            float slope = height_at(x + 3, z) - height_at(x - 3, z) + height_at(x, z + 3) - height_at(x, z - 3);
            float light = std::clamp(0.8f - slope * 0.09f, 0.35f, 1.15f), k = vnoise(x * 0.03f, z * 0.03f);
            bool road = std::fabs(std::sin(x * 0.006f) * 120 + 1024 - z) < 5;
            float r = road ? 0.42f : 0.36f + 0.2f * k, g = road ? 0.36f : 0.38f + 0.08f * k, b = road ? 0.28f : 0.18f + 0.08f * k;
            dxt_block(&d[static_cast<size_t>((j * nb + i) * 8)], r * light, g * light, b * light, hash2(i + tx * 9973, j + tz * 7919 + level));
        }
        glCompressedTexImage2D(GL_TEXTURE_2D, level, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, s, s, 0, static_cast<GLsizei>(d.size()), d.data());
        tick();
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

// ---- shaders. highp only for positions; texture coordinates mediump-safe per tile; colours lowp (fill rate).
static const char* kTerrVs = R"(
attribute vec3 pos; uniform mat4 vp; uniform vec3 cam; uniform vec3 tile; uniform vec2 fog;
varying vec2 uv; varying float f;
void main() { uv = (pos.xz - tile.xy) * tile.z; f = clamp((distance(pos, cam) - fog.x) * fog.y, 0.0, 1.0); gl_Position = vp * vec4(pos, 1.0); })";
static const char* kTerrFs = R"(precision mediump float;
uniform sampler2D tex; uniform lowp vec3 fogc; varying mediump vec2 uv; varying lowp float f;
void main() { lowp vec3 c = texture2D(tex, uv).rgb; gl_FragColor = vec4(mix(c, fogc, f), 1.0); })";
static const char* kObjVs = R"(
attribute vec3 pos; attribute vec3 nrm; uniform mat4 vp; uniform mat4 model; uniform vec3 cam; uniform vec2 fog; uniform vec3 tint;
varying vec3 col; varying float f;
void main() { vec4 w = model * vec4(pos, 1.0); vec3 n = (model * vec4(nrm, 0.0)).xyz;
  col = tint * (0.45 + 0.65 * max(dot(n, vec3(0.42, 0.80, 0.42)), 0.0)); f = clamp((distance(w.xyz, cam) - fog.x) * fog.y, 0.0, 1.0); gl_Position = vp * w; })";
static const char* kObjFs = R"(precision mediump float;
uniform lowp vec3 fogc; varying lowp vec3 col; varying lowp float f;
void main() { gl_FragColor = vec4(mix(col, fogc, f), 1.0); })";
static GLuint program(const char* vs, const char* fs, const char* a1) {
    GLuint p = glCreateProgram(); bool ok = true;
    for (int i = 0; i < 2; ++i) {
        GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); const char* src = i ? fs : vs;
        glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
        GLint c = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &c);
        if (!c) { char l[400] = ""; glGetShaderInfoLog(s, sizeof l, nullptr, l); plog("[shader] compile: %s", l); ok = false; }
        glAttachShader(p, s);
    }
    glBindAttribLocation(p, 0, "pos"); if (a1) glBindAttribLocation(p, 1, a1);
    glLinkProgram(p);
    GLint l = 0; glGetProgramiv(p, GL_LINK_STATUS, &l);
    plog("[shader] %s", ok && l ? "program ready" : "PROGRAM FAILED"); tick();
    return p;
}

struct Mesh { GLuint vb, ib; int n; };
// Box with subdivided faces: stands in for a model of a given triangle count.
static Mesh box(float hx, float hy, float hz, int s) {
    std::vector<float> v; std::vector<uint16_t> ix;
    const float ax[6][9] = {{1,0,0, 0,1,0, 0,0,-1}, {-1,0,0, 0,1,0, 0,0,1}, {0,1,0, 0,0,-1, 1,0,0}, {0,-1,0, 0,0,1, 1,0,0}, {0,0,1, 0,1,0, 1,0,0}, {0,0,-1, 0,1,0, -1,0,0}};
    for (auto& a : ax) {
        uint16_t base = static_cast<uint16_t>(v.size() / 6);
        for (int j = 0; j <= s; ++j) for (int i = 0; i <= s; ++i) {
            float p = 2.0f * static_cast<float>(i) / static_cast<float>(s) - 1, q = 2.0f * static_cast<float>(j) / static_cast<float>(s) - 1;
            v.insert(v.end(), {(a[0] + a[3] * q + a[6] * p) * hx, (a[1] + a[4] * q + a[7] * p) * hy, (a[2] + a[5] * q + a[8] * p) * hz, a[0], a[1], a[2]});
        }
        for (int j = 0; j < s; ++j) for (int i = 0; i < s; ++i) {
            uint16_t o = static_cast<uint16_t>(base + j * (s + 1) + i), w = static_cast<uint16_t>(s + 1);
            ix.insert(ix.end(), {o, static_cast<uint16_t>(o + 1), static_cast<uint16_t>(o + w), static_cast<uint16_t>(o + 1), static_cast<uint16_t>(o + w + 1), static_cast<uint16_t>(o + w)});
        }
    }
    Mesh m; GLuint b[2]; glGenBuffers(2, b); m.vb = b[0]; m.ib = b[1]; m.n = static_cast<int>(ix.size());
    glBindBuffer(GL_ARRAY_BUFFER, m.vb); glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * 4), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ib); glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(ix.size() * 2), ix.data(), GL_STATIC_DRAW);
    return m;
}

// ---- physics layers
struct BPL final : BroadPhaseLayerInterface {
    uint GetNumBroadPhaseLayers() const override { return 2; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return BroadPhaseLayer(static_cast<uint8>(l)); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(BroadPhaseLayer) const override { return "layer"; }
#endif
};
struct OBF final : ObjectVsBroadPhaseLayerFilter { bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return a == 1 || b == BroadPhaseLayer(1); } };
struct OPF final : ObjectLayerPairFilter { bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override { return a == 1 || b == 1; } };

struct Planes { Vec4 p[5]; };
static bool visible(const Planes& f, Vec3 c, float r) { for (auto& p : f.p) if (p.GetX() * c.GetX() + p.GetY() * c.GetY() + p.GetZ() * c.GetZ() + p.GetW() < -r) return false; return true; }

struct Stage { const char* name; int buildings, vehicles, soldiers; };
static const Stage kStages[] = {{"terrain only", 0, 0, 0}, {"250 buildings", 250, 0, 0}, {"8 vehicles, 16 soldiers", 250, 8, 16},
                                {"16 vehicles, 32 soldiers", 250, 16, 32}, {"32 vehicles, 64 soldiers", 250, 32, 64}};

int main() {
    sceIoMkdir("ux0:data/bf1942", 0777);
    g_log = sceIoOpen("ux0:data/bf1942/probe.log", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000);
    int grow = sceAppMgrGrowMemory(16 << 20, 1);
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);
    plog("clocks: ARM %d, BUS %d, GPU %d, XBAR %d MHz; DMR +16 MiB -> 0x%08X", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
         scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency(), grow);
    vglInitExtended(0, 960, 544, 32 * 1024 * 1024, SCE_GXM_MULTISAMPLE_4X);
    log_memory("after graphics start");

    float t = now_ms();
    g_h.resize(kN * kN);
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        float x = static_cast<float>(i), z = static_cast<float>(j);
        g_h[static_cast<size_t>(j * kN + i)] = 70 * vnoise(x * 0.012f, z * 0.012f) + 14 * vnoise(x * 0.05f, z * 0.05f) + 2 * vnoise(x * 0.2f, z * 0.2f);
    }
    GLuint tiles[kTiles * kTiles];
    for (int b = 0; b < kTiles; ++b) for (int a = 0; a < kTiles; ++a) tiles[b * kTiles + a] = ground_texture(a, b);

    // terrain: one vertex buffer per chunk, three shared index lists (every 1st, 2nd, 4th grid line)
    struct Chunk { GLuint vb; Vec3 c; float r; };
    std::vector<Chunk> chunks;
    for (int cz = 0; cz < kChunks; ++cz) for (int cx = 0; cx < kChunks; ++cx) {
        std::vector<float> v; float lo = 1e9f, hi = -1e9f;
        for (int j = 0; j <= kCells; ++j) for (int i = 0; i <= kCells; ++i) {
            int gx = cx * kCells + i, gz = cz * kCells + j; float h = g_h[static_cast<size_t>(gz * kN + gx)];
            lo = std::min(lo, h); hi = std::max(hi, h);
            v.insert(v.end(), {static_cast<float>(gx) * kStep, h, static_cast<float>(gz) * kStep});
        }
        Chunk c; glGenBuffers(1, &c.vb); glBindBuffer(GL_ARRAY_BUFFER, c.vb); glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * 4), v.data(), GL_STATIC_DRAW);
        float s = kCells * kStep; c.c = Vec3((static_cast<float>(cx) + 0.5f) * s, (lo + hi) * 0.5f, (static_cast<float>(cz) + 0.5f) * s);
        c.r = std::sqrt(s * s * 0.5f + (hi - lo) * (hi - lo) * 0.25f);
        chunks.push_back(c);
    }
    GLuint ib[3]; int in[3]; glGenBuffers(3, ib);
    for (int l = 0; l < 3; ++l) {
        std::vector<uint16_t> ix; int st = 1 << l, w = kCells + 1;
        for (int j = 0; j < kCells; j += st) for (int i = 0; i < kCells; i += st) {
            auto id = [&](int a, int b) { return static_cast<uint16_t>((j + b * st) * w + i + a * st); };
            ix.insert(ix.end(), {id(0, 0), id(0, 1), id(1, 0), id(1, 0), id(0, 1), id(1, 1)});
        }
        in[l] = static_cast<int>(ix.size());
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib[l]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(ix.size() * 2), ix.data(), GL_STATIC_DRAW);
    }
    Mesh m_house = box(6, 4, 8, 6), m_veh = box(1.5f, 1.1f, 3, 8), m_man = box(0.3f, 0.9f, 0.3f, 4);
    GLuint pt = program(kTerrVs, kTerrFs, nullptr), po = program(kObjVs, kObjFs, "nrm");
    plog("world generated in %d ms: 256 terrain sections, 16 ground textures (1024 x 1024 DXT1)", static_cast<int>(now_ms() - t));
    log_memory("after world load");

    RegisterDefaultAllocator();
    Factory::sInstance = new Factory();
    RegisterTypes();
    TempAllocatorImpl temp(16 * 1024 * 1024);
    JobSystemVita jobs(1024, 8, 3);
    BPL bpl; OBF obf; OPF opf;
    PhysicsSystem phys; phys.Init(1024, 0, 2048, 1024, bpl, obf, opf);
    phys.SetGravity(Vec3(0, -14.73f, 0));
    BodyInterface& bi = phys.GetBodyInterface();
    {
        std::vector<float> s(512 * 512);
        for (int j = 0; j < 512; ++j) std::memcpy(&s[static_cast<size_t>(j * 512)], &g_h[static_cast<size_t>(j * kN)], 512 * 4);
        HeightFieldShapeSettings hs(s.data(), Vec3::sZero(), Vec3(kStep, 1, kStep), 512);
        auto r = hs.Create();
        if (r.HasError()) plog("[physics] height field failed: %s", r.GetError().c_str());
        else bi.CreateAndAddBody(BodyCreationSettings(r.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, 0), EActivation::DontActivate);
    }
    struct House { Mat44 m; Vec3 c; };
    std::vector<House> houses;
    RefConst<Shape> house_shape = new BoxShape(Vec3(6, 4, 8));
    for (int i = 0; i < 250; ++i) {  // five villages along the road
        int v = i % 5; float x = 350.0f + static_cast<float>(v) * 330 + static_cast<float>(hash2(i, 1) % 260) - 130, z = std::sin(x * 0.006f) * 120 + 1024 + static_cast<float>(hash2(i, 2) % 260) - 130;
        Vec3 c(x, height_at(x, z) + 3, z); Quat q = Quat::sRotation(Vec3::sAxisY(), static_cast<float>(hash2(i, 3) % 4) * 0.7f);
        houses.push_back({Mat44::sRotationTranslation(q, c), c});
        bi.CreateAndAddBody(BodyCreationSettings(house_shape, RVec3(c), q, EMotionType::Static, 0), EActivation::DontActivate);
    }
    phys.OptimizeBroadPhase();
    log_memory("after physics start");

    std::vector<BodyID> movers; int nveh = 0;
    RefConst<Shape> veh_shape = new BoxShape(Vec3(1.5f, 1.1f, 3)), man_shape = new CapsuleShape(0.6f, 0.3f);
    GLint tvp = glGetUniformLocation(pt, "vp"), tcam = glGetUniformLocation(pt, "cam"), ttile = glGetUniformLocation(pt, "tile"), tfog = glGetUniformLocation(pt, "fog"), tfc = glGetUniformLocation(pt, "fogc");
    GLint ovp = glGetUniformLocation(po, "vp"), omodel = glGetUniformLocation(po, "model"), ocam = glGetUniformLocation(po, "cam"), ofog = glGetUniformLocation(po, "fog"), ofc = glGetUniformLocation(po, "fogc"), otint = glGetUniformLocation(po, "tint");
    glClearColor(0.66f, 0.73f, 0.80f, 1); glEnable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    const float fog0 = 350, fog1 = 800;
    float cam_t = 0; int nsold = 0;

    for (const Stage& st : kStages) {
        for (; nveh < st.vehicles; ++nveh) {
            float x = 500.0f + static_cast<float>(hash2(nveh, 5) % 500), z = std::sin(x * 0.006f) * 120 + 1024 + static_cast<float>(hash2(nveh, 6) % 80) - 40;
            BodyCreationSettings s(veh_shape, RVec3(x, height_at(x, z) + 3, z), Quat::sIdentity(), EMotionType::Dynamic, 1);
            s.mAllowSleeping = false; s.mFriction = 0.3f; s.mUserData = 1; movers.push_back(bi.CreateAndAddBody(s, EActivation::Activate));
        }
        for (; nsold < st.soldiers; ++nsold) {
            float x = 500.0f + static_cast<float>(hash2(nsold, 7) % 500), z = std::sin(x * 0.006f) * 120 + 1024 + static_cast<float>(hash2(nsold, 8) % 80) - 40;
            BodyCreationSettings s(man_shape, RVec3(x, height_at(x, z) + 2, z), Quat::sIdentity(), EMotionType::Dynamic, 1);
            s.mAllowSleeping = false; s.mAllowedDOFs = EAllowedDOFs::TranslationX | EAllowedDOFs::TranslationY | EAllowedDOFs::TranslationZ; s.mUserData = 0;
            movers.push_back(bi.CreateAndAddBody(s, EActivation::Activate));
        }
        for (int capped = 1; capped >= 0; --capped) {
            eglSwapInterval(0, capped ? 2 : 0);
            SceKernelSystemInfo s0{}; s0.size = sizeof s0; SceKernelSystemInfo s1 = s0;
            const int warm = 20, frames = 200; float start = 0, last = now_ms(), cpu = 0, phy = 0, worst = 0; int miss = 0; long tris = 0, draws = 0;
            for (int f = 0; f < warm + frames; ++f) {
                tick();
                float b = now_ms(), dt = std::min((b - last) * 0.001f, 0.1f);
                if (f == warm) { start = b; sceKernelGetSystemInfo(&s0); }
                if (f > warm) { worst = std::max(worst, b - last); if (b - last > 34.5f) ++miss; }
                last = b; cam_t += dt;
                if (!movers.empty()) {  // always one 1/30 s step per frame: the load a 30 FPS game has
                    for (size_t i = 0; i < movers.size(); ++i) {
                        Vec3 v = bi.GetLinearVelocity(movers[i]); float a = cam_t * 0.15f + static_cast<float>(i), sp = bi.GetUserData(movers[i]) ? 9.0f : 4.0f;
                        bi.SetLinearVelocity(movers[i], Vec3(std::cos(a) * sp, v.GetY(), std::sin(a) * sp));
                    }
                    phys.Update(1.0f / 30.0f, 2, &temp, &jobs);
                }
                float p = now_ms();
                // camera: drives along the road at 12 m/s, 14 m up
                float cx = 450 + std::fmod(cam_t * 12, 700.0f), cz = std::sin(cx * 0.006f) * 120 + 1024, cy = height_at(cx, cz) + 14;
                Vec3 eye(cx, cy, cz), fw = Vec3(1, -0.12f, 0.35f * std::sin(cam_t * 0.2f)).Normalized(), rt = fw.Cross(Vec3::sAxisY()).Normalized(), up = rt.Cross(fw);
                const float ty = 0.5774f, tx = ty * 960 / 544, zn = 0.5f, zf = 850;
                Mat44 view(Vec4(rt.GetX(), up.GetX(), -fw.GetX(), 0), Vec4(rt.GetY(), up.GetY(), -fw.GetY(), 0), Vec4(rt.GetZ(), up.GetZ(), -fw.GetZ(), 0), Vec4(-rt.Dot(eye), -up.Dot(eye), fw.Dot(eye), 1));
                Mat44 proj(Vec4(1 / tx, 0, 0, 0), Vec4(0, 1 / ty, 0, 0), Vec4(0, 0, -(zf + zn) / (zf - zn), -1), Vec4(0, 0, -2 * zf * zn / (zf - zn), 0));
                Mat44 vp = proj * view; Float4 vpf[4]; vp.StoreFloat4x4(vpf);
                auto plane = [&](Vec3 n) { n = n.Normalized(); return Vec4(n, -n.Dot(eye)); };
                Planes fr{{plane(fw * tx + rt), plane(fw * tx - rt), plane(fw * ty + up), plane(fw * ty - up), Vec4(-fw, fw.Dot(eye) + zf)}};
                long dt_tris = 0, dt_draws = 0;
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                glUseProgram(pt);
                glUniformMatrix4fv(tvp, 1, GL_FALSE, &vpf[0].x); glUniform3f(tcam, cx, cy, cz); glUniform2f(tfog, fog0, 1 / (fog1 - fog0)); glUniform3f(tfc, 0.66f, 0.73f, 0.80f);
                glEnableVertexAttribArray(0); glDisableVertexAttribArray(1);
                for (int tl = 0; tl < kTiles * kTiles; ++tl) {
                    bool bound = false;
                    for (int k = 0; k < 16; ++k) {
                        int x = (tl % kTiles) * 4 + k % 4, z = (tl / kTiles) * 4 + k / 4; const Chunk& c = chunks[static_cast<size_t>(z * kChunks + x)];
                        if (!visible(fr, c.c, c.r)) continue;
                        if (!bound) { glBindTexture(GL_TEXTURE_2D, tiles[tl]); glUniform3f(ttile, static_cast<float>(tl % kTiles) * 512, static_cast<float>(tl / kTiles) * 512, 1 / 512.0f); bound = true; }
                        float d = (c.c - eye).Length() - c.r; int l = d < 120 ? 0 : d < 350 ? 1 : 2;
                        glBindBuffer(GL_ARRAY_BUFFER, c.vb); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
                        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib[l]); glDrawElements(GL_TRIANGLES, in[l], GL_UNSIGNED_SHORT, nullptr);
                        dt_tris += in[l] / 3; ++dt_draws;
                    }
                }
                glUseProgram(po); glEnableVertexAttribArray(1);
                glUniformMatrix4fv(ovp, 1, GL_FALSE, &vpf[0].x); glUniform3f(ocam, cx, cy, cz); glUniform2f(ofog, fog0, 1 / (fog1 - fog0)); glUniform3f(ofc, 0.66f, 0.73f, 0.80f);
                auto use = [&](const Mesh& m, float r, float g, float bl) {
                    glBindBuffer(GL_ARRAY_BUFFER, m.vb); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, nullptr); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, reinterpret_cast<void*>(12));
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ib); glUniform3f(otint, r, g, bl);
                };
                auto draw = [&](const Mesh& m, const Mat44& w) { Float4 mf[4]; w.StoreFloat4x4(mf); glUniformMatrix4fv(omodel, 1, GL_FALSE, &mf[0].x); glDrawElements(GL_TRIANGLES, m.n, GL_UNSIGNED_SHORT, nullptr); dt_tris += m.n / 3; ++dt_draws; };
                use(m_house, 0.72f, 0.64f, 0.52f);
                for (int i = 0; i < st.buildings; ++i) if (visible(fr, houses[static_cast<size_t>(i)].c, 11)) draw(m_house, houses[static_cast<size_t>(i)].m);
                for (int pass = 0; pass < 2; ++pass) {
                    const Mesh& m = pass ? m_man : m_veh;
                    if (pass) use(m, 0.40f, 0.42f, 0.22f); else use(m, 0.28f, 0.34f, 0.20f);
                    for (BodyID id : movers) if (bi.GetUserData(id) == static_cast<uint64>(1 - pass)) { Mat44 w = bi.GetWorldTransform(id); if (visible(fr, w.GetTranslation(), 4)) draw(m, w); }
                }
                float e = now_ms();
                vglSwapBuffers(GL_FALSE);
                if (f >= warm) { cpu += e - b; phy += p - b; tris += dt_tris; draws += dt_draws; }
            }
            float total = now_ms() - start; sceKernelGetSystemInfo(&s1);
            int load[4]; for (int c = 0; c < 4; ++c) load[c] = std::clamp(100 - static_cast<int>(static_cast<float>(s1.cpuInfo[c].idleClock - s0.cpuInfo[c].idleClock) / (total * 10)), 0, 100);
            float avg = total / frames, ac = cpu / frames; auto h = [](float v) { return static_cast<int>(v * 100 + 0.5f); };
            if (capped) {
                plog("STAGE %s | locked 30: avg %d.%02d ms, worst %d.%02d ms, %d of %d frames late %s", st.name, h(avg) / 100, h(avg) % 100, h(worst) / 100, h(worst) % 100, miss, frames, miss > 4 ? "[OVER BUDGET]" : "[within budget: not CPU-, GPU-, RAM-, VMEM- or bandwidth-bound]");
            } else {
                bool cb = ac > avg * 0.9f;
                plog("  uncapped: avg %d.%02d ms (main thread %d.%02d: physics %d.%02d, drawing calls %d.%02d) %s", h(avg) / 100, h(avg) % 100, h(ac) / 100, h(ac) % 100, h(phy / frames) / 100, h(phy / frames) % 100, h(ac - phy / frames) / 100, h(ac - phy / frames) % 100,
                     cb ? "[CPU-bound, not GPU-bound: main thread fills the frame]" : "[GPU-bound, not CPU-bound: main thread waits for the GPU]");
            }
            plog("  core load %d/%d/%d/%d %%, %ld triangles, %ld draws per frame", load[0], load[1], load[2], load[3], tris / frames, draws / frames);
        }
    }
    log_memory("at end");
    plog("DONE");
    sceIoClose(g_log);
    sceKernelExitProcess(0);
    return 0;
}
