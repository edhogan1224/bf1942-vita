// Made-up soldiers in the game's file formats: skeleton, skinned body, first-person arms and every animation state the
// game asks for. No game data. Body space: metres, y up, facing +z, x to the right.
#pragma once
#include <array>
#include <functional>

#include "../enginetest/level.h"

namespace battle {

using testlevel::Bytes;
using testlevel::Part;
using testlevel::Writer;
using obf::Mat4;
using V3 = std::array<float, 3>;

enum B { Root, Pelvis, Spine, Head, RArm, RFore, RHand, LArm, LFore, LHand, RThigh, RCalf, RFoot, LThigh, LCalf, LFoot, kBones };
struct BoneDef { const char* name; int parent; V3 at; };
inline const BoneDef kRig[kBones] = {
    {"Root", -1, {0, 0, 0}}, {"Body Pelvis", Root, {0, 0.95f, 0}}, {"Body Spine", Pelvis, {0, 0.15f, 0}}, {"Body Head", Spine, {0, 0.45f, 0}},
    {"Body R UpperArm", Spine, {0.2f, 0.34f, 0}}, {"Body R Forearm", RArm, {0, -0.28f, 0}}, {"Bip01 R Hand", RFore, {0, -0.26f, 0}},
    {"Body L UpperArm", Spine, {-0.2f, 0.34f, 0}}, {"Body L Forearm", LArm, {0, -0.28f, 0}}, {"Body L Hand", LFore, {0, -0.26f, 0}},
    {"Body R Thigh", Pelvis, {0.1f, -0.03f, 0}}, {"Body R Calf", RThigh, {0, -0.45f, 0}}, {"Body R Foot", RCalf, {0, -0.42f, 0}},
    {"Body L Thigh", Pelvis, {-0.1f, -0.03f, 0}}, {"Body L Calf", LThigh, {0, -0.45f, 0}}, {"Body L Foot", LCalf, {0, -0.42f, 0}}};

inline V3 rest(int b) {  // bone origin in the rest pose (no bone is turned there)
    V3 p{};
    for (; b >= 0; b = kRig[b].parent)
        for (size_t k = 0; k < 3; ++k) p[k] += kRig[b].at[k];
    return p;
}

// ---- the body: rings of 10 points joined into tubes; a ring at a joint follows both bones
struct Body {
    Part part;
    std::vector<std::pair<int, std::pair<int, float>>> bones;  // per vertex: bone, second bone and its share
    struct Ring { float x, y, z, rx, rz; int a, b; float share; };
    // v: the texture's band, 0 helmet, 1 skin, 2 cloth, 3 leather
    void tube(const std::vector<Ring>& rs, int band) {
        constexpr int n = 10;
        const float v = (static_cast<float>(band) + 0.5f) / 4;
        for (size_t i = 0; i + 1 < rs.size(); ++i)
            for (int k = 0; k < n; ++k) {
                const uint16_t base = static_cast<uint16_t>(part.v.size() / 8);
                for (int c = 0; c < 4; ++c) {
                    const Ring& r = rs[i + static_cast<size_t>(c >> 1)];
                    const float t = static_cast<float>((k + (c & 1)) % n) * 6.2831853f / n, cs = std::cos(t), sn = std::sin(t);
                    const float nl = std::max(1e-4f, std::hypot(cs * r.rz, sn * r.rx));
                    part.v.insert(part.v.end(), {r.x + cs * r.rx, r.y, r.z + sn * r.rz, cs * r.rz / nl, 0, sn * r.rx / nl,
                                                 static_cast<float>(k + (c & 1)) / n * 2, v + ((c >> 1) ? 0.06f : -0.06f)});
                    bones.push_back({r.a, {r.b, r.share}});
                }
                for (int q : {0, 2, 1, 1, 2, 3}) part.ix.push_back(static_cast<uint16_t>(base + q));
            }
    }
    void box(float x0, float y0, float z0, float x1, float y1, float z1, int bone, int band) {
        const size_t from = part.v.size();
        part.box(x0, y0, z0, x1, y1, z1, 0.4f, 1);
        const float o[3] = {x0, y0, z0}, a[3] = {x1 - x0, 0, 0}, b[3] = {0, 0, z1 - z0};
        part.quad(o, a, b, 0.4f, 1);
        for (size_t i = from; i < part.v.size(); i += 8) part.v[i + 7] = (static_cast<float>(band) + 0.4f + 0.2f * part.v[i + 7]) / 4, bones.push_back({bone, {bone, 0}});
    }
};

inline void arms(Body& m, bool shoulders) {
    for (float s : {1.0f, -1.0f}) {
        const int up = s > 0 ? RArm : LArm, fore = s > 0 ? RFore : LFore, hand = s > 0 ? RHand : LHand;
        const float x = 0.2f * s;
        std::vector<Body::Ring> r;
        if (shoulders) r = {{x * 0.8f, 1.49f, 0, 0.03f, 0.03f, Spine, up, 0.4f}, {x, 1.46f, 0, 0.065f, 0.07f, up, Spine, 0.3f}};
        r.insert(r.end(), {{x, 1.36f, 0, 0.062f, 0.065f, up, up, 0}, {x, 1.22f, 0, 0.052f, 0.055f, up, fore, 0.15f}, {x, 1.16f, 0, 0.05f, 0.052f, up, fore, 0.5f},
                           {x, 1.10f, 0, 0.048f, 0.05f, fore, up, 0.15f}, {x, 0.92f, 0, 0.037f, 0.04f, fore, fore, 0}});
        m.tube(r, 2);
        m.box(x - 0.028f, 0.81f, -0.04f, x + 0.028f, 0.925f, 0.045f, hand, 1);
    }
}

inline Body body() {
    Body m;
    m.tube({{0, 0.84f, 0, 0.06f, 0.06f, Pelvis, Pelvis, 0}, {0, 0.88f, 0, 0.165f, 0.12f, Pelvis, Pelvis, 0}, {0, 1.0f, 0, 0.16f, 0.115f, Pelvis, Spine, 0.2f}, {0, 1.08f, 0, 0.155f, 0.11f, Spine, Pelvis, 0.4f},
            {0, 1.18f, 0, 0.17f, 0.115f, Spine, Spine, 0}, {0, 1.34f, 0, 0.195f, 0.125f, Spine, Spine, 0}, {0, 1.45f, 0, 0.18f, 0.11f, Spine, Spine, 0}, {0, 1.51f, 0, 0.07f, 0.07f, Spine, Spine, 0}}, 2);
    m.tube({{0, 1.0f, 0, 0.17f, 0.125f, Pelvis, Spine, 0.2f}, {0, 1.05f, 0, 0.17f, 0.125f, Pelvis, Spine, 0.4f}}, 3);  // belt
    m.tube({{0, 1.49f, 0.01f, 0.055f, 0.055f, Spine, Head, 0.3f}, {0, 1.56f, 0.01f, 0.055f, 0.06f, Head, Spine, 0.3f}, {0, 1.585f, 0.02f, 0.07f, 0.085f, Head, Head, 0}, {0, 1.65f, 0.015f, 0.082f, 0.1f, Head, Head, 0}, {0, 1.74f, 0.01f, 0.085f, 0.1f, Head, Head, 0}}, 1);
    m.box(-0.012f, 1.635f, 0.1f, 0.012f, 1.675f, 0.135f, Head, 1);  // nose: shows where he looks
    m.tube({{0, 1.69f, 0, 0.135f, 0.15f, Head, Head, 0}, {0, 1.74f, 0, 0.118f, 0.132f, Head, Head, 0}, {0, 1.8f, 0, 0.1f, 0.112f, Head, Head, 0}, {0, 1.84f, 0, 0.055f, 0.065f, Head, Head, 0}, {0, 1.85f, 0, 0.005f, 0.005f, Head, Head, 0}}, 0);
    m.box(-0.15f, 1.12f, -0.24f, 0.15f, 1.42f, -0.11f, Spine, 3);  // pack
    for (float s : {1.0f, -1.0f}) {
        const int th = s > 0 ? RThigh : LThigh, ca = s > 0 ? RCalf : LCalf, ft = s > 0 ? RFoot : LFoot;
        const float x = 0.1f * s;
        m.tube({{x * 0.8f, 0.97f, 0, 0.07f, 0.08f, Pelvis, Pelvis, 0}, {x, 0.9f, 0, 0.095f, 0.105f, Pelvis, th, 0.5f}, {x, 0.8f, 0, 0.09f, 0.1f, th, th, 0}, {x, 0.55f, 0, 0.07f, 0.075f, th, ca, 0.15f},
                {x, 0.47f, 0, 0.065f, 0.068f, th, ca, 0.5f}, {x, 0.4f, 0, 0.065f, 0.068f, ca, th, 0.15f}, {x, 0.27f, 0, 0.06f, 0.066f, ca, ca, 0}}, 2);
        m.tube({{x, 0.28f, 0, 0.066f, 0.07f, ca, ca, 0}, {x, 0.1f, 0, 0.05f, 0.055f, ca, ft, 0.4f}, {x, 0.06f, 0, 0.05f, 0.06f, ft, ft, 0}}, 3);
        m.box(x - 0.05f, 0, -0.08f, x + 0.05f, 0.09f, 0.18f, ft, 3);
    }
    arms(m, true);
    return m;
}

inline Bytes skin(const Body& m) {
    Writer w;
    const size_t n = m.part.v.size() / 8;
    w.u32(1), w.u32(n);
    for (size_t i = 0; i < n; ++i) {
        const float* p = &m.part.v[i * 8];
        const int a = m.bones[i].first, b = m.bones[i].second.first;
        const float s = m.bones[i].second.second;
        w.raw(p, 12), w.d.push_back(s > 0 ? 2 : 1);
        for (auto [bone, weight] : {std::pair<int, float>{a, 1 - s}, {b, s}}) {
            if (!(weight > 0)) continue;
            const V3 o = rest(bone);
            w.u16(bone), w.f(weight);
            for (size_t k = 0; k < 3; ++k) w.f(p[k] - o[k]);
        }
    }
    w.u16(kBones);
    for (auto& b : kRig) w.name(b.name);
    return w.d;
}

inline Bytes skeleton(const std::vector<BoneDef>& bones) {
    Writer w;
    w.u32(1), w.u32(bones.size());
    for (auto& b : bones) {
        w.name(b.name), w.u16(b.parent);
        for (int r = 0; r < 3; ++r) w.f(r == 0), w.f(r == 1), w.f(r == 2), w.f(b.at[static_cast<size_t>(r)]);
    }
    return w.d;
}

// ---- poses: hands and feet are put where they belong, elbows and knees follow
struct Pose {
    V3 pelvis{0, 0.93f, 0}, pelvis_turn{0, 0, 0};       // turns: yaw, pitch (+ leans forward), roll in degrees
    V3 foot[2] = {{0.12f, 0.05f, 0}, {-0.12f, 0.05f, 0}}, foot_turn[2] = {};  // ankles in root space; [0] right
    V3 spine_turn{0, 0, 0}, head_turn{0, 0, 0};
    V3 hand[2] = {{0.24f, -0.15f, 0.05f}, {-0.24f, -0.15f, 0.05f}}, hand_turn[2] = {};  // wrists in the spine's space
};
inline Mat4 turn(const V3& t) { return obf::rotation_ypr(t[0], t[1], t[2]); }
inline V3 mul(const Mat4& m, const V3& p, float w = 1) {
    V3 o;
    for (size_t i = 0; i < 3; ++i) o[i] = m.m[i] * p[0] + m.m[4 + i] * p[1] + m.m[8 + i] * p[2] + m.m[12 + i] * w;
    return o;
}
inline Mat4 inverse(const Mat4& m) {  // rotation and translation only
    Mat4 r = Mat4::identity();
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) r.m[a * 4 + b] = m.m[b * 4 + a];
    V3 t = mul(r, {m.m[12], m.m[13], m.m[14]}, 0);
    for (size_t a = 0; a < 3; ++a) r.m[12 + a] = -t[a];
    return r;
}
inline float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V3 unit(V3 a) {
    const float l = std::sqrt(std::max(dot(a, a), 1e-12f));
    return {a[0] / l, a[1] / l, a[2] / l};
}
inline V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
// A limb bone at `at` whose -y runs to `to`, its z as near `front` as it can be.
inline Mat4 along(const V3& at, const V3& to, const V3& front) {
    V3 y = unit({at[0] - to[0], at[1] - to[1], at[2] - to[2]}), x = unit(cross(y, front)), z = cross(x, y);
    Mat4 m = Mat4::identity();
    for (size_t i = 0; i < 3; ++i) m.m[i] = x[i], m.m[4 + i] = y[i], m.m[8 + i] = z[i], m.m[12 + i] = at[i];
    return m;
}
// Two bones of lengths a, b from s to t, bending towards pole; knees bend to the bones' front, elbows to their back.
inline void limb(const V3& s, V3 t, float a, float b, const V3& pole, bool knee, Mat4& first, Mat4& second) {
    V3 d = {t[0] - s[0], t[1] - s[1], t[2] - s[2]};
    float l = std::sqrt(dot(d, d));
    const V3 u = unit(d);
    if (l > (a + b) * 0.998f) l = (a + b) * 0.998f, t = {s[0] + u[0] * l, s[1] + u[1] * l, s[2] + u[2] * l};
    const float k = (a * a - b * b + l * l) / (2 * l), h = std::sqrt(std::max(0.0f, a * a - k * k)), pd = dot(pole, u);
    const V3 out = unit({pole[0] - u[0] * pd, pole[1] - u[1] * pd, pole[2] - u[2] * pd});
    const V3 e = {s[0] + u[0] * k + out[0] * h, s[1] + u[1] * k + out[1] * h, s[2] + u[2] * k + out[2] * h};
    const V3 front = knee ? out : V3{-out[0], -out[1], -out[2]};
    first = along(s, e, front), second = along(e, t, front);
}

inline std::array<Mat4, kBones> solve(const Pose& p) {  // local matrices
    std::array<Mat4, kBones> w, l;
    auto child = [&](int b, const Mat4& t) { w[static_cast<size_t>(b)] = w[static_cast<size_t>(kRig[b].parent)] * obf::translate(kRig[b].at[0], kRig[b].at[1], kRig[b].at[2]) * t; };
    w[Root] = Mat4::identity();
    w[Pelvis] = obf::translate(p.pelvis[0], p.pelvis[1], p.pelvis[2]) * turn(p.pelvis_turn);
    child(Spine, turn(p.spine_turn)), child(Head, turn(p.head_turn));
    for (int s = 0; s < 2; ++s) {
        const size_t q = static_cast<size_t>(s);
        const int arm = s ? LArm : RArm, leg = s ? LThigh : RThigh;
        const Mat4& sp = w[Spine];
        const V3 shoulder = mul(sp, kRig[arm].at), wrist = mul(sp, p.hand[q]), elbow = mul(sp, {s ? -0.5f : 0.5f, -1, -0.15f}, 0);
        limb(shoulder, wrist, 0.28f, 0.26f, elbow, false, w[static_cast<size_t>(arm)], w[static_cast<size_t>(arm + 1)]);
        const V3 at = mul(w[static_cast<size_t>(arm + 1)], {0, -0.26f, 0});
        w[static_cast<size_t>(arm + 2)] = sp * turn(p.hand_turn[q]);
        for (size_t k = 0; k < 3; ++k) w[static_cast<size_t>(arm + 2)].m[12 + k] = at[k];
        const V3 hip = mul(w[Pelvis], kRig[leg].at), knee = mul(w[Pelvis], {s ? -0.12f : 0.12f, 0, 1}, 0);
        limb(hip, p.foot[q], 0.45f, 0.42f, knee, true, w[static_cast<size_t>(leg)], w[static_cast<size_t>(leg + 1)]);
        const V3 an = mul(w[static_cast<size_t>(leg + 1)], {0, -0.42f, 0});
        w[static_cast<size_t>(leg + 2)] = turn(p.foot_turn[q]);
        for (size_t k = 0; k < 3; ++k) w[static_cast<size_t>(leg + 2)].m[12 + k] = an[k];
    }
    for (size_t b = 0; b < kBones; ++b) l[b] = kRig[b].parent < 0 ? w[b] : inverse(w[static_cast<size_t>(kRig[b].parent)]) * w[b];
    return l;
}

// frames of pose(u), u from 0 to 1; looped: the last frame leads back to the first.
inline Bytes baf(int frames, bool looped, const std::vector<int>& bones, const std::function<Pose(float)>& pose) {
    std::vector<std::array<Mat4, kBones>> all;
    for (int f = 0; f < frames; ++f) all.push_back(solve(pose(static_cast<float>(f) / static_cast<float>(std::max(1, looped ? frames : frames - 1)))));
    Writer w;
    w.u32(3), w.u16(static_cast<int>(bones.size()));
    for (int b : bones) w.name(kRig[b].name);
    w.u32(static_cast<size_t>(frames)), w.d.push_back(12);
    for (int b : bones) {
        std::vector<std::array<float, 7>> keys;
        for (auto& m4 : all) {
            const float* m = m4[static_cast<size_t>(b)].m;
            std::array<float, 7> k{};  // matrix -> quaternion
            const float tr = m[0] + m[5] + m[10];
            if (tr > 0) {
                const float s = std::sqrt(tr + 1) * 2;
                k = {(m[6] - m[9]) / s, (m[8] - m[2]) / s, (m[1] - m[4]) / s, s / 4, 0, 0, 0};
            } else if (m[0] > m[5] && m[0] > m[10]) {
                const float s = std::sqrt(1 + m[0] - m[5] - m[10]) * 2;
                k = {s / 4, (m[4] + m[1]) / s, (m[8] + m[2]) / s, (m[6] - m[9]) / s, 0, 0, 0};
            } else if (m[5] > m[10]) {
                const float s = std::sqrt(1 + m[5] - m[0] - m[10]) * 2;
                k = {(m[4] + m[1]) / s, s / 4, (m[9] + m[6]) / s, (m[8] - m[2]) / s, 0, 0, 0};
            } else {
                const float s = std::sqrt(1 + m[10] - m[0] - m[5]) * 2;
                k = {(m[8] + m[2]) / s, (m[9] + m[6]) / s, s / 4, (m[1] - m[4]) / s, 0, 0, 0};
            }
            k[0] = -k[0], k[1] = -k[1], k[2] = -k[2];  // stored conjugated
            k[4] = m[12], k[5] = m[13], k[6] = m[14];
            if (!keys.empty()) {  // the same side of the sphere as the frame before: they are blended
                float d = 0;
                for (size_t i = 0; i < 4; ++i) d += k[i] * keys.back()[i];
                if (d < 0)
                    for (size_t i = 0; i < 4; ++i) k[i] = -k[i];
            }
            keys.push_back(k);
        }
        Writer c;
        for (size_t ch = 0; ch < 7; ++ch) {
            c.u16(frames + (frames + 126) / 127);
            for (int f = 0; f < frames; f += 127) {
                const int n = std::min(127, frames - f);
                c.d.push_back(static_cast<uint8_t>(n)), c.d.push_back(0);
                for (int i = f; i < f + n; ++i) c.put(static_cast<int16_t>(std::lround(std::clamp(keys[static_cast<size_t>(i)][ch] * (ch < 4 ? 32767.0f : 4096.0f), -32767.0f, 32767.0f))));
            }
        }
        w.u16(static_cast<int>(c.d.size() / 2) - 7), w.raw(c.d.data(), c.d.size());
    }
    return w.d;
}

enum Hold { Long, Short, Shoulder, Throw };  // rifles and machine guns, pistols, rocket launchers, grenades and packs
struct Gun { std::string name; Hold hold; };

// Adds the files and the state commands.
inline void soldiers(obf::Vfs& vfs, obf::Con& con, const std::vector<Gun>& guns) {
    const Body man = body();
    Body hands;
    arms(hands, false);
    for (const char* side : {"red", "blue"}) {
        for (auto& [suffix, m] : {std::pair<std::string, const Body*>{"man", &man}, {"arms", &hands}}) {
            Part p = m->part;
            p.name = "Man";
            vfs.add("standardmesh/" + std::string(side) + suffix + ".sm", testlevel::sm({p}));
            vfs.add("standardmesh/" + std::string(side) + suffix + ".rs", testlevel::text(testlevel::subshader("Man", std::string("texture/") + side)));
        }
        const bool red = side[0] == 'r';
        vfs.add(std::string("texture/") + side + ".dds", testlevel::dds(64, false, [&](float, float v, int i, int j, int, uint8_t* o) {
            const float c[4][3] = {{red ? 0.30f : 0.28f, red ? 0.32f : 0.34f, red ? 0.30f : 0.16f}, {0.80f, 0.58f, 0.45f}, {red ? 0.46f : 0.50f, red ? 0.46f : 0.42f, red ? 0.44f : 0.24f}, {0.25f, 0.17f, 0.11f}};
            const float* q = c[std::min(3, static_cast<int>(v * 4))];
            testlevel::shade(o, q[0], q[1], q[2], testlevel::hash2(i, j), 0.08f);
        }));
    }
    vfs.add("animations/man2.skn", skin(man)), vfs.add("animations/arms2.skn", skin(hands));
    vfs.add("animations/man2.ske", skeleton({std::begin(kRig), std::end(kRig)}));
    vfs.add("animations/gun.ske", skeleton({{"Root", -1, {0, 0, 0}}, {"Base", 0, {0, 0, 0}}}));

    const std::vector<int> low = {Pelvis, RThigh, RCalf, RFoot, LThigh, LCalf, LFoot}, high = {Spine, Head, RArm, RFore, RHand, LArm, LFore, LHand};
    auto state = [&](const std::string& name, const std::string& file, const char* speed, const std::string& first = "") {
        auto& s = con.settings["animationstatemachine"];
        s.push_back({"createstate", {name}}), s.push_back({"addanimation", {"animations/" + file + ".baf", speed}});
        if (!first.empty()) s.push_back({"addanimation", {"animations/" + first + ".baf", speed}});
    };
    auto add = [&](const std::string& file, int frames, bool looped, const std::vector<int>& bones, const std::function<Pose(float)>& f) { vfs.add("animations/" + file + ".baf", baf(frames, looped, bones, f)); };
    constexpr float tau = 6.2831853f;

    // ---- legs. dx, dz: the way the feet travel
    auto stride = [=](float u, float dx, float dz, float reach, float lift, float height, float lean) {
        Pose p;
        p.pelvis[1] = height - 0.025f * std::cos(2 * tau * u), p.pelvis_turn = {0, lean, 0};
        for (size_t s = 0; s < 2; ++s) {
            const float a = tau * (u + (s ? 0.5f : 0)), c = std::cos(a) * reach, up = std::max(0.0f, -std::sin(a));
            p.foot[s] = {(s ? -0.1f : 0.1f) + dx * c, 0.05f + up * lift, dz * c}, p.foot_turn[s] = {0, up * 35 * dz, 0};
        }
        return p;
    };
    add("stand", 2, true, low, [](float) { Pose p; p.foot[0] = {0.13f, 0.05f, -0.08f}, p.foot[1] = {-0.13f, 0.05f, 0.1f}; return p; });
    add("run", 16, true, low, [=](float u) { return stride(u, 0, 1, 0.4f, 0.3f, 0.88f, 10); });
    add("strafe", 16, true, low, [=](float u) { return stride(u, 1, 0.1f, 0.22f, 0.15f, 0.88f, 0); });
    add("crouch", 2, true, low, [](float) { Pose p; p.pelvis = {0, 0.47f, 0}, p.foot[0] = {0.15f, 0.06f, -0.25f}, p.foot[1] = {-0.14f, 0.05f, 0.25f}, p.foot_turn[0] = {0, 40, 0}; return p; });
    add("crouchrun", 16, true, low, [=](float u) { return stride(u, 0, 1, 0.28f, 0.15f, 0.55f, 18); });
    auto flat = [=](float crawl) {
        Pose p;
        p.pelvis = {0, 0.14f, -0.2f}, p.pelvis_turn = {0, 88, 0};
        p.foot[0] = {0.2f, 0.07f, -1.0f + 0.2f * crawl}, p.foot[1] = {-0.2f, 0.07f, -1.0f - 0.2f * crawl};
        p.foot_turn[0] = p.foot_turn[1] = {0, 80, 0};
        return p;
    };
    add("lie", 2, true, low, [=](float) { return flat(0); });
    add("crawl", 24, true, low, [=](float u) { return flat(std::sin(tau * u)); });
    add("jump", 12, false, low, [](float u) { Pose p; const float k = std::sin(u * 3.1416f); p.foot[0] = {0.12f, 0.05f + 0.35f * k, 0.15f * k}, p.foot[1] = {-0.12f, 0.05f + 0.2f * k, -0.25f * k}; return p; });
    add("sit", 2, true, low, [](float) { Pose p; p.pelvis = {0, 0.12f, 0}, p.foot[0] = {0.13f, -0.22f, 0.5f}, p.foot[1] = {-0.13f, -0.22f, 0.5f}; return p; });
    add("standin", 2, true, low, [](float) { Pose p; p.foot[0] = {0.18f, 0.05f, 0}, p.foot[1] = {-0.18f, 0.05f, 0}; return p; });
    auto fall = [](float u) {  // onto his back
        Pose p;
        const float k = u * u;
        p.pelvis = {0, 0.93f - 0.79f * k, -0.45f * k}, p.pelvis_turn = {0, -88 * k, 12 * k};
        p.foot[0] = {0.16f, 0.06f, 0.45f * k}, p.foot[1] = {-0.22f, 0.06f + 0.1f * std::sin(u * 3.14f), 0.35f * k};
        return p;
    };
    add("die", 18, false, low, fall);
    state("lb_stand", "stand", "1"), state("lb_runforward", "run", "1"), state("lb_runbackward", "run", "-0.9");
    state("lb_straferight", "strafe", "-1"), state("lb_strafeleft", "strafe", "1");
    state("lb_crouch", "crouch", "1"), state("lb_crouchforward", "crouchrun", "0.8"), state("lb_crouchbackward", "crouchrun", "-0.8");
    state("lb_crouchstraferight", "crouchrun", "0.8"), state("lb_crouchstrafeleft", "crouchrun", "0.8");
    state("lb_lie", "lie", "1"), state("lb_lieforward", "crawl", "1"), state("lb_liebackward", "crawl", "-1"), state("lb_liestraferight", "crawl", "1"), state("lb_liestrafeleft", "crawl", "1");
    state("lb_standjump", "jump", "0.5"), state("lb_runjump", "jump", "0.5"), state("lb_diecheststand", "die", "1");
    state("lb_sitinvehicle", "sit", "1"), state("lb_standinvehicle", "standin", "1");
    for (const char* s : {"swimforward", "swimbackward", "floating"}) state(std::string("lb_") + s, "run", "0.4");

    // ---- arms, by how the weapon is held. kick: pushed back by a shot; mag: the left hand at the magazine pouch
    auto aim = [](Hold h, float kick, float mag, float bob) {
        Pose p;
        V3 r, l;
        if (h == Long) r = {0.10f, 0.255f, 0.27f}, l = {0.06f, 0.25f, 0.45f}, p.spine_turn = {16, 4, 0}, p.head_turn = {-16, -2, 0};
        else if (h == Short) r = {0.07f, 0.29f, 0.46f}, l = {0.03f, 0.25f, 0.45f};
        else if (h == Shoulder) r = {0.17f, 0.36f, 0.24f}, l = {0.04f, 0.33f, 0.4f}, p.spine_turn = {10, 0, 0}, p.head_turn = {-10, 0, 4};
        else r = {0.14f, 0.26f, 0.36f}, l = {-0.2f, 0.1f, 0.22f};
        r[2] -= kick * (h == Short ? 0.03f : 0.045f), l[2] -= kick * 0.045f, r[1] += bob, l[1] += bob;
        const V3 pouch = {-0.12f, 0.0f, 0.18f};
        for (size_t k = 0; k < 3; ++k) l[k] += (pouch[k] - l[k]) * mag;
        p.hand[0] = r, p.hand[1] = l;
        p.hand_turn[0] = {-p.spine_turn[0], -p.spine_turn[1] - kick * (h == Short ? 9 : 3) + mag * 14, mag * 12};  // the barrel stays ahead
        p.hand_turn[1] = {0, -80, 0};
        return p;
    };
    auto prone = [=](Hold h, float kick, float mag) {  // the spine lies along +z: ahead is its y, up its -z
        Pose p = aim(h, kick, mag, 0);
        p.spine_turn = {0, -14, 0}, p.head_turn = {0, -62, 0};
        const V3 r = {0.09f, 0.62f - 0.03f * kick, 0.02f}, l = {0.02f, 0.78f - 0.03f * kick, 0.03f}, pouch = {-0.22f, 0.35f, 0.1f};
        p.hand[0] = r;
        for (size_t k = 0; k < 3; ++k) p.hand[1][k] = l[k] + (pouch[k] - l[k]) * mag;
        p.hand_turn[0] = {0, -74, 0}, p.hand_turn[1] = {0, -150, 0};
        return p;
    };
    const char* kHold[] = {"long", "short", "shoulder", "throw"};
    for (Hold h : {Long, Short, Shoulder, Throw}) {
        const std::string n = kHold[h];
        add("aim_" + n, 32, true, high, [=](float u) { return aim(h, 0, 0, 0.004f * std::sin(tau * u)); });
        add("run_" + n, 16, true, high, [=](float u) { Pose p = aim(h, 0, 0, 0.018f * std::cos(2 * tau * u)); p.spine_turn[0] += 4 * std::sin(tau * u), p.hand_turn[0][1] += 4; return p; });
        add("prone_" + n, 2, true, high, [=](float) { return prone(h, 0, 0); });
        auto shot = [=](float u) { return h == Throw ? std::sin(std::min(1.0f, u * 1.6f) * 3.1416f) * -5 : (u < 0.2f ? u / 0.2f : (1 - u) / 0.8f); };  // a throw swings ahead
        add("fire_" + n, 6, false, high, [=](float u) { return aim(h, shot(u), 0, 0); });
        add("pronefire_" + n, 6, false, high, [=](float u) { return prone(h, h == Throw ? 0 : shot(u), 0); });
        auto mag = [](float u) { return std::clamp(std::min(u, 1 - u) * 5, 0.0f, 1.0f); };
        add("reload_" + n, 30, false, high, [=](float u) { return aim(h, 0, mag(u), 0); });
        add("pronereload_" + n, 30, false, high, [=](float u) { return prone(h, 0, mag(u)); });
    }
    add("sitarms", 2, true, high, [](float) { Pose p; p.hand[0] = {0.15f, 0.1f, 0.42f}, p.hand[1] = {-0.15f, 0.1f, 0.42f}, p.hand_turn[0] = p.hand_turn[1] = {0, -70, 0}; return p; });
    add("diearms", 18, false, high, [](float u) { Pose p; p.hand[0] = {0.3f + 0.25f * u, 0.1f + 0.25f * u, 0.2f - 0.25f * u}, p.hand[1] = {-0.3f - 0.2f * u, 0.1f + 0.1f * u, 0.15f - 0.2f * u}, p.head_turn = {20 * u, -10 * u, 0}; return p; });
    for (const Gun& g : guns) {
        const std::string n = kHold[g.hold], w = obf::lower(g.name);
        state("ub_standaim" + w, "aim_" + n, "0.4"), state("ub_runforward" + w, "run_" + n, "1"), state("ub_crouch" + w, "aim_" + n, "0.4");
        state("ub_lie" + w, "prone_" + n, "1", "aim_" + n), state("ub_fire" + w, "fire_" + n, "1"), state("ub_liefire" + w, "pronefire_" + n, "1", "fire_" + n);
        state("ub_standreload" + w, "reload_" + n, "1"), state("ub_liereload" + w, "pronereload_" + n, "1", "reload_" + n);
    }
    state("ub_diecheststand", "diearms", "1"), state("ub_sitinvehicle", "sitarms", "1");
    for (const char* s : {"swimforward", "swimbackward", "floating"}) state(std::string("ub_") + s, "diearms", "1");
}

}  // namespace battle
