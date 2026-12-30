/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cd.h"
#include <SDL3/SDL.h>

/* One channel of the DMA controllers. Words count on channels 4 to 7. */
typedef struct {
    uint16_t address, count;
    uint8_t page;
} DmaChannel;

/* A Sound Blaster 16 at 220h that plays the effects, and the music of the
   CD. Times are those of the guest. */
typedef struct {
    SDL_AudioDeviceID device;
    SDL_AudioStream *effects, *music;
    const uint8_t *mem;
    const Cd *cd;
    SDL_Mutex *lock;
    float music_gain, effects_gain; // Chosen by the player

    /* The rest is part of a saved state. */
    DmaChannel dma[8];
    bool flip[2];

    uint8_t reset, command, arguments[3], reply[16], mixer_index, mixer[256];
    unsigned wanted, given, reply_read, reply_write;
    unsigned rate, block; // Samples per second and per interrupt
    bool wide, sign, stereo, repeat, playing;
    unsigned channel;
    uint32_t position; // In the DMA buffer in bytes
    uint64_t due;      // Next interrupt, or zero

    uint8_t cd_volume;
    bool cd_playing;
    uint32_t cd_start, cd_end;
    uint64_t cd_since;
    uint32_t cd_next; // Sector the audio thread reads next
} Sound;

bool sound_init(Sound *s, const uint8_t *mem);
void sound_destroy(Sound *s);
void sound_reset(Sound *s);
/* Thread-safe. From 0 to 1. */
void sound_gain(Sound *s, float music, float effects);
void sound_pause(Sound *s, bool paused);
/* The state from dma on, as bytes. Loading continues the music at its place. */
enum { SOUND_STATE = sizeof(Sound) - offsetof(Sound, dma) };
void sound_save(Sound *s, uint8_t out[SOUND_STATE]);
void sound_load(Sound *s, const uint8_t in[SOUND_STATE], const Cd *cd, uint64_t now);
bool sound_port(unsigned port);
uint8_t sound_in(Sound *s, unsigned port);
void sound_out(Sound *s, unsigned port, uint8_t value, uint64_t now);
/* Plays the next block once due. Returns true to interrupt the guest. */
bool sound_tick(Sound *s, uint64_t now);
unsigned sound_irq(const Sound *s);

void sound_cd_play(Sound *s, const Cd *cd, uint32_t start, uint32_t count, uint64_t now);
void sound_cd_stop(Sound *s, uint64_t now);
void sound_cd_resume(Sound *s, uint64_t now);
bool sound_cd_busy(Sound *s, uint64_t now);
uint32_t sound_cd_sector(Sound *s, uint64_t now);
void sound_cd_volume(Sound *s, uint8_t volume);
