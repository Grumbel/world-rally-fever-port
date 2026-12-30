/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "guest.h"

/* Controls of SETUP.CFG, in the order of that file */
typedef enum { ACCELERATE, BRAKE, LEFT, RIGHT, WEAPON, JUMP, CONTROLS } Control;

/* Turns SDL events into scan codes. Several sources can hold one key. */
typedef struct {
    Guest *guest;
    uint8_t bound[CONTROLS]; // Scan codes
    uint8_t held[128];
    int8_t axis[SDL_GAMEPAD_AXIS_COUNT];
    uint8_t button[SDL_GAMEPAD_BUTTON_COUNT]; // Scan code that a press sent
} Input;

/* Read the key bindings that the player chose in the setup. */
void input_bind(Input *in, const uint8_t *config, size_t size);
void input_event(Input *in, const SDL_Event *event);
void input_release(Input *in);
