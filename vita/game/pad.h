// The Vita's buttons, sticks and front touch screen, and taps told from holds.
#pragma once
#include <psp2/ctrl.h>
#include <psp2/touch.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

struct Pad {
    unsigned buttons = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0;  // right and down +
    bool touch = false;
    float tx = 0, ty = 0;  // 960 x 544
};

inline Pad read_pad() {
    SceCtrlData d{};
    sceCtrlPeekBufferPositive(0, &d, 1);
    // A round dead zone of 14 %, all the way out from 93 %, then a curve: fine near the middle, the direction kept.
    auto stick = [](uint8_t h, uint8_t v, float& x, float& y) {
        x = (static_cast<float>(h) - 127.5f) / 127.5f, y = (static_cast<float>(v) - 127.5f) / 127.5f;
        const float r = std::hypot(x, y), a = std::clamp((r - 0.14f) / 0.79f, 0.0f, 1.0f), k = r > 0 ? a * (0.35f + 0.65f * a) / r : 0.0f;
        x *= k, y *= k;
    };
    Pad p;
    p.buttons = d.buttons, stick(d.lx, d.ly, p.lx, p.ly), stick(d.rx, d.ry, p.rx, p.ry);
    SceTouchData t{};
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) > 0 && t.reportNum > 0)
        p.touch = true, p.tx = static_cast<float>(t.report[0].x) / 2, p.ty = static_cast<float>(t.report[0].y) / 2;  // 1920 x 1088
    return p;
}

// Driving: within 25 degrees of straight up or down the wheel stays straight, and the gas stays full until 60 degrees; the
// wheel comes in gently (a curve), full at 70 degrees. Near sideways (within 12 degrees) there is no gas: turning on the spot.
inline void drive_stick(float& x, float& y) {
    const float r = std::hypot(x, y);
    if (r < 1e-3f) return;
    const float push = std::min(1.0f, r * 1.15f), from_up = std::atan2(std::fabs(x), std::fabs(y)) * 57.29578f;  // 0 straight, 90 sideways
    const float turn = std::clamp((from_up - 25) / 45, 0.0f, 1.0f), gas = std::clamp((78 - from_up) / 18, 0.0f, 1.0f);
    x = std::copysign(std::pow(turn, 1.4f) * push, x), y = std::copysign(gas * push, y);
}

// One finger on the glass: a tap, a hold, or a drag (moved more than 14 pixels), and where it began.
struct Finger {
    bool down = false, began = false, tapped = false, held = false, dragging = false;
    float x0 = 0, y0 = 0, x = 0, y = 0, dx = 0, dy = 0, time = 0;
    void step(const Pad& p, float dt) {
        began = tapped = held = false, dx = dy = 0;
        if (p.touch && !down) down = began = true, dragging = false, time = 0, x0 = x = p.tx, y0 = y = p.ty;
        else if (p.touch) {
            const float was = time;
            time += dt;
            if (!dragging && std::hypot(p.tx - x0, p.ty - y0) > 14) dragging = true, x = p.tx, y = p.ty;
            if (dragging) dx = p.tx - x, dy = p.ty - y;
            x = p.tx, y = p.ty;
            held = !dragging && was < 0.4f && time >= 0.4f;
        } else if (down) down = false, tapped = !dragging && time < 0.4f;
    }
};

// A button with two commands: tapped (let go within 0.3 s) or held (from then on).
struct TapHold {
    float at = -1;
    bool tapped = false, held = false, began = false;  // this frame: tapped; held: still down; began: the hold started
    void step(bool down, float dt) {
        tapped = began = false;
        if (down) {
            at = at < 0 ? 0 : at + dt;
            if (at > 0.3f && !held) held = began = true;
        } else {
            tapped = at >= 0 && !held;
            at = -1, held = false;
        }
    }
};
