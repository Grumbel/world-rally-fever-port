/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cheats.h"
#include "graphics.h"
#include <stdbool.h>

/* Choices of the player */
typedef struct {
    int view;  // See stereo.h
    int depth; // Percent
    int wide, fullscreen;
    int music, effects; // Volume from 0 to 10
    int cheats[CHEATS]; // See cheats.h
    int graphics[GRAPHICS]; // The game keeps these, in SETUP.CFG.
} Settings;

enum { MAX_DEPTH = 1000, LOUDEST = 10 };

extern const Settings settings_default;
/* Unknown lines and values out of range are left out. */
/* Returns false if there is no such setting or the value is out of range. */
bool settings_set(Settings *settings, const char *name, int value);
void settings_load(Settings *settings, const char *path);
bool settings_save(const Settings *settings, const char *path);
