// Textures on the Vita: DXT stays DXT in video memory (RGBA8 would cost 4-8 times as much); mip levels come from the
// DDS file, or are built and compressed here when the file has none. TGA (lightmaps, menus) is compressed at load.
#pragma once
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <vitaGL.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "dds.h"
#include "render_vita.h"
#include "workers_vita.h"

extern "C" void stb_compress_dxt_block(unsigned char* dest, const unsigned char* rgba, int alpha, int mode);  // in libvitaGL

namespace obf {

struct Tex {
    GLuint id = 0;
    bool cutout = false;  // has texels under half alpha: drawn with the (slower) discarding shader
};

// Called before every texture and mesh upload: the app keeps the console awake and shows its loading screen here.
inline void (*g_loading)() = nullptr;

inline Workers* g_workers = nullptr;  // set while a Renderer loads: compression runs on every core

struct LoadTimer {  // adds its lifetime to a counter
    explicit LoadTimer(float& to) : to_(to), t_(sceKernelGetProcessTimeWide()) {}
    ~LoadTimer() { to_ += static_cast<float>(sceKernelGetProcessTimeWide() - t_) * 0.001f; }
    float& to_;
    SceUInt64 t_;
};

// f(row) for every row, over the cores when it is worth it.
template <class F>
void each_row(int n, F&& f) {
    if (g_workers && n >= 8) {
        const int step = std::max(n / 16, 1);
        g_workers->run((n + step - 1) / step, [&](int k) {
            for (int y = k * step; y < std::min(n, (k + 1) * step); ++y) f(y);
        });
    } else for (int y = 0; y < n; ++y) f(y);
}

inline size_t g_texture_bytes = 0, g_texture_count = 0;  // uploaded so far
inline size_t g_hd_whole = 0, g_hd_cut = 0;              // larger textures (tools/hd_pack.py) taken whole / at the original's size
inline size_t g_hd_budget = 0, g_hd_extra = 0;          // bytes their extra levels may take on this map / have taken

struct DdsView {
    int w = 0, h = 0, fmt = 0, levels = 0;  // levels: present in the file and at least one 4 x 4 block
    const uint8_t* data = nullptr;
    size_t block() const { return fmt == 1 ? 8 : 16; }
    size_t level_size(int l) const { return static_cast<size_t>((std::max(w >> l, 1) + 3) / 4) * static_cast<size_t>((std::max(h >> l, 1) + 3) / 4) * block(); }
    size_t level_offset(int l) const {
        size_t o = 0;
        for (int i = 0; i < l; ++i) o += level_size(i);
        return o;
    }
};

inline bool pot(int v) { return v > 0 && (v & (v - 1)) == 0; }

inline DdsView dds_view(const std::vector<uint8_t>& d) {
    DdsView v;
    if (d.size() < 128 || std::memcmp(d.data(), "DDS ", 4) != 0) throw std::runtime_error("not a DDS file");
    v.fmt = !std::memcmp(&d[84], "DXT1", 4) ? 1 : !std::memcmp(&d[84], "DXT3", 4) ? 3 : !std::memcmp(&d[84], "DXT5", 4) ? 5 : 0;
    if (!v.fmt) throw std::runtime_error("DDS: only DXT1/3/5 supported");
    int32_t mips = 0;
    std::memcpy(&v.h, &d[12], 4), std::memcpy(&v.w, &d[16], 4), std::memcpy(&mips, &d[28], 4);
    if (v.w <= 0 || v.h <= 0 || v.w > 4096 || v.h > 4096) throw std::runtime_error("DDS: bad size");
    v.data = d.data() + 128;
    if (d.size() < 128 + v.level_size(0)) throw std::runtime_error("DDS: truncated");
    // A larger texture from the owner's pack says how many of its levels are above the original's size. They are
    // left out once the map's budget for them is used up (set by the game from what the map left free last time).
    if (!std::memcmp(&d[32], "HDx1", 4)) {
        int32_t extra = 0;
        std::memcpy(&extra, &d[36], 4);
        extra = std::clamp<int>(extra, 0, std::min<int>(mips, 13) - 1);
        // Measured on the Vita: the larger levels take 2 to 2.4 times their file size of graphics memory (Wake 41 MiB
        // of levels, 86 MiB gone; Omaha 22 and 53), so they are charged at 2.5 times.
        const size_t skip = v.level_offset(extra), more = skip * 5 / 2;
        static const uint8_t* seen = nullptr;  // the same file looked at again (a ground tile, for the minimap): decided once
        static bool seen_cut = false;
        const bool again = seen == d.data();
        // Seen on the Vita (Wake, 2026-12-18): with 120 MiB or more of the 165 MiB pool in use, buildings were drawn
        // black (fine at 102); the cause is not known, so larger textures stop at 100 MiB of it. [RAM-bound]
        // (the budget the game sets keeps the pool under that)
        const bool cut = again ? seen_cut : extra > 0 && g_hd_extra + more > g_hd_budget;
        if (cut) v.data += skip, v.w >>= extra, v.h >>= extra, mips -= extra;
        if (!again) cut ? ++g_hd_cut : (++g_hd_whole, g_hd_extra += more);
        seen = d.data(), seen_cut = cut;
    }
    v.levels = 1;
    for (int l = 1; l < std::clamp<int>(mips, 1, 13) && (v.w >> l) >= 4 && (v.h >> l) >= 4; ++l) {
        if (d.size() < 128 + v.level_offset(l) + v.level_size(l)) break;
        v.levels = l + 1;
    }
    return v;
}

// One level of the file, decoded by the engine's own decoder.
inline Image dds_level(const std::vector<uint8_t>& d, const DdsView& v, int l) {
    if (l == 0) return dds_decode(d);
    std::vector<uint8_t> one(d.begin(), d.begin() + 128);
    int32_t w = v.w >> l, h = v.h >> l;
    std::memcpy(&one[12], &h, 4), std::memcpy(&one[16], &w, 4);
    const uint8_t* p = v.data + v.level_offset(l);
    one.insert(one.end(), p, p + v.level_size(l));
    return dds_decode(one);
}

inline bool dds_cutout(const DdsView& v) {
    size_t n = v.level_size(0) / v.block();
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* b = v.data + i * v.block();
        if (v.fmt == 1) {
            if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) continue;
            for (int k = 4; k < 8; ++k)
                if (b[k] & (b[k] >> 1) & 0x55) return true;  // an index 3: transparent in this mode
        } else if (v.fmt == 3) {
            for (int k = 0; k < 8; ++k)
                if ((b[k] & 15) < 8 || (b[k] >> 4) < 8) return true;
        } else {
            if (b[0] >= 128 && b[1] >= 128 && b[0] > b[1]) continue;
            int pal[8] = {b[0], b[1]};
            for (int k = 2; k < 8; ++k)
                pal[k] = b[0] > b[1] ? ((8 - k) * b[0] + (k - 1) * b[1]) / 7 : k < 6 ? ((6 - k) * b[0] + (k - 1) * b[1]) / 5 : k == 6 ? 0 : 255;
            uint64_t bits = 0;
            for (int k = 0; k < 6; ++k) bits |= static_cast<uint64_t>(b[2 + k]) << (8 * k);
            for (int k = 0; k < 16; ++k)
                if (pal[bits >> (3 * k) & 7] < 128) return true;
        }
    }
    return false;
}

inline GLenum dxt_format(int fmt) {
    return fmt == 1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : fmt == 3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
}

inline void put_level(int l, int fmt, int w, int h, const uint8_t* p, size_t n) {
    glCompressedTexImage2D(GL_TEXTURE_2D, l, dxt_format(fmt), w, h, 0, static_cast<GLsizei>(n), p);
    sceGxmTransferFinish();  // the copy is asynchronous, and the next level may move this one to a larger block
    g_texture_bytes += n;
}

inline Image half_size(const Image& s) {
    Image d{std::max(s.w / 2, 1), std::max(s.h / 2, 1), {}};
    d.rgba.resize(static_cast<size_t>(d.w) * d.h * 4);
    each_row(d.h, [&](int y) {
        for (int x = 0; x < d.w; ++x) {
            const uint8_t* a = &s.rgba[(static_cast<size_t>(y) * 2 * s.w + static_cast<size_t>(x) * 2) * 4];
            const uint8_t* b = a + static_cast<size_t>(s.w) * 4;
            uint8_t* o = &d.rgba[(static_cast<size_t>(y) * d.w + x) * 4];
            for (int k = 0; k < 4; ++k) o[k] = static_cast<uint8_t>((a[k] + a[k + 4] + b[k] + b[k + 4] + 2) / 4);
        }
    });
    return d;
}

inline std::vector<uint8_t> dxt_encode(const Image& i, bool alpha) {
    size_t bs = alpha ? 16 : 8, bw = static_cast<size_t>(i.w) / 4, bh = static_cast<size_t>(i.h) / 4;
    std::vector<uint8_t> out(bw * bh * bs);
    static const bool ready = [] {  // the encoder builds its tables on first use: not from several threads
        uint8_t block[16], flat[64] = {};
        stb_compress_dxt_block(block, flat, 1, 0);
        return true;
    }();
    (void)ready;
    each_row(static_cast<int>(bh), [&](int row) {
        uint8_t px[64];
        const size_t y = static_cast<size_t>(row);
        for (size_t x = 0; x < bw; ++x) {
            for (size_t r = 0; r < 4; ++r) std::memcpy(px + r * 16, &i.rgba[((y * 4 + r) * static_cast<size_t>(i.w) + x * 4) * 4], 16);
            stb_compress_dxt_block(&out[(y * bw + x) * bs], px, alpha, 0);
        }
    });
    return out;
}

inline void encode_levels(Image img, bool alpha, int first) {  // img is level 0; levels before `first` are there already
    LoadTimer timer(g_render_stats.load_encode);
    for (int l = 0; img.w >= 4 && img.h >= 4; ++l) {
        if (l >= first) {
            auto c = dxt_encode(img, alpha);
            put_level(l, alpha ? 5 : 1, img.w, img.h, c.data(), c.size());
        }
        if (img.w < 8 || img.h < 8) break;
        img = half_size(img);
    }
}

// trilinear: blends mip levels (the ground, where the steps between them would show as lines).
inline void sampling(bool mips, bool trilinear, bool clamp) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, !mips ? GL_LINEAR : trilinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
}

inline Tex new_texture();

// An uncompressed 16-bit DDS (5 bits red, 6 green, 5 blue: the sea's normal maps), kept as it is, with its mip levels.
inline Tex upload_565(const std::vector<uint8_t>& d) {
    int32_t w = 0, h = 0, mips = 0, bits = 0;
    if (d.size() < 128) throw std::runtime_error("not a DDS file");
    std::memcpy(&h, &d[12], 4), std::memcpy(&w, &d[16], 4), std::memcpy(&mips, &d[28], 4), std::memcpy(&bits, &d[88], 4);
    if (bits != 16 || d[93] != 0xF8 || !pot(w) || !pot(h) || w > 1024 || h > 1024) throw std::runtime_error("DDS: not 16-bit 5-6-5");
    LoadTimer timer(g_render_stats.load_textures);
    Tex t = new_texture();
    size_t at = 128;
    int l = 0;
    for (; l < std::max(mips, 1) && (w >> l) >= 8 && (h >> l) >= 8; ++l) {  // smaller rows than 8 texels would need padding
        const size_t n = static_cast<size_t>(w >> l) * static_cast<size_t>(h >> l) * 2;
        if (at + n > d.size()) break;
        glTexImage2D(GL_TEXTURE_2D, l, GL_RGB, w >> l, h >> l, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, &d[at]);
        sceGxmTransferFinish();
        at += n, g_texture_bytes += n;
    }
    if (!l) throw std::runtime_error("DDS: truncated");
    sampling(l > 1, true, false);
    return t;
}

inline Tex new_texture() {
    if (g_loading) g_loading();
    Tex t;
    glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_2D, t.id);
    ++g_texture_count;
    return t;
}

inline Tex upload_image(const Image& img, bool clamp = false) {
    LoadTimer timer(g_render_stats.load_textures);
    Tex t = new_texture();
    bool alpha = false;
    for (size_t i = 3; i < img.rgba.size(); i += 4) alpha |= img.rgba[i] < 255, t.cutout |= img.rgba[i] < 128;
    if (pot(img.w) && pot(img.h) && img.w >= 4 && img.h >= 4) {
        encode_levels(img, alpha, 0);
        sampling(img.w >= 8 && img.h >= 8, false, clamp);
    } else {  // odd sizes: uncompressed, no mips
        // RGBA rows are always 4-byte aligned; vitaGL has no GL_UNPACK_ALIGNMENT (asking for it reported 0x500: measured)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.w, img.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
        g_texture_bytes += img.rgba.size();
        sampling(false, false, clamp);
    }
    return t;
}

inline Tex upload_dds(const std::vector<uint8_t>& file, bool trilinear = false, bool clamp = false) {
    // Not packed (plain 32 bits, a few menu icons): through the common reader. It was refused and drawn white.
    if (file.size() >= 128 && std::memcmp(&file[84], "DXT", 3) != 0) return upload_image(dds_decode(file), clamp);
    DdsView v = dds_view(file);
    if (!pot(v.w) || !pot(v.h) || v.w < 4 || v.h < 4) return upload_image(dds_decode(file), clamp);
    bool cut = dds_cutout(v), small = v.w < 8 || v.h < 8;
    if (v.levels == 1 && !small && (v.fmt == 3 || (v.fmt == 1 && cut))) {  // the encoder has no DXT3 or 1-bit alpha
        Tex t = upload_image(dds_decode(file), clamp);
        sampling(true, trilinear, clamp);
        return t;
    }
    LoadTimer timer(g_render_stats.load_textures);
    Tex t = new_texture();
    t.cutout = cut;
    for (int l = 0; l < v.levels; ++l) put_level(l, v.fmt, v.w >> l, v.h >> l, v.data + v.level_offset(l), v.level_size(l));
    if (v.levels == 1 && !small) encode_levels(dds_decode(file), v.fmt != 1, 1);
    sampling(!small, trilinear, clamp);
    return t;
}

}  // namespace obf
