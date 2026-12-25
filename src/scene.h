/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "screen.h"

/* A picture of a race, taken apart into layers with a depth.

   Depth is stored as nearness: 64 / z, which is also the scale at which the
   game draws. It is linear across the screen on every flat surface. Zero is
   the horizon. */

enum {
    ATLAS_SIZE = 2048,
    MAX_LAYERS = 2048,
    TILE_WIDTH = 640,
    TILE_HEIGHT = 32,
    TILES = 16,
    TILE_BYTES = TILE_WIDTH * TILE_HEIGHT * TILES,
    CLEAR = 0xff, // Color number of transparent pixels
};

typedef enum {
    LAYER_SKY,
    LAYER_GROUND,
    LAYER_SHADOW,
    LAYER_ITEM,
    LAYER_PICTURE,
    LAYER_OVERLAY
} LayerKind;

/* U and V count texels from the corner of the picture. */
typedef struct {
    float x, y, nearness, u, v;
} Corner;

/* What the game drew, or for LAYER_PICTURE the picture that it scaled */
typedef struct {
    LayerKind kind;
    int x, y, width, height; // On the screen of the game before the tilt
    int u, v;                // In the atlas, or in the pictures
    float nearness[3];       // Per pixel to the right, per pixel down, and at the origin
    Corner corners[4];       // Of a picture: left and right above, then below
    int limit;               // A picture ends above this row, behind a crest.
} Layer;

/* A row of the road as the game computes it. A negative tile ends the use. */
typedef struct {
    int16_t tile[3]; // To the left, in the middle, to the right
    int16_t v, width, left, shade;
} GroundRow;

typedef struct {
    Layer layers[MAX_LAYERS]; // From back to front
    int count;
    GroundRow rows[SCREEN_HEIGHT];
    float cosine, sine;             // Of the tilt, times the scale of 250 / 256
    int border;                     // Rows missing at the top and bottom of a small picture
    uint8_t display[SCREEN_PIXELS]; // Text and gauges after the tilt
    int atlas_rows, picture_rows;   // In use
    unsigned tiles_serial, pictures_serial;
    // Large parts follow, which are only copied as far as necessary.
    uint8_t atlas[ATLAS_SIZE * ATLAS_SIZE];
    uint8_t pictures[ATLAS_SIZE * ATLAS_SIZE];
    uint8_t tiles[TILE_BYTES];
} Scene;
