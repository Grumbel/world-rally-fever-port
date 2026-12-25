/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "picture.h"
#include "bytes.h"
#include "guest.h"
#include <math.h>

/* Clear texels between pictures, for the smaller versions of the atlas */
enum { GAP = 16, CAR = 0x20, EFFECT = 0xc0, WALL = 0x1000 };

/* Operands of the code that draws, as linked in ROLLING.EXE */
enum {
    CURVES = 0x444b2,
    HEIGHTS = 0x444d3,
    SLOPE = 0x444e2,
    OBJECT_TABLE = 0x4449f,
    OBJECT_HEADERS = 0x44557,
    OBJECT_LIMIT = 0x4452f,
    CAR_LIMIT = 0x53681,
    CAR_ROWS = 0x53874,
    CAR_PIXELS = 0x5387d,
    CAR_WIDTH = 0x5368d,
    CAR_HEIGHT = 0x536c8,
    CAR_CUT = 0x5374e,
    EFFECT_STANDS = 0x56dd2,
    EFFECT_LIMIT = 0x56ee3,
    EFFECT_PIXELS = 0x5702f,
    EFFECT_WIDTH = 0x5703b,
    EFFECT_HEIGHT = 0x57047,
    WALL_LIST = 0x38bb5,
    WALL_DRAWN = 0x38bbc,
    WALL_LIMIT = 0x38db1,
};

/* Guest memory, or zeros where a wrong address leads */
static const uint8_t *memory(const Guest *g, uint32_t at, uint32_t size)
{
    static const uint8_t nothing[16];
    if (at < RAM_SIZE && size <= RAM_SIZE - at)
        return g->mem + at;
    return size <= sizeof nothing ? nothing : NULL;
}

static uint32_t read32(const Guest *g, uint32_t at)
{
    return get32(memory(g, at, 4));
}
static int read16(const Guest *g, uint32_t at)
{
    return (int16_t)get16(memory(g, at, 2));
}

static uint32_t operand(const Pictures *p, const Guest *g, uint32_t code)
{
    return read32(g, IMAGE_DELTA + code + (code < 0x40000 ? p->quads : p->objects));
}

void pictures_clear(Pictures *p, Scene *scene)
{
    p->count = p->shelf = p->shelf_x = p->shelf_height = 0;
    memset(scene->pictures, CLEAR, sizeof scene->pictures);
    scene->picture_rows = 0;
    scene->pictures_serial++;
}

void pictures_begin(Pictures *p, Scene *scene)
{
    if (p->count > (int)SDL_arraysize(p->known) * 3 / 4 || p->shelf > ATLAS_SIZE * 3 / 4)
        pictures_clear(p, scene);
}

/* Returns the texels of a new picture, or null if it is known or too large. */
static uint8_t *enter(Pictures *p, Scene *s, uint64_t key, int width, int height, Layer *l,
                      bool *ok)
{
    *ok = true;
    for (int i = 0; i < p->count; i++)
        if (p->known[i].key == key && p->known[i].width == width && p->known[i].height == height) {
            l->u = p->known[i].u;
            l->v = p->known[i].v;
            return NULL;
        }
    *ok = false;
    if (p->count == SDL_arraysize(p->known) || width <= 0 || height <= 0 ||
        width > ATLAS_SIZE - 2 * GAP)
        return NULL;
    if (p->shelf_x + width + 2 * GAP > ATLAS_SIZE) {
        p->shelf += p->shelf_height;
        p->shelf_x = p->shelf_height = 0;
    }
    if (p->shelf + height + 2 * GAP > ATLAS_SIZE)
        return NULL;
    l->u = p->shelf_x + GAP;
    l->v = p->shelf + GAP;
    p->known[p->count].key = key;
    p->known[p->count].u = l->u;
    p->known[p->count].v = l->v;
    p->known[p->count].width = width;
    p->known[p->count++].height = height;
    p->shelf_x += width + GAP;
    p->shelf_height = SDL_max(p->shelf_height, height + GAP);
    s->picture_rows = p->shelf + p->shelf_height + GAP;
    s->pictures_serial++;
    *ok = true;
    return s->pictures + l->v * ATLAS_SIZE + l->u;
}

static uint64_t hash(uint64_t h, const uint8_t *data, size_t size)
{
    for (; size >= 8; data += 8, size -= 8) {
        uint64_t v;
        memcpy(&v, data, 8);
        h = (h ^ v) * 0x9e3779b97f4a7c15u;
        h ^= h >> 32;
    }
    while (size--)
        h = (h ^ *data++) * 0x100000001b3u;
    return h;
}

/* An upright picture around a point, at a scale. The lowest part can be
   missing. */
static void stand(Layer *l, float x, float y, float scale, float nearness, float shown)
{
    float w = l->width * scale, h = l->height * scale;
    for (int i = 0; i < 4; i++)
        l->corners[i] = (Corner){x + (i & 1 ? w : -w) / 2, y - h / 2 + (i & 2 ? h * shown : 0),
                                 nearness, i & 1 ? l->width : 0, i & 2 ? l->height * shown : 0};
}

/* Roadside objects have sizes prepared at the start of the race. The first
   one has the size of the picture in the file. */
static bool find_object(Pictures *p, Scene *s, const Guest *g, const int16_t item[4], Layer *l)
{
    int z = item[3];
    uint32_t table = operand(p, g, OBJECT_TABLE) + item[0] * 0x520;
    uint32_t header = operand(p, g, OBJECT_HEADERS) + (uint16_t)read16(g, table);
    l->width = read16(g, header);
    l->height = read16(g, header + 2);
    uint32_t ends = read32(g, header + 4);
    l->limit = read16(g, operand(p, g, OBJECT_LIMIT));
    float x = item[1] + read16(g, operand(p, g, CURVES) + z * 2);
    float y = item[2] + read16(g, operand(p, g, HEIGHTS) + z * 2);
    float slope = (int32_t)read32(g, operand(p, g, SLOPE)) / 1024.0f;
    stand(l, x * 64 / z + 160, (y * 64 + (z - 64) * slope) / z + 100, fminf(64.0f / z, 1),
          64.0f / z, 1);

    bool ok;
    uint8_t *out = enter(p, s, (uint64_t)1 << 32 | header, l->width, l->height, l, &ok);
    if (!out)
        return ok;
    // Rows of runs: a number of clear pixels, a number of pixels, and those
    for (int y = 0; y < l->height; y++, out += ATLAS_SIZE) {
        uint32_t at = read32(g, ends + y * 4), end = read32(g, ends + y * 4 + 4);
        for (int x = 0; at < end;) {
            x += *memory(g, at++, 1);
            if (at >= end)
                break;
            for (int n = *memory(g, at++, 1); n; n--, x++, at++)
                if (x < l->width)
                    out[x] = *memory(g, at, 1);
        }
    }
    return true;
}

static float slope_of_cars(const Pictures *p, const Guest *g, int z)
{
    return (z - 64) * ((int32_t)read32(g, operand(p, g, SLOPE)) + 0xe00) / 1024.0f;
}

/* Cars get their engine and tires before they are drawn, and other colors in
   a second copy, so the pixels tell them apart. */
static bool find_car(Pictures *p, Scene *s, const Guest *g, const int16_t item[4], Layer *l)
{
    int z = item[3];
    if (z <= 8)
        return false;
    uint32_t height = operand(p, g, CAR_HEIGHT), rows = read32(g, operand(p, g, CAR_ROWS));
    l->width = read16(g, operand(p, g, CAR_WIDTH));
    l->height = read16(g, height);
    l->limit = read16(g, operand(p, g, CAR_LIMIT));
    float scale = fminf(64.0f / (z - 8), 1);
    float cut = (int32_t)read32(g, operand(p, g, CAR_CUT)); // Rows on the screen
    if (l->width <= read16(g, height + 2)) // Drawn as it is, which changes the height
        l->height += cut;
    float shown = 1 - cut / fmaxf(l->height * scale, 1);
    if (l->width <= 0 || l->height <= 0 || shown <= 0)
        return false;
    stand(l, item[1] * 64.0f / z + 160,
          (item[2] * 64 + slope_of_cars(p, g, z)) / z + 99 + fminf(roundf(256.0f / (z - 8)), 4),
          scale, 64.0f / z, fminf(shown, 1));

    size_t size = l->width * l->height;
    const uint8_t *pixels = memory(g, read32(g, operand(p, g, CAR_PIXELS)), size);
    if (!pixels)
        return false;
    bool ok;
    uint64_t key = hash((uint64_t)2 << 32 | rows, pixels, size);
    uint8_t *out = enter(p, s, key, l->width, l->height, l, &ok);
    if (!out)
        return ok;
    for (int y = 0; y < l->height; y++, out += ATLAS_SIZE, pixels += l->width) {
        int first = read16(g, rows + y * 6), n = read16(g, rows + y * 6 + 2);
        if (first >= 0 && n > 0 && first + n <= l->width)
            memcpy(out + first, pixels + first, n);
    }
    return true;
}

/* Dust, weapons and things on the road, with zero for clear pixels */
static bool find_effect(Pictures *p, Scene *s, const Guest *g, const int16_t item[4], Layer *l)
{
    bool stands = read32(g, operand(p, g, EFFECT_STANDS));
    int z = item[3], near = stands ? z : z - 8;
    if (near <= 0)
        return false;
    l->width = read16(g, operand(p, g, EFFECT_WIDTH));
    l->height = read16(g, operand(p, g, EFFECT_HEIGHT));
    l->limit = read16(g, operand(p, g, EFFECT_LIMIT));
    float y = (item[2] * 64 + (stands ? 0x4000 : 0) + slope_of_cars(p, g, z)) / z + 99;
    if (!stands)
        y -= fminf(24 * 64.0f / near, 24);
    stand(l, item[1] * 64.0f / z + 160, y, fminf(64.0f / near, 1), 64.0f / z, 1);

    if (l->width <= 0 || l->height <= 0)
        return false;
    size_t size = l->width * l->height;
    const uint8_t *pixels = memory(g, read32(g, operand(p, g, EFFECT_PIXELS)), size);
    if (!pixels)
        return false;
    bool ok;
    uint8_t *out = enter(p, s, hash((uint64_t)3 << 32, pixels, size), l->width, l->height, l, &ok);
    for (int y = 0; out && y < l->height; y++, out += ATLAS_SIZE)
        for (int x = 0; x < l->width; x++, pixels++)
            if (*pixels)
                out[x] = *pixels;
    return ok;
}

/* Walls, fences and gates have four corners with their own depth, clockwise
   from the left above. */
static bool find_wall(Pictures *p, Scene *s, const Guest *g, const int16_t item[4], Layer *l)
{
    static const int order[] = {0, 1, 3, 2};
    uint32_t wall = read32(g, operand(p, g, WALL_LIST)) + (item[0] - WALL) * 0x22;
    uint32_t drawn = operand(p, g, WALL_DRAWN), at = read32(g, drawn + 0x12);
    uint32_t curves = operand(p, g, CURVES), heights = operand(p, g, HEIGHTS);
    float slope = (int32_t)read32(g, operand(p, g, SLOPE)) / 1024.0f;
    int columns = read32(g, drawn + 0x16), lines = read32(g, drawn + 0x1a);
    bool turned = read32(g, drawn + 0x1e) == 2; // Stored by columns from below
    if (!at)
        columns = lines = 8;
    if (columns <= 0 || lines <= 0 || columns > 1024 || lines > 1024)
        return false;
    l->width = turned ? lines : columns;
    l->height = turned ? columns : lines;
    l->limit = read16(g, operand(p, g, WALL_LIMIT));
    for (int i = 0; i < 4; i++) {
        uint32_t corner = wall + 8 + order[i] * 6;
        int z = item[3] + read16(g, corner + 4);
        if (z < 4)
            return false;
        float x = item[1] + read16(g, corner) + read16(g, curves + z * 2);
        float y = item[2] + read16(g, corner + 2) + read16(g, heights + z * 2);
        l->corners[i] = (Corner){x * 64 / z + 160, (y * 64 + (z - 64) * slope) / z + 100, 64.0f / z,
                                 i & 1 ? l->width : 0, i & 2 ? l->height : 0};
    }

    const uint8_t *texels = memory(g, at, columns * lines);
    if (!texels)
        return false;
    int color = *memory(g, drawn + 0x10, 1);
    bool ok;
    uint64_t key = at ? (uint64_t)(4 + turned) << 32 | at : (uint64_t)6 << 32 | color;
    uint8_t *out = enter(p, s, key, l->width, l->height, l, &ok);
    for (int y = 0; out && y < l->height; y++, out += ATLAS_SIZE)
        for (int x = 0; x < l->width; x++)
            out[x] = !at      ? color
                     : turned ? texels[x * columns + columns - 1 - y]
                              : texels[y * columns + x];
    return ok;
}

bool picture_find(Pictures *p, Scene *s, const Guest *g, const int16_t item[4], Layer *l)
{
    if (item[0] < 0 || item[3] <= 0 || item[3] > 0xb00)
        return false;
    return (item[0] < CAR      ? find_object
            : item[0] < EFFECT ? find_car
            : item[0] < WALL   ? find_effect
                               : find_wall)(p, s, g, item, l);
}

bool picture_named(const int16_t item[4])
{
    return item[0] >= EFFECT && item[0] < 0x2a6 && item[3] >= 0x60 && item[3] <= 0x100;
}

bool picture_covers(const Scene *s, const Layer *l, int x, int y)
{
    const Corner *a = &l->corners[0], *b = &l->corners[3];
    float sx = l->width / (b->x - a->x), sy = b->v / (b->y - a->y);
    float u = (x + 0.5f - a->x) * sx, v = (y + 0.5f - a->y) * sy;
    for (int i = -1; i <= 1; i++)
        for (int j = -1; j <= 1; j++) {
            int c = floorf(u + i * sx), r = floorf(v + j * sy);
            if (c >= 0 && c < l->width && r >= 0 && r < l->height &&
                s->pictures[(l->v + r) * ATLAS_SIZE + l->u + c] != CLEAR)
                return true;
        }
    return false;
}
