/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "choice.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct Guest;

/* What the setup of the game offers under Graphics, in the order of
   SETUP.CFG. The host can change it during a race. */
typedef enum {
    GRAPHICS_ROTATION,
    GRAPHICS_PAN,
    GRAPHICS_DEPTH,
    GRAPHICS_OBJECTS,
    GRAPHICS_ROAD,
    GRAPHICS_DUST,
    GRAPHICS
} Graphics;

extern const ChoiceInfo graphics_info[GRAPHICS];

/* Between the settings and the contents of SETUP.CFG. The second returns
   false if nothing changes. */
void graphics_read(int values[GRAPHICS], const uint8_t *config, size_t size);
bool graphics_write(const int values[GRAPHICS], uint8_t *config, size_t size);

/* Thread-safe */
void graphics_set(struct Guest *g, const int values[GRAPHICS]);

/* Before each frame of a race */
void graphics_frame(struct Guest *g);
/* If the road has one color for each tile */
bool graphics_plain_road(const struct Guest *g);

/* Code of a race where the choices act */
enum {
    GRAPHICS_START = 0x10328c2, // SETUP.CFG has been read.
    GRAPHICS_ADD_DUST = 0x1062403,
    GRAPHICS_PLAIN_ROAD = 0x1063785, // Two ways to draw a row of a tile
    GRAPHICS_MAPPED_ROAD = 0x10637ab,
};
static inline bool graphics_acts(uint32_t at)
{
    return at == GRAPHICS_START || at == GRAPHICS_ADD_DUST || at == GRAPHICS_PLAIN_ROAD ||
           at == GRAPHICS_MAPPED_ROAD;
}
/* Called before a block there. Returns true if execution continues at resume
   instead. */
bool graphics_block(struct Guest *g, uint32_t at);
