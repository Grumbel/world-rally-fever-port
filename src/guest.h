/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "capture.h"
#include "cd.h"
#include "cheats.h"
#include "cpu.h"
#include "dos.h"
#include "graphics.h"
#include "regs.h"
#include "screen.h"
#include "sound.h"
#include <SDL3/SDL.h>

/* The programs are linked at 64 KiB. They move up by IMAGE_DELTA, which
   leaves the first megabyte to DOS and the video memory. */
enum {
    RAM_SIZE = 0x3000000,
    DOS_START = 0x1000, // Paragraphs
    DOS_END = 0x9f00,
    VIDEO = 0xa0000,
    GDT = 0xf0000,
    STUBS = 0xf8000,
    IMAGE_DELTA = 0x1000000,
    HEAP = 0x2000000,
    HEAP_SIZE = RAM_SIZE - HEAP,
    SELECTORS = 64,
};

typedef struct {
    uint32_t base, limit;
    uint16_t rights;
    bool used;
} Selector;

typedef struct {
    uint16_t start, size; // Paragraphs
    uint16_t selector;
} DosBlock;

typedef struct {
    uint64_t start, due; // Guest time, due is zero without an interrupt
    uint32_t count;
    uint16_t latch;
    uint8_t mode, low;
    bool high_write, high_read;
} Pit;

/* What RALLY.EXE keeps in memory between the programs, see launcher.c. */
enum { LAUNCHER_STATE = 219 };
typedef struct {
    unsigned part, demo, track;
    uint8_t state[LAUNCHER_STATE];
} Launcher;

/* What the window asks of the guest. RESTART leads to the main menu. */
typedef enum { NO_REQUEST, SAVE_STATE, LOAD_STATE, RESTART } Request;

typedef struct Guest {
    uc_engine *cpu;
    uint8_t *mem;
    Dos dos;
    Cd *cd;
    Sound sound;
    Screen *screen;
    Capture *capture; // May be null
    bool trace;
    uint32_t speed; // Nanoseconds per 256 bytes of code
    bool virtual_clock;
    uint64_t wall_start, guest_start;
    bool moved; // The host replaced code, and execution continues at resume.
    bool serve; // The CPU stopped for a request.

    Launcher launcher;
    char program[128];

    /* The rest of the machine up to its end is part of a saved state.

       The guest has its own clock in nanoseconds. It advances with the code
       that runs and jumps ahead while a program waits. Once per frame it
       waits for the wall clock, unless the run is virtual. */
    uint64_t now, next_event, next_frame;
    bool flat;
    uint32_t resume, last_block;
    uint32_t scaler; // Code that the host replaces, or zero
    unsigned status_reads;
    uint8_t mode, scan, masks[2], ports[1024];
    uint8_t dac[768];
    unsigned dac_index, dac_read;
    Pit pit;
    unsigned irqs; // Requested
    int vector;    // To enter, or -1
    struct {
        uint16_t selector;
        uint32_t offset;
    } vectors[256];
    Selector selectors[SELECTORS];
    DosBlock blocks[32];
    uint32_t heap;
    char machine_end;

    bool done, failed, restart;
    uint32_t cars;    // Of a race with cheats, or zero
    bool crashed;     // The player, in the last frame
    unsigned unarmed; // Frames since the player had a weapon
    SDL_AtomicInt cheats[CHEATS], graphics[GRAPHICS];
    int result;
    SDL_AtomicInt racing;

    SDL_Mutex *lock;
    uint8_t keys[64]; // Scan codes for port 60h
    unsigned key_read, key_write;
    bool down[128]; // Keys that the guest knows or will read as pressed
    SDL_AtomicInt quit, paused, request, reply;
    char request_path[1200], reply_text[256];
    unsigned paused_frames;

    /* Called once per frame on the thread of the guest. */
    void (*frame)(struct Guest *guest, void *user);
    void *frame_user;
} Guest;

bool guest_init(Guest *g);
void guest_destroy(Guest *g);
/* Run a program from drive C and return its exit code, or -1. */
int guest_run(Guest *g, const char *path);
/* Thread-safe. A set top bit releases the key. */
void guest_key(Guest *g, uint8_t scan);
void guest_quit(Guest *g);
void guest_stop(Guest *g, int result);
/* Thread-safe. The guest shows a few more frames before it pauses, so that a
   change of the view has a picture. */
void guest_pause(Guest *g, bool paused);
/* Thread-safe. The path is that of a saved state. Returns false if the guest
   is busy with another request. */
bool guest_request(Guest *g, Request request, const char *path);
/* The result of a finished request, with a text that may be empty. */
bool guest_reply(Guest *g, bool *ok, char text[256]);
/* An engine for the memory, without a program */
uc_err guest_open_cpu(Guest *g, bool flat);
/* Host address of size bytes at a guest address, or a null pointer. */
uint8_t *guest_pointer(Guest *g, const Regs *r, uint16_t segment, uint32_t offset, uint32_t size);
void guest_request_irq(Guest *g, unsigned irq);

/* dpmi.c */
void dpmi_init(Guest *g);
bool dpmi_int(Guest *g, Regs *r);
uint32_t dpmi_base(const Guest *g, uint16_t selector);
uint16_t dos_allocate(Guest *g, uint16_t paragraphs, uint16_t *largest);
bool dos_release(Guest *g, uint16_t segment);
/* Returns the largest possible size. The block changes only if it fits. */
uint16_t dos_resize(Guest *g, uint16_t segment, uint16_t paragraphs);
/* guest.c */
bool guest_bios(Guest *g, unsigned num, Regs *r);
/* mscdex.c */
bool mscdex_int(Guest *g, Regs *r);
bool mscdex_ioctl(Guest *g, uint8_t *buffer, uint32_t size);
