#include "anim_states.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "vfs.h"

namespace obf {
namespace {

std::string low(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}

std::string swapped(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
    return s;
}

float number(const std::vector<std::string>& a, size_t i, float otherwise) {
    if (i >= a.size()) return otherwise;
    const char* s = a[i].c_str();
    bool minus = false;
    while (*s == '-') minus = true, ++s;  // the tables hold a few "--1.0"
    const float v = static_cast<float>(std::atof(s));
    return std::isfinite(v) ? (minus ? -v : v) : otherwise;
}

// A missing file is not added; a first one whose path says "1p" is the first person's, and third person has none.
void add(AnimState& s, const std::string& baf, float speed, bool once, const std::function<bool(const std::string&)>& has) {
    if (s.clips >= 2 || baf.empty() || !has(baf)) return;
    if (s.clips == 0 && baf.find("1p") != std::string::npos) s.clips = 1;
    s.clip[s.clips++] = {baf, speed, once};
}

}  // namespace

AnimStates anim_states(const ConCalls& calls, const std::function<bool(const std::string&)>& has) {
    AnimStates all;
    AnimStates::iterator cur = all.end();
    for (const auto& [method, args] : calls) {
        if (args.empty()) continue;
        if (method == "createstate") {
            cur = all.insert_or_assign(low(args[0]), AnimState{}).first;
        } else if (method == "setactivestate") {
            cur = all.find(low(args[0]));
        } else if (cur == all.end()) {
            continue;
        } else if (method == "addanimation") {
            // <loops>: c_AsmLooping / 1, or c_AsmPlayOnce / 0
            const std::string how = args.size() > 2 ? low(args[2]) : "1";
            add(cur->second, Vfs::key(args[0]), number(args, 1, 1), how == "0" || how == "c_asmplayonce", has);
        } else if (method == "addtransitionwhendone") {
            cur->second.done = low(args[0]);
        } else if (method == "addrandomtransition") {
            cur->second.random.push_back(low(args[0]));
        } else if (method == "setmorphfactor") {
            cur->second.morph = number(args, 0, 5);
        } else if (method == "setotherstate") {
            if (args.size() > 1 && low(args[0]) == "c_asmweaponstate") cur->second.weapon = low(args[1]);
        } else if ((method == "copystate" || method == "copystate2") && args.size() >= 2) {
            // copyState2 <new> <from>; copyState <new> <from> <3p weapon> <speed> <1p weapon> <speed>: the state as it
            // stands, for another weapon. The state worked on stays the same.
            const std::string to = low(args[0]), from = low(args[1]), name = swapped(cur->first, from, to);
            if (to == from || name == cur->first || all.count(name)) continue;
            const AnimState& s = cur->second;
            const bool own = method == "copystate" && args.size() >= 6;
            const std::string w3 = own ? low(args[2]) : to, w1 = own ? low(args[4]) : to;
            const float s3 = own ? number(args, 3, 1) : s.clips > 0 ? s.clip[0].speed : 0, s1 = own ? number(args, 5, 1) : s.clips > 1 ? s.clip[1].speed : 0;
            AnimState n;
            n.morph = s.morph, n.done = swapped(s.done, from, to), n.weapon = swapped(s.weapon, from, to);
            for (const std::string& r : s.random) n.random.push_back(swapped(r, from, to));
            for (int i = 0; i < s.clips; ++i) {
                const bool first = i == 1 || (s.clips == 1 && name.rfind("ub_", 0) != 0);
                add(n, swapped(s.clip[i].baf, from, first ? w1 : w3), first ? s1 : s3, s.clip[i].once, has);
            }
            if (n.clips || !s.clips) all.emplace(name, std::move(n));  // (a map keeps `cur`)
        }
    }
    for (const auto& [method, args] : calls) {
        const bool one = method == "set1panimationspeed";
        if ((!one && method != "set3panimationspeed") || args.size() < 2) continue;
        auto s = all.find(low(args[0]));
        if (s != all.end() && s->second.clips > (one ? 1 : 0)) s->second.clip[one ? 1 : 0].speed = number(args, 1, 1);
    }
    return all;
}

void AnimPlay::enter(const AnimStates& all, const std::string& next, bool first, float since) {
    auto s = all.find(next);
    if (s != all.end() && !s->second.random.empty()) s = all.find(s->second.random[static_cast<size_t>(std::rand()) % s->second.random.size()]);
    name = next;
    if (s == all.end() || s->second.of(first).baf.empty()) return;  // not in the game: the arms stay as they are
    if (state && s->second.morph < 1000) old = state, old_phase = phase, weight = 0;
    else old = nullptr, weight = 1;
    state = &s->second;
    const float sp = state->of(first).speed;
    phase = (sp < 0 ? 1.0f : 0.0f) + since * sp;
}

bool AnimPlay::step(float dt, bool first) {
    if (old) {
        weight += dt * state->morph;
        const AnimState::Clip& c = old->of(first);
        old_phase += dt * c.speed;
        if (weight >= 1) old = nullptr, weight = 1;
    }
    if (!state) return false;
    const AnimState::Clip& c = state->of(first);
    phase += dt * c.speed;
    if (!c.once) {
        phase -= std::floor(phase);
        return false;
    }
    const bool through = phase >= 1 ? c.speed > 0 : phase <= 0 && c.speed < 0;
    phase = std::clamp(phase, 0.0f, 1.0f);
    return through;
}

float anim_frame(const AnimState::Clip& c, float phase, unsigned frames) {
    if (frames < 2) return 0;
    if (c.once) return std::clamp(phase, 0.0f, 1.0f) * (static_cast<float>(frames) - 1.001f);
    return (phase - std::floor(phase)) * static_cast<float>(frames);
}

void SoldierAnim::update(const AnimStates& all, const Wish& w, float now) {
    const float dt = seen < 0 || now < seen ? 0.0f : std::min(now - seen, 1.0f);
    const bool fresh = seen < 0 || now - seen > 1;
    seen = now;
    if (w.dead_at >= 0) {
        if (lower.name != w.lower) lower.enter(all, w.lower, w.first, now - w.dead_at);
        else lower.step(dt, w.first);
        if (upper.name != w.pose) upper.enter(all, w.pose, w.first, now - w.dead_at);
        else upper.step(dt, w.first);
        acting = false, weapon = {};
        return;
    }
    if (w.lower != lower.name) lower.enter(all, w.lower, w.first, w.lower_at >= 0 ? now - w.lower_at : 0);
    else lower.step(dt, w.first);

    auto start = [&](const std::string& s, float since) {
        upper.enter(all, s, w.first, since);
        auto it = all.find(upper.name);
        if (it != all.end() && !it->second.weapon.empty()) {
            weapon = {};
            weapon.enter(all, it->second.weapon, w.first, since);
        }
    };
    if (w.gun != gun) {  // another weapon in the hand: it is raised
        const bool first_one = gun.empty() || fresh;
        gun = w.gun, acting = false, weapon = {};
        acted = std::max(acted, w.act_at);
        const std::string raise = (w.pose.rfind("ub_lie", 0) == 0 ? "ub_lieraiseweapon" : w.pose.rfind("ub_crouch", 0) == 0 ? "ub_crouchraiseweapon" : "ub_standraiseweapon") + w.gun;
        if (!first_one && !w.gun.empty() && all.count(raise)) start(raise, 0), acting = true;
    }
    if (w.act.empty()) acting = false;
    else if (w.loop) {
        if (upper.name != w.act) start(w.act, 0);
        acting = true, acted = w.act_at;
    } else if (w.act_at > acted) {
        acted = w.act_at;
        if (all.count(w.act) && now - w.act_at < 6) start(w.act, now - w.act_at), acting = true;
    }
    const bool through = upper.step(dt, w.first);
    if (acting && upper.state) {
        if (!upper.state->of(w.first).once) acting = w.loop;
        else if (through) {
            const std::string next = upper.state->done;
            if (!next.empty() && next != "_pose_" && all.count(next)) start(next, 0);
            else acting = false;
        }
    }
    if (!acting && upper.name != w.pose) {
        upper.enter(all, w.pose, w.first);
        // in step with the legs, as the original's instances share their place
        if (lower.state && upper.state && !upper.state->of(w.first).once && !lower.state->of(false).once
            && std::fabs(lower.state->of(false).speed) == std::fabs(upper.state->of(w.first).speed)) upper.phase = lower.phase;
    }
    if (weapon.state && weapon.step(dt, w.first)) {
        if (weapon.name != w.rest) weapon = {};
    } else if (weapon.state && weapon.name != w.rest && !weapon.state->of(w.first).once && !acting) weapon = {};
    if (!weapon.state && !w.rest.empty() && all.count(w.rest)) weapon.enter(all, w.rest, w.first);
    else if (w.rest.empty() && weapon.state && weapon.name.rfind("weaponoutofammo", 0) == 0) weapon = {};
}

}  // namespace obf
