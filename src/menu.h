/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "screen.h"
#include "settings.h"

/* What the host has to do after an event */
typedef enum {
    MENU_NOTHING,
    MENU_CLOSE,
    MENU_SAVE,
    MENU_LOAD,
    MENU_CHANGED, // One of the settings
    MENU_CENTER,
    MENU_MAIN, // Leave the race for the main menu of the game
    MENU_QUIT,
} MenuAction;

/* The menu of the host, painted over the picture of the game */
typedef struct {
    Settings *settings;
    bool open, headset;
    int item, stick[2];
    bool sure; // The next press does what cannot be undone.
    bool used; // The slot has a state.
    Page page; // Of that state
    char date[16], time[16];
    char message[64];
    uint64_t message_end;
    SDL_Surface *surface;
    SDL_Renderer *renderer;
} Menu;

bool menu_init(Menu *m, Settings *settings);
void menu_quit(Menu *m);
void menu_open(Menu *m);
/* Show the state in this file as that of the chosen slot. */
void menu_look(Menu *m, const char *path);
/* For all events while the menu is open */
MenuAction menu_event(Menu *m, const SDL_Event *event);
void menu_message(Menu *m, const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);
/* 320x200 RGBA pixels, or null if there is nothing to show */
const void *menu_paint(Menu *m);
