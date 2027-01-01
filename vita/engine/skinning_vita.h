// CPU skinning for the Vita: the same results as upstream's pose() + skin_apply() + welded face normals, without
// string compares per frame, on each distinct point once, with NEON. Safe to run for several soldiers at once.
#pragma once
#include <arm_neon.h>

#include <cmath>
#include <cstdint>
#include <array>
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "anim.h"

namespace obf {

// pose() matches animation bones to skeleton bones by name; those pairs never change.
using BonePairs = std::vector<std::pair<uint16_t, uint16_t>>;  // animation bone, skeleton bone
inline BonePairs bone_pairs(const Skeleton& s, const Animation& a) {
    BonePairs out;
    for (size_t b = 0; b < a.bones.size(); ++b)
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i].name == a.bones[b]) out.push_back({static_cast<uint16_t>(b), static_cast<uint16_t>(i)});
    return out;
}

inline void mul_affine(const float* a, const float* b, float* out) {  // column-major a * b
    float32x4_t a0 = vld1q_f32(a), a1 = vld1q_f32(a + 4), a2 = vld1q_f32(a + 8), a3 = vld1q_f32(a + 12), r[4];
    for (int c = 0; c < 4; ++c) {
        float32x2_t lo = vld1_f32(b + c * 4), hi = vld1_f32(b + c * 4 + 2);
        r[c] = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(a0, lo, 0), a1, lo, 1), a2, hi, 0), a3, hi, 1);
    }
    for (int c = 0; c < 4; ++c) vst1q_f32(out + c * 4, r[c]);
}

// From anim.cpp, where it is private.
// The rotation of the conjugate quaternion (-x, -y, -z, w): read straight, soldiers lean back with their hips bent
// and weapons cross their hands; conjugated, legs line up with the torso and the left hand lies on the barrel axis.
inline Mat4 quat_local(float x, float y, float z, float w, float px, float py, float pz) {
    x = -x, y = -y, z = -z;
    Mat4 m = Mat4::identity();
    m.m[0] = 1 - 2 * (y * y + z * z), m.m[4] = 2 * (x * y - z * w), m.m[8] = 2 * (x * z + y * w);
    m.m[1] = 2 * (x * y + z * w), m.m[5] = 1 - 2 * (x * x + z * z), m.m[9] = 2 * (y * z - x * w);
    m.m[2] = 2 * (x * z - y * w), m.m[6] = 2 * (y * z + x * w), m.m[10] = 1 - 2 * (x * x + y * y);
    m.m[12] = px, m.m[13] = py, m.m[14] = pz;
    return m;
}

struct PoseLayer {
    const Animation* anim;
    const BonePairs* pairs;
    float frame;
    float weight = 1;  // under 1: fades in over the layers before it
};

// As pose() in anim.cpp, line for line but for the pairs.
inline void pose_fast(const Skeleton& s, const std::vector<PoseLayer>& layers, bool biped_root, std::vector<Mat4>& local, std::vector<Mat4>& world) {
    local.resize(s.size()), world.resize(s.size());
    for (size_t i = 0; i < s.size(); ++i) local[i] = s[i].local;
    bool fades = false;
    for (const PoseLayer& l : layers) fades |= l.weight < 1;
    std::array<float, 8> kept[96];  // the turn and place of each bone so far, and whether there is one
    if (fades)
        for (auto& k : kept) k[7] = 0;
    for (const PoseLayer& l : layers) {
        const Animation* a = l.anim;
        if (!a || !a->frames) continue;
        float f = std::isfinite(l.frame) ? std::fmod(l.frame, static_cast<float>(a->frames)) : 0.0f;
        if (f < 0) f += static_cast<float>(a->frames);
        if (!(f < static_cast<float>(a->frames))) f = 0;
        uint32_t f0 = static_cast<uint32_t>(f), f1 = (f0 + 1) % a->frames;
        float t = f - static_cast<float>(f0);
        for (auto [b, i] : *l.pairs) {
            float v[7];
            for (int c = 0; c < 7; ++c) {
                const float* ch = a->channel(b, c);
                v[c] = ch[f0] * (1 - t) + ch[f1] * t;
            }
            float ql = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
            if (ql > 0) ql = 1 / ql, v[0] *= ql, v[1] *= ql, v[2] *= ql, v[3] *= ql;
            if (fades && i < 96) {
                auto& k = kept[i];
                if (k[7] > 0 && l.weight < 1) {
                    const float near = k[0] * v[0] + k[1] * v[1] + k[2] * v[2] + k[3] * v[3] < 0 ? -1.0f : 1.0f, w = l.weight;
                    for (int c = 0; c < 4; ++c) v[c] = k[c] * near * (1 - w) + v[c] * w;
                    for (int c = 4; c < 7; ++c) v[c] = k[c] * (1 - w) + v[c] * w;
                    const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
                    if (n > 0) for (int c = 0; c < 4; ++c) v[c] /= n;
                }
                std::copy(v, v + 7, k.begin()), k[7] = 1;
            }
            local[i] = quat_local(v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
        }
    }
    if (biped_root && !s.empty()) {
        Mat4 c = Mat4::identity();
        c.m[5] = 0, c.m[6] = 1, c.m[9] = -1, c.m[10] = 0;
        local[0] = c * local[0];
    }
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i].parent < 0) world[i] = local[i];
        else mul_affine(world[static_cast<size_t>(s[i].parent)].m, local[i].m, world[i].m);
    }
}

// What the GPU reads for a skinned vertex: the position as floats, the normal as signed bytes.
struct SkinVertex {
    float pos[3];
    int8_t nrm[4];
};

class FastSkin {
public:
    std::vector<SkinVertex> out;  // one per mesh vertex, written by deform()

    // base: 10 floats per vertex; map, to_ske: from skin_map() and bone_index(); weld: first vertex at the same place.
    void build(const Skin& skin, const std::vector<int>& map, const std::vector<int>& to_ske, const std::vector<uint32_t>& weld,
               const std::vector<float>& base, const std::vector<uint32_t>& idx, size_t bones, float normal_sign) {
        sign_ = normal_sign, bones_ = bones;
        const size_t n = map.size();
        out.resize(n), remap_.resize(n);
        first_.assign(1, 0);
        for (size_t v = 0; v < n; ++v) {
            if (weld[v] != v) {
                remap_[v] = remap_[weld[v]];
                continue;
            }
            remap_[v] = static_cast<uint32_t>(first_.size() - 1);
            bool ok = map[v] >= 0;
            if (ok)
                for (auto& inf : skin.records[static_cast<size_t>(map[v])].influences) ok = ok && to_ske[inf.bone] >= 0;
            if (ok)
                for (auto& inf : skin.records[static_cast<size_t>(map[v])].influences)
                    infl_.push_back({{inf.weight * inf.offset[0], inf.weight * inf.offset[1], inf.weight * inf.offset[2], inf.weight}, static_cast<uint32_t>(to_ske[inf.bone])});
            else infl_.push_back({{base[v * 10], base[v * 10 + 1], base[v * 10 + 2], 1}, static_cast<uint32_t>(bones)});  // unskinned: stays put
            first_.push_back(static_cast<uint32_t>(infl_.size()));
        }
        for (size_t t = 0; t + 2 < idx.size(); t += 3)
            if (idx[t] < n && idx[t + 1] < n && idx[t + 2] < n)
                for (size_t k = 0; k < 3; ++k) tri_.push_back(remap_[idx[t + k]]);
        pos_.resize((first_.size() - 1) * 4), nrm_.resize(pos_.size());
    }

    size_t points() const { return first_.size() - 1; }

    void deform(std::vector<Mat4>& world) {  // world: one per bone; a spare identity is added for the unskinned
        world.resize(bones_ + 1);
        world[bones_] = Mat4::identity();
        const size_t n = points();
        float *pos = pos_.data(), *nrm = nrm_.data();
        const Influence* in = infl_.data();
        for (size_t u = 0; u < n; ++u) {
            float32x4_t sum = vdupq_n_f32(0);
            for (uint32_t k = first_[u + 1] - first_[u]; k; --k, ++in) {
                const float* m = world[in->bone].m;
                float32x2_t lo = vld1_f32(in->p), hi = vld1_f32(in->p + 2);
                sum = vmlaq_lane_f32(sum, vld1q_f32(m), lo, 0), sum = vmlaq_lane_f32(sum, vld1q_f32(m + 4), lo, 1);
                sum = vmlaq_lane_f32(sum, vld1q_f32(m + 8), hi, 0), sum = vmlaq_lane_f32(sum, vld1q_f32(m + 12), hi, 1);
            }
            vst1q_f32(pos + u * 4, sum);
        }
        std::memset(nrm, 0, nrm_.size() * 4);
        for (size_t t = 0; t < tri_.size(); t += 3) {  // area-weighted face normals
            const size_t a = tri_[t] * 4, b = tri_[t + 1] * 4, c = tri_[t + 2] * 4;
            float32x4_t p0 = vld1q_f32(pos + a), e1 = vsubq_f32(vld1q_f32(pos + b), p0), e2 = vsubq_f32(vld1q_f32(pos + c), p0);
            float32x4_t fn = yzx(vmlsq_f32(vmulq_f32(e1, yzx(e2)), yzx(e1), e2));
            vst1q_f32(nrm + a, vaddq_f32(vld1q_f32(nrm + a), fn));
            vst1q_f32(nrm + b, vaddq_f32(vld1q_f32(nrm + b), fn));
            vst1q_f32(nrm + c, vaddq_f32(vld1q_f32(nrm + c), fn));
        }
        const float32x2_t tiny = vdup_n_f32(1e-24f);
        for (size_t u = 0; u < n; ++u) {  // unit length, packed into the position's fourth float
            float32x4_t v = vsetq_lane_f32(0, vld1q_f32(nrm + u * 4), 3), q = vmulq_f32(v, v);
            float32x2_t l = vadd_f32(vget_low_f32(q), vget_high_f32(q));
            l = vmax_f32(vpadd_f32(l, l), tiny);
            float32x2_t r = vrsqrte_f32(l);
            r = vmul_f32(r, vrsqrts_f32(vmul_f32(l, r), r)), r = vmul_f32(r, vrsqrts_f32(vmul_f32(l, r), r));
            int16x4_t h = vmovn_s32(vcvtq_s32_f32(vmulq_lane_f32(vmulq_n_f32(v, 127 * sign_), r, 0)));
            vst1_lane_s32(reinterpret_cast<int32_t*>(pos + u * 4 + 3), vreinterpret_s32_s8(vmovn_s16(vcombine_s16(h, h))), 0);
        }
        float* o = out[0].pos;
        for (size_t v = 0; v < remap_.size(); ++v) vst1q_f32(o + v * 4, vld1q_f32(pos + remap_[v] * 4));
    }

private:
    struct Influence {
        float p[4];  // weight x (offset, 1)
        uint32_t bone;
    };
    static float32x4_t yzx(float32x4_t v) {
        float32x2_t lo = vget_low_f32(v);
        return vcombine_f32(vext_f32(lo, vget_high_f32(v), 1), lo);
    }
    std::vector<uint32_t> first_, remap_, tri_;
    std::vector<Influence> infl_;
    std::vector<float> pos_, nrm_;
    size_t bones_ = 0;
    float sign_ = 1;
};
static_assert(sizeof(SkinVertex) == 16);

// skin_map() compares every vertex with every record. Same answer: the first record at exactly this place, found by
// hash; only vertices without one search for the nearest.
inline std::vector<int> skin_map_fast(const Skin& skin, const std::vector<float>& v, size_t fpv) {
    struct Hash {
        size_t operator()(const std::array<uint32_t, 3>& k) const { return (k[0] * 73856093u) ^ (k[1] * 19349663u) ^ (k[2] * 83492791u) ^ (k[0] >> 13) ^ (k[1] >> 11); }
    };
    auto key = [](const float* p) {
        std::array<uint32_t, 3> k;
        for (size_t i = 0; i < 3; ++i) {
            float f = p[i] == 0 ? 0.0f : p[i];  // -0 is 0
            std::memcpy(&k[i], &f, 4);
        }
        return k;
    };
    std::unordered_map<std::array<uint32_t, 3>, int, Hash> at;
    at.reserve(skin.records.size() * 2);
    for (size_t r = 0; r < skin.records.size(); ++r) at.emplace(key(skin.records[r].pos), static_cast<int>(r));
    std::vector<int> out(v.size() / fpv, -1);
    for (size_t i = 0; i < out.size(); ++i) {
        const float* p = &v[i * fpv];
        auto hit = at.find(key(p));
        if (hit != at.end()) {
            out[i] = hit->second;
            continue;
        }
        float best = 1e-6f;  // 1 mm squared
        for (size_t r = 0; r < skin.records.size(); ++r) {
            const float* q = skin.records[r].pos;
            float d = (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]);
            if (d <= best) best = d, out[i] = static_cast<int>(r);
        }
    }
    return out;
}

// A skinned shape for the GPU: static vertices that the shader (SKIN in shaders_vita.h) bends with the bones' matrices,
// so one copy serves every soldier. Per vertex: uv, then per influence 4 floats and 4 signed bytes.
// Normals are fixed to their bones at the skeleton's rest pose; the CPU path recomputes them from the bent faces.
struct GpuSkin {
    static constexpr size_t kMaxBones = 64;
    int influences = 0;                // 1, 2 or 4; 0: more than the shader takes, use FastSkin
    std::vector<uint16_t> palette;     // shader bone -> skeleton bone (one past the last: stays put)
    std::vector<uint8_t> vertices;
    size_t stride() const { return 8 + static_cast<size_t>(influences) * 20; }

    // rest: every bone's matrix at rest plus a final identity; posed: FastSkin's result for that pose.
    bool build(const Skin& skin, const std::vector<int>& map, const std::vector<int>& to_ske, const std::vector<float>& base,
               const std::vector<Mat4>& rest, const std::vector<SkinVertex>& posed) {
        struct Inf { float o[3], w; uint16_t bone; };
        const size_t n = map.size(), still = rest.size() - 1;
        std::vector<std::vector<Inf>> all(n);
        std::vector<int> slot(rest.size(), -1);
        size_t most = 1;
        for (size_t v = 0; v < n; ++v) {
            bool ok = map[v] >= 0;
            if (ok)
                for (auto& i : skin.records[static_cast<size_t>(map[v])].influences) ok = ok && to_ske[i.bone] >= 0;
            if (ok)
                for (auto& i : skin.records[static_cast<size_t>(map[v])].influences) {
                    if (i.weight == 0) continue;
                    if (!(i.weight > 0 && i.weight <= 1)) return false;
                    all[v].push_back({{i.offset[0], i.offset[1], i.offset[2]}, i.weight, static_cast<uint16_t>(to_ske[i.bone])});
                }
            else all[v].push_back({{base[v * 10], base[v * 10 + 1], base[v * 10 + 2]}, 1, static_cast<uint16_t>(still)});
            most = std::max(most, all[v].size());
            for (auto& i : all[v])
                if (slot[i.bone] < 0) slot[i.bone] = static_cast<int>(palette.size()), palette.push_back(i.bone);
        }
        if (most > 4 || palette.size() > kMaxBones) return false;
        influences = most > 2 ? 4 : static_cast<int>(most);
        vertices.assign(n * stride(), 0);
        for (size_t v = 0; v < n; ++v) {
            uint8_t* o = &vertices[v * stride()];
            std::memcpy(o, &base[v * 10 + 6], 8);
            for (size_t k = 0; k < all[v].size(); ++k) {
                const Inf& i = all[v][k];
                const float f[4] = {i.o[0] * i.w, i.o[1] * i.w, i.o[2] * i.w, static_cast<float>(slot[i.bone] * 2) + i.w};
                std::memcpy(o + 8 + k * 20, f, 16);
                const float* m = rest[i.bone].m;  // the normal back into the bone's space
                float b[3], l = 0;
                for (size_t c = 0; c < 3; ++c) {
                    b[c] = m[c * 4] * posed[v].nrm[0] + m[c * 4 + 1] * posed[v].nrm[1] + m[c * 4 + 2] * posed[v].nrm[2];
                    l += b[c] * b[c];
                }
                l = l > 0 ? 127 / std::sqrt(l) : 0;
                for (size_t c = 0; c < 3; ++c) o[8 + k * 20 + 16 + c] = static_cast<uint8_t>(static_cast<int8_t>(std::lrint(b[c] * l)));
            }
        }
        return true;
    }
    // The shader's three rows per bone; world as pose_fast() leaves it plus a final identity.
    void rows(const std::vector<Mat4>& world, std::vector<float>& out) const {
        out.resize(palette.size() * 12);
        for (size_t b = 0; b < palette.size(); ++b) {
            float32x4x4_t t = vld4q_f32(world[palette[b]].m);  // columns in, rows out
            for (int r = 0; r < 3; ++r) vst1q_f32(&out[b * 12 + static_cast<size_t>(r) * 4], t.val[r]);
        }
    }
};

}  // namespace obf
