/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "exe.h"
#include "bytes.h"

enum { MAX_OBJECTS = 8, PAGE = 4096 };

typedef struct {
    uint32_t size, base, flags, page, pages;
} Object;

static const char *load_mz(const uint8_t *f, size_t size, uint8_t *mem, size_t mem_size,
                           uint16_t segment, Program *out)
{
    uint32_t header = get16(f + 8) * 16, end = get16(f + 4) * 512;
    if (get16(f + 2))
        end -= 512 - get16(f + 2);
    uint32_t base = segment * 16, relocations = get16(f + 6), table = get16(f + 24);
    if (header > end || end > size || base + (end - header) + 65536 > mem_size ||
        table + relocations * 4 > size)
        return "Truncated MZ executable";
    memcpy(mem + base, f + header, end - header);
    for (uint32_t i = 0; i < relocations; i++) {
        const uint8_t *r = f + table + i * 4;
        uint32_t at = get16(r + 2) * 16 + get16(r);
        if (at + 2 > end - header)
            return "Invalid MZ relocation";
        put16(mem + base + at, get16(mem + base + at) + segment);
    }
    *out = (Program){.eip = get16(f + 20),
                     .cs = get16(f + 22) + segment,
                     .esp = get16(f + 16),
                     .ss = get16(f + 14) + segment,
                     .end = base + (end - header) + get16(f + 10) * 16};
    return NULL;
}

const char *exe_load(const uint8_t *f, size_t size, uint8_t *mem, size_t mem_size, uint32_t delta,
                     uint16_t segment, Program *out)
{
    if (size < 64 || memcmp(f, "MZ", 2))
        return "Expected an MZ executable";
    uint32_t le = get32(f + 0x3c);
    if (get16(f + 24) < 0x40 || le > size || size - le < 0xb0 || memcmp(f + le, "LE", 2))
        return load_mz(f, size, mem, mem_size, segment, out);

    const uint8_t *h = f + le;
    size_t left = size - le;
    uint32_t pages = get32(h + 0x14), last = get32(h + 0x2c), count = get32(h + 0x44);
    uint32_t objects = get32(h + 0x40), map = get32(h + 0x48), data = get32(h + 0x80);
    uint32_t fix_pages = get32(h + 0x68), fix_records = get32(h + 0x6c);
    if (get32(h + 0x28) != PAGE || !count || count > MAX_OBJECTS || pages > 65536 ||
        objects > left || left - objects < count * 24 || map > left || left - map < pages * 4 ||
        fix_pages > left || left - fix_pages < (pages + 1) * 4 || fix_records > left)
        return "Unsupported LE header";
    Object object[MAX_OBJECTS];
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *o = h + objects + i * 24;
        object[i] = (Object){get32(o), get32(o + 4) + delta, get32(o + 8), get32(o + 12),
                             get32(o + 16)};
        if (object[i].base > mem_size || object[i].size > mem_size - object[i].base ||
            object[i].pages > (object[i].size + PAGE - 1) / PAGE ||
            (object[i].pages &&
             (!object[i].page || object[i].page + object[i].pages - 1 > pages)))
            return "Invalid LE object";
        memset(mem + object[i].base, 0, object[i].size);
        if (object[i].base + object[i].size > out->end || !i)
            out->end = object[i].base + object[i].size;
    }
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t k = 0; k < object[i].pages; k++) {
            uint32_t page = object[i].page + k, base = object[i].base + k * PAGE;
            const uint8_t *e = h + map + (page - 1) * 4;
            uint32_t index = e[0] << 16 | e[1] << 8 | e[2];
            uint32_t bytes = index == pages ? last : PAGE;
            uint32_t room = object[i].size - k * PAGE;
            if (!index || index > pages || bytes > PAGE ||
                data + (uint64_t)(index - 1) * PAGE + bytes > size)
                return "Truncated LE page";
            memcpy(mem + base, f + data + (index - 1) * PAGE, bytes < room ? bytes : room);
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t k = 0; k < object[i].pages; k++) {
            uint32_t page = object[i].page + k;
            uint32_t at = get32(h + fix_pages + (page - 1) * 4);
            uint32_t end = get32(h + fix_pages + page * 4);
            if (end > left - fix_records || at > end)
                return "Invalid LE fixup table";
            const uint8_t *p = h + fix_records + at, *stop = h + fix_records + end;
            while (p < stop) {
                // Internal references to a single 32-bit offset are all there is.
                if (stop - p < 7 || p[0] != 7 || (p[1] & ~0x50))
                    return "Unsupported LE fixup";
                bool wide_object = p[1] & 0x40, wide = p[1] & 0x10;
                if (stop - p < 7 + wide_object + 2 * wide)
                    return "Truncated LE fixup";
                int64_t where = (int64_t)object[i].base + k * PAGE + (int16_t)get16(p + 2);
                p += 4;
                uint32_t target = wide_object ? get16(p) : *p;
                p += 1 + wide_object;
                uint32_t offset = wide ? get32(p) : get16(p);
                p += 2 + 2 * wide;
                if (!target || target > count || where < object[i].base ||
                    where + 4 > (int64_t)object[i].base + object[i].size)
                    return "Invalid LE fixup";
                put32(mem + where, object[target - 1].base + offset);
            }
        }
    }
    uint32_t code = get32(h + 0x18), stack = get32(h + 0x20);
    if (!code || code > count || !stack || stack > count)
        return "Invalid LE entry point";
    out->flat = true;
    out->eip = object[code - 1].base + get32(h + 0x1c);
    out->esp = object[stack - 1].base + get32(h + 0x24);
    out->cs = out->ss = 0;
    return NULL;
}
