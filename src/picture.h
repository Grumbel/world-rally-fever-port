/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "scene.h"

typedef struct Guest Guest;

/* The pictures from which the game scales the objects of a race. They stay
   in the scene, so each is only read once. */
typedef struct {
    uint32_t objects, quads; // Distance of the code from that in ROLLING.EXE
    struct {
        uint64_t key;
        int16_t u, v, width, height;
    } known[2048];
    int count, shelf, shelf_x, shelf_height;
} Pictures;

void pictures_clear(Pictures *p, Scene *scene);
/* Make room before a frame. Its layers must not move. */
void pictures_begin(Pictures *p, Scene *scene);
/* Fill in where the game has just drawn an item, and the picture of it. An
   item is a type, X, Y and Z. Returns false if that is unknown. */
bool picture_find(Pictures *p, Scene *scene, const Guest *g, const int16_t item[4], Layer *l);
/* The same for an item that the game left out because it is beside or above
   the screen. Returns false if it has another reason, such as a hill. */
bool picture_outside(Pictures *p, Scene *scene, const Guest *g, const int16_t item[4], Layer *l);
/* The same for a roadside object or a wall that the game never lists because
   it is too close. Only things that are completely beside its screen count. */
bool picture_beside(Pictures *p, Scene *scene, const Guest *g, const int16_t item[4], Layer *l);
/* A part of the picture is beside or above the screen. */
bool picture_reaches_out(const Layer *l);
/* The name of a driver is drawn above this item. */
bool picture_named(const int16_t item[4]);
/* The picture has something near the middle of a pixel of the game. */
bool picture_covers(const Scene *scene, const Layer *l, int x, int y);
