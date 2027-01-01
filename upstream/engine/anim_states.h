// The soldiers' animation states (animations/AnimationStates*.con) and how they are played: which animation, how fast,
// what follows it. Rules read from the original (dice::anim::AnimationStateMachine). Spec: docs/formats/anim.md
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace obf {

struct AnimState {
    struct Clip {
        std::string baf;  // "": none (a state with only a first-person animation)
        float speed = 1;  // passes per second: 0.25 = once through in 4 s; below 0 backwards
        bool once = false;
    };
    Clip clip[2];         // third person, first person
    int clips = 0;        // 1: the same for both
    std::string done;     // the state that follows at the end; "_pose_": back to what the body is doing
    std::string weapon;   // the state of the weapon in the hand (its bolt, its magazine)
    std::vector<std::string> random;  // no animation of its own: one of these (the knife's five swings)
    float morph = 5;      // how fast it fades in from the state before, per second; above 1000 at once
    const Clip& of(bool first) const { return clip[first && clips > 1 ? 1 : 0]; }
};
using AnimStates = std::map<std::string, AnimState>;  // by name, lower case

using ConCalls = std::vector<std::pair<std::string, std::vector<std::string>>>;
AnimStates anim_states(const ConCalls& calls, const std::function<bool(const std::string&)>& has);

// One state being played.
struct AnimPlay {
    const AnimState* state = nullptr;
    std::string name;
    float phase = 0;  // 0..1 through the animation
    const AnimState* old = nullptr;  // fading out
    float old_phase = 0, weight = 1;
    void enter(const AnimStates& all, const std::string& next, bool first, float since = 0);
    bool step(float dt, bool first);  // true: a play-once animation is through
};
float anim_frame(const AnimState::Clip& c, float phase, unsigned frames);

// What a soldier's body, arms and weapon are playing.
struct SoldierAnim {
    AnimPlay lower, upper, weapon;
    std::string gun;
    float acted = -1e9f, seen = -1;
    bool acting = false;
    // pose: what the arms do by the way he moves; act: what he did at act_at (a shot, a reload, a hit), "" for none;
    // loop: he keeps doing it (automatic fire); rest: the weapon's state when nothing moves it (empty: slide back).
    struct Wish {
        const std::string &lower, &pose, &act, &gun, &rest;
        float lower_at, act_at, dead_at;  // < 0: no
        bool loop, first;
    };
    void update(const AnimStates& all, const Wish& w, float now);
};

}  // namespace obf
