/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "capture.h"
#include "bytes.h"
#include "guest.h"
#include "picture.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Places in the program. One thing is drawn between a BEGIN and its END. */
typedef enum {
    NOWHERE,
    SKY_END,
    ITEM_BEGIN,
    ITEM_END,
    GROUND_BEGIN,
    GROUND_END, // The shadow of the player's car follows.
    SHADOW_END,
    OVERLAY_BEGIN,
    OVERLAY_END,
    BLIT_BEGIN,
    BLIT_END,
    DISPLAY_BEGIN,
    DISPLAY_END,
} Place;

typedef struct {
    uint32_t at;
    Place place;
} Mark;

/* Addresses as linked. Data is found through the code that uses it. */
typedef struct {
    const char *program;
    Mark marks[18];
    uint32_t rows, pieces, items, tiles, cosine, sine, border, quads, corners;
    uint32_t objects, walls; // Distance of the code from that in ROLLING.EXE
} Version;

/* The marks share their distances within a source file of the game. */
#define VERSION(name, frame, ground, blit, quad)                                                   \
    {                                                                                              \
        name,                                                                                      \
        {{frame + 0x7467e, SKY_END},                                                               \
         {frame + 0x7468f, GROUND_END},                                                            \
         {frame + 0x74694, SHADOW_END},                                                            \
         {frame + 0x746a0, OVERLAY_BEGIN},                                                         \
         {frame + 0x746af, OVERLAY_END},                                                           \
         {frame + 0x74be5, ITEM_BEGIN},                                                            \
         {frame + 0x74c15, ITEM_END},                                                              \
         {ground + 0x634b0, GROUND_BEGIN},                                                         \
         {blit + 0x587c6, BLIT_BEGIN},                                                             \
         {blit + 0x5827f, BLIT_END},                                                               \
         {blit + 0x588c5, DISPLAY_BEGIN},                                                          \
         {blit + 0x588e2, DISPLAY_END},                                                            \
         {blit + 0x588fc, DISPLAY_BEGIN},                                                          \
         {blit + 0x58919, DISPLAY_END},                                                            \
         {blit + 0x58935, DISPLAY_BEGIN},                                                          \
         {blit + 0x58952, DISPLAY_END}},                                                           \
        ground + 0x634b1,                                                                          \
        ground + 0x6316b,                                                                          \
        frame + 0x77917,                                                                           \
        ground + 0x6350a,                                                                          \
        blit + 0x587d8,                                                                            \
        blit + 0x58800,                                                                            \
        blit + 0x5889b,                                                                            \
        quad + 0x38bb5,                                                                            \
        quad + 0x38bbc,                                                                            \
        blit,                                                                                      \
        quad,                                                                                      \
    }

static const Version versions[] = {
    VERSION("ROLLING.EXE", 0, 0, 0, 0),
    VERSION("ROAD.EXE", 0x7c, 0x94, 0x50, 0x51),
};

enum { FIRST = IMAGE_DELTA + 0x10000, LAST = IMAGE_DELTA + 0x80000, BACK_BUFFER = 0x10665 };

struct Capture {
    uint8_t places[LAST - FIRST];
    const Version *version;
    Place drawing; // The BEGIN whose END is due
    uint8_t *target;
    bool separate; // The target is clear and its picture is in saved.
    uint8_t saved[SCREEN_PIXELS];
    int16_t item[4]; // Type, X, Y and Z
    int shelf, shelf_x, shelf_height;
    bool complete, blitting, valid;
    uint8_t expected[SCREEN_PIXELS]; // On the screen after the race drew it
    Scene *building, *shared;
    Pictures pictures;
    bool fresh, tiles_known, plain;
    unsigned serial;
    SDL_Mutex *lock;
    SDL_AtomicInt wanted;
};

static uint32_t data(const Guest *g, uint32_t code)
{
    uint32_t at = get32(g->mem + IMAGE_DELTA + code);
    return at < RAM_SIZE - 0x10000 ? at : 0;
}

static uint8_t *back_buffer(Guest *g)
{
    uint32_t at = get32(g->mem + IMAGE_DELTA + BACK_BUFFER);
    return at >= FIRST && at < RAM_SIZE - SCREEN_PIXELS ? g->mem + at : NULL;
}

/* Put the picture into the atlas, with a clear edge for the filter. */
static Layer *add(Capture *c, LayerKind kind, SDL_Rect r)
{
    Scene *s = c->building;
    if (r.w <= 0 || r.h <= 0 || s->count == MAX_LAYERS)
        return NULL;
    if (c->shelf_x + r.w + 2 > ATLAS_SIZE) {
        c->shelf += c->shelf_height;
        c->shelf_x = c->shelf_height = 0;
    }
    if (c->shelf + r.h + 2 > ATLAS_SIZE)
        return NULL;
    Layer *l = &s->layers[s->count++];
    *l = (Layer){.kind = kind,
                 .x = r.x,
                 .y = r.y,
                 .width = r.w,
                 .height = r.h,
                 .u = c->shelf_x + 1,
                 .v = c->shelf + 1};
    for (int y = -1; y <= r.h; y++) {
        uint8_t *out = s->atlas + (l->v + y) * ATLAS_SIZE + l->u;
        if (y < 0 || y == r.h)
            memset(out - 1, CLEAR, r.w + 2);
        else {
            memcpy(out, c->target + (r.y + y) * SCREEN_WIDTH + r.x, r.w);
            // The sky repeats after the width of the screen.
            out[-1] = kind == LAYER_SKY ? out[r.w - 1] : CLEAR;
            out[r.w] = kind == LAYER_SKY ? out[0] : CLEAR;
        }
    }
    c->shelf_x += r.w + 2;
    c->shelf_height = SDL_max(c->shelf_height, r.h + 2);
    s->atlas_rows = c->shelf + c->shelf_height;
    return l;
}

/* From here on the guest draws on a clear picture, one thing at a time. */
static void begin(Capture *c, Place place, uint8_t *target)
{
    if (!target)
        return;
    c->drawing = place;
    if (c->separate)
        return;
    c->separate = true;
    c->target = target;
    memcpy(c->saved, target, SCREEN_PIXELS);
    memset(target, CLEAR, SCREEN_PIXELS);
}

/* The part of the picture that was drawn since begin */
static SDL_Rect drawn(const Capture *c)
{
    int left = SCREEN_WIDTH, right = -1, top = SCREEN_HEIGHT, bottom = -1;
    for (int y = 0; y < SCREEN_HEIGHT; y++) {
        const uint8_t *row = c->target + y * SCREEN_WIDTH;
        if (row[0] == CLEAR && !memcmp(row, row + 1, SCREEN_WIDTH - 1))
            continue;
        int a = 0, b = SCREEN_WIDTH;
        while (row[a] == CLEAR)
            a++;
        while (row[b - 1] == CLEAR)
            b--;
        left = SDL_min(left, a);
        right = SDL_max(right, b);
        top = SDL_min(top, y);
        bottom = y + 1;
    }
    return right < 0 ? (SDL_Rect){0} : (SDL_Rect){left, top, right - left, bottom - top};
}

/* Move the part onto the picture that the guest would have by itself. */
static void compose(Capture *c, SDL_Rect r)
{
    for (int y = r.y; y < r.y + r.h; y++) {
        uint8_t *from = c->target + y * SCREEN_WIDTH + r.x, *to = c->saved + (from - c->target);
        for (int x = 0; x < r.w; x++)
            to[x] = from[x] == CLEAR ? to[x] : from[x];
        memset(from, CLEAR, r.w);
    }
    c->drawing = NOWHERE;
}

/* Give the guest that picture. */
static void restore(Capture *c)
{
    memcpy(c->target, c->saved, SCREEN_PIXELS);
    c->separate = false;
}

/* Flat surfaces with four corners, such as walls and gates, have a depth at
   each. Others stand upright and face the camera. */
static void find_depth(const Capture *c, const Guest *g, Layer *l)
{
    l->nearness[2] = 64.0f / SDL_max(c->item[3], 1);
    if (c->item[0] < 0x1000)
        return;
    uint32_t list = data(g, c->version->quads);
    uint32_t object = list ? get32(g->mem + list) : 0, screen = data(g, c->version->corners);
    object += (c->item[0] - 0x1000) * 0x22;
    if (!screen || object >= RAM_SIZE - 0x22)
        return;
    double p[4][3], best = 16;
    for (int i = 0; i < 4; i++) {
        p[i][0] = (int16_t)get16(g->mem + screen + i * 4);
        p[i][1] = (int16_t)get16(g->mem + screen + i * 4 + 2);
        p[i][2] = 64.0 / SDL_max(c->item[3] + (int16_t)get16(g->mem + object + 0xc + i * 6), 1);
    }
    for (int i = 0; i < 4; i++) { // Leave one corner out, for the largest triangle.
        const double *o = p[(i + 1) & 3], *a = p[(i + 2) & 3], *b = p[(i + 3) & 3];
        double ax = a[0] - o[0], ay = a[1] - o[1], az = a[2] - o[2];
        double bx = b[0] - o[0], by = b[1] - o[1], bz = b[2] - o[2];
        double area = ax * by - ay * bx;
        if (fabs(area) <= best)
            continue;
        best = fabs(area);
        l->nearness[0] = (az * by - ay * bz) / area;
        l->nearness[1] = (ax * bz - az * bx) / area;
        l->nearness[2] = o[2] - l->nearness[0] * o[0] - l->nearness[1] * o[1];
    }
}

/* The part of the screen where the picture should be, for comparison */
static bool agrees(const Layer *l, SDL_Rect r)
{
    float left = SCREEN_WIDTH, right = 0, top = SCREEN_HEIGHT, bottom = 0;
    for (int i = 0; i < 4; i++) {
        left = fminf(left, l->corners[i].x);
        right = fmaxf(right, l->corners[i].x);
        top = fminf(top, l->corners[i].y);
        bottom = fmaxf(bottom, l->corners[i].y);
    }
    const float slack = 8; // The prepared sizes are a few pixels too large.
    return r.x > left - slack && r.x + r.w < right + slack && r.y > top - slack &&
           r.y + r.h < bottom + slack;
}

/* Use the picture that the game scaled, if that is known. */
static void end_item(Capture *c, const Guest *g)
{
    Scene *s = c->building;
    SDL_Rect r = drawn(c);
    Layer picture = {.kind = LAYER_PICTURE};
    bool found = r.w > 0 ? picture_find(&c->pictures, s, g, c->item, &picture)
                         : picture_outside(&c->pictures, s, g, c->item, &picture);
    bool named = found && picture_named(c->item);
    if (found && !named && r.w > 0)
        found = agrees(&picture, r) || picture_reaches_out(&picture);
    Layer *l = found && !named ? NULL : add(c, LAYER_ITEM, r);
    if (l)
        find_depth(c, g, l);
    if (l && named) { // Leave the text.
        int left = 0;
        for (int y = 0; y < r.h; y++)
            for (int x = 0; x < r.w; x++) {
                uint8_t *pixel = s->atlas + (l->v + y) * ATLAS_SIZE + l->u + x;
                if (*pixel != CLEAR && picture_covers(s, &picture, r.x + x, r.y + y))
                    *pixel = CLEAR;
                left += *pixel != CLEAR;
            }
        if (!left)
            s->count--;
    }
    if (found && s->count < MAX_LAYERS)
        s->layers[s->count++] = picture;
    compose(c, r);
}

static void end(Capture *c, LayerKind kind)
{
    SDL_Rect r = drawn(c);
    add(c, kind, r);
    compose(c, r);
}

/* The table of rows rounds a lot in the distance, so take what the game
   makes it from. */
static void read_pieces(Capture *c, const Guest *g)
{
    enum { SEGMENT = 14 };
    Scene *s = c->building;
    uint32_t code = c->version->pieces;
    uint32_t bends = data(g, code + 0x26), start = data(g, code + 0x35);
    uint32_t offset = data(g, code + 0x50), end = data(g, code + 0x63);
    uint32_t begin = data(g, code + 0x6a), far = data(g, code + 0xc0);
    uint32_t height = data(g, code + 0xed), pitch = data(g, code + 0x12a);
    uint32_t side = data(g, code + 0x202);
    s->piece_count = 0;
    if (!bends || !start || !offset || !end || !begin || !far || !height || !pitch || !side)
        return;
    start = get32(g->mem + start), end = get32(g->mem + end);
    int z = NEAREST - (int)get32(g->mem + offset), limit = get32(g->mem + far);
    if (begin >= end || end >= RAM_SIZE || start < begin || start >= end || z < 0 || z > NEAREST ||
        limit <= NEAREST || limit > MAX_BENDS)
        return;
    s->side = (int32_t)get32(g->mem + side);
    s->height = (int32_t)get32(g->mem + height);
    s->pitch = (int32_t)get32(g->mem + pitch) / 65536.0f;
    // One more piece behind, which the tilt brings into view
    uint32_t at = start == begin ? end - SEGMENT : start - SEGMENT;
    int camera = get32(g->mem + height);
    for (z -= PIECE_LENGTH; z < limit && s->piece_count < MAX_PIECES; z += PIECE_LENGTH) {
        uint32_t next = at + SEGMENT >= end ? begin : at + SEGMENT;
        GroundPiece *p = &s->pieces[s->piece_count++];
        for (int i = 0; i < 3; i++)
            p->tile[i] = get16(g->mem + at + 4 + 2 * i);
        p->z = z;
        p->near = camera - (int16_t)get16(g->mem + at + 2);
        p->far = camera - (int16_t)get16(g->mem + next + 2);
        at = next;
    }
    s->bend_count = limit - NEAREST;
    // Whole numbers would make steps of a pixel nearby.
    for (int i = 0; i < s->bend_count; i++) {
        int n = SDL_min(8, SDL_min(i, s->bend_count - 1 - i)), sum = 0;
        for (int j = i - n; j <= i + n; j++)
            sum += (int16_t)get16(g->mem + bends + 2 * j);
        s->bends[i] = (float)sum / (2 * n + 1);
    }
}

/* The game leaves out what is closer than its screen can show at the sides.
   A wider picture needs it. The lists of items belong to track segments. */
static void add_beside(Capture *c, const Guest *g)
{
    enum { SEGMENT = 14, ITEM = 8, CLOSEST = 0x36, BEHIND = 4, MAX_ITEMS = 256 };
    Scene *s = c->building;
    uint32_t code = c->version->pieces, table = data(g, c->version->items);
    if (!s->piece_count || !table)
        return;
    uint32_t start = get32(g->mem + data(g, code + 0x35)), begin = data(g, code + 0x6a);
    uint32_t end = get32(g->mem + data(g, code + 0x63));
    if (begin >= end || end >= RAM_SIZE || start < begin || start >= end)
        return;
    int segments = (end - begin) / SEGMENT, first = (start - begin) / SEGMENT;
    for (int i = 0; i >= -BEHIND; i--) { // From back to front
        int segment = ((first + i) % segments + segments) % segments;
        uint32_t list = table + get16(g->mem + begin + segment * SEGMENT) * 4;
        uint32_t at = list < RAM_SIZE - 4 ? get32(g->mem + list) : RAM_SIZE;
        uint32_t count = 0;
        while (count < MAX_ITEMS && at < RAM_SIZE - (count + 1) * ITEM &&
               get16(g->mem + at + count * ITEM) != 0xffff)
            count++;
        while (count--) {
            const uint8_t *p = g->mem + at + count * ITEM;
            int z = (int)s->pieces[0].z + PIECE_LENGTH * (i + 1) + (int16_t)get16(p + 6);
            const int16_t item[] = {get16(p), (int16_t)get16(p + 2) + s->side - 400,
                                    (int16_t)get16(p + 4) + s->height, z};
            Layer picture = {.kind = LAYER_PICTURE};
            if (z < CLOSEST && s->count < MAX_LAYERS &&
                picture_beside(&c->pictures, s, g, item, &picture))
                s->layers[s->count++] = picture;
        }
    }
}

static void read_ground(Capture *c, const Guest *g)
{
    Scene *s = c->building;
    uint32_t rows = data(g, c->version->rows), tiles = data(g, c->version->tiles);
    if (!rows || !tiles || (tiles = get32(g->mem + tiles)) >= RAM_SIZE - TILE_BYTES)
        return;
    memcpy(s->rows, g->mem + rows, sizeof s->rows);
    read_pieces(c, g);
    s->rows[SCREEN_HEIGHT - 1].tile[0] = -1; // The game leaves out the last row.
    bool plain = graphics_plain_road(g);
    if (!c->tiles_known || c->plain != plain) {
        memcpy(s->tiles, g->mem + tiles, TILE_BYTES);
        for (int i = 0; plain && i < TILES; i++) // The game takes the first texel.
            memset(s->tiles + i * (TILE_BYTES / TILES), s->tiles[i * (TILE_BYTES / TILES)],
                   TILE_BYTES / TILES);
        c->plain = plain;
        s->tiles_serial = ++c->serial;
        c->tiles_known = true;
    }
}

static void begin_blit(Capture *c, const Guest *g)
{
    Scene *s = c->building;
    const Version *v = c->version;
    s->cosine = (int32_t)get32(g->mem + data(g, v->cosine)) / 256.0f;
    s->sine = (int32_t)get32(g->mem + data(g, v->sine)) / 256.0f;
    s->border = get32(g->mem + data(g, v->border)) * 4 / SCREEN_WIDTH;
    memset(s->display, CLEAR, sizeof s->display);
    c->blitting = true;
}

static void copy_scene(Scene *to, const Scene *from)
{
    bool tiles = to->tiles_serial != from->tiles_serial;
    bool pictures = to->pictures_serial != from->pictures_serial;
    memcpy(to, from, offsetof(Scene, atlas));
    memcpy(to->atlas, from->atlas, (size_t)from->atlas_rows * ATLAS_SIZE);
    if (tiles)
        memcpy(to->tiles, from->tiles, TILE_BYTES);
    if (pictures)
        memcpy(to->pictures, from->pictures, (size_t)from->picture_rows * ATLAS_SIZE);
}

static void end_blit(Capture *c, const uint8_t *video)
{
    Scene *s = c->building;
    c->blitting = false;
    memcpy(c->expected, video, SCREEN_PIXELS);
    // Later parts of the picture covered what does not match.
    for (int i = 0; i < SCREEN_PIXELS; i++)
        if (s->display[i] != video[i])
            s->display[i] = CLEAR;
    SDL_LockMutex(c->lock);
    copy_scene(c->shared, s);
    c->fresh = c->valid = true;
    SDL_UnlockMutex(c->lock);
}

void capture_block(Capture *c, Guest *g, uint32_t pc)
{
    if (!c->version || pc < FIRST || pc >= LAST || !c->places[pc - FIRST])
        return;
    // An interrupt can start a block a second time, so nothing may repeat.
    Place place = c->places[pc - FIRST];
    uint8_t *video = g->mem + VIDEO, *back = back_buffer(g);
    if (place != SKY_END && place != BLIT_BEGIN && !c->building->count)
        return;
    switch (place) {
    case SKY_END:
        if (!back)
            return;
        c->building->count = c->building->atlas_rows = 0;
        c->shelf = c->shelf_x = c->shelf_height = 0;
        c->complete = false;
        c->drawing = NOWHERE;
        c->separate = false;
        if (!SDL_GetAtomicInt(&c->wanted)) {
            SDL_LockMutex(c->lock);
            c->valid = false;
            SDL_UnlockMutex(c->lock);
            break;
        }
        c->building->piece_count = 0;
        for (int i = 0; i < SCREEN_HEIGHT; i++)
            c->building->rows[i].tile[0] = -1;
        pictures_begin(&c->pictures, c->building);
        c->target = back;
        add(c, LAYER_SKY, (SDL_Rect){0, 0, SCREEN_WIDTH, SCREEN_HEIGHT});
        break;
    case ITEM_BEGIN:
        if (c->drawing || c->complete)
            return;
        uint32_t record = 0;
        uc_reg_read(g->cpu, UC_X86_REG_ESI, &record);
        if (record >= RAM_SIZE - 8)
            return;
        for (int i = 0; i < 4; i++)
            c->item[i] = get16(g->mem + record + i * 2);
        begin(c, ITEM_BEGIN, back);
        break;
    case ITEM_END:
        if (c->drawing == ITEM_BEGIN)
            end_item(c, g);
        break;
    case GROUND_BEGIN:
        if (c->drawing || c->complete)
            return;
        read_ground(c, g);
        begin(c, GROUND_BEGIN, back);
        break;
    case GROUND_END:
        if (c->drawing != GROUND_BEGIN)
            return;
        end(c, LAYER_GROUND);
        begin(c, GROUND_END, back);
        break;
    case SHADOW_END:
        if (c->drawing == GROUND_END)
            end(c, LAYER_SHADOW);
        break;
    case OVERLAY_BEGIN:
        if (c->drawing || c->complete)
            return;
        add_beside(c, g);
        begin(c, OVERLAY_BEGIN, back);
        break;
    case OVERLAY_END:
        if (c->drawing != OVERLAY_BEGIN)
            return;
        end(c, LAYER_OVERLAY);
        restore(c);
        c->complete = true;
        break;
    case BLIT_BEGIN:
        if (c->complete)
            begin_blit(c, g);
        break;
    case BLIT_END:
        if (c->blitting)
            end_blit(c, video);
        break;
    case DISPLAY_BEGIN:
        if (c->blitting && !c->drawing)
            begin(c, DISPLAY_BEGIN, video);
        break;
    case DISPLAY_END:
        if (c->drawing != DISPLAY_BEGIN)
            return;
        for (int i = 0; i < SCREEN_PIXELS; i++)
            if (video[i] != CLEAR)
                c->building->display[i] = video[i];
        compose(c, (SDL_Rect){0, 0, SCREEN_WIDTH, SCREEN_HEIGHT});
        restore(c);
        break;
    case NOWHERE:
        break;
    }
}

bool capture_busy(const Capture *c)
{
    return c->drawing || c->blitting || c->separate;
}

void capture_program(Capture *c, Guest *g)
{
    c->version = NULL;
    c->building->count = 0;
    c->drawing = NOWHERE;
    c->complete = c->blitting = c->tiles_known = c->separate = false;
    SDL_LockMutex(c->lock);
    c->valid = c->fresh = false;
    SDL_UnlockMutex(c->lock);
    for (unsigned i = 0; i < SDL_arraysize(versions); i++) {
        const Version *v = &versions[i];
        if (strcmp(v->program, g->program))
            continue;
        // MOV EBX, table and MOV ESI, [picture]
        const uint8_t *code = g->mem + IMAGE_DELTA;
        if (code[v->rows - 1] != 0xbb || get16(code + v->cosine - 0x12) != 0x358b) {
            fprintf(stderr, "Unknown version of %s, no 3D\n", v->program);
            return;
        }
        memset(c->places, 0, sizeof c->places);
        for (const Mark *m = v->marks; m->place; m++)
            c->places[m->at + IMAGE_DELTA - FIRST] = m->place;
        c->version = v;
        c->pictures.objects = v->objects;
        c->pictures.quads = v->walls;
        pictures_clear(&c->pictures, c->building);
    }
}

void capture_screen(Capture *c, const uint8_t *video)
{
    if (!c->valid || c->blitting || !memcmp(video, c->expected, SCREEN_PIXELS))
        return;
    int changed = 0;
    for (int i = 0; i < SCREEN_PIXELS; i++)
        changed += video[i] != c->expected[i];
    SDL_LockMutex(c->lock);
    if (changed > SCREEN_PIXELS / 4)
        c->valid = false; // Something else than a race
    else {
        // The game wrote over its picture.
        for (int i = 0; i < SCREEN_PIXELS; i++)
            if (video[i] != c->expected[i])
                c->building->display[i] = video[i];
        memcpy(c->expected, video, SCREEN_PIXELS);
        memcpy(c->shared->display, c->building->display, SCREEN_PIXELS);
        c->fresh = true;
    }
    SDL_UnlockMutex(c->lock);
}

void capture_enable(Capture *c, bool wanted)
{
    SDL_SetAtomicInt(&c->wanted, wanted);
}

bool capture_take(Capture *c, Scene *scene, bool *fresh)
{
    SDL_LockMutex(c->lock);
    bool valid = c->valid;
    if ((*fresh = valid && c->fresh))
        copy_scene(scene, c->shared);
    c->fresh = false;
    SDL_UnlockMutex(c->lock);
    return valid;
}

Capture *capture_create(void)
{
    Capture *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->building = calloc(1, sizeof *c->building);
    c->shared = calloc(1, sizeof *c->shared);
    c->lock = SDL_CreateMutex();
    if (c->building && c->shared && c->lock)
        return c;
    capture_destroy(c);
    return NULL;
}

void capture_destroy(Capture *c)
{
    if (!c)
        return;
    SDL_DestroyMutex(c->lock);
    free(c->building);
    free(c->shared);
    free(c);
}
