/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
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
/* Draws the picture of an eye as a screen in the room, see vr.h. */
void stereo_screen(int eye, const float clip_from_seat[16]);
/* Shows the pictures in the window. */
void stereo_show(View view, int width, int height);
