#pragma once

#include <cstdint>

// Buttons as the screens think of them. Directions merge the D-pad and the left stick.
enum class Button { A, B, X, Y, L, R, ZL, ZR, Plus, Minus, Up, Down, Left, Right, Count };

// Controller state for one frame, with key repeat on directions and shoulder buttons so
// holding a direction scrolls through long lists.
class Input {
public:
    void init();
    void update(uint64_t nowMs);

    // Pressed this frame, or repeating while held (directions, L/R).
    bool pressed(Button b) const { return pressed_[static_cast<int>(b)]; }
    bool held(Button b) const { return held_[static_cast<int>(b)]; }
    // Right stick, -1..1 (up is negative), for scrolling text.
    float rightY() const { return rightY_; }

    // Raw state for streaming: libnx HidNpadButton bits and both sticks (-1..1, x right,
    // y down, as the W3C gamepad standard has it).
    uint64_t raw() const { return raw_; }
    float stick(int axis) const { return sticks_[axis]; }  // 0 LX, 1 LY, 2 RX, 3 RY

private:
    bool pressed_[static_cast<int>(Button::Count)] = {};
    bool held_[static_cast<int>(Button::Count)] = {};
    uint64_t heldSince_[static_cast<int>(Button::Count)] = {};
    uint64_t lastRepeat_[static_cast<int>(Button::Count)] = {};
    float rightY_ = 0;
    uint64_t raw_ = 0;
    float sticks_[4] = {0, 0, 0, 0};
};
