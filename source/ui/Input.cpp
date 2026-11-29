#include "ui/Input.hpp"

#include <switch.h>

namespace {

PadState g_pad;

constexpr uint64_t REPEAT_DELAY_MS = 380;
constexpr uint64_t REPEAT_EVERY_MS = 75;

bool repeats(Button b) {
    return b == Button::Up || b == Button::Down || b == Button::Left || b == Button::Right || b == Button::L ||
           b == Button::R;
}

}  // namespace

void Input::init() {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
}

void Input::update(uint64_t nowMs) {
    padUpdate(&g_pad);
    u64 buttons = padGetButtons(&g_pad);
    u64 down = padGetButtonsDown(&g_pad);

    const u64 masks[static_cast<int>(Button::Count)] = {
        HidNpadButton_A,
        HidNpadButton_B,
        HidNpadButton_X,
        HidNpadButton_Y,
        HidNpadButton_L,
        HidNpadButton_R,
        HidNpadButton_ZL,
        HidNpadButton_ZR,
        HidNpadButton_Plus,
        HidNpadButton_Minus,
        HidNpadButton_Up | HidNpadButton_StickLUp,
        HidNpadButton_Down | HidNpadButton_StickLDown,
        HidNpadButton_Left | HidNpadButton_StickLLeft,
        HidNpadButton_Right | HidNpadButton_StickLRight,
    };

    for (int i = 0; i < static_cast<int>(Button::Count); ++i) {
        bool isHeld = (buttons & masks[i]) != 0;
        bool justDown = (down & masks[i]) != 0 && !held_[i];
        pressed_[i] = false;
        if (justDown || (isHeld && !held_[i])) {
            pressed_[i] = true;
            heldSince_[i] = nowMs;
            lastRepeat_[i] = nowMs;
        } else if (isHeld && repeats(static_cast<Button>(i)) && nowMs - heldSince_[i] >= REPEAT_DELAY_MS &&
                   nowMs - lastRepeat_[i] >= REPEAT_EVERY_MS) {
            pressed_[i] = true;
            lastRepeat_[i] = nowMs;
        }
        held_[i] = isHeld;
    }

    raw_ = buttons;
    HidAnalogStickState left = padGetStickPos(&g_pad, 0);
    HidAnalogStickState right = padGetStickPos(&g_pad, 1);
    sticks_[0] = static_cast<float>(left.x) / JOYSTICK_MAX;
    sticks_[1] = -static_cast<float>(left.y) / JOYSTICK_MAX;
    sticks_[2] = static_cast<float>(right.x) / JOYSTICK_MAX;
    sticks_[3] = -static_cast<float>(right.y) / JOYSTICK_MAX;
    float y = -static_cast<float>(right.y) / JOYSTICK_MAX;
    rightY_ = (y > 0.2f || y < -0.2f) ? y : 0.f;
}
