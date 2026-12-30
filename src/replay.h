/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <SDL3/SDL.h>
#include <stdio.h>

/* Input read from a file, for tests. Times are those of the guest. */
typedef struct {
    FILE *file;
    unsigned line;
    uint64_t at, epoch; // Milliseconds
    char wait[64];      // Part of the path of a file to wait for
    SDL_Event event;
} Replay;

bool replay_open(Replay *replay, const char *path);
/* Returns false without an event that is due. */
bool replay_poll(Replay *replay, uint64_t now_ms, SDL_Event *event);
/* A program opened this file. */
void replay_opened(Replay *replay, const char *path, uint64_t now_ms);
