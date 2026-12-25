/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include <stdbool.h>

/* Choices of the player that the host keeps, not the game */
typedef struct {
    int view;  // See stereo.h
    int depth; // Percent
    int wide, fullscreen;
    int music, effects; // Volume from 0 to 10
    int slot;           // For saved states, from 1
} Settings;

enum { SLOTS = 8, MAX_DEPTH = 1000, LOUDEST = 10 };

extern const Settings settings_default;
/* Unknown lines and values out of range are left out. */
void settings_load(Settings *settings, const char *path);
bool settings_save(const Settings *settings, const char *path);
