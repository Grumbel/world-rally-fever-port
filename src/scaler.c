/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "scaler.h"
#include "bytes.h"
#include "guest.h"

/* Addresses in ROLLING.EXE. ROAD.EXE has the same code further up. */
enum { CODE = 0x58048, END = 0x57272, BACK_BUFFER = 0x10665, IN_ROAD = 0x50 };

/* Parameters of the game, as 32-bit numbers in this order */
enum { WIDTH, HEIGHT, PICTURE_WIDTH, PICTURE_HEIGHT, X, Y, PICTURE, LEFT, RIGHT, ABOVE, BELOW };

uint32_t scaler_find(const Guest *g)
{
    uint32_t at = IMAGE_DELTA + CODE;
    if (!strcmp(g->program, "ROAD.EXE"))
        at += IN_ROAD;
    else if (strcmp(g->program, "ROLLING.EXE"))
        return 0;
    // MOV EAX, [picture width]; SHL EAX, 16; CDQ; MOV EBX, [width]
    const uint8_t *code = g->mem + at;
    uint32_t width = get32(code + 11);
    return code[0] == 0xa1 && get32(code + 5) == 0x9910e0c1 && get16(code + 9) == 0x1d8b &&
                   get32(code + 1) == width + 8 && width < RAM_SIZE - 64
               ? at
               : 0;
}

/* The steps and the rounding are those of the game. */
static uint64_t scale(const Guest *g, uint32_t at)
{
    const uint8_t *parameters = g->mem + get32(g->mem + at + 11);
    int64_t p[BELOW + 1];
    for (int i = 0; i <= BELOW; i++)
        p[i] = (int32_t)get32(parameters + 4 * i);
    int64_t columns = p[WIDTH] - p[LEFT] - p[RIGHT], rows = p[HEIGHT] - p[ABOVE] - p[BELOW];
    if (p[WIDTH] <= 0 || p[HEIGHT] <= 0 || p[LEFT] < 0 || p[RIGHT] < 0 || p[ABOVE] < 0 ||
        p[BELOW] < 0 || columns <= 0 || rows <= 0 || columns > SCREEN_WIDTH ||
        rows > SCREEN_HEIGHT || p[PICTURE_WIDTH] <= 0 || p[PICTURE_WIDTH] > 0x7fff ||
        p[PICTURE_HEIGHT] <= 0 || p[PICTURE_HEIGHT] > 0x7fff)
        return 0;

    uint32_t step = (p[PICTURE_WIDTH] << 16) / p[WIDTH], part = step << 16;
    uint32_t sum = (part >> 1) - part, from = 0;
    uint32_t whole = step > 0x1ffff ? p[PICTURE_WIDTH] / p[WIDTH] : 1;
    uint32_t offsets[SCREEN_WIDTH];
    for (int i = 0; i < p[LEFT]; i++) {
        sum += part;
        from += (step >> 16) + (sum < part);
    }
    for (int i = 0; i < columns; i++) {
        sum += part;
        from += whole - 1 + (sum < part);
        offsets[i] = from++;
    }

    uint32_t down = (p[PICTURE_HEIGHT] << 16) / p[HEIGHT], down_part = down << 16;
    uint32_t down_sum = (down_part >> 1) - down_part, width = p[PICTURE_WIDTH];
    uint32_t row = p[PICTURE] - (down >> 16) * width;
    int64_t to = p[X] - p[WIDTH] / 2 + p[LEFT] + (p[Y] - p[HEIGHT] / 2 + p[ABOVE]) * SCREEN_WIDTH +
                 get32(g->mem + IMAGE_DELTA + BACK_BUFFER);
    if (to < IMAGE_DELTA || to + rows * SCREEN_WIDTH > RAM_SIZE)
        return 0;
    for (int64_t y = -p[ABOVE]; y < rows; y++) {
        down_sum += down_part;
        row += (down >> 16) * width + (down_sum < down_part ? width : 0);
        if (y < 0)
            continue;
        if (row >= RAM_SIZE - from)
            return 0;
        const uint8_t *source = g->mem + row;
        uint8_t *pixels = g->mem + to + y * SCREEN_WIDTH;
        for (int x = 0; x < columns; x++)
            if (source[offsets[x]])
                pixels[x] = source[offsets[x]];
    }
    return columns * rows;
}

bool scaler_run(Guest *g, uint32_t at)
{
    uint64_t pixels = scale(g, at);
    uint32_t esp = 0;
    if (!pixels)
        return false;
    // Return to the caller of the caller, which does not use the registers.
    uc_reg_read(g->cpu, UC_X86_REG_ESP, &esp);
    esp += 4;
    uc_reg_write(g->cpu, UC_X86_REG_ESP, &esp);
    g->resume = at - CODE + END;
    g->now += pixels * 2;
    return true;
}
