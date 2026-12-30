/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "settings.h"
#include "stereo.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const Settings settings_default = {
    .view = VIEW_NATIVE,
    .depth = 100,
    .wide = 1,
    .music = LOUDEST,
    .effects = LOUDEST,
    .cheats = {[CHEAT_SPEED] = 100, [CHEAT_RIVALS] = 100},
    .graphics = {3, 3, 4, 1, 1, 1},
};

static const struct {
    const char *name;
    size_t at;
    int first, last;
} entries[] = {
    {"view", offsetof(Settings, view), 0, VIEWS - 1},
    {"depth", offsetof(Settings, depth), 0, MAX_DEPTH},
    {"wide", offsetof(Settings, wide), 0, 1},
    {"fullscreen", offsetof(Settings, fullscreen), 0, 1},
    {"music", offsetof(Settings, music), 0, LOUDEST},
    {"effects", offsetof(Settings, effects), 0, LOUDEST},
};
enum { ENTRIES = sizeof entries / sizeof *entries };

static bool set_choice(const ChoiceInfo *info, int count, int *values, const char *name, int value)
{
    for (int i = 0; i < count; i++)
        if (!strcmp(name, info[i].name) && value >= info[i].first && value <= info[i].last) {
            values[i] = value;
            return true;
        }
    return false;
}

bool settings_set(Settings *s, const char *name, int value)
{
    for (int i = 0; i < ENTRIES; i++)
        if (!strcmp(name, entries[i].name)) {
            if (value < entries[i].first || value > entries[i].last)
                return false;
            *(int *)((char *)s + entries[i].at) = value;
            return true;
        }
    return set_choice(cheat_info, CHEATS, s->cheats, name, value) ||
           set_choice(graphics_info, GRAPHICS, s->graphics, name, value);
}

void settings_load(Settings *s, const char *path)
{
    FILE *file = fopen(path, "r");
    char line[128], name[32];
    int value;
    while (file && fgets(line, sizeof line, file))
        if (sscanf(line, "%31s %d", name, &value) == 2)
            settings_set(s, name, value);
    if (file)
        fclose(file);
}

bool settings_save(const Settings *s, const char *path)
{
    FILE *file = fopen(path, "w");
    if (!file)
        return false;
    for (int i = 0; i < ENTRIES; i++)
        fprintf(file, "%s %d\n", entries[i].name, *(const int *)((const char *)s + entries[i].at));
    for (int i = 0; i < CHEATS; i++)
        fprintf(file, "%s %d\n", cheat_info[i].name, s->cheats[i]);
    return !fclose(file);
}
