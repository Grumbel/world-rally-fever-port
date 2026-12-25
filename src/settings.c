/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "settings.h"
#include "stereo.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const Settings settings_default = {
    .depth = 100, .wide = 1, .music = LOUDEST, .effects = LOUDEST, .slot = 1};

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
    {"slot", offsetof(Settings, slot), 1, SLOTS},
};
enum { ENTRIES = sizeof entries / sizeof *entries };

void settings_load(Settings *s, const char *path)
{
    FILE *file = fopen(path, "r");
    char line[128], name[32];
    int value;
    while (file && fgets(line, sizeof line, file))
        if (sscanf(line, "%31s %d", name, &value) == 2)
            for (int i = 0; i < ENTRIES; i++)
                if (!strcmp(name, entries[i].name) && value >= entries[i].first &&
                    value <= entries[i].last)
                    *(int *)((char *)s + entries[i].at) = value;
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
    return !fclose(file);
}
