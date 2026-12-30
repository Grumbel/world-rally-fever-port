/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "replay.h"

static bool parse(Replay *r, const char *line)
{
    char command[16], name[64], extra;
    unsigned at;
    int value;
    SDL_Event *e = &r->event;
    if (sscanf(line, "%u %15s %63s", &at, command, name) != 3 || at < r->at)
        return false;
    r->at = at;
    SDL_zerop(e);
    if (!strcmp(command, "axis")) {
        SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(name);
        if (axis == SDL_GAMEPAD_AXIS_INVALID ||
            sscanf(line, "%*u %*s %*s %d %c", &value, &extra) != 1 || value < -32768 ||
            value > 32767)
            return false;
        e->type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        e->gaxis.axis = axis;
        e->gaxis.value = value;
        return true;
    }
    bool down = !strcmp(command, "down");
    if (!down && strcmp(command, "up"))
        return false;
    if (!strncmp(name, "pad-", 4)) {
        SDL_GamepadButton button = SDL_GetGamepadButtonFromString(name + 4);
        if (button == SDL_GAMEPAD_BUTTON_INVALID)
            return false;
        e->type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        e->gbutton.button = button;
        e->gbutton.down = down;
        return true;
    }
    for (char *p = name; (p = strchr(p, '_'));)
        *p = ' ';
    e->type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e->key.scancode = SDL_GetScancodeFromName(name);
    e->key.down = down;
    return e->key.scancode != SDL_SCANCODE_UNKNOWN;
}

/* Read one event ahead. */
static bool next(Replay *r)
{
    char line[256];
    while (fgets(line, sizeof line, r->file)) {
        r->line++;
        if (*line == '#' || *line == '\n')
            continue;
        if (sscanf(line, "after-open %63s", r->wait) == 1) {
            r->at = 0;
            continue;
        }
        if (parse(r, line))
            return true;
        fprintf(stderr, "Invalid replay at line %u\n", r->line);
        break;
    }
    fclose(r->file);
    r->file = NULL;
    return false;
}

bool replay_open(Replay *r, const char *path)
{
    *r = (Replay){.file = fopen(path, "r")};
    if (!r->file) {
        perror(path);
        return false;
    }
    return next(r);
}

bool replay_poll(Replay *r, uint64_t now, SDL_Event *event)
{
    if (!r->file || *r->wait || now < r->epoch + r->at)
        return false;
    *event = r->event;
    next(r);
    return true;
}

void replay_opened(Replay *r, const char *path, uint64_t now)
{
    if (*r->wait && strstr(path, r->wait)) {
        *r->wait = 0;
        r->epoch = now;
    }
}
