// The real controller reader (gamepad_sdl.h) against an SDL virtual gamepad: plugging in is noticed and named, sticks,
// triggers and buttons arrive in PadState, and unplugging is noticed. Needs no hardware or window.
#include <cmath>
#include <cstdio>
#include <string>

#include "streetkit/app/gamepad_sdl.h"

static int failures = 0;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            ++failures;                                                         \
        }                                                                       \
    } while (0)

int main() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    streetkit::app::SdlPad pad;
    std::string note;
    pad.read(note);
    CHECK(note.empty());  // nothing plugged in

    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test Virtual Pad";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    SDL_Joystick* stick = SDL_OpenJoystick(id);
    CHECK(stick != nullptr);
    SDL_UpdateGamepads();

    streetkit::app::PadState s = pad.read(note);
    CHECK(note == "Controller connected: Test Virtual Pad");
    SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 32767);
    SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTY, -32768);
    SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
    SDL_UpdateGamepads();
    note.clear();
    s = pad.read(note);
    CHECK(note.empty());
    CHECK(std::fabs(s.leftX - 1) < 1e-3f && std::fabs(s.rightY + 1) < 1e-3f && s.leftY == 0);
    CHECK(s.rightTrigger > 0.99f && s.leftTrigger == 0);
    CHECK((s.buttons & streetkit::app::kPadA) && (s.buttons & streetkit::app::kPadDown) && !(s.buttons & streetkit::app::kPadB));

    SDL_CloseJoystick(stick);
    SDL_DetachVirtualJoystick(id);
    SDL_UpdateGamepads();
    s = pad.read(note);
    CHECK(note == "Controller disconnected");
    CHECK(s.buttons == 0 && s.leftX == 0);
    std::printf(failures ? "FAILED\n" : "ok\n");
    return failures ? 1 : 0;
}
