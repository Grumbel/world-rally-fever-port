/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "screen.h"

/* Draws pages into the current OpenGL context, 3.3 core or ES 2.0. */
enum { DISPLAY_PAGE_UNIT, DISPLAY_PALETTE_UNIT }; // Texture units in use
bool display_init(bool es);
void display_quit(void);
void display_upload(const Page *page);
/* The 4:3 picture as large as possible */
SDL_Rect display_box(int width, int height);
void display_draw(int width, int height);
/* A picture of 320x200 RGBA pixels over the 4:3 part of the framebuffer */
void display_overlay(const void *pixels, int width, int height);
/* 320x200 RGBA pixels over the 4:3 part of the current framebuffer */
void display_overlay(const void *pixels, int width, int height);
bool display_save(const char *path, int width, int height);
