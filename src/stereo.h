/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "scene.h"

typedef enum { VIEW_ORIGINAL, VIEW_NATIVE, VIEW_SIDE_BY_SIDE, VIEW_ANAGLYPH, VIEWS } View;

/* Draws scenes for each eye into the current OpenGL context. */
bool stereo_init(bool es);
void stereo_quit(void);
void stereo_upload(const Scene *scene);
/* That of the page given to display_upload */
void stereo_palette(const uint8_t palette[768]);
/* Renders the picture of an eye, or both with an eye of 0. Without a scene it is
   the last page of display_upload. Parallax moves the horizon by as many
   pixels of the game to the side of the eye. */
enum { LEFT_EYE = -1, BOTH_EYES, RIGHT_EYE };
void stereo_render(int eye, bool scene, float parallax, int width, int height);
/* Draws 320x200 RGBA pixels over the picture of an eye. */
void stereo_overlay(int eye, const void *pixels);
/* Draws the picture of an eye as a screen in the room, see vr.h. */
void stereo_screen(int eye, const float clip_from_seat[16]);
/* The part of the window for the pictures: 4:3, or up to 21:9 if wide. A race
   shows more at the sides there, everything else stays in the middle. */
SDL_Rect stereo_box(int width, int height, bool wide);
/* Shows the pictures in the window. */
void stereo_show(View view, bool wide, int width, int height);
