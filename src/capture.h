/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "scene.h"

typedef struct Guest Guest;
typedef struct Capture Capture;

/* Watches how the race programs draw and takes each frame apart. The guest
   sees the same memory as without it. */
Capture *capture_create(void);
void capture_destroy(Capture *c);
/* A program has been loaded. */
void capture_program(Capture *c, Guest *g);
/* The guest is about to run the block of code at pc. */
void capture_block(Capture *c, Guest *g, uint32_t pc);
/* A part of the picture is not in the memory of the guest right now. */
bool capture_busy(const Capture *c);
/* The screen is about to be shown. */
void capture_screen(Capture *c, const uint8_t *video);

/* Scenes cost time, so there are none until someone wants them. */
void capture_enable(Capture *c, bool wanted);
/* Thread-safe. Copies the scene if there is a new one. Returns false if
   the screen shows something else than a race. */
bool capture_take(Capture *c, Scene *scene, bool *fresh);
