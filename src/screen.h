/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <SDL3/SDL.h>

enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200, SCREEN_PIXELS = SCREEN_WIDTH * SCREEN_HEIGHT };

/* A page of mode 13h with its palette of 6 bits per channel */
typedef struct {
    uint8_t pixels[SCREEN_PIXELS];
    uint8_t palette[768];
} Page;

/* Hands complete pages from the guest to the window. */
typedef struct {
    SDL_Mutex *lock;
    Page page;
    unsigned serial;
} Screen;

bool page_save(const Page *page, const char *path);
