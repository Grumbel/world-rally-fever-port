/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CD_RAW = 2352, CD_SECTOR = 2048, CD_FPS = 75, CD_PREGAP = 150 };

typedef struct {
    char path[64]; // Uppercase, separated by slashes, without a version
    uint32_t sector, size;
    bool directory;
} CdFile;

/* A cue sheet with one raw image. Track 1 has a file system, the others
   are music. Sectors count from the start of the image. */
typedef struct {
    int fd;
    int tracks;
    uint32_t start[100]; // Of each track. The last one is the lead-out.
    bool audio[100];
    CdFile *files;
    size_t count;
} Cd;

bool cd_open(Cd *cd, const char *cue);
void cd_close(Cd *cd);
const CdFile *cd_find(const Cd *cd, const char *path);
/* Returns the number of bytes read. Safe to call from any thread. */
size_t cd_read(const Cd *cd, const CdFile *file, uint32_t offset, void *out, size_t size);
/* Stereo samples of 16 bits at 44100 Hz. */
bool cd_read_audio(const Cd *cd, uint32_t sector, uint8_t out[CD_RAW]);
/* Minute, second and frame on the disc, as the driver returns them. */
uint32_t cd_msf(uint32_t sector);
uint32_t cd_sector(uint32_t msf);
