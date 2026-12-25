/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "input.h"
#include "keyboard.h"

enum {
    KEY_ESCAPE = 0x01,
    KEY_BACKSPACE = 0x0e,
    KEY_ENTER = 0x1c,
    CONFIG_KEYS = 13,
    PRESS = 14000,
    RELEASE = 10000
};

void input_bind(Input *in, const uint8_t *config, size_t size)
{
    static const uint8_t standard[CONTROLS] = {0x48, 0x50, 0x4b, 0x4d, 0x1c, 0x36};
    for (int i = 0; i < CONTROLS; i++)
        in->bound[i] = size > CONFIG_KEYS + CONTROLS ? config[CONFIG_KEYS + i] & 127 : standard[i];
}

static void hold(Input *in, uint8_t scan, bool down)
{
    uint8_t *n = &in->held[scan & 127];
    if (!scan || (!down && !*n))
        return;
    *n += down ? 1 : -1;
    if (*n == (down ? 1 : 0))
        guest_key(in->guest, scan | (down ? 0 : 128));
}

void input_release(Input *in)
{
    for (int i = 1; i < 128; i++)
        if (in->held[i])
            guest_key(in->guest, i | 128);
    SDL_zeroa(in->held);
    SDL_zeroa(in->axis);
    SDL_zeroa(in->button);
}

/* The programs know digital controls only. */
static void axis(Input *in, int which, int value)
{
    uint8_t low = 0, high = 0;
    switch (which) {
    case SDL_GAMEPAD_AXIS_LEFTX:
        low = in->bound[LEFT];
        high = in->bound[RIGHT];
        break;
    case SDL_GAMEPAD_AXIS_LEFTY: // For the menus. A race also has the triggers.
        low = in->bound[ACCELERATE];
        high = in->bound[BRAKE];
        break;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        high = in->bound[ACCELERATE];
        break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        high = in->bound[BRAKE];
        break;
    default:
        return;
    }
    int old = in->axis[which], limit = old ? RELEASE : PRESS;
    int next = value > limit ? 1 : value < -limit ? -1 : 0;
    if (next == old)
        return;
    if (old)
        hold(in, old > 0 ? high : low, false);
    if (next)
        hold(in, next > 0 ? high : low, true);
    in->axis[which] = next;
}

static uint8_t button_key(const Input *in, int button)
{
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return in->bound[ACCELERATE];
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return in->bound[BRAKE];
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return in->bound[LEFT];
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return in->bound[RIGHT];
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return in->bound[WEAPON];
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return in->bound[JUMP];
    case SDL_GAMEPAD_BUTTON_WEST:
        return in->bound[ACCELERATE];
    case SDL_GAMEPAD_BUTTON_START:
        // The pause menu of a race, and the choice in all other menus
        return SDL_GetAtomicInt(&in->guest->racing) ? KEY_ESCAPE : KEY_ENTER;
    case SDL_GAMEPAD_BUTTON_NORTH: // Correct the name
        return KEY_BACKSPACE;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return in->bound[BRAKE];
    case SDL_GAMEPAD_BUTTON_BACK:
        return KEY_ESCAPE;
    default:
        return 0;
    }
}

void input_event(Input *in, const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (!e->key.repeat && e->key.scancode < SDL_arraysize(scan_table))
            hold(in, scan_table[e->key.scancode], e->key.down);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.axis < SDL_arraysize(in->axis))
            axis(in, e->gaxis.axis, e->gaxis.value);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e->gbutton.button < SDL_arraysize(in->button) && !in->button[e->gbutton.button]) {
            uint8_t scan = button_key(in, e->gbutton.button);
            in->button[e->gbutton.button] = scan;
            hold(in, scan, true);
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (e->gbutton.button < SDL_arraysize(in->button)) {
            hold(in, in->button[e->gbutton.button], false);
            in->button[e->gbutton.button] = 0;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        input_release(in);
        break;
    }
}
