/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sound.h"
#include "bytes.h"
#include "startup_report.h"
#include <stdio.h>

enum { BASE = 0x220, CD_RATE = 44100, LOW_MEMORY = 0x100000 };

/* Effects start with this much silence, so a late frame leaves no gap. */
static const unsigned lead_ms = 30, limit_ms = 120;

/* SDL holds the lock of the stream. */
static void SDLCALL play_cd(void *user, SDL_AudioStream *stream, int bytes, int total)
{
    (void)total;
    Sound *s = user;
    uint8_t sector[CD_RAW];
    while (bytes > 0) {
        SDL_LockMutex(s->lock);
        bool play = s->cd_playing && s->cd_next < s->cd_end;
        uint32_t at = play ? s->cd_next++ : 0;
        const Cd *cd = s->cd;
        SDL_UnlockMutex(s->lock);
        if (!play || !cd_read_audio(cd, at, sector) ||
            !SDL_PutAudioStreamData(stream, sector, sizeof sector))
            return;
        bytes -= sizeof sector;
    }
}

bool sound_init(Sound *s, const uint8_t *mem)
{
    s->mem = mem;
    s->cd_volume = 255;
    s->music_gain = s->effects_gain = 1;
    s->lock = SDL_CreateMutex();
    sound_reset(s);
    s->device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    if (!s->device)
        return false;
    report_audio(s->device);
    const SDL_AudioSpec cd = {SDL_AUDIO_S16LE, 2, CD_RATE};
    const SDL_AudioSpec effects = {SDL_AUDIO_U8, 1, 22050};
    s->music = SDL_CreateAudioStream(&cd, NULL);
    s->effects = SDL_CreateAudioStream(&effects, NULL);
    return s->music && s->effects && SDL_SetAudioStreamGetCallback(s->music, play_cd, s) &&
           SDL_BindAudioStream(s->device, s->music) && SDL_BindAudioStream(s->device, s->effects);
}

void sound_destroy(Sound *s)
{
    SDL_DestroyAudioStream(s->music);
    SDL_DestroyAudioStream(s->effects);
    if (s->device)
        SDL_CloseAudioDevice(s->device);
    SDL_DestroyMutex(s->lock);
}

void sound_reset(Sound *s)
{
    s->playing = false;
    s->due = 0;
    s->wanted = s->given = 0;
    s->reply_read = s->reply_write = 0;
    s->rate = 22050;
    s->block = 1;
    if (!s->mixer[0x80]) { // Interrupt 5 and DMA channels 1 and 5
        s->mixer[0x80] = 2;
        s->mixer[0x81] = 0x22;
    }
    if (s->effects)
        SDL_ClearAudioStream(s->effects);
}

unsigned sound_irq(const Sound *s)
{
    switch (s->mixer[0x80]) {
    case 1:
        return 2;
    case 4:
        return 7;
    case 8:
        return 10;
    default:
        return 5;
    }
}

static unsigned sample_bytes(const Sound *s)
{
    return (s->wide ? 2 : 1) * (s->stereo ? 2 : 1);
}

static bool constant(const uint8_t *data, uint32_t size)
{
    return size <= 4 || !memcmp(data, data + 4, size - 4);
}

/* Queue the block that the card has fetched since the last interrupt. */
static void queue_block(Sound *s)
{
    const DmaChannel *d = &s->dma[s->channel];
    bool words = s->channel > 3;
    uint32_t base = words ? (d->page & 0xfe) << 16 | d->address << 1 : d->page << 16 | d->address;
    uint32_t size = (d->count + 1u) << words;
    uint32_t left = s->block * sample_bytes(s);
    if (base + size > LOW_MEMORY)
        return;
    if (s->effects) {
        const SDL_AudioSpec spec = {s->wide   ? SDL_AUDIO_S16LE
                                    : s->sign ? SDL_AUDIO_S8
                                              : SDL_AUDIO_U8,
                                    s->stereo ? 2 : 1, s->rate};
        int rate = s->rate * sample_bytes(s), queued = SDL_GetAudioStreamQueued(s->effects);
        SDL_SetAudioStreamFormat(s->effects, &spec, NULL);
        if (queued > (int)(rate * limit_ms / 1000)) // The clocks drift apart.
            SDL_ClearAudioStream(s->effects), queued = 0;
        if (!queued) {
            uint8_t silence[1024];
            memset(silence, SDL_GetSilenceValueForFormat(spec.format), sizeof silence);
            for (unsigned n = rate * lead_ms / 1000 & ~3u; n;) {
                unsigned part = SDL_min(n, sizeof silence);
                SDL_PutAudioStreamData(s->effects, silence, part);
                n -= part;
            }
        }
    }
    while (left) {
        s->position %= size;
        uint32_t part = SDL_min(left, size - s->position);
        const uint8_t *data = s->mem + base + s->position;
        if (s->effects && constant(data, part)) {
            // The game starts the card before it has mixed anything. The
            // lowest level in the buffer would be a loud thump.
            uint8_t silence[1024];
            memset(silence, s->wide || s->sign ? 0 : 0x80, sizeof silence);
            for (uint32_t i = 0; i < part; i += sizeof silence)
                SDL_PutAudioStreamData(s->effects, silence, SDL_min(part - i, sizeof silence));
        } else if (s->effects)
            SDL_PutAudioStreamData(s->effects, data, part);
        s->position += part;
        left -= part;
    }
}

static void start(Sound *s, uint64_t now)
{
    s->playing = true;
    s->position = 0;
    s->due = now + s->block * SDL_NS_PER_SECOND / s->rate;
}

bool sound_tick(Sound *s, uint64_t now)
{
    if (!s->due || now < s->due)
        return false;
    if (s->playing)
        queue_block(s);
    if (s->repeat && s->playing) {
        s->due += s->block * SDL_NS_PER_SECOND / s->rate;
    } else {
        s->playing = false;
        s->due = 0;
    }
    return true;
}

static void reply(Sound *s, uint8_t value)
{
    s->reply[s->reply_write++ % sizeof s->reply] = value;
}

/* The game enables channels 0, 1 and 3 at once, but programs only one. Words
   go through a byte channel if no word channel is enabled. */
static unsigned pick_channel(const Sound *s)
{
    static const uint8_t order[] = {5, 6, 7, 1, 0, 3};
    for (unsigned i = s->wide ? 0 : 3; i < sizeof order; i++)
        if (s->mixer[0x81] >> order[i] & 1 && s->dma[order[i]].count)
            return order[i];
    return 1;
}

static void execute(Sound *s, uint64_t now)
{
    const uint8_t *a = s->arguments;
    uint8_t c = s->command;
    if (c >= 0xb0 && c < 0xd0) { // SB16: Bx has 16 bits, Cx has 8
        s->wide = c < 0xc0;
        s->sign = a[0] & 0x10;
        s->stereo = a[0] & 0x20;
        s->repeat = c & 4;
        s->block = (get16(a + 1) + 1) / (s->stereo ? 2 : 1);
        s->channel = pick_channel(s);
        start(s, now);
        return;
    }
    switch (c) {
    case 0x14:
    case 0x1c:
    case 0x90:
    case 0x91:
        if (c == 0x14)
            s->block = get16(a) + 1;
        s->wide = s->sign = false;
        s->stereo = s->mixer[0x0e] & 2;
        s->repeat = c == 0x1c || c == 0x90;
        s->channel = 1;
        if (s->stereo)
            s->block /= 2;
        start(s, now);
        break;
    case 0x40:
        s->rate = 1000000 / (256 - a[0]);
        break;
    case 0x41:
    case 0x42:
        s->rate = SDL_clamp(a[0] << 8 | a[1], 4000, 48000);
        break;
    case 0x48:
        s->block = get16(a) + 1;
        break;
    case 0xd0:
    case 0xd5:
        s->due = 0;
        break;
    case 0xd4:
    case 0xd6:
        if (s->playing)
            s->due = now + s->block * SDL_NS_PER_SECOND / s->rate;
        break;
    case 0xd9:
    case 0xda:
        s->repeat = false;
        break;
    case 0xe0:
        reply(s, ~a[0]);
        break;
    case 0xe1:
        reply(s, 4);
        reply(s, 5);
        break;
    case 0x10: // Direct output and the speaker switch
    case 0xd1:
    case 0xd3:
        break;
    default:
        fprintf(stderr, "Unsupported Sound Blaster command %02x\n", c);
    }
}

static unsigned argument_count(uint8_t command)
{
    if (command >= 0xb0 && command < 0xd0)
        return 3;
    switch (command) {
    case 0x10:
    case 0x40:
    case 0xe0:
        return 1;
    case 0x14:
    case 0x41:
    case 0x42:
    case 0x48:
        return 2;
    default:
        return 0;
    }
}

static const uint8_t page_ports[8] = {0x87, 0x83, 0x81, 0x82, 0x8f, 0x8b, 0x89, 0x8a};

bool sound_port(unsigned port)
{
    return (port >= BASE && port < BASE + 16) || port < 0x10 || (port >= 0xc0 && port < 0xe0) ||
           (port > 0x80 && port < 0x90);
}

uint8_t sound_in(Sound *s, unsigned port)
{
    switch (port) {
    case BASE + 5:
        return s->mixer[s->mixer_index];
    case BASE + 0xa:
        return s->reply_read != s->reply_write ? s->reply[s->reply_read++ % sizeof s->reply] : 0xff;
    case BASE + 0xc: // Ready for a command
        return 0x7f;
    case BASE + 0xe:
        return s->reply_read != s->reply_write ? 0xff : 0x7f;
    default:
        return 0xff;
    }
}

void sound_out(Sound *s, unsigned port, uint8_t v, uint64_t now)
{
    bool words = port >= 0xc0;
    unsigned r = words && port < 0xe0 ? (port - 0xc0) / 2 : port;
    if (port < 0x10 || (port >= 0xc0 && port < 0xe0)) {
        if (r < 8) {
            DmaChannel *d = &s->dma[r / 2 + 4 * words];
            uint16_t *half = r & 1 ? &d->count : &d->address;
            *half = s->flip[words] ? (*half & 0x00ff) | v << 8 : (*half & 0xff00) | v;
            s->flip[words] = !s->flip[words];
        } else if (r == 12)
            s->flip[words] = false;
        return;
    }
    if (port < 0x90) {
        for (int i = 0; i < 8; i++)
            if (page_ports[i] == port)
                s->dma[i].page = v;
        return;
    }
    switch (port) {
    case BASE + 4:
        s->mixer_index = v;
        break;
    case BASE + 5:
        s->mixer[s->mixer_index] = v;
        break;
    case BASE + 6:
        if (s->reset == 1 && !v) {
            sound_reset(s);
            reply(s, 0xaa);
        }
        s->reset = v;
        break;
    case BASE + 0xc:
        if (s->given < s->wanted)
            s->arguments[s->given++] = v;
        else {
            s->command = v;
            s->given = 0;
            s->wanted = argument_count(v);
        }
        if (s->given == s->wanted) {
            s->given = s->wanted = 0;
            execute(s, now);
        }
        break;
    }
}

static uint32_t cd_position(const Sound *s, uint64_t now)
{
    uint64_t at = s->cd_start;
    if (s->cd_playing)
        at += (now - s->cd_since) * CD_FPS / SDL_NS_PER_SECOND;
    return SDL_min(at, s->cd_end);
}

void sound_cd_play(Sound *s, const Cd *cd, uint32_t start, uint32_t count, uint64_t now)
{
    uint32_t end = cd->start[cd->tracks];
    SDL_LockMutex(s->lock);
    s->cd = cd;
    s->cd_start = s->cd_next = SDL_min(start, end);
    s->cd_end = s->cd_start + SDL_min(count, end - s->cd_start);
    s->cd_since = now;
    s->cd_playing = true;
    SDL_UnlockMutex(s->lock);
    if (s->music)
        SDL_ClearAudioStream(s->music);
}

void sound_cd_stop(Sound *s, uint64_t now)
{
    SDL_LockMutex(s->lock);
    s->cd_start = s->cd_next = cd_position(s, now);
    s->cd_playing = false;
    SDL_UnlockMutex(s->lock);
    if (s->music)
        SDL_ClearAudioStream(s->music);
}

void sound_cd_resume(Sound *s, uint64_t now)
{
    SDL_LockMutex(s->lock);
    if (s->cd && !s->cd_playing) {
        s->cd_playing = true;
        s->cd_since = now;
    }
    SDL_UnlockMutex(s->lock);
}

bool sound_cd_busy(Sound *s, uint64_t now)
{
    return s->cd_playing && cd_position(s, now) < s->cd_end;
}

uint32_t sound_cd_sector(Sound *s, uint64_t now)
{
    return cd_position(s, now);
}

/* Without the lock, which play_cd takes while SDL holds that of the stream */
static void apply_gain(Sound *s)
{
    if (s->music)
        SDL_SetAudioStreamGain(s->music, s->cd_volume / 255.0f * s->music_gain);
    if (s->effects)
        SDL_SetAudioStreamGain(s->effects, s->effects_gain);
}

void sound_cd_volume(Sound *s, uint8_t volume)
{
    s->cd_volume = volume;
    apply_gain(s);
}

void sound_gain(Sound *s, float music, float effects)
{
    s->music_gain = music;
    s->effects_gain = effects;
    apply_gain(s);
}

void sound_pause(Sound *s, bool paused)
{
    if (s->device && paused)
        SDL_PauseAudioDevice(s->device);
    else if (s->device)
        SDL_ResumeAudioDevice(s->device);
}

void sound_save(Sound *s, uint8_t out[SOUND_STATE])
{
    SDL_LockMutex(s->lock);
    memcpy(out, s->dma, SOUND_STATE);
    SDL_UnlockMutex(s->lock);
}

void sound_load(Sound *s, const uint8_t in[SOUND_STATE], const Cd *cd, uint64_t now)
{
    SDL_LockMutex(s->lock);
    memcpy(s->dma, in, SOUND_STATE);
    s->cd = cd;
    // Never behind the end of the image, whatever the file says
    s->cd_end = SDL_min(s->cd_end, cd->start[cd->tracks]);
    s->cd_next = cd_position(s, now);
    s->channel &= 7;
    s->rate = SDL_clamp(s->rate, 4000, 48000);
    SDL_UnlockMutex(s->lock);
    if (s->music)
        SDL_ClearAudioStream(s->music);
    if (s->effects)
        SDL_ClearAudioStream(s->effects);
    apply_gain(s);
}
