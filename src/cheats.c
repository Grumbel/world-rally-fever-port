/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cheats.h"
#include "bytes.h"
#include "guest.h"
#include "launcher.h"

static const char *const switches[] = {"off", "on"};
static const char *const weapons[] = {"off", "crate", "bomb", "turbo", "shield", "crates"};
static const char *const tracks[] = {
    "of the cup", "1.1 Scotland", "1.2 Rio",    "1.3 France",   "1.4 New York", "2.1 Tokyo",
    "2.2 Utah",   "2.3 Scotland", "2.4 Hawaii", "3.1 Utah",     "3.2 Kyoto",    "3.3 Hawaii",
    "3.4 Italy",  "4.1 France",   "4.2 Kyoto",  "4.3 New York", "4.4 Himalayas"};

const ChoiceInfo cheat_info[CHEATS] = {
    [CHEAT_CREDITS] = {"cheat-credits", "Endless credits", 0, 1, 1, 0, switches},
    [CHEAT_FIRST] = {"cheat-first", "Always win", 0, 1, 1, 0, switches},
    [CHEAT_SPEED] = {"cheat-speed", "Your speed", 100, 200, 10, 100, NULL},
    [CHEAT_RIVALS] = {"cheat-rivals", "Rivals' speed", 50, 100, 5, 100, NULL},
    [CHEAT_CARS] = {"cheat-cars", "Ignore cars", 0, 1, 1, 0, switches},
    [CHEAT_OBSTACLES] = {"cheat-obstacles", "Ignore obstacles", 0, 1, 1, 0, switches},
    [CHEAT_RECOVERY] = {"cheat-recovery", "Short crashes", 0, 1, 1, 0, switches},
    [CHEAT_SHIELD] = {"cheat-shield", "Always shielded", 0, 1, 1, 0, switches},
    [CHEAT_WEAPON] = {"cheat-weapon", "Endless weapon", 0, 5, 1, 0, weapons},
    [CHEAT_TRACK] = {"cheat-track", "Next track", 0, 16, 1, 0, tracks},
};

/* Places in ROAD.EXE as linked, see docs/emulation.md. */
enum {
    MOVE_CARS = 0x600d8, // Start of a frame, MOV ESI, cars
    // EAX has the result for the car ESI. Two ways lead there, and the first
    // still adds the slope.
    TOP_SPEED_SLOPE = 0x606b7,
    TOP_SPEED = 0x606be, // MOV [ESI + 3Ch], EAX
    ACCELERATION_SLOPE = 0x606e5,
    ACCELERATION = 0x606f5, // MOV [ESI + 30h], EAX
    CARS_MEET = 0x5d02d,    // EBX and ECX are the places of two cars on the track.
    HIT_LOOSE = 0x5c3ea,    // The player's car touches part of an object of type DI.
    MISS_LOOSE = 0x5c61e,   // Go on with the next part.
    HIT_FIXED = 0x5ca34,
    MISS_FIXED = 0x5cd5b,
    ADD_TRACK = 0x609dc, // ADD EAX, segments of the track
    ADD_TILES = 0x609f7, // ADD EBX, kinds of ground
    FLASH = 0x62583,     // The car ESI has a shield and may be drawn in white.
    NO_FLASH = 0x62599,
    FINISH = 0x61bbc, // EAX = 8 - ECX is the place, from 0.
};

/* Time left of the shield from the cheat. Those of the game last 700. */
enum { SHIELD = 30 };

/* Offsets in a car */
enum {
    CAR_ON_TRACK = 0x24, // 64 for each segment
    CAR_SPEED = 0x2c,
    CAR_TOP_SPEED = 0x3c,
    CAR_X = 0x44,    // From the middle of the road
    CAR_WAIT = 0xae, // Until a crashed car moves back to the road
    CAR_FLAGS = 0xcc,
    CAR_PLACE = 0xe4, // After the finish, or -1
    CAR_WEAPON = 0x114,
    CAR_TURBO = 0x118,
    CAR_REVERSED = 0x11a, // Time that left and right are swapped
    CAR_SHIELD = 0x11c,
    CAR_SIZE = 0x148,
    CARS = 8,
    PLAYER = 2, // Flags
    CRASHED = 0x800000,
};

/* Kinds of objects that are not in the way */
enum { SPECIAL_OBJECT = 6, POWER_UP = 8 };

static int cheat(const Guest *g, Cheat c)
{
    return SDL_GetAtomicInt((SDL_AtomicInt *)&g->cheats[c]);
}

void cheats_set(Guest *g, const int values[CHEATS])
{
    for (int i = 0; i < CHEATS; i++)
        SDL_SetAtomicInt(&g->cheats[i], values[i]);
}

uint32_t cheats_find(const Guest *g)
{
    static const struct {
        uint32_t at;
        uint8_t size, code[7];
    } places[] = {
        {MOVE_CARS, 1, {0xbe}},
        {TOP_SPEED_SLOPE, 5, {0x8b, 0x5e, 0x6c, 0xd1, 0xfb}},
        {TOP_SPEED, 5, {0x89, 0x46, 0x3c, 0x8b, 0x07}},
        {ACCELERATION_SLOPE, 6, {0x8b, 0x5e, 0x6c, 0xc1, 0xfb, 0x08}},
        {ACCELERATION, 3, {0x89, 0x46, 0x30}},
        {CARS_MEET, 2, {0x89, 0x1d}},
        {HIT_LOOSE, 5, {0x0f, 0xba, 0xa5, 0xcc, 0x00}},
        {MISS_LOOSE, 4, {0x83, 0xc3, 0x08, 0xe2}},
        {HIT_FIXED, 5, {0x0f, 0xba, 0xa5, 0xcc, 0x00}},
        {MISS_FIXED, 4, {0x83, 0xc3, 0x08, 0xe2}},
        {ADD_TRACK, 1, {0x05}},
        {ADD_TILES, 2, {0x81, 0xc3}},
        {FLASH, 3, {0x66, 0x83, 0x3d}},
        {NO_FLASH, 4, {0x0f, 0xba, 0xe5, 0x00}},
        {FINISH, 7, {0xb8, 0x08, 0x00, 0x00, 0x00, 0x2b, 0xc1}},
    };
    if (strcmp(g->program, "ROAD.EXE"))
        return 0;
    uint32_t cars = get32(g->mem + IMAGE_DELTA + MOVE_CARS + 1);
    bool ok = cars >= IMAGE_DELTA && cars < RAM_SIZE - CARS * CAR_SIZE;
    for (size_t i = 0; i < SDL_arraysize(places); i++)
        ok = ok && !memcmp(g->mem + IMAGE_DELTA + places[i].at, places[i].code, places[i].size);
    if (!ok)
        fprintf(stderr, "Unknown version of ROAD.EXE, some cheats have no effect\n");
    return ok ? cars : 0;
}

static uint32_t reg(const Guest *g, int id)
{
    uint32_t v = 0;
    uc_reg_read(g->cpu, id, &v);
    return v;
}

static bool is_player(const Guest *g, uint32_t car)
{
    return car >= g->cars && car < g->cars + CARS * CAR_SIZE && g->mem[car + CAR_FLAGS] & PLAYER;
}

static uint8_t *player(const Guest *g)
{
    for (int i = 0; i < CARS; i++)
        if (is_player(g, g->cars + i * CAR_SIZE))
            return g->mem + g->cars + i * CAR_SIZE;
    return NULL;
}

/* Scale the speed in EAX that the game has computed for the car in ESI. */
static void scale(Guest *g, bool rivals)
{
    bool mine = is_player(g, reg(g, UC_X86_REG_ESI));
    int percent = mine ? cheat(g, CHEAT_SPEED) : rivals ? cheat(g, CHEAT_RIVALS) : 100;
    if (percent == 100)
        return;
    uint32_t eax = (int64_t)(int32_t)reg(g, UC_X86_REG_EAX) * percent / 100;
    uc_reg_write(g->cpu, UC_X86_REG_EAX, &eax);
}

/* If there is no ground beside the road where the player is, here or in the
   next segment */
static bool cliff(const Guest *g, const uint8_t *car)
{
    enum { SEGMENT = 14, LEFT_TILE = 4, RIGHT_TILE = 8, TILE = 32, FALL = 16 };
    uint32_t track = get32(g->mem + IMAGE_DELTA + ADD_TRACK + 1);
    uint32_t tiles = get32(g->mem + IMAGE_DELTA + ADD_TILES + 2);
    uint32_t at = track + get32(car + CAR_ON_TRACK) / 64 * SEGMENT;
    at += (int32_t)get32(car + CAR_X) < 0 ? LEFT_TILE : RIGHT_TILE;
    for (int i = 0; i < 2; i++, at += SEGMENT) {
        if (at >= RAM_SIZE - 2)
            return false;
        uint32_t tile = tiles + get16(g->mem + at) / 2 * TILE + FALL;
        if (tile < RAM_SIZE - 2 && get16(g->mem + tile))
            return true;
    }
    return false;
}

static void start_frame(Guest *g)
{
    // Times are in frames of the screen.
    enum { LONGEST = 700, RELOAD = 30, EDGE = 330, NO_WEAPON = -1 };
    static const uint8_t numbers[] = {0, 0, 1, 2, 5, 6}; // Weapons in the game
    uint8_t *car = player(g);
    if (!car)
        return;
    if (cheat(g, CHEAT_SHIELD)) {
        if ((int16_t)get16(car + CAR_SHIELD) < SHIELD)
            put16(car + CAR_SHIELD, SHIELD);
        put16(car + CAR_REVERSED, 0);
    }
    int weapon = cheat(g, CHEAT_WEAPON);
    if (get32(car + CAR_WEAPON) != (uint32_t)NO_WEAPON)
        g->unarmed = 0;
    else if (weapon && g->unarmed++ >= RELOAD) // The key may still be down.
        put32(car + CAR_WEAPON, numbers[weapon]);
    if (weapon) // The game adds them up, in 16 bits.
        for (int at = CAR_TURBO; at <= CAR_SHIELD; at += CAR_SHIELD - CAR_TURBO)
            put16(car + at, SDL_min((int16_t)get16(car + at), LONGEST));
    bool crashed = get32(car + CAR_FLAGS) & CRASHED;
    if (cheat(g, CHEAT_RECOVERY)) {
        if (crashed && (int16_t)get16(car + CAR_WAIT) > 0)
            put16(car + CAR_WAIT, 0);
        if (!crashed && g->crashed)
            put32(car + CAR_SPEED, get32(car + CAR_TOP_SPEED) / 2);
    }
    g->crashed = crashed;
    // Without the barriers the car would fall. The road ends at 400.
    if (cheat(g, CHEAT_OBSTACLES) && !crashed && cliff(g, car))
        put32(car + CAR_X, SDL_clamp((int32_t)get32(car + CAR_X), -EDGE, EDGE));
}

/* The player's car takes the first place, and the ones before it move back. */
static void finish(Guest *g)
{
    if (!cheat(g, CHEAT_FIRST) || !is_player(g, reg(g, UC_X86_REG_ESI)))
        return;
    for (int i = 0; i < CARS; i++) {
        uint8_t *place = g->mem + g->cars + i * CAR_SIZE + CAR_PLACE;
        if ((int32_t)get32(place) >= 0)
            put32(place, get32(place) + 1);
    }
    const uint32_t first = 8;
    uc_reg_write(g->cpu, UC_X86_REG_ECX, &first);
}

static bool miss(Guest *g, uint32_t next)
{
    uint16_t type = reg(g, UC_X86_REG_EDI);
    if (!cheat(g, CHEAT_OBSTACLES) || type == SPECIAL_OBJECT || type == POWER_UP ||
        !is_player(g, reg(g, UC_X86_REG_EBP)))
        return false;
    g->resume = IMAGE_DELTA + next;
    return true;
}

bool cheats_block(Guest *g, uint32_t at)
{
    switch (at - IMAGE_DELTA) {
    case MOVE_CARS:
        graphics_frame(g);
        start_frame(g);
        return false;
    case TOP_SPEED_SLOPE:
    case TOP_SPEED:
        scale(g, true);
        return false;
    case ACCELERATION_SLOPE:
    case ACCELERATION:
        scale(g, false);
        return false;
    case CARS_MEET:
        if (cheat(g, CHEAT_CARS) &&
            (is_player(g, reg(g, UC_X86_REG_ESI)) || is_player(g, reg(g, UC_X86_REG_EBP)))) {
            uint32_t far = reg(g, UC_X86_REG_ECX) + 0x1000;
            uc_reg_write(g->cpu, UC_X86_REG_EBX, &far);
        }
        return false;
    case HIT_LOOSE:
        return miss(g, MISS_LOOSE);
    case HIT_FIXED:
        return miss(g, MISS_FIXED);
    case FLASH: // Not for a whole race
        if (!cheat(g, CHEAT_SHIELD) || !is_player(g, reg(g, UC_X86_REG_ESI)) ||
            (int16_t)get16(player(g) + CAR_SHIELD) > SHIELD)
            return false;
        g->resume = IMAGE_DELTA + NO_FLASH;
        return true;
    case FINISH:
        finish(g);
        return false;
    default:
        return false;
    }
}

void cheats_record(const Guest *g, uint8_t *record, bool race)
{
    enum { MANY = 9 }; // The game shows one digit.
    int track = cheat(g, CHEAT_TRACK) - 1;
    if (cheat(g, CHEAT_CREDITS))
        put32(record + RECORD_CREDITS, ~(uint32_t)MANY);
    if (race && track >= 0)
        put32(record + RECORD_TRACK, ~(uint32_t)(track / 4 << 8 | track % 4));
}
