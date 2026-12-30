/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "screen.h"
#include "settings.h"

/* What the host has to do after an event */
typedef enum {
    MENU_NOTHING,
    MENU_CLOSE,
    MENU_SAVE, // The chosen state
    MENU_LOAD,
    MENU_CHANGED, // One of the settings
    MENU_CENTER,
    MENU_MAIN, // Leave the race for the main menu of the game
    MENU_QUIT,
} MenuAction;

/* States are numbered. F5 and F9 have one of their own. */
enum { QUICK_SAVE = 0, LAST_SAVE = 99 };

typedef enum { MENU_MAIN_PAGE, MENU_SAVE_PAGE, MENU_LOAD_PAGE, MENU_CHEAT_PAGE, MENU_GRAPHICS_PAGE } MenuPage;

/* The menu of the host, painted over the picture of the game */
typedef struct {
    Settings *settings;
    const char *saves; // Directory of the states
    bool open, headset;
    MenuPage at;
    int item, stick[2];
    bool sure;  // The next press does what cannot be undone.
    int chosen; // Number of the state for MENU_SAVE and MENU_LOAD
    struct {
        int number;
        SDL_Time time;
    } states[LAST_SAVE + 1]; // The newest first
    int count;
    bool readable; // The state at the cursor has a picture.
    Page page;
    char message[64];
    uint64_t message_end;
    SDL_Surface *surface;
    SDL_Renderer *renderer;
} Menu;

bool menu_init(Menu *m, Settings *settings, const char *saves);
void menu_quit(Menu *m);
void menu_open(Menu *m);
/* Look for states again. */
void menu_refresh(Menu *m);
void menu_path(const Menu *m, int number, char path[1200]);
/* Such as "Save 3" */
void menu_name(int number, char name[16]);
/* For all events while the menu is open */
MenuAction menu_event(Menu *m, const SDL_Event *event);
void menu_message(Menu *m, const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);
/* 320x200 RGBA pixels, or null if there is nothing to show */
const void *menu_paint(Menu *m);
