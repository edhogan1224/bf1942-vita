// Audio: RIFF PCM .wav, .ssc sound scripts, and a software mixer (no SDL; the executable feeds a device).
// Spec: docs/formats/sound.md
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

#include <string>
#include <vector>

#include "lock.h"

namespace obf {

struct Wav {
    int rate = 0, channels = 1;
    std::vector<int16_t> samples;  // interleaved
    size_t frames() const { return channels ? samples.size() / static_cast<size_t>(channels) : 0; }
};
Wav wav_parse(const std::vector<uint8_t>& data);  // PCM 8 / 16-bit, mono or stereo; throws std::runtime_error

// beginEffect ... endEffect: one control curve on a layer.
struct SoundEffect {
    enum Dest { Volume, Pitch } dest = Volume;
    enum Source { Distance, Time, TimeRelease, Control, Speed, Acceleration, Unknown } source = Unknown;  // Control: "Default"
    enum Shape { Ramp, Linear } shape = Ramp;
    std::vector<float> params;
    float eval(float x) const;  // Ramp: x0 x1 y0 dy -> y0 + dy * clamp((x - x0) / (x1 - x0)); Linear: a + b * x
};

// One "load" in a patch.
struct SoundLayer {
    std::string wav;  // VFS path, @ROOT / @RTD resolved (sound/44khz/...)
    bool loop = false, stereo = false;  // stereo: not positioned (first-person sounds)
    bool finish = false;                // stop FinishSample: a released loop plays its pass to the end
    bool trigger = false;               // trigger Volume: starts when its time / control volume first rises above 0
    bool on_release = false;            // trigger Release: starts when the patch is released (gear stops)
    float volume = 1, min_distance = 1;
    float lower = 0, higher = 0;        // randomStartPitch <a> / <b>: each start between 1 - a and 1 + b (read so)
    std::vector<SoundEffect> effects;
};

struct SoundPatch {
    std::vector<SoundLayer> layers;
    bool random = false;  // randomPlay 1: each start plays one of the layers, not all together
};

// Parses one template level (HIGH / MEDIUM / LOW) of a script; read(path) returns a file's text or "" if missing.
// #include paths are relative to the including file.
// The game's samples come in three rates, sound/11khz, 22khz and 44khz (@RTD in the scripts): the Sound Quality option of
// the original's sound page, 0 low, 1 medium, 2 high. Set before any script is read; 44100 at the start.
void sound_rate(int hz);  // 11025, 22050 or 44100; anything else is 44100
int sound_rate();
SoundPatch ssc_parse(const std::string& path, const std::function<std::string(const std::string&)>& read,
                     const std::string& level = "HIGH");  // some scripts ship only HIGH (Elco torpedoes)
// The same, one patch per newPatch. Hand weapons: 0 single shot, 1 reload, 2 distant shot, 5 automatic fire (loop).
std::vector<SoundPatch> ssc_patches(const std::string& path, const std::function<std::string(const std::string&)>& read,
                                    const std::string& level = "HIGH");

struct Listener {
    float pos[3] = {}, right[3] = {1, 0, 0};
};

// Mixes playing patches into interleaved stereo float. Thread-safe: the game thread adds and moves voices while the
// audio thread mixes; the lock covers only the voice list, so callers load files and parse scripts outside it.
class Mixer {
public:
    explicit Mixer(int rate) : rate_(rate) {}
    // wavs: one per layer (null skips the layer). Returns a handle for update / release.
    int play(const SoundPatch& patch, const std::vector<std::shared_ptr<const Wav>>& wavs, const float pos[3], float control = 0);
    void update(int handle, const float pos[3], float control, float speed = 0, float accel = 0);
    // The same for many handles in one pass over the voices (a pass for each was 1 ms a frame on the Vita: every
    // running part of every vehicle, and 300 voices to look through for each).
    struct Update {
        int handle;
        float pos[3], control, speed, accel;
    };
    void update(const std::vector<Update>& all);
    void release(int handle);  // loops fade by their TimeRelease effects (or stop), one-shots finish
    void mix(float* out, int frames, const Listener& l);  // adds into out (2 * frames)
    void listen(const Listener& l);                       // the listener mix(out, frames) uses
    void mix(float* out, int frames);
    // Where mix() spends its time, ms summed (the reader clears them): waiting for the lock, weighing the voices,
    // mixing them, clearing up. Read from another thread without care: a measurement only.
    float spent[4] = {};
    unsigned counted[5] = {};  // blocks, voices weighed, voices mixed, of them with two channels, samples done one at a time
    size_t audible = 0;  // > 0: only this many of the loudest voices are mixed, the others run on silently
    size_t voices() const {
        std::lock_guard<Lock> g(m_);
        return voices_.size();
    }

private:
    struct Voice {
        int handle;
        SoundLayer layer;
        std::shared_ptr<const Wav> wav;
        float pos[3], control = 0, time = 0, release_time = -1, speed = 0, accel = 0;
        double phase = 0;
        bool started = false;  // a trigger layer that has begun
        float gain = 0, lg = 1, rg = 1;  // this block's
        bool sounding = false, unheard = false, ending = false;
        bool far = false;  // waits for its trigger where it could not be heard if it began
        bool skip = false;  // not looked at in this block
        int owed = 0;       // blocks it was not looked at since the last time: its place in the sample is that far behind
        double step = 0, tone = 1;
        float was_l = -1, was_r = -1;  // the last block's, to slide from; < 0: just begun
    };
    static constexpr size_t kMaxVoices = 512;
    static constexpr float kUnit = 4096;  // a volume of 1 in blend's whole numbers
    void blend(const Wav& w, size_t base, uint32_t at, uint32_t inc, float left, float right, float left1, float right1, bool stereo, int run, int to);
    std::vector<int32_t> sum_[2];  // left, right
    unsigned turn_ = 0, seed_ = 1942;
    float chance() { return seed_ = seed_ * 1664525u + 1013904223u, static_cast<float>(seed_ >> 8) / 16777216.0f; }
    std::vector<float> loud_;
    int rate_, next_ = 1;
    std::vector<Voice> voices_;
    Listener listener_;
    mutable Lock m_, pick_;
};

}  // namespace obf
