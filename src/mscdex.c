/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bytes.h"
#include "guest.h"

/* The game calls the CD driver through MSCDEX and through a file handle.
   Drive D is unit 0. */
enum { DRIVE = 3, HEADER = 0xfff0 }; // The device header lies at HEADER:0.

static bool control_input(Guest *g, uint8_t *b, uint32_t size)
{
    const Cd *cd = g->cd;
    switch (b[0]) {
    case 1: { // Location of the head
        uint32_t at = sound_cd_sector(&g->sound, g->now);
        if (size < 6)
            return false;
        put32(b + 2, b[1] ? cd_msf(at) : at);
        return true;
    }
    case 4: // Volume
        if (size < 9)
            return false;
        for (int i = 0; i < 4; i++) {
            b[1 + 2 * i] = i;
            b[2 + 2 * i] = i < 2 ? g->sound.cd_volume : 0;
        }
        return true;
    case 6: // Status: audio and data, both address formats, volume control
        if (size < 5)
            return false;
        put32(b + 1, 0x312);
        return true;
    case 7:
        if (size < 4)
            return false;
        put16(b + 2, b[1] ? CD_RAW : CD_SECTOR);
        return true;
    case 8:
        if (size < 5)
            return false;
        put32(b + 1, cd->start[cd->tracks]);
        return true;
    case 9:
        if (size < 2)
            return false;
        b[1] = 1; // Not changed
        return true;
    case 10:
        if (size < 7)
            return false;
        b[1] = 1;
        b[2] = cd->tracks;
        put32(b + 3, cd_msf(cd->start[cd->tracks]));
        return true;
    case 11:
        if (size < 7 || !b[1] || b[1] > cd->tracks)
            return false;
        put32(b + 2, cd_msf(cd->start[b[1] - 1]));
        b[6] = cd->audio[b[1] - 1] ? 0 : 0x40;
        return true;
    default:
        return false;
    }
}

bool mscdex_ioctl(Guest *g, uint8_t *buffer, uint32_t size)
{
    bool ok = size && control_input(g, buffer, size);
    if (!ok)
        fprintf(stderr, "Unsupported CD request %u\n", size ? buffer[0] : 0);
    return ok;
}

static void device_request(Guest *g, const Regs *r, uint8_t *q)
{
    bool ok = true;
    switch (q[2]) {
    case 3:
    case 12: {
        uint32_t size = get16(q + 18);
        uint8_t *b = guest_pointer(g, r, get16(q + 16), get16(q + 14), size);
        if (!b || !size)
            ok = false;
        else if (q[2] == 3)
            ok = control_input(g, b, size);
        else if (b[0] == 3 && size >= 5) // Volume of the left channel
            sound_cd_volume(&g->sound, b[2]);
        break;
    }
    case 0x84: {
        uint32_t start = get32(q + 14), count = get32(q + 18);
        if (q[13])
            start = cd_sector(start);
        if (g->trace)
            fprintf(stderr, "CD play %u + %u\n", start, count);
        sound_cd_play(&g->sound, g->cd, start, count, g->now);
        break;
    }
    case 0x85:
        sound_cd_stop(&g->sound, g->now);
        break;
    case 0x88:
        sound_cd_resume(&g->sound, g->now);
        break;
    default:
        fprintf(stderr, "Unsupported CD command %02x\n", q[2]);
        ok = false;
    }
    bool busy = sound_cd_busy(&g->sound, g->now);
    put16(q + 3, 0x100 | busy << 9 | (ok ? 0 : 0x8003));
}

bool mscdex_int(Guest *g, Regs *r)
{
    uint8_t *p;
    switch (r->eax & 0xffff) {
    case 0x1100: { // Installed. The caller pushed DADAh.
        if (!(p = guest_pointer(g, r, r->ss, r->sp, 2)) || get16(p) != 0xdada)
            return false;
        put16(p, 0xadad);
        r->eax |= 255;
        return true;
    }
    case 0x1500:
        set_low(&r->ebx, 1);
        set_low(&r->ecx, DRIVE);
        return true;
    case 0x1501:
        if (!(p = guest_pointer(g, r, r->es, r->ebx, 5)))
            return false;
        p[0] = 0;
        put16(p + 1, 0);
        put16(p + 3, HEADER);
        memcpy(g->mem + HEADER * 16 + 10, "MSCD001 ", 8);
        return true;
    case 0x150b:
        set_low(&r->ebx, 0xadad);
        set_low(&r->eax, (r->ecx & 0xffff) == DRIVE);
        return true;
    case 0x150c:
        set_low(&r->ebx, 0x0217);
        return true;
    case 0x150d:
        if (!(p = guest_pointer(g, r, r->es, r->ebx, 1)))
            return false;
        *p = DRIVE;
        return true;
    case 0x1510:
        if (!(p = guest_pointer(g, r, r->es, r->ebx, 26)))
            return false;
        device_request(g, r, p);
        set_carry(r, false);
        return true;
    default:
        return false;
    }
}
