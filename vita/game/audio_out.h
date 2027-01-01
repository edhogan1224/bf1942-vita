// Sound on the Vita: a thread of its own on core 1 feeds the speaker from the engine's mixer.
#pragma once
#include <arm_neon.h>
#include <psp2/audioout.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

#include "app.h"
#include "audio.h"

struct AudioOut {
    std::atomic<float> volume{1};  // the options page's master volume
    // 17.4 ms a block at the rate of the chosen Sound Quality (the game's samples come at 11, 22 and 44 kHz; the
    // speaker's BGM port takes all three). Set with rate() while no AudioOut runs.
    static constexpr int kMost = 768;
    static inline int hz = 44100, frames = kMost;
    static void rate(int to) { hz = to == 11025 || to == 22050 ? to : 44100, frames = hz == 11025 ? 192 : hz == 22050 ? 384 : kMost; }
    obf::Mixer* mixer = nullptr;
    std::atomic<bool> run{false};
    std::atomic<unsigned> blocks{0}, busy_us{0}, worst_us{0}, voices{0}, fewest{32};
    bool adapt = false;
    std::atomic<bool> hold{false};  // filming: the speaker is silent and film() takes the mixer, a picture's worth at a time
    void film(FILE* to) {
        const int n = hz / 30;
        static float mix[44100 / 30 * 2];
        static int16_t out[44100 / 30 * 2];
        static float hush = 1;
        std::fill_n(mix, n * 2, 0.0f);
        mixer->mix(mix, n);
        float peak = 0;
        for (float v : mix) peak = std::max(peak, std::fabs(v));
        peak *= volume * 0.5f;
        const float want = peak > 0.97f ? 0.97f / peak : 1.0f, from = hush;
        hush = std::min(want, hush + 0.13f);  // as the speaker's way, for blocks twice as long
        for (int i = 0; i < n * 2; ++i) {
            const float loud = volume * (hush < from ? (i < 128 ? from + (hush - from) * static_cast<float>(i) / 128 : hush) : from + (hush - from) * static_cast<float>(i) / (n * 2));
            out[i] = static_cast<int16_t>(std::clamp(mix[i] * loud * 16384.0f, -32767.0f, 32767.0f));
        }
        if (to) std::fwrite(out, 2, static_cast<size_t>(n) * 2, to);
    }
    SceUID thread = -1;
    static int entry(SceSize, void* arg) {
        AudioOut& a = **static_cast<AudioOut**>(arg);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x20000);
        const int kFrames = frames, kHz = hz;  // as they are when it starts
        const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, kFrames, kHz, SCE_AUDIO_OUT_MODE_STEREO);  // MAIN takes 48000 only
        if (port < 0) return plog("NO SOUND: port 0x%08X", static_cast<unsigned>(port)), port;
        static float mix[kMost * 2];
        static int16_t out[2][kMost * 2];
        float near_ = 0, hush = 1;
        size_t voices_now = 32;
        for (int k = 0; a.run; k ^= 1) {
            const SceUInt64 t = sceKernelGetProcessTimeWide();
            std::fill_n(mix, kFrames * 2, 0.0f);
            if (!a.hold) a.mixer->mix(mix, kFrames);
            // A din is turned down as a whole for the moment, not cut off at the top (that rasps): at once when a block is
            // too loud, back up over about a quarter of a second.
            float32x4_t top = vdupq_n_f32(0);
            for (int i = 0; i < kFrames * 2; i += 4) top = vmaxq_f32(top, vabsq_f32(vld1q_f32(mix + i)));
            const float32x2_t two = vpmax_f32(vget_low_f32(top), vget_high_f32(top));
            const float peak = vget_lane_f32(vpmax_f32(two, two), 0) * a.volume * 0.5f;
            const float want = peak > 0.97f ? 0.97f / peak : 1.0f, from = hush;
            hush = std::min(want, hush + 0.07f);
            for (int i = 0; i < kFrames * 2; i += 8) {
                const float32x4_t loud = vdupq_n_f32(a.volume * (hush < from ? (i < 128 ? from + (hush - from) * static_cast<float>(i) / 128 : hush) : from + (hush - from) * static_cast<float>(i) / (kFrames * 2)));
                const int32x4_t a = vcvtq_n_s32_f32(vmulq_f32(vld1q_f32(mix + i), loud), 14), b = vcvtq_n_s32_f32(vmulq_f32(vld1q_f32(mix + i + 4), loud), 14);
                vst1q_s16(out[k] + i, vcombine_s16(vqmovn_s32(a), vqmovn_s32(b)));
            }
            const unsigned us = static_cast<unsigned>(sceKernelGetProcessTimeWide() - t), v = static_cast<unsigned>(a.mixer->voices());
            a.busy_us += us, ++a.blocks;
            if (us > a.worst_us) a.worst_us = us;
            // At most 1 ms in 33.3 ms: in a din the quietest voices wait (32 at best, never under 16).
            if (a.adapt) {
                const float kAim = 1000.0f * static_cast<float>(kFrames) / static_cast<float>(kHz) / 33.3f * 1000 * 0.92f;
                near_ += (static_cast<float>(us) - near_) * 0.2f;
                if (near_ > kAim && voices_now > 16) --voices_now;
                else if (near_ < kAim * 0.85f && voices_now < 32) ++voices_now;
                a.mixer->audible = voices_now;
                if (voices_now < a.fewest) a.fewest = static_cast<unsigned>(voices_now);
            }
            if (v > a.voices) a.voices = v;
            sceAudioOutOutput(port, out[k]);  // waits until the block before it has been played
        }
        sceAudioOutOutput(port, nullptr);
        sceAudioOutReleasePort(port);
        return 0;
    }
    void start(obf::Mixer& m) {
        mixer = &m, run = true;
        thread = sceKernelCreateThread("bf_audio", entry, 0x10000100 - 32, 64 * 1024, 0, 0, nullptr);
        AudioOut* self = this;
        if (thread < 0 || sceKernelStartThread(thread, sizeof self, &self) < 0) plog("NO SOUND: thread 0x%08X", static_cast<unsigned>(thread));
    }
    ~AudioOut() { stop(); }  // also when the battle ends in an error: the mixer goes away with it
    void stop() {
        run = false;
        if (thread >= 0) sceKernelWaitThreadEnd(thread, nullptr, nullptr), sceKernelDeleteThread(thread), thread = -1;
    }
};
