#include "audio.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <sstream>
#include <stdexcept>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace obf {

Wav wav_parse(const std::vector<uint8_t>& d) {
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) throw std::runtime_error("wav: not RIFF WAVE");
    Wav w;
    int bits = 0;
    bool fmt = false;
    for (size_t o = 12; o + 8 <= d.size();) {
        uint32_t len;
        std::memcpy(&len, d.data() + o + 4, 4);
        size_t body = o + 8;
        if (len > d.size() - body) throw std::runtime_error("wav: chunk past the end");
        if (!std::memcmp(d.data() + o, "fmt ", 4)) {
            if (len < 16) throw std::runtime_error("wav: short fmt");
            uint16_t format, ch, b;
            uint32_t rate;
            std::memcpy(&format, d.data() + body, 2), std::memcpy(&ch, d.data() + body + 2, 2);
            std::memcpy(&rate, d.data() + body + 4, 4), std::memcpy(&b, d.data() + body + 14, 2);
            if (format != 1 || (ch != 1 && ch != 2) || (b != 8 && b != 16) || rate < 1000 || rate > 192000) throw std::runtime_error("wav: unsupported format");
            w.channels = ch, w.rate = static_cast<int>(rate), bits = b, fmt = true;
        } else if (!std::memcmp(d.data() + o, "data", 4)) {
            if (!fmt) throw std::runtime_error("wav: data before fmt");
            if (bits == 16) {
                w.samples.resize(len / 2);
                std::memcpy(w.samples.data(), d.data() + body, w.samples.size() * 2);
            } else {
                w.samples.resize(len);
                for (size_t i = 0; i < len; ++i) w.samples[i] = static_cast<int16_t>((d[body + i] - 128) * 256);
            }
            w.samples.resize(w.samples.size() / static_cast<size_t>(w.channels) * static_cast<size_t>(w.channels));
            return w;
        }
        o = body + len + (len & 1);
    }
    throw std::runtime_error("wav: no data chunk");
}

float SoundEffect::eval(float x) const {
    if (shape == Linear) return params.size() >= 2 ? params[0] + params[1] * x : 1.0f;
    if (params.size() < 4) return 1.0f;
    // shortcut: ramps with more than four params (two segments?) use the first four.
    float x0 = params[0], x1 = params[1], y0 = params[2], dy = params[3];
    if (x1 == x0) return x < x0 ? y0 : y0 + dy;
    return y0 + dy * std::clamp((x - x0) / (x1 - x0), 0.0f, 1.0f);
}

namespace {

std::string lowered(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string dir_of(const std::string& p) {
    auto s = p.rfind('/');
    return s == std::string::npos ? "" : p.substr(0, s);
}

std::string join(const std::string& dir, const std::string& rel) {
    std::vector<std::string> parts;
    std::stringstream ss(dir.empty() ? rel : dir + "/" + rel);
    for (std::string part; std::getline(ss, part, '/');) {
        if (part.empty() || part == ".") continue;
        if (part == ".." && !parts.empty()) parts.pop_back();
        else if (part != "..") parts.push_back(part);
    }
    std::string out;
    for (auto& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

void parse_into(std::vector<SoundPatch>& patches, const std::string& path, const std::function<std::string(const std::string&)>& read,
                const std::string& level, int depth) {
    if (depth > 8) return;
    std::string text = read(path);
    for (size_t a; (a = text.find("/*")) != std::string::npos;) {  // block comments
        size_t b = text.find("*/", a + 2);
        text.erase(a, b == std::string::npos ? std::string::npos : b + 2 - a);
    }
    std::istringstream in(text);
    bool active = true;  // lines before any #templateLevel belong to every level
    SoundEffect* fx = nullptr;
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        std::string kw;
        if (!(ls >> kw)) continue;
        std::string k = lowered(kw);
        if (k == "#templatelevel") {
            std::string lv;
            ls >> lv;
            active = lowered(lv) == lowered(level);
            continue;
        }
        if (!active) continue;
        if (k == "#include") {
            std::string rel;
            ls >> rel;
            if (!rel.empty()) parse_into(patches, join(dir_of(path), lowered(rel)), read, level, depth + 1);
            fx = nullptr;  // the include may have moved the patches
            continue;
        }
        if (k[0] == '#' || k[0] == '*') continue;  // comments
        std::string arg;
        ls >> arg;
        float v = static_cast<float>(std::atof(arg.c_str()));
        if (!std::isfinite(v)) v = 0;
        if (k == "newpatch") {
            patches.emplace_back();
            fx = nullptr;
            continue;
        }
        if (patches.empty()) patches.emplace_back();  // layers before any newPatch
        SoundPatch& patch = patches.back();
        SoundLayer* layer = patch.layers.empty() ? nullptr : &patch.layers.back();
        if (k == "load") {
            // @ROOT/Sound/@RTD/x.wav -> sound/44khz/x.wav (@RTD: the sample-rate folder of the chosen Sound Quality)
            std::string p = lowered(arg);
            if (p.rfind("@root/", 0) == 0) p = p.substr(6);
            else p = join(dir_of(path), p);
            for (size_t r; (r = p.find("@rtd")) != std::string::npos;) p.replace(r, 4, sound_rate() == 11025 ? "11khz" : sound_rate() == 22050 ? "22khz" : "44khz");
            patch.layers.push_back({p, false, false, false, false, false, 1, 1, {}});
            fx = nullptr;
        } else if (k == "randomplay") {
            patch.random = v != 0;
        } else if (!layer) {
            continue;
        } else if (k == "randomstartpitch") {  // "0.3 / 0.1", "0.3/0.1"
            const size_t s = line.find('/');
            layer->lower = std::clamp(v, 0.0f, 0.9f), layer->higher = s == std::string::npos ? 0.0f : std::clamp(static_cast<float>(std::atof(line.c_str() + s + 1)), 0.0f, 2.0f);
        } else if (k == "loop") {
            layer->loop = true;
        } else if (k == "stop") {
            layer->finish = lowered(arg) == "finishsample";
        } else if (k == "stereo") {
            layer->stereo = true;
        } else if (k == "trigger") {
            layer->trigger = lowered(arg) == "volume", layer->on_release = lowered(arg) == "release";
        } else if (k == "volume") {
            layer->volume = v;
        } else if (k == "mindistance") {
            layer->min_distance = std::max(0.01f, v);
        } else if (k == "begineffect") {
            layer->effects.push_back({});
            fx = &layer->effects.back();
        } else if (k == "endeffect") {
            fx = nullptr;
        } else if (fx && k == "controldestination") {
            fx->dest = lowered(arg) == "pitch" ? SoundEffect::Pitch : SoundEffect::Volume;
        } else if (fx && k == "controlsource") {
            std::string s = lowered(arg);
            fx->source = s == "distance" ? SoundEffect::Distance : s == "time" ? SoundEffect::Time : s == "timerelease" ? SoundEffect::TimeRelease
                       : s == "default" ? SoundEffect::Control : s == "speed" ? SoundEffect::Speed
                       : s == "acceleration" ? SoundEffect::Acceleration : SoundEffect::Unknown;
        } else if (fx && k == "envelope") {
            fx->shape = lowered(arg) == "linear" ? SoundEffect::Linear : SoundEffect::Ramp;
        } else if (fx && k == "param" && !arg.empty()) {
            fx->params.push_back(v);
        }
    }
}

}  // namespace

std::vector<SoundPatch> ssc_patches(const std::string& path, const std::function<std::string(const std::string&)>& read,
                                    const std::string& level) {
    std::vector<SoundPatch> patches;
    parse_into(patches, join("", lowered(path)), read, level, 0);  // ".." from loadSoundScript paths resolved
    return patches;
}


namespace {
int g_sound_rate = 44100;
}
void sound_rate(int hz) { g_sound_rate = hz == 11025 || hz == 22050 ? hz : 44100; }
int sound_rate() { return g_sound_rate; }

SoundPatch ssc_parse(const std::string& path, const std::function<std::string(const std::string&)>& read, const std::string& level) {
    SoundPatch all;
    for (SoundPatch& p : ssc_patches(path, read, level)) all.random = p.random && all.layers.empty(), all.layers.insert(all.layers.end(), p.layers.begin(), p.layers.end());
    return all;
}

int Mixer::play(const SoundPatch& patch, const std::vector<std::shared_ptr<const Wav>>& wavs, const float pos[3], float control) {
    std::vector<Voice> fresh;  // copied before the lock: the audio thread must not wait for it
    std::lock_guard<Lock> pick(pick_);
    const size_t only = patch.random && !patch.layers.empty() ? std::min(static_cast<size_t>(chance() * static_cast<float>(patch.layers.size())), patch.layers.size() - 1) : SIZE_MAX;
    for (size_t i = 0; i < patch.layers.size() && i < wavs.size(); ++i)
        if (wavs[i] && wavs[i]->frames() && (only == SIZE_MAX || only == i)) {
            fresh.push_back(Voice{0, patch.layers[i], wavs[i], {pos[0], pos[1], pos[2]}, control, 0, -1, 0});
            const SoundLayer& l = patch.layers[i];
            fresh.back().tone = 1 - l.lower + chance() * (l.lower + l.higher);
        }
    std::lock_guard<Lock> g(m_);
    // Single sounds that nobody can hear where they begin and that end before anybody could get there are not kept.
    fresh.erase(std::remove_if(fresh.begin(), fresh.end(), [&](const Voice& v) {
        if (v.layer.loop || v.layer.stereo || v.layer.trigger || v.layer.on_release) return false;
        const float d = std::hypot(v.pos[0] - listener_.pos[0], v.pos[1] - listener_.pos[1], v.pos[2] - listener_.pos[2]);
        float gain = std::min(1.0f, v.layer.volume) * std::min(1.0f, v.layer.min_distance / std::max(d, 1e-3f));
        for (const SoundEffect& e : v.layer.effects)
            if (e.source == SoundEffect::Distance && e.dest == SoundEffect::Volume) gain *= std::max(0.0f, e.eval(d));
        return gain < 1e-3f;
    }), fresh.end());
    // A stalled device (WSLg's PulseAudio paused callbacks for seconds) stops one-shots from ending, and they pile up:
    // past the cap the oldest one-shots go; loops stay.
    if (voices_.size() >= kMaxVoices) {
        size_t drop = voices_.size() - kMaxVoices + patch.layers.size();
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return !v.layer.loop && v.unheard && drop && drop--; }), voices_.end());
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [&](const Voice& v) { return !v.layer.loop && drop && drop--; }), voices_.end());
    }
    int h = next_++;
    for (Voice& v : fresh) v.handle = h, voices_.push_back(std::move(v));
    return h;
}

void Mixer::update(int handle, const float pos[3], float control, float speed, float accel) {
    std::lock_guard<Lock> g(m_);
    for (auto& v : voices_)
        if (v.handle == handle) std::copy(pos, pos + 3, v.pos), v.control = control, v.speed = speed, v.accel = accel;
}

void Mixer::update(const std::vector<Update>& all) {
    if (all.empty()) return;
    std::vector<const Update*> by;  // sorted by handle
    by.reserve(all.size());
    for (const Update& u : all) by.push_back(&u);
    std::sort(by.begin(), by.end(), [](const Update* a, const Update* b) { return a->handle < b->handle; });
    std::lock_guard<Lock> g(m_);
    for (auto& v : voices_) {
        auto it = std::lower_bound(by.begin(), by.end(), v.handle, [](const Update* u, int h) { return u->handle < h; });
        if (it == by.end() || (*it)->handle != v.handle) continue;
        const Update& u = **it;
        std::copy(u.pos, u.pos + 3, v.pos), v.control = u.control, v.speed = u.speed, v.accel = u.accel;
    }
}

void Mixer::release(int handle) {
    std::lock_guard<Lock> g(m_);
    for (auto& v : voices_) {
        if (v.handle != handle || v.release_time >= 0) continue;
        if (v.layer.finish) v.layer.loop = false;  // stop FinishSample: this pass to its end
        else v.release_time = v.time;
    }
}

void Mixer::listen(const Listener& l) {
    std::lock_guard<Lock> g(m_);
    listener_ = l;
}

void Mixer::mix(float* out, int frames) {
    Listener l;
    {
        std::lock_guard<Lock> g(m_);
        l = listener_;
    }
    mix(out, frames, l);
}

// `run` samples of one voice from `base` + at / 65536, every inc / 65536, added to the totals from frame `to` on.
// Whole numbers, because the Vita's chip is slow at moving numbers between its two sets of registers: the samples are
// picked by the one, then weighed eight at a time by the other. The caller keeps the last sample out of it.
void Mixer::blend(const Wav& w, size_t base, uint32_t at, uint32_t inc, float left, float right, float left1, float right1, bool stereo, int run, int to) {
    constexpr int kPart = 128;
    int16_t buf[2][kPart + 8];
    const size_t ch = static_cast<size_t>(w.channels);
    const int16_t* s = w.samples.data() + base * ch;
    const bool plain = at == 0 && inc == 65536;
    for (int done = 0; done < run;) {
        const int n = std::min(run - done, kPart);
        const int16_t *a = buf[0], *b = buf[0];
        if (ch == 1 && plain) {
            a = b = s + done;
        } else if (ch == 1) {
            int k = 0;
#ifdef __ARM_NEON
            int32_t pair[kPart + 8];
            uint32_t p = at;
            for (; k < n; ++k, p += inc) std::memcpy(&pair[k], s + (p >> 16), 4);  // this sample and the next
            const uint32_t first[4] = {at, at + inc, at + 2 * inc, at + 3 * inc};
            uint32x4_t pos = vld1q_u32(first);
            const uint32x4_t next = vdupq_n_u32(4 * inc);
            const int16x8_t one = vdupq_n_s16(32767);
            for (k = 0; k < n; k += 8) {
                const int16x8x2_t two = vuzpq_s16(vreinterpretq_s16_s32(vld1q_s32(pair + k)), vreinterpretq_s16_s32(vld1q_s32(pair + k + 4)));
                const uint16x4_t lo = vmovn_u32(pos);
                pos = vaddq_u32(pos, next);
                const int16x8_t f = vreinterpretq_s16_u16(vshrq_n_u16(vcombine_u16(lo, vmovn_u32(pos)), 1)), g = vsubq_s16(one, f);
                pos = vaddq_u32(pos, next);
                const int32x4_t x = vmlal_s16(vmull_s16(vget_low_s16(two.val[0]), vget_low_s16(g)), vget_low_s16(two.val[1]), vget_low_s16(f));
                const int32x4_t y = vmlal_s16(vmull_s16(vget_high_s16(two.val[0]), vget_high_s16(g)), vget_high_s16(two.val[1]), vget_high_s16(f));
                vst1q_s16(buf[0] + k, vcombine_s16(vshrn_n_s32(x, 15), vshrn_n_s32(y, 15)));
            }
            at += static_cast<uint32_t>(n) * inc;
#else
            for (; k < n; ++k, at += inc) {
                const int32_t f = static_cast<int32_t>((at & 0xFFFF) >> 1);
                buf[0][k] = static_cast<int16_t>((s[at >> 16] * (32767 - f) + s[(at >> 16) + 1] * f) >> 15);
            }
#endif
        } else {
            for (int k = 0; k < n; ++k, at += inc) {
                const int16_t* q = s + 2 * (at >> 16);
                const int32_t f = static_cast<int32_t>((at & 0xFFFF) >> 1), e = 32767 - f;
                const int32_t x = (q[0] * e + q[2] * f) >> 15, y = (q[1] * e + q[3] * f) >> 15;
                buf[0][k] = static_cast<int16_t>(stereo ? x : (x + y) / 2), buf[1][k] = static_cast<int16_t>(y);
            }
            if (stereo) b = buf[1];
        }
        const float along = (static_cast<float>(done) + static_cast<float>(n) * 0.5f) / static_cast<float>(run);  // slides from the one loudness to the other
        const int16_t gl = static_cast<int16_t>(std::min(left + (left1 - left) * along, 7.9f) * kUnit + 0.5f), gr = static_cast<int16_t>(std::min(right + (right1 - right) * along, 7.9f) * kUnit + 0.5f);
        int32_t *l = sum_[0].data() + to + done, *r = sum_[1].data() + to + done;
        int k = 0;
#ifdef __ARM_NEON
        for (; k + 8 <= n; k += 8) {  // doubles the product: a sum too large stays at the largest number
            const int16x8_t x = vld1q_s16(a + k), y = vld1q_s16(b + k);
            vst1q_s32(l + k, vqdmlal_n_s16(vld1q_s32(l + k), vget_low_s16(x), gl)), vst1q_s32(l + k + 4, vqdmlal_n_s16(vld1q_s32(l + k + 4), vget_high_s16(x), gl));
            vst1q_s32(r + k, vqdmlal_n_s16(vld1q_s32(r + k), vget_low_s16(y), gr)), vst1q_s32(r + k + 4, vqdmlal_n_s16(vld1q_s32(r + k + 4), vget_high_s16(y), gr));
        }
#endif
        auto add = [](int32_t& t, int32_t x) { t = static_cast<int32_t>(std::clamp<int64_t>(int64_t{t} + 2 * int64_t{x}, INT32_MIN, INT32_MAX)); };
        for (; k < n; ++k) add(l[k], a[k] * gl), add(r[k], b[k] * gr);
        done += n;
    }
}

void Mixer::mix(float* out, int frames, const Listener& l) {
    using Clock = std::chrono::steady_clock;
    auto lap = [this, last = Clock::now()](int k) mutable {
        const Clock::time_point n = Clock::now();
        spent[k] += std::chrono::duration<float, std::milli>(n - last).count(), last = n;
    };
    std::lock_guard<Lock> g(m_);
    lap(0);
    for (auto& s : sum_) s.assign(static_cast<size_t>(frames), 0);
    ++turn_;
    const float dt = static_cast<float>(frames) / static_cast<float>(rate_);
    for (auto& v : voices_) {
        // With a limit on audible voices, those that were not heard are looked at again every eighth block (0.14 s).
        // Until then nothing of them is touched: 300 unheard voices' samples and curves lie all over the memory, and
        // reading a little of each in every block was most of the mixer's time on the Vita (2 ms a frame for 16 heard).
        if (audible > 0 && v.unheard && (turn_ + static_cast<unsigned>(v.handle)) % 8) {
            v.skip = true, ++v.owed;
            continue;
        }
        v.skip = false;
        if (v.owed) {  // on by what it missed
            v.time += dt * static_cast<float>(v.owed), v.phase += v.step * frames * v.owed, v.owed = 0;
            const double n = static_cast<double>(v.wav->frames());
            if (v.phase >= n) {
                if (v.layer.loop && n > 0) v.phase = std::fmod(v.phase, n);
                else {
                    v.release_time = -2, v.sounding = false;
                    continue;
                }
            }
        }
        // So are those that wait for their trigger too far off to be heard if it came (an engine has a layer for every
        // range of revolutions, and every vehicle on the map its engine: two thirds of the voices on Tobruk).
        if (audible > 0 && v.far && (turn_ + static_cast<unsigned>(v.handle)) % 8) {
            v.time += dt;
            continue;
        }
        ++counted[1];
        v.sounding = false;
        float d[3] = {v.pos[0] - l.pos[0], v.pos[1] - l.pos[1], v.pos[2] - l.pos[2]};
        float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float gain = std::min(v.layer.volume, 1.0f), pitch = 1;  // shortcut: volumes above 1 (first-person shots say 10) capped
        float timed = 1;  // the volume from time and control curves alone: what starts a trigger layer
        float placed = gain;  // the volume from where it is alone
        bool has_release = false;
        for (const SoundEffect& e : v.layer.effects) {
            float x = e.source == SoundEffect::Distance ? dist : e.source == SoundEffect::Time ? v.time
                    : e.source == SoundEffect::TimeRelease ? (v.release_time < 0 ? 0.0f : v.time - v.release_time)
                    : e.source == SoundEffect::Control ? v.control : e.source == SoundEffect::Speed ? v.speed
                    : e.source == SoundEffect::Acceleration ? v.accel : 0.0f;
            if (e.source == SoundEffect::Unknown) continue;
            has_release |= e.source == SoundEffect::TimeRelease;
            float y = e.eval(x);
            if (e.dest == SoundEffect::Volume) {
                gain *= std::max(0.0f, y), timed *= e.source == SoundEffect::Distance ? 1.0f : std::max(0.0f, y);
                if (e.source == SoundEffect::Distance) placed *= std::max(0.0f, y);
            }
            else pitch *= std::max(0.05f, y);
        }
        // Done: a loop that stops without a TimeRelease curve fades over this block (17 ms) rather than being cut.
        v.ending = v.layer.loop && v.release_time >= 0 && (!has_release || v.time - v.release_time > 10);
        if (v.ending) gain = 0;
        float lg = 1, rg = 1;
        if (!v.layer.stereo) {  // DirectSound-style roll-off beyond minDistance, equal-power pan
            gain *= std::min(1.0f, v.layer.min_distance / std::max(dist, 1e-3f)), placed *= std::min(1.0f, v.layer.min_distance / std::max(dist, 1e-3f));
            float pan = dist > 1e-3f ? std::clamp((d[0] * l.right[0] + d[1] * l.right[1] + d[2] * l.right[2]) / dist, -1.0f, 1.0f) : 0.0f;
            lg = std::sqrt((1 - pan) / 2) * 1.41421356f, rg = std::sqrt((1 + pan) / 2) * 1.41421356f;
        }
        if ((v.layer.trigger || v.layer.on_release) && !v.started) {  // waits silent, without reading its sample, until its moment
            if (v.layer.on_release ? v.release_time < 0 : timed <= 1e-4f) {
                v.time += dt;  // looked at in every block, so that it starts on time
                v.far = !v.layer.stereo && placed < 1e-3f;
                continue;
            }
            v.started = true, v.far = false;
        }
        v.gain = gain, v.lg = lg, v.rg = rg, v.step = static_cast<double>(v.wav->rate) / rate_ * pitch * v.tone;
        v.sounding = true;
    }
    float least = 1e-4f;
    if (audible > 0 && voices_.size() > audible) {
        loud_.clear();
        for (const Voice& v : voices_)
            if (v.sounding && v.gain > least) loud_.push_back(v.gain);
        if (loud_.size() > audible) {
            std::nth_element(loud_.begin(), loud_.begin() + static_cast<std::ptrdiff_t>(audible), loud_.end(), std::greater<float>());
            least = loud_[audible];
        }
    }
    lap(1);
    for (auto& v : voices_) {
        if (!v.sounding || v.skip) continue;
        float gain = v.gain > least ? v.gain : 0;
        const float lg = v.lg, rg = v.rg;
        v.unheard = gain <= 0;
        // What it ends this block at; it slides there from the last block's end, so nothing is switched on, off or over
        // with a click. A sound that has just begun keeps its attack.
        const float end_l = gain * lg, end_r = gain * rg, from_l = v.was_l < 0 ? end_l : v.was_l, from_r = v.was_r < 0 ? end_r : v.was_r;
        v.was_l = end_l, v.was_r = end_r;
        gain = std::max(gain, std::max(from_l, from_r));
        auto slide = [&](int i, float a, float b) { return a + (b - a) * static_cast<float>(i) / static_cast<float>(frames); };
        const double step = v.step;
        const Wav& w = *v.wav;
        size_t n = w.frames();
        if (gain <= 1e-4f && v.ending) v.release_time = -2;
        if (gain <= 1e-4f && v.release_time != -2) {  // not heard: only its place in the sample moves on
            v.phase += step * frames, v.time += dt;
            if (v.phase >= static_cast<double>(n)) {
                if (v.layer.loop && n) v.phase = std::fmod(v.phase, static_cast<double>(n));
                else v.release_time = -2;
            }
            continue;
        }
        for (int i = 0; i < frames && v.release_time != -2; ++i) {
            // The stretch up to the sample's end in one go; the code below does the last sample, the end and the loop.
            if (v.phase + 1 < static_cast<double>(n) && step > 0 && step < 64) {
                const int run = static_cast<int>(std::min(static_cast<double>(frames - i), std::ceil((static_cast<double>(n) - 1 - v.phase) / step - 1e-3)));
                if (run > 0 && gain <= 1e-4f) {
                    v.phase += step * run, i += run - 1;
                    continue;
                }
                if (run > 0) {
                    if (i == 0) ++counted[2], counted[3] += w.channels == 2;
                    const size_t base = static_cast<size_t>(v.phase);
                    blend(w, base, static_cast<uint32_t>((v.phase - static_cast<double>(base)) * 65536), static_cast<uint32_t>(step * 65536),
                          slide(i, from_l, end_l), slide(i, from_r, end_r), slide(i + run, from_l, end_l), slide(i + run, from_r, end_r), v.layer.stereo, run, i);
                    v.phase += step * run, i += run - 1;
                    continue;
                }
            }
            if (v.phase >= static_cast<double>(n)) {
                if (!v.layer.loop) {
                    v.release_time = -2;
                    break;
                }
                v.phase = std::fmod(v.phase, static_cast<double>(n));
            }
            if (gain > 1e-4f) {
                ++counted[4];
                size_t i0 = static_cast<size_t>(v.phase), i1 = i0 + 1 < n ? i0 + 1 : (v.layer.loop ? 0 : i0);
                float f = static_cast<float>(v.phase - static_cast<double>(i0));
                auto at = [&](size_t idx, int ch) { return static_cast<float>(w.samples[idx * static_cast<size_t>(w.channels) + static_cast<size_t>(ch)]) / 32768.0f; };
                float left = at(i0, 0) * (1 - f) + at(i1, 0) * f;
                float right = w.channels == 2 ? at(i0, 1) * (1 - f) + at(i1, 1) * f : left;
                if (!v.layer.stereo) left = right = (left + right) * 0.5f;
                out[2 * i] += left * slide(i, from_l, end_l);
                out[2 * i + 1] += right * slide(i, from_r, end_r);
            }
            v.phase += step;
        }
        v.time += dt;
        if (v.ending) v.release_time = -2;
    }
    lap(2);
    ++counted[0];
    for (size_t i = 0; i < voices_.size();) {  // the last one into a finished one's place: their order means nothing, and closing up moved hundreds
        if (voices_[i].release_time != -2) ++i;
        else {
            if (i + 1 < voices_.size()) voices_[i] = std::move(voices_.back());
            voices_.pop_back();
        }
    }
    const float unit = 1.0f / (32768.0f * 2 * kUnit);
    int i = 0;
#ifdef __ARM_NEON
    for (; i + 4 <= frames; i += 4) {
        float32x4x2_t o = vld2q_f32(out + 2 * i);
        o.val[0] = vmlaq_n_f32(o.val[0], vcvtq_f32_s32(vld1q_s32(sum_[0].data() + i)), unit);
        o.val[1] = vmlaq_n_f32(o.val[1], vcvtq_f32_s32(vld1q_s32(sum_[1].data() + i)), unit);
        vst2q_f32(out + 2 * i, o);
    }
#endif
    for (; i < frames; ++i) {
        out[2 * i] += static_cast<float>(sum_[0][static_cast<size_t>(i)]) * unit;
        out[2 * i + 1] += static_cast<float>(sum_[1][static_cast<size_t>(i)]) * unit;
    }
    lap(3);
}

}  // namespace obf
