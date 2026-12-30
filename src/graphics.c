/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "graphics.h"
#include "bytes.h"
#include "guest.h"

static const char *const switches[] = {"off", "on"};
static const char *const rotations[] = {"none", "normal", "huge", "insane"};
static const char *const pans[] = {"", "tiny", "medium", "huge"};
static const char *const depths[] = {"", "tiny", "small", "medium", "huge"};

const ChoiceInfo graphics_info[GRAPHICS] = {
    [GRAPHICS_ROTATION] = {"graphics-rotation", "Rotation", 0, 3, 1, 3, rotations},
    [GRAPHICS_PAN] = {"graphics-pan", "Camera pan", 1, 3, 1, 3, pans},
    [GRAPHICS_DEPTH] = {"graphics-depth", "Road depth", 1, 4, 1, 4, depths},
    [GRAPHICS_OBJECTS] = {"graphics-objects", "3D objects", 0, 1, 1, 1, switches},
    [GRAPHICS_ROAD] = {"graphics-road", "Road mapping", 0, 1, 1, 1, switches},
    [GRAPHICS_DUST] = {"graphics-dust", "Dust", 0, 1, 1, 1, switches},
};

enum { CONFIG = 0x3b }; // In SETUP.CFG, one byte for each

/* Variables of ROAD.EXE as linked, see docs/emulation.md */
enum {
    ROTATION = 0x581ce, // Byte. Zero is another way to draw.
    PAN = 0x581cf,      // Byte
    FAR = 0x581d4,      // How far the road goes
    STEEPEST = 0x58263, // Limit of the rotation
    SCALE = 0x591dc,    // Of the rotated picture, in 1/256
    OBJECTS = 0x38bf8,  // Byte
    ROAD = 0x631b5,
    DUST = 0x34004,
};

void graphics_read(int values[GRAPHICS], const uint8_t *config, size_t size)
{
    if (!config || size < CONFIG + GRAPHICS)
        return;
    for (int i = 0; i < GRAPHICS; i++)
        values[i] = SDL_clamp(config[CONFIG + i], graphics_info[i].first, graphics_info[i].last);
}

bool graphics_write(const int values[GRAPHICS], uint8_t *config, size_t size)
{
    bool changed = false;
    if (!config || size < CONFIG + GRAPHICS)
        return false;
    for (int i = 0; i < GRAPHICS; i++) {
        changed |= config[CONFIG + i] != values[i];
        config[CONFIG + i] = values[i];
    }
    return changed;
}

void graphics_set(Guest *g, const int values[GRAPHICS])
{
    for (int i = 0; i < GRAPHICS; i++)
        SDL_SetAtomicInt(&g->graphics[i], values[i]);
}

void graphics_frame(Guest *g)
{
    enum { ZOOM = 250, STEP = 3, LENGTH = 640, NEAR = 64, LONGEST = 2624 };
    uint8_t *program = g->mem + IMAGE_DELTA;
    int v[GRAPHICS];
    for (int i = 0; i < GRAPHICS; i++)
        v[i] = SDL_GetAtomicInt(&g->graphics[i]);
    // An old state may come from a race that started without rotation.
    if (program[ROTATION]) {
        program[ROTATION] = SDL_max(v[GRAPHICS_ROTATION], 1);
        put32(program + STEEPEST, STEP * v[GRAPHICS_ROTATION]);
        // The zoom hides the corners, which a level picture does not need.
        put32(program + SCALE, v[GRAPHICS_ROTATION] ? ZOOM : 256);
    }
    program[PAN] = v[GRAPHICS_PAN];
    put32(program + FAR, SDL_min(LENGTH * v[GRAPHICS_DEPTH] + NEAR, LONGEST));
    program[OBJECTS] = v[GRAPHICS_OBJECTS];
    put32(program + ROAD, v[GRAPHICS_ROAD]);
}

bool graphics_plain_road(const Guest *g)
{
    return g->cars && !get32(g->mem + IMAGE_DELTA + ROAD);
}

/* Make the race load and prepare what every choice needs. */
static void start(Guest *g)
{
    uint8_t *program = g->mem + IMAGE_DELTA;
    program[ROTATION] = SDL_max(program[ROTATION], 1);
    put32(program + ROAD, 1);
    put32(program + DUST, 1);
}

bool graphics_block(Guest *g, uint32_t at)
{
    static const uint32_t no_dust = 0x2dc;
    uint32_t road = graphics_plain_road(g) ? GRAPHICS_PLAIN_ROAD : GRAPHICS_MAPPED_ROAD;
    switch (at) {
    case GRAPHICS_START:
        start(g);
        return false;
    case GRAPHICS_ADD_DUST: // EAX is the picture behind a car.
        if (!SDL_GetAtomicInt(&g->graphics[GRAPHICS_DUST]))
            uc_reg_write(g->cpu, UC_X86_REG_EAX, &no_dust);
        return false;
    case GRAPHICS_PLAIN_ROAD:
    case GRAPHICS_MAPPED_ROAD:
        g->resume = road;
        return at != road;
    default:
        return false;
    }
}
