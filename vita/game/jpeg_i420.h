// A small baseline JPEG writer for the trailer's clips: I420 in (as film_whole makes it), 4:2:0 out, the standard
// Huffman tables. Whole frames went over the bridge at 0.19 MB a second; these are about a tenth of the size.
#pragma once
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <cstdint>
#include <cstring>
#include <vector>

namespace jpeg_i420 {

inline const uint8_t kZig[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                                 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
inline const uint8_t kLumQ[64] = {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
                                  18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
inline const uint8_t kChrQ[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                                  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
inline const uint8_t kDcLumN[17] = {0, 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0}, kDcV[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
inline const uint8_t kDcChrN[17] = {0, 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
inline const uint8_t kAcLumN[17] = {0, 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
inline const uint8_t kAcLumV[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1,
    0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37,
    0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,
    0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
    0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3,
    0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
inline const uint8_t kAcChrN[17] = {0, 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
inline const uint8_t kAcChrV[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1,
    0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36,
    0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
    0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca,
    0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

struct Code {
    uint16_t bits = 0;
    uint8_t len = 0;
};

class Writer {
public:
    explicit Writer(int quality = 92) {
        const int s = quality < 50 ? 5000 / quality : 200 - quality * 2;
        for (int i = 0; i < 64; ++i) {
            q_[0][i] = static_cast<uint8_t>(std::min(255, std::max(1, (kLumQ[i] * s + 50) / 100)));
            q_[1][i] = static_cast<uint8_t>(std::min(255, std::max(1, (kChrQ[i] * s + 50) / 100)));
        }
        // The transform below leaves each coefficient 8 x its scale factors too large (AAN): divided out with the table.
        static const float aan[8] = {1.0f, 1.387039845f, 1.306562965f, 1.175875602f, 1.0f, 0.785694958f, 0.541196100f, 0.275899379f};
        for (int t = 0; t < 2; ++t)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) f_[t][y * 8 + x] = 1 / (static_cast<float>(q_[t][y * 8 + x]) * aan[y] * aan[x] * 8);
        table(kDcLumN, kDcV, dc_[0]), table(kDcChrN, kDcV, dc_[1]), table(kAcLumN, kAcLumV, ac_[0]), table(kAcChrN, kAcChrV, ac_[1]);
    }
    // yuv: w x h Y, then (w/2) x (h/2) U and V; w and h multiples of 16
    const std::vector<uint8_t>& encode(const uint8_t* yuv, int w, int h) {
        out_.clear(), acc_ = 0, n_ = 0;
        auto put = [&](std::initializer_list<int> b) { for (int v : b) out_.push_back(static_cast<uint8_t>(v)); };
        put({0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0});
        for (int t = 0; t < 2; ++t) {
            put({0xFF, 0xDB, 0, 67, t});
            for (int i = 0; i < 64; ++i) out_.push_back(q_[t][kZig[i]]);
        }
        put({0xFF, 0xC0, 0, 17, 8, h >> 8, h & 255, w >> 8, w & 255, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1});
        huff(0x00, kDcLumN, kDcV, 12), huff(0x10, kAcLumN, kAcLumV, 162), huff(0x01, kDcChrN, kDcV, 12), huff(0x11, kAcChrN, kAcChrV, 162);
        put({0xFF, 0xDA, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0});
        const uint8_t *Y = yuv, *U = Y + w * h, *V = U + (w / 2) * (h / 2);
        int dc[3] = {0, 0, 0};
        for (int my = 0; my < h; my += 16)
            for (int mx = 0; mx < w; mx += 16) {
                for (int b = 0; b < 4; ++b) block(Y + (my + (b >> 1) * 8) * w + mx + (b & 1) * 8, w, 0, dc[0]);
                block(U + (my / 2) * (w / 2) + mx / 2, w / 2, 1, dc[1]);
                block(V + (my / 2) * (w / 2) + mx / 2, w / 2, 1, dc[2]);
            }
        bits(0x7F, 7);
        put({0xFF, 0xD9});
        return out_;
    }

private:
    uint8_t q_[2][64];
    float f_[2][64];
    Code dc_[2][12], ac_[2][256];
    std::vector<uint8_t> out_;
    uint32_t acc_ = 0;
    int n_ = 0;

    static void table(const uint8_t* counts, const uint8_t* values, Code* to) {
        int code = 0, k = 0;
        for (int len = 1; len <= 16; ++len) {
            for (int i = 0; i < counts[len]; ++i) to[values[k++]] = {static_cast<uint16_t>(code++), static_cast<uint8_t>(len)};
            code <<= 1;
        }
    }
    void huff(int id, const uint8_t* counts, const uint8_t* values, int n) {
        out_.insert(out_.end(), {0xFF, 0xC4, static_cast<uint8_t>((n + 19) >> 8), static_cast<uint8_t>((n + 19) & 255), static_cast<uint8_t>(id)});
        out_.insert(out_.end(), counts + 1, counts + 17), out_.insert(out_.end(), values, values + n);
    }
    void bits(unsigned v, int len) {
        acc_ = acc_ << len | (v & ((1u << len) - 1)), n_ += len;
        while (n_ >= 8) {
            const uint8_t b = static_cast<uint8_t>(acc_ >> (n_ - 8));
            out_.push_back(b);
            if (b == 0xFF) out_.push_back(0);
            n_ -= 8;
        }
    }
    void number(int v, const Code& c) {  // its size class by the table, then its bits
        bits(c.bits, c.len);
        int a = v < 0 ? -v : v, size = 0;
        while (a) ++size, a >>= 1;
        if (size) bits(static_cast<unsigned>(v < 0 ? v - 1 : v), size);
    }
    static int size_of(int v) {
        int a = v < 0 ? -v : v, size = 0;
        while (a) ++size, a >>= 1;
        return size;
    }
    static void dct(float* d, int step) {  // AAN, one row or column
        const float t0 = d[0] + d[7 * step], t7 = d[0] - d[7 * step], t1 = d[step] + d[6 * step], t6 = d[step] - d[6 * step];
        const float t2 = d[2 * step] + d[5 * step], t5 = d[2 * step] - d[5 * step], t3 = d[3 * step] + d[4 * step], t4 = d[3 * step] - d[4 * step];
        float a = t0 + t3, b = t1 + t2, c = t1 - t2, e = t0 - t3;
        d[0] = a + b, d[4 * step] = a - b;
        const float z1 = (c + e) * 0.707106781f;
        d[2 * step] = e + z1, d[6 * step] = e - z1;
        a = t4 + t5, b = t5 + t6, c = t6 + t7;
        const float z5 = (a - c) * 0.382683433f, z2 = a * 0.541196100f + z5, z4 = c * 1.306562965f + z5, z3 = b * 0.707106781f;
        const float z11 = t7 + z3, z13 = t7 - z3;
        d[5 * step] = z13 + z2, d[3 * step] = z13 - z2, d[step] = z11 + z4, d[7 * step] = z11 - z4;
    }
    void block(const uint8_t* src, int pitch, int t, int& dc) {
        float d[64];
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) d[y * 8 + x] = static_cast<float>(src[y * pitch + x]) - 128;
        for (int y = 0; y < 8; ++y) dct(d + y * 8, 1);
        for (int x = 0; x < 8; ++x) dct(d + x, 8);
        int q[64];
        for (int i = 0; i < 64; ++i) {
            const float v = d[kZig[i]] * f_[t][kZig[i]];
            q[i] = static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f);
        }
        number(q[0] - dc, dc_[t][size_of(q[0] - dc)]);
        dc = q[0];
        int last = 63;
        while (last > 0 && !q[last]) --last;
        for (int i = 1, run = 0; i <= last; ++i) {
            if (!q[i]) {
                ++run;
                continue;
            }
            for (; run > 15; run -= 16) bits(ac_[t][0xF0].bits, ac_[t][0xF0].len);
            number(q[i], ac_[t][run << 4 | size_of(q[i])]);
            run = 0;
        }
        if (last < 63) bits(ac_[t][0].bits, ac_[t][0].len);
    }
};

}  // namespace jpeg_i420
