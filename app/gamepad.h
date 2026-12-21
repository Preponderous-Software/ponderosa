// Which key a controller button stands for on each of Ponderosa's screens. Pure: tested without a GPU or a controller.
// The stick shaping and button names are streetkit's (app/gamepad.h), the reading of the real controller streetkit's
// (app/gamepad_sdl.h). A button never has logic of its own: it presses the key that already does the job, so every rule
// stays in one place.
#pragma once

#include "ponderosa.h"
#include "streetkit/app/gamepad.h"

namespace ponderosa {

enum class PadScreen { Play, PlayHelp, Start, StartSearch, Places, BigMap };

// USB HID usage ids, as script.h's key names (SDL3 scancodes).
constexpr int kKeyF = 9, kKeyG = 10, kKeyH = 11, kKeyM = 16, kKeyEnter = 40, kKeyEscape = 41, kKeyMinus = 45, kKeyEquals = 46,
              kKeySlash = 56, kKeyPageUp = 75, kKeyPageDown = 78, kKeyRight = 79, kKeyLeft = 80, kKeyDown = 81, kKeyUp = 82, kKeyShift = 225;

// The key a button press stands for on this screen. False when it does nothing there. A and the triggers' running are not
// here: jumping and running are held, and read from the PadFrame.
inline bool padKeyFor(PadScreen screen, PadButton button, PadKey& key) {
    auto arrow = [&](int code) { key = {code, false}; return true; };
    const bool dpad = button == kPadUp || button == kPadDown || button == kPadLeft || button == kPadRight;
    const int arrowKey = button == kPadUp ? kKeyUp : button == kPadDown ? kKeyDown : button == kPadLeft ? kKeyLeft : kKeyRight;
    switch (screen) {
    case PadScreen::Start:
    case PadScreen::StartSearch:
        if (button == kPadUp || button == kPadDown) return arrow(arrowKey);
        if (button == kPadA) return arrow(kKeyEnter);
        if (button == kPadB && screen == PadScreen::StartSearch) return arrow(kKeyEscape);  // closes the search; Esc alone on the list would quit
        if (button == kPadX && screen == PadScreen::Start) return arrow(kKeySlash);       // the street search
        return false;
    case PadScreen::Places:
        if (button == kPadUp || button == kPadDown) return arrow(arrowKey);
        if (button == kPadA) return arrow(kKeyEnter);
        if (button == kPadB || button == kPadX) return arrow(kKeyEscape);
        return false;
    case PadScreen::BigMap:
        if (dpad) return arrow(arrowKey);
        if (button == kPadLeftShoulder) return arrow(kKeyMinus);
        if (button == kPadRightShoulder) return arrow(kKeyEquals);
        if (button == kPadB || button == kPadBack) return arrow(kKeyEscape);
        return false;
    case PadScreen::PlayHelp:
        if (button == kPadB) return arrow(kKeyEscape);  // closes the help panel
        [[fallthrough]];
    case PadScreen::Play:
        if (button == kPadUp) return arrow(kKeyPageUp);      // faster
        if (button == kPadDown) return arrow(kKeyPageDown);  // slower
        if (button == kPadStart) return arrow(kKeyH);
        if (button == kPadBack) {
            key = {kKeyM, true};
            return true;
        }
        if (button == kPadY) return arrow(kKeyF);
        if (button == kPadX) return arrow(kKeyG);
        return false;
    }
    return false;
}

}  // namespace ponderosa
