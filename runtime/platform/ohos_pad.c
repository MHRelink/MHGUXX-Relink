// The SDL virtual Xbox gamepad the runtime reads (host_input.c treats it as a real pad, so the prompts, trigger
// handling and touch-control hiding all follow without a second code path). ohos_gamepad.c decodes the Game
// Controller Kit's events and calls core_gamepad(action, idx, val):
//   0 attach (lazily, on the first event), 1 button, 2 axis (-32768..32767).
// Real Xbox One S VID/PID, so SDL's controller table names the buttons as a player's Xbox pad (PromptIcons).
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>

static SDL_Joystick *g_vpad;

int core_gamepad(int action, int idx, int val) {
    if (action == 0) {
        if (g_vpad) return 0;
        SDL_VirtualJoystickDesc d;
        SDL_zero(d);
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Xbox One S Controller (HarmonyOS)";
        d.vendor_id = 0x045E;
        d.product_id = 0x02FD;
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        g_vpad = id ? SDL_OpenJoystick(id) : NULL;
        fprintf(stderr, "[gamepad] attach id=%u %s\n", (unsigned)id, g_vpad ? "ok" : SDL_GetError());
        return g_vpad ? 0 : -1;
    }
    if (!g_vpad) return -2;
    if (action == 1) {
        if (idx < 0 || idx >= SDL_GAMEPAD_BUTTON_COUNT) return -3;
        SDL_SetJoystickVirtualButton(g_vpad, (SDL_GamepadButton)idx, val ? true : false);
        return 0;
    }
    if (action == 2) {
        if (idx < 0 || idx >= SDL_GAMEPAD_AXIS_COUNT) return -3;
        Sint16 v = (Sint16)(val < -32768 ? -32768 : val > 32767 ? 32767 : val);
        // SDL maps a gamepad's trigger axes from the joystick's FULL range (-32768..32767) to 0..32767, so a
        // released trigger written as 0 reads back as ~16383: past the port's 8000 press threshold, and the game
        // then thinks ZL/ZR are held forever (the first press works, every later one is swallowed - no new edge).
        // Triggers are therefore written in full-range terms: rest -32768, fully pressed +32767.
        if (idx == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || idx == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            v = (Sint16)(v > 32767 ? 32767 : (v * 2 - 32768 < -32768 ? -32768 : v * 2 - 32768));
        SDL_SetJoystickVirtualAxis(g_vpad, (SDL_GamepadAxis)idx, v);
        return 0;
    }
    return 0;
}
