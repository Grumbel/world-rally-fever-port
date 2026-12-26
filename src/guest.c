/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "guest.h"
#include "bytes.h"
#include "exe.h"
#include "scaler.h"
#include "state.h"
#include <stdlib.h>

/* 25.175 MHz with 800 by 449 pixels, 70.09 frames per second. The vertical
   retrace starts each period. */
static const uint64_t frame_ns = 14268123, line_ns = 31778, retrace_ns = 2 * 31778;
static const uint64_t blank_ns = 49 * 31778;
static const uint32_t pit_hz = 1193182;

/* 256 bytes take 512 ns, about 140 million instructions per second. */
enum { SPEED = 512, SLOWEST = 8192, CALL_NS = 5000, KEYBOARD_VECTOR = 9 };

static uint64_t pit_ns(uint32_t count)
{
    return count * SDL_NS_PER_SECOND / pit_hz;
}

uint8_t *guest_pointer(Guest *g, const Regs *r, uint16_t segment, uint32_t offset, uint32_t size)
{
    uint32_t at = r->real ? segment * 16 + (offset & 0xffff) : dpmi_base(g, segment) + offset;
    return at < RAM_SIZE && size <= RAM_SIZE - at ? g->mem + at : NULL;
}

void guest_key(Guest *g, uint8_t scan)
{
    SDL_LockMutex(g->lock);
    if (g->key_write - g->key_read < sizeof g->keys) {
        g->keys[g->key_write++ % sizeof g->keys] = scan;
        g->down[scan & 127] = !(scan & 128);
    }
    SDL_UnlockMutex(g->lock);
}

void guest_pause(Guest *g, bool paused)
{
    SDL_SetAtomicInt(&g->paused, paused);
}

bool guest_request(Guest *g, Request request, const char *path)
{
    if (SDL_GetAtomicInt(&g->request) || SDL_GetAtomicInt(&g->reply))
        return false;
    snprintf(g->request_path, sizeof g->request_path, "%s", path ? path : "");
    SDL_SetAtomicInt(&g->request, request);
    return true;
}

bool guest_reply(Guest *g, bool *ok, char text[256])
{
    int reply = SDL_GetAtomicInt(&g->reply);
    if (!reply)
        return false;
    *ok = reply > 0;
    memcpy(text, g->reply_text, sizeof g->reply_text);
    SDL_SetAtomicInt(&g->reply, 0);
    return true;
}

void guest_quit(Guest *g)
{
    SDL_SetAtomicInt(&g->quit, 1);
}

void guest_stop(Guest *g, int result)
{
    g->done = true;
    g->result = result;
    if (g->cpu)
        uc_emu_stop(g->cpu);
}

void guest_request_irq(Guest *g, unsigned irq)
{
    g->irqs |= 1u << irq;
    g->next_event = g->now;
}

static void schedule(Guest *g)
{
    uint64_t at = g->next_frame;
    if (g->pit.due)
        at = SDL_min(at, g->pit.due);
    if (g->sound.due)
        at = SDL_min(at, g->sound.due);
    g->next_event = at;
}

bool guest_bios(Guest *g, unsigned num, Regs *r)
{
    unsigned ah = r->eax >> 8 & 255, al = r->eax & 255;
    switch (num) {
    case 0x10:
        if (ah == 0) {
            g->mode = g->mem[0x449] = al & 127;
            if (!(al & 128))
                memset(g->mem + VIDEO, 0, 0x10000);
        } else if (ah == 0x0f) {
            set_low(&r->eax, (g->mode == 0x13 ? 0x2800 : 0x5000) | g->mode);
            r->ebx &= ~0xff00u;
        } else if (ah > 3)
            return false;
        return true;
    case 0x16:
        if (ah & 1)
            r->flags |= ZERO;
        set_low(&r->eax, 0);
        return true;
    case 0x21:
        return dos_int(g, r);
    case 0x2f:
        return mscdex_int(g, r);
    case 0x31:
        return !r->real && dpmi_int(g, r);
    default:
        return false;
    }
}

static void interrupt(uc_engine *cpu, uint32_t num, void *user)
{
    Guest *g = user;
    Regs r = {.real = !g->flat};
    uint32_t eip;
    int ids[] = {UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX,    UC_X86_REG_EDX, UC_X86_REG_ESI,
                 UC_X86_REG_EDI, UC_X86_REG_ES,  UC_X86_REG_EFLAGS, UC_X86_REG_DS,  UC_X86_REG_EIP};
    void *values[] = {&r.eax, &r.ebx, &r.ecx, &r.edx, &r.esi, &r.edi, &r.es, &r.flags, &r.ds, &eip};
    uc_reg_read_batch(cpu, ids, values, 10);
    // Loops around calls measure the speed of the machine.
    g->now += CALL_NS;
    // Programs in real mode bring some handlers of their own.
    if (!g->flat && get16(g->mem + num * 4 + 2) != STUBS / 16) {
        uint16_t cs;
        uc_reg_read(cpu, UC_X86_REG_CS, &cs);
        g->resume = cs * 16 + (eip & 0xffff);
        g->vector = num;
        uc_emu_stop(cpu);
        return;
    }
    if (guest_bios(g, num, &r)) {
        uc_reg_write_batch(cpu, ids, values, 8);
        return;
    }
    fprintf(stderr, "%s: unhandled interrupt %02x at %08x EAX=%08x EBX=%08x ECX=%08x EDX=%08x\n",
            g->program, num, eip, r.eax, r.ebx, r.ecx, r.edx);
    g->failed = true;
    guest_stop(g, 1);
}

static uint8_t pit_read(Guest *g)
{
    Pit *p = &g->pit;
    if (!p->high_read) {
        uint64_t ticks = (g->now - p->start) * pit_hz / SDL_NS_PER_SECOND;
        p->latch = p->count - ticks;
    }
    p->high_read = !p->high_read;
    return p->high_read ? p->latch : p->latch >> 8;
}

static void pit_write(Guest *g, uint8_t v)
{
    Pit *p = &g->pit;
    p->high_write = !p->high_write;
    if (p->high_write) {
        p->low = v;
        return;
    }
    p->count = p->low | v << 8;
    p->count = p->count ? p->count : 65536;
    p->start = g->now;
    p->due = g->now + pit_ns(p->count);
    schedule(g);
}

/* A program that polls this port waits for an edge. */
static uint8_t video_status(Guest *g)
{
    uint64_t phase = (g->now + frame_ns - g->next_frame) % frame_ns;
    bool retrace = phase < retrace_ns;
    if (++g->status_reads > 8) {
        uint64_t edge = g->now + (retrace ? retrace_ns : frame_ns) - phase;
        g->now = g->next_event > g->now ? SDL_min(edge, g->next_event) : edge;
        g->status_reads = 0;
    }
    bool blank = phase < blank_ns || phase % line_ns > line_ns * 4 / 5;
    return retrace << 3 | blank;
}

static uint32_t in_port(uc_engine *cpu, uint32_t port, int size, void *user)
{
    Guest *g = user;
    (void)cpu;
    (void)size;
    switch (port) {
    case 0x20:
        return 0;
    case 0x21:
        return g->masks[0];
    case 0xa1:
        return g->masks[1];
    case 0x40:
        return pit_read(g);
    case 0x60:
        /* Most programs poll the controller instead of using interrupts, and
           get the last code again when nothing happened. */
        SDL_LockMutex(g->lock);
        if (g->key_read != g->key_write)
            g->scan = g->keys[g->key_read++ % sizeof g->keys];
        SDL_UnlockMutex(g->lock);
        return g->scan;
    case 0x64:
        return g->key_read != g->key_write;
    case 0x201: // No joystick. The host maps gamepads to keys.
        return 0xff;
    case 0x3c9: {
        uint8_t v = g->dac[g->dac_read];
        g->dac_read = (g->dac_read + 1) % sizeof g->dac;
        return v;
    }
    case 0x3da:
        return video_status(g);
    default:
        if (sound_port(port))
            return sound_in(&g->sound, port);
        return port < SDL_arraysize(g->ports) ? 0xff : 0;
    }
}

static void out_byte(Guest *g, uint32_t port, uint8_t v)
{
    switch (port) {
    case 0x20:
    case 0xa0:
        break;
    case 0x21:
        g->masks[0] = v;
        break;
    case 0xa1:
        g->masks[1] = v;
        break;
    case 0x40:
        pit_write(g, v);
        break;
    case 0x43:
        if (v & 0xc0)
            break;
        g->pit.high_read = false;
        if (v & 0x30) {
            g->pit.mode = v >> 1 & 7;
            g->pit.high_write = false;
            g->pit.due = 0;
        }
        break;
    case 0x3c7:
        g->dac_read = v * 3;
        break;
    case 0x3c8:
        g->dac_index = v * 3;
        break;
    case 0x3c9:
        g->dac[g->dac_index] = v & 63;
        g->dac_index = (g->dac_index + 1) % sizeof g->dac;
        break;
    default:
        if (sound_port(port)) {
            sound_out(&g->sound, port, v, g->now);
            schedule(g);
        }
    }
}

static void out_port(uc_engine *cpu, uint32_t port, int size, uint32_t value, void *user)
{
    (void)cpu;
    for (int i = 0; i < size; i++)
        out_byte(user, port + i, value >> 8 * i);
}

/* Wait for the wall clock once per frame. A few slow frames are caught up
   with. A host that stays behind makes the guest slower too, up to a point
   where time itself falls behind. */
static void pace(Guest *g)
{
    if (g->virtual_clock)
        return;
    uint64_t wall = SDL_GetTicksNS(), due = g->wall_start + (g->now - g->guest_start);
    if (wall > due + 2 * frame_ns)
        g->speed = SDL_min(g->speed + g->speed / 4, SLOWEST);
    else
        g->speed = SDL_max(g->speed - g->speed / 8, SPEED);
    if (due > wall)
        SDL_DelayPrecise(due - wall);
    else if (wall - due > 50 * SDL_NS_PER_MS) {
        g->wall_start = wall;
        g->guest_start = g->now;
    }
}

static void frame(Guest *g)
{
    g->next_frame += frame_ns;
    if (SDL_GetAtomicInt(&g->quit)) {
        guest_stop(g, 0);
        return;
    }
    if (g->mode == 0x13) {
        if (g->capture)
            capture_screen(g->capture, g->mem + VIDEO);
        SDL_LockMutex(g->screen->lock);
        memcpy(g->screen->page.pixels, g->mem + VIDEO, SCREEN_PIXELS);
        memcpy(g->screen->page.palette, g->dac, sizeof g->dac);
        g->screen->serial++;
        SDL_UnlockMutex(g->screen->lock);
    }
    if (g->frame)
        g->frame(g, g->frame_user);
    enum { FRAMES_BEFORE_PAUSE = 4 };
    if (!SDL_GetAtomicInt(&g->paused))
        g->paused_frames = 0;
    else if (g->paused_frames < FRAMES_BEFORE_PAUSE)
        g->paused_frames++;
    else {
        sound_pause(&g->sound, true);
        while (SDL_GetAtomicInt(&g->paused) && !SDL_GetAtomicInt(&g->quit) &&
               !SDL_GetAtomicInt(&g->request))
            SDL_Delay(5);
        sound_pause(&g->sound, false);
        g->wall_start = SDL_GetTicksNS();
        g->guest_start = g->now;
    }
    pace(g);
}

/* Most programs poll the keyboard. SETUP waits for its interrupt. */
static bool key_waits(Guest *g)
{
    bool handler = g->flat ? g->vectors[KEYBOARD_VECTOR].offset != STUBS
                           : get16(g->mem + KEYBOARD_VECTOR * 4 + 2) != STUBS / 16;
    if (!handler)
        return false;
    SDL_LockMutex(g->lock);
    bool waits = g->key_read != g->key_write;
    SDL_UnlockMutex(g->lock);
    return waits;
}

/* Handle what is due and pick an interrupt to deliver. */
static void events(Guest *g)
{
    if (g->pit.due && g->now >= g->pit.due) {
        g->irqs |= 1;
        // Mode 0 counts once, the others start over.
        g->pit.due = g->pit.mode ? g->pit.due + pit_ns(g->pit.count) : 0;
        if (g->pit.due && g->pit.due < g->now)
            g->pit.due = g->now + pit_ns(g->pit.count);
    }
    if (sound_tick(&g->sound, g->now))
        g->irqs |= 1u << sound_irq(&g->sound);
    if (key_waits(g))
        g->irqs |= 1u << 1;
    if (g->now >= g->next_frame)
        frame(g);
    schedule(g);
    unsigned ready = g->irqs & ~(g->masks[0] | g->masks[1] << 8);
    if (g->done || !ready)
        return;
    uint32_t flags;
    uc_reg_read(g->cpu, UC_X86_REG_EFLAGS, &flags);
    if (!(flags & INTERRUPTS)) {
        g->next_event = SDL_min(g->next_event, g->now + 1000);
        return;
    }
    unsigned irq = 0;
    while (!(ready >> irq & 1))
        irq++;
    g->irqs &= ~(1u << irq);
    g->vector = irq < 8 ? irq + 8 : irq - 8 + 0x70;
}

/* A comparison with memory that repeats itself can only end with an
   interrupt. */
static bool waits(const uint8_t *p, uint32_t size)
{
    const uint8_t *jump = p + size - 2;
    p += *p == 0x66;
    bool compare = *p == 0x38 || *p == 0x39 || *p == 0x3a || *p == 0x3b || *p == 0x80 ||
                   *p == 0x81 || *p == 0x83;
    return size >= 8 && size <= 16 && compare && (p[1] & 0xc7) == 5 && (*jump & 0xf0) == 0x70 &&
           jump[1] == (uint8_t)-size;
}

static void block(uc_engine *cpu, uint64_t pc, uint32_t size, void *user)
{
    Guest *g = user;
    g->now += size * g->speed / 256;
    if (pc == g->last_block && g->flat && waits(g->mem + pc, size) && g->next_event > g->now)
        g->now = g->next_event;
    g->last_block = pc;
    if (pc == g->scaler && pc && scaler_run(g, pc)) {
        g->moved = true;
        uc_emu_stop(cpu);
        return;
    }
    if (g->capture)
        capture_block(g->capture, g, pc);
    if (g->now >= g->next_event) {
        events(g);
        if (SDL_GetAtomicInt(&g->request) && !g->done) {
            // The capture keeps a part of the picture for itself meanwhile.
            g->serve = !g->capture || !capture_busy(g->capture);
            if (!g->serve)
                g->next_event = SDL_min(g->next_event, g->now + 1000);
        }
        if (g->vector >= 0 || g->serve) {
            g->resume = pc; // The guest has yet to run this block.
            uc_emu_stop(cpu);
            return;
        }
    }
    // Last, since a cheat must not act twice on the same block.
    if (g->cars && ((graphics_acts(pc) && graphics_block(g, pc)) ||
                    (pc >= CHEATS_BEGIN && pc < CHEATS_END && cheats_block(g, pc)))) {
        g->moved = true;
        uc_emu_stop(cpu);
    }
}

/* Called for addresses outside of the memory only. A hook that covers the
   memory would slow down every write.
   There is no memory protection. A race starts with null pointers to cars
   and reads far behind the memory, where a real bus returns ones. */
static bool open_bus(uc_engine *cpu, uc_mem_type type, uint64_t at, int size, int64_t value,
                     void *user)
{
    Guest *g = user;
    static uint8_t page[4096];
    (void)size;
    (void)value;
    if (type != UC_MEM_READ_UNMAPPED && type != UC_MEM_WRITE_UNMAPPED)
        return false;
    if (g->trace)
        fprintf(stderr, "%s: no memory at %08x\n", g->program, (unsigned)at);
    memset(page, 0xff, sizeof page);
    return uc_mem_map(cpu, at & ~4095ull, 4096, UC_PROT_READ | UC_PROT_WRITE) == UC_ERR_OK &&
           uc_mem_write(cpu, at & ~4095ull, page, sizeof page) == UC_ERR_OK;
}

static void enter_interrupt(Guest *g)
{
    uint32_t flags, esp;
    uint16_t cs, ss;
    int ids[] = {UC_X86_REG_EFLAGS, UC_X86_REG_ESP, UC_X86_REG_CS, UC_X86_REG_SS};
    void *values[] = {&flags, &esp, &cs, &ss};
    uc_reg_read_batch(g->cpu, ids, values, 4);
    unsigned vector = g->vector;
    g->vector = -1;
    if (g->flat) {
        esp -= 12;
        put32(g->mem + esp, g->resume);
        put32(g->mem + esp + 4, cs);
        put32(g->mem + esp + 8, flags);
        g->resume = g->vectors[vector].offset;
        flags &= ~INTERRUPTS;
        uc_reg_write_batch(g->cpu, ids, values, 2);
        return;
    }
    uint16_t frame[] = {flags, cs, g->resume - cs * 16};
    for (int i = 0; i < 3; i++) {
        esp = (esp & 0xffff0000) | ((esp - 2) & 0xffff);
        put16(g->mem + ss * 16 + (esp & 0xffff), frame[i]);
    }
    flags &= ~INTERRUPTS;
    cs = get16(g->mem + vector * 4 + 2);
    g->resume = cs * 16 + get16(g->mem + vector * 4);
    uc_reg_write_batch(g->cpu, ids, values, 3);
}

uc_err guest_open_cpu(Guest *g, bool flat)
{
    uc_err e = uc_open(UC_ARCH_X86, flat ? UC_MODE_32 : UC_MODE_16, &g->cpu);
    uc_hook hook;
    if (e)
        return e;
    if ((e = uc_mem_map_ptr(g->cpu, 0, RAM_SIZE, UC_PROT_ALL, g->mem)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INTR, interrupt, g, 1, 0)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INSN, in_port, g, 1, 0, UC_X86_INS_IN)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INSN, out_port, g, 1, 0, UC_X86_INS_OUT)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED,
                         open_bus, g, RAM_SIZE, UINT32_MAX)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_BLOCK, block, g, 1, 0)))
        return e;
    const uc_x86_mmr gdt = {.base = GDT, .limit = SELECTORS * 8 - 1};
    return flat ? uc_reg_write(g->cpu, UC_X86_REG_GDTR, &gdt) : UC_ERR_OK;
}

static uc_err start_cpu(Guest *g, const Program *p)
{
    uc_err e = guest_open_cpu(g, p->flat);
    if (e)
        return e;
    uint32_t flags = 0x202, esp = p->esp;
    uint16_t cs = p->cs, ss = p->ss, data = DOS_START; // The PSP
    if (p->flat) {
        cs = 8;
        ss = data = 16;
    }
    int ids[] = {UC_X86_REG_CS, UC_X86_REG_SS, UC_X86_REG_DS,  UC_X86_REG_ES,
                 UC_X86_REG_FS, UC_X86_REG_GS, UC_X86_REG_ESP, UC_X86_REG_EFLAGS};
    void *values[] = {&cs, &ss, &data, &data, &data, &data, &esp, &flags};
    return uc_reg_write_batch(g->cpu, ids, values, SDL_arraysize(ids));
}

/* The CPU stands still. */
static uc_err serve(Guest *g)
{
    uc_err e = UC_ERR_OK;
    Request request = SDL_GetAtomicInt(&g->request);
    bool ok = true;
    *g->reply_text = 0;
    if (request == RESTART) {
        g->restart = true;
        guest_stop(g, 0);
    } else if (request == SAVE_STATE)
        ok = state_save(g, g->request_path);
    else if ((ok = state_load(g, g->request_path, &e))) {
        SDL_SetAtomicInt(&g->racing, !strcmp(g->program, "ROAD.EXE"));
        if (g->capture)
            capture_program(g->capture, g);
        g->scaler = scaler_find(g);
        g->cars = cheats_find(g);
        g->paused_frames = 0;
        g->wall_start = SDL_GetTicksNS();
        g->guest_start = g->now;
    }
    if (!ok)
        snprintf(g->reply_text, sizeof g->reply_text, "%s", SDL_GetError());
    SDL_SetAtomicInt(&g->reply, ok ? 1 : -1);
    SDL_SetAtomicInt(&g->request, NO_REQUEST);
    return e;
}

int guest_run(Guest *g, const char *path)
{
    size_t size;
    uint8_t *file = dos_load(&g->dos, path, &size);
    Program p = {0};
    const char *error = "Not found";
    uint16_t segment = DOS_START + 16;
    snprintf(g->program, sizeof g->program, "%s", path);
    SDL_SetAtomicInt(&g->racing, !strcmp(path, "ROAD.EXE"));
    // The video memory carries the state of the game between programs.
    memset(g->mem, 0, VIDEO);
    memset(g->mem + IMAGE_DELTA, 0, RAM_SIZE - IMAGE_DELTA);
    if (file)
        error = exe_load(file, size, g->mem, RAM_SIZE, IMAGE_DELTA, segment, &p);
    free(file);
    if (error) {
        fprintf(stderr, "%s: %s\n", path, error);
        return -1;
    }
    if (g->trace)
        fprintf(stderr, "run %s at %.3f s\n", path, g->now / 1e9);
    dpmi_init(g);
    // The BIOS data that programs read: video mode, columns, CRTC port
    g->mem[0x449] = g->mode;
    put16(g->mem + 0x44a, 40);
    put16(g->mem + 0x463, 0x3d4);
    if (!p.flat) // The program owns all memory until it returns some.
        g->blocks[0] = (DosBlock){DOS_START, DOS_END - DOS_START, 0};
    put16(g->mem + (segment - 16) * 16 + 2, DOS_END);
    put16(g->mem + (segment - 16) * 16 + 0x2c, segment - 15);

    /* Acknowledge the interrupt and return, for vectors without a handler. */
    const uint8_t stub[] = {0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf};
    memcpy(g->mem + STUBS, stub, sizeof stub);
    for (unsigned i = 0; i < 256; i++) {
        g->vectors[i].selector = 8;
        g->vectors[i].offset = STUBS;
        put16(g->mem + i * 4, 0);
        put16(g->mem + i * 4 + 2, STUBS / 16);
    }
    g->flat = p.flat;
    g->masks[0] = 0;
    g->masks[1] = 0;
    g->irqs = 0;
    g->vector = -1;
    g->pit = (Pit){.mode = 3, .count = 65536, .start = g->now, .due = g->now + pit_ns(65536)};
    g->done = false;
    g->last_block = 0;
    sound_reset(&g->sound);
    schedule(g);

    if (g->capture)
        capture_program(g->capture, g);
    g->scaler = scaler_find(g);
    g->cars = cheats_find(g);
    g->moved = g->serve = false;
    uc_err e = start_cpu(g, &p);
    g->resume = p.flat ? p.eip : p.cs * 16 + p.eip;
    while (!e && !g->done) {
        e = uc_emu_start(g->cpu, g->resume, RAM_SIZE, 0, 0);
        if (g->done || e)
            break;
        if (g->moved) {
            g->moved = false;
            continue;
        }
        if (g->vector < 0 && !g->serve) {
            e = UC_ERR_EXCEPTION;
            break;
        }
        if (g->vector >= 0)
            enter_interrupt(g);
        if (g->serve) {
            g->serve = false;
            e = serve(g);
        }
    }
    if (e) {
        uint32_t eip = 0;
        uc_reg_read(g->cpu, UC_X86_REG_EIP, &eip);
        fprintf(stderr, "%s stopped at %08x: %s\n", g->program, eip, uc_strerror(e));
        g->failed = true;
    }
    uc_close(g->cpu);
    g->cpu = NULL;
    dos_close_all(&g->dos);
    sound_reset(&g->sound);
    if (g->trace)
        fprintf(stderr, "exit %d\n", g->result);
    return g->failed ? -1 : g->result;
}

bool guest_init(Guest *g)
{
    g->mem = SDL_aligned_alloc(4096, RAM_SIZE);
    g->lock = SDL_CreateMutex();
    if (!g->mem || !g->lock)
        return false;
    memset(g->mem, 0, RAM_SIZE);
    g->dos.drive = 2;
    g->speed = SPEED;
    g->vector = -1;
    g->scan = 0x9c; // The release of Enter, which started the game
    g->next_frame = frame_ns;
    g->wall_start = SDL_GetTicksNS();
    if (!sound_init(&g->sound, g->mem))
        fprintf(stderr, "No sound: %s\n", SDL_GetError());
    return true;
}

void guest_destroy(Guest *g)
{
    sound_destroy(&g->sound);
    dos_close_all(&g->dos);
    SDL_DestroyMutex(g->lock);
    SDL_aligned_free(g->mem);
}
