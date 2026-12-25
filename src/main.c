/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "bytes.h"
#include "display.h"
#include "guest.h"
#include "input.h"
#include "launcher.h"
#include "replay.h"
#include "stereo.h"
#include "vr.h"
#include <epoxy/gl.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>

/* Sound cards in SETUP.CFG */
enum { SB_PRO = 0x21, SB_16 = 0x22 };

typedef struct {
    uint64_t ms;
    const char *path;
} Snapshot;

typedef struct {
    Guest guest;
    Cd cd;
    Screen screen;
    Input input;
    Replay replay;
    LauncherOptions options;
    bool replayed; // Ignore the devices
    Snapshot captures[64];
    int capture, capture_count;
    SDL_Window *window;
    SDL_GLContext gl;
    SDL_Gamepad *gamepad;
    int width, height;
    bool es, headless, narrow;
    View view;
    bool in_vr;
    Vr *vr;
    float depth; // Parallax of the horizon in pixels of the game
    const char *screenshot;
    int result;
    SDL_AtomicInt finished;
} Host;

/* On the thread of the guest */
static void frame(Guest *g, void *user)
{
    Host *h = user;
    uint64_t ms = g->now / SDL_NS_PER_MS;
    if (*g->dos.last) {
        replay_opened(&h->replay, g->dos.last, ms);
        *g->dos.last = 0;
    }
    for (SDL_Event e; replay_poll(&h->replay, ms, &e);)
        input_event(&h->input, &e);
    while (h->capture < h->capture_count && ms >= h->captures[h->capture].ms) {
        // This thread is the only one that writes the page.
        if (!page_save(&h->screen.page, h->captures[h->capture].path)) {
            fprintf(stderr, "Cannot save the picture: %s\n", SDL_GetError());
            g->failed = true;
        }
        if (++h->capture == h->capture_count)
            guest_quit(g);
    }
}

static int SDLCALL guest_thread(void *user)
{
    Host *h = user;
    h->result = launcher_run(&h->guest, &h->options);
    SDL_SetAtomicInt(&h->finished, 1);
    return h->result;
}

static bool open_window(Host *h)
{
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        h->es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, h->es ? 2 : 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, h->es ? 0 : 3);
    h->window =
        SDL_CreateWindow("World Rally Fever", h->width, h->height,
                         SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!h->window || !(h->gl = SDL_GL_CreateContext(h->window)))
        return false;
    SDL_GL_SetSwapInterval(1);
    return (display_init(h->es) && stereo_init(h->es)) || SDL_SetError("Cannot set up OpenGL");
}

/* Use one gamepad at a time. SDL only sends input from open ones. */
static void gamepad_device(Host *h, const SDL_Event *e)
{
    if (e->type == SDL_EVENT_GAMEPAD_REMOVED && h->gamepad &&
        e->gdevice.which == SDL_GetGamepadID(h->gamepad)) {
        SDL_CloseGamepad(h->gamepad);
        h->gamepad = NULL;
    } else if (e->type != SDL_EVENT_GAMEPAD_ADDED)
        return;
    int count = 0;
    SDL_JoystickID *ids = h->gamepad ? NULL : SDL_GetGamepads(&count);
    for (int i = 0; i < count && !h->gamepad; i++)
        h->gamepad = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
}

static const char *const view_names[VIEWS] = {"original", "native", "side-by-side", "anaglyph"};

/* Draw the latest page or scene into the window. */
static void draw(Host *h, const Page *page, int width, int height)
{
    static Scene scene;
    View view = h->view;
    bool fresh = false, race = view && capture_take(h->guest.capture, &scene, &fresh);
    display_upload(page);
    stereo_palette(page->palette);
    if (fresh)
        stereo_upload(&scene);
    if (!view) {
        display_draw(width, height);
        return;
    }
    SDL_Rect box = stereo_box(width, height, !h->narrow);
    bool stereo = view != VIEW_NATIVE;
    for (int eye = stereo ? LEFT_EYE : BOTH_EYES; eye <= stereo; eye += 2)
        stereo_render(eye, race, h->depth, box.w, box.h);
    stereo_show(view, !h->narrow, width, height);
}

static void draw_screen(void *user, int eye, const float clip_from_seat[16])
{
    (void)user;
    stereo_screen(eye, clip_from_seat);
}

/* Show the page or scene in the headset, and one eye of it in the window. */
static void draw_vr(Host *h, const Page *page, bool turned, int width, int height)
{
    static Scene scene;
    enum { WIDTH = 1600, HEIGHT = 1200 };
    bool fresh = false, race = capture_take(h->guest.capture, &scene, &fresh);
    if (fresh)
        stereo_upload(&scene);
    // The head moves more often than the game draws.
    if (fresh || turned) {
        display_upload(page);
        stereo_palette(page->palette);
        for (int eye = LEFT_EYE; eye <= RIGHT_EYE; eye += 2)
            stereo_render(eye, race, h->depth, WIDTH, HEIGHT);
    }
    switch (vr_frame(h->vr, draw_screen, h)) {
    case VR_LOST:
        fprintf(stderr, "VR: %s\n", SDL_GetError());
        vr_destroy(h->vr);
        h->vr = NULL;
        SDL_GL_SetSwapInterval(1);
        capture_enable(h->guest.capture, h->view);
        return;
    case VR_IDLE:
        SDL_Delay(10);
        break;
    case VR_HIDDEN:
    case VR_FRAME:
        break;
    }
    vr_mirror(h->vr, width, height);
}

static void window_loop(Host *h)
{
    static Page page;
    unsigned shown = 0;
    int width = 0, height = 0;
    while (!SDL_GetAtomicInt(&h->finished)) {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            gamepad_device(h, &e);
            if (e.type == SDL_EVENT_QUIT)
                guest_quit(&h->guest);
            else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_RETURN &&
                     e.key.mod & SDL_KMOD_ALT) {
                if (!e.key.repeat)
                    SDL_SetWindowFullscreen(
                        h->window, !(SDL_GetWindowFlags(h->window) & SDL_WINDOW_FULLSCREEN));
            } else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F12) {
                if (!e.key.repeat)
                    h->view = (h->view + 1) % VIEWS;
                capture_enable(h->guest.capture, h->vr || h->view);
            } else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11 &&
                       h->vr) {
                vr_recenter(h->vr);
            } else if (!h->replayed)
                input_event(&h->input, &e);
        }
        SDL_LockMutex(h->screen.lock);
        bool fresh = shown != h->screen.serial;
        if (fresh) {
            page = h->screen.page;
            shown = h->screen.serial;
        }
        SDL_UnlockMutex(h->screen.lock);
        SDL_GetWindowSizeInPixels(h->window, &width, &height);
        if (h->vr)
            draw_vr(h, &page, fresh, width, height);
        else
            draw(h, &page, width, height);
        SDL_GL_SwapWindow(h->window);
        if (!fresh && !h->vr)
            SDL_Delay(1);
    }
    if (h->screenshot) {
        if (h->vr)
            vr_mirror(h->vr, width, height);
        else
            draw(h, &h->screen.page, width, height);
        if (!display_save(h->screenshot, width, height)) {
            fprintf(stderr, "Cannot save the window: %s\n", SDL_GetError());
            h->result = 1;
        }
    }
}

/* The gamepad sends the keys that the player chose. */
static void bind_gamepad(void *user)
{
    Host *h = user;
    size_t size = 0;
    uint8_t *config = dos_load(&h->guest.dos, "SETUP/SETUP.CFG", &size);
    input_bind(&h->input, config, size);
    free(config);
}

static int run(Host *h, const char *root, const char *saves)
{
    Guest *g = &h->guest;
    char cue[1100];
    snprintf(g->dos.root, sizeof g->dos.root, "%s", root);
    if (saves)
        snprintf(g->dos.saves, sizeof g->dos.saves, "%s", saves);
    else
        snprintf(g->dos.saves, sizeof g->dos.saves, "%.1000s/wrf-saves", root);
    snprintf(cue, sizeof cue, "%s/WRF.DAT", root);
    if (!cd_open(&h->cd, cue)) {
        fprintf(stderr,
                "Expected World Rally Fever from GOG in %s\n"
                "Run nix run .#extract or pass the directory of the game.\n",
                root);
        return 1;
    }
    if (mkdir(g->dos.saves, 0777) && errno != EEXIST) {
        perror(g->dos.saves);
        return 1;
    }
    if (h->headless) // Nobody would read the event of a signal.
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (!SDL_Init(h->headless ? SDL_INIT_AUDIO : SDL_INIT_VIDEO | SDL_INIT_AUDIO) ||
        (!h->headless && !open_window(h))) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    // A replay brings its own input.
    if (!h->headless && !h->replayed && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        fprintf(stderr, "No gamepads: %s\n", SDL_GetError());
    h->screen.lock = SDL_CreateMutex();
    g->screen = &h->screen;
    g->cd = &h->cd;
    g->dos.cd = &h->cd;
    g->frame = frame;
    g->frame_user = h;
    h->input.guest = g;
    h->options.setup = bind_gamepad;
    h->options.user = h;
    if ((!h->headless || h->view) && !(g->capture = capture_create()))
        return 1;
    if (h->in_vr && !h->headless && !(h->vr = vr_create(h->window))) {
        fprintf(stderr, "VR: %s\n", SDL_GetError());
        return 1;
    }
    if (h->vr) // The headset sets the pace.
        SDL_GL_SetSwapInterval(0);
    if (g->capture)
        capture_enable(g->capture, h->vr || h->view);
    if (!h->screen.lock || !guest_init(g)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    size_t size = 0;
    uint8_t *config = dos_load(&g->dos, "SETUP/SETUP.CFG", &size);
    // The game comes set up for 8 bits at 22 kHz. Start with the best sound,
    // until the player saves another choice.
    if (config && size >= 8 && config[1] == SB_PRO && !dos_saved(&g->dos, "SETUP/SETUP.CFG")) {
        config[1] = SB_16;
        put16(config + 6, 44100);
        dos_save(&g->dos, "SETUP/SETUP.CFG", config, size);
    }
    input_bind(&h->input, config, size);
    free(config);

    SDL_Thread *thread = SDL_CreateThread(guest_thread, "guest", h);
    if (!thread) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    if (!h->headless)
        window_loop(h);
    SDL_WaitThread(thread, NULL);
    return h->result || g->failed;
}

int main(int argc, char **argv)
{
    static Host h;
    h.cd.fd = -1;
    h.options.demo = -1;
    h.width = 960;
    h.depth = 3.15f;
    h.height = 720;
    h.guest.trace = getenv("WRF_TRACE") != NULL;
    const char *saves = NULL;
    static const char usage[] =
        "Usage: wrf [OPTIONS] [GAME_DIRECTORY]\n"
        "Run World Rally Fever from a GOG installation (default: local/World Rally Fever).\n"
        "  --size WxH          Size of the window\n"
        "  --gles2             Use OpenGL ES 2.0 instead of OpenGL 3.3\n"
        "  --view VIEW         Show races as original, native, side-by-side or anaglyph\n"
        "  --depth PERCENT     Strength of the 3D effect (default: 100)\n"
        "  --narrow            Keep races at 4:3 in a wide window\n"
        "  --vr                Show the game on a screen in an OpenXR headset\n"
        "  --saves DIR         Keep changes here instead of wrf-saves in the game\n"
        "  --menu              Skip the logos and the intro\n"
        "Tests:\n"
        "  --run PROGRAM       Run one program of the game, such as CREDITS/CREDITS.EXE\n"
        "  --demo TRACK        Show a race, from 00 to 33: cup and stage\n"
        "  --headless          No window\n"
        "  --virtual-clock     Run as fast as possible, always with the same result\n"
        "  --replay FILE       Read input from a file\n"
        "  --snapshot MS PNG   Save the original picture. The last one exits.\n"
        "  --screenshot PNG    Save the window on exit\n";
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        const char *arg = argv[i];
        char extra, *end;
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
            fputs(usage, stdout);
            return 0;
        }
        if (!strcmp(arg, "--headless"))
            h.headless = true;
        else if (!strcmp(arg, "--gles2"))
            h.es = true;
        else if (!strcmp(arg, "--narrow"))
            h.narrow = true;
        else if (!strcmp(arg, "--vr"))
            h.in_vr = true;
        else if (!strcmp(arg, "--menu"))
            h.options.menu = true;
        else if (!strcmp(arg, "--run") && i + 1 < argc)
            h.options.program = argv[++i];
        else if (!strcmp(arg, "--demo") && i + 1 < argc) {
            unsigned cup, stage;
            if (sscanf(argv[++i], "%1u%1u%c", &cup, &stage, &extra) != 2 || cup > 3 || stage > 3)
                goto invalid;
            h.options.demo = cup << 8 | stage;
        } else if (!strcmp(arg, "--view") && i + 1 < argc) {
            int view = 0;
            i++;
            while (view < VIEWS && strcmp(view_names[view], argv[i]))
                view++;
            if (view == VIEWS)
                goto invalid;
            h.view = view;
        } else if (!strcmp(arg, "--depth") && i + 1 < argc) {
            int percent;
            if (sscanf(argv[++i], "%d%c", &percent, &extra) != 1 || percent < 0 || percent > 1000)
                goto invalid;
            h.depth *= percent / 100.0f;
        } else if (!strcmp(arg, "--virtual-clock"))
            h.guest.virtual_clock = true;
        else if (!strcmp(arg, "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d%c", &h.width, &h.height, &extra) != 2 || h.width < 160 ||
                h.height < 120 || h.width > 16384 || h.height > 16384)
                goto invalid;
        } else if (!strcmp(arg, "--saves") && i + 1 < argc)
            saves = argv[++i];
        else if (!strcmp(arg, "--replay") && i + 1 < argc) {
            if (!replay_open(&h.replay, argv[++i]))
                return 1;
            h.replayed = true;
        } else if (!strcmp(arg, "--screenshot") && i + 1 < argc)
            h.screenshot = argv[++i];
        else if (!strcmp(arg, "--snapshot") && i + 2 < argc) {
            uint64_t ms = strtoull(argv[++i], &end, 10);
            if (*end || h.capture_count == SDL_arraysize(h.captures) ||
                (h.capture_count && ms < h.captures[h.capture_count - 1].ms))
                goto invalid;
            h.captures[h.capture_count++] = (Snapshot){ms, argv[++i]};
        } else
            goto invalid;
    }
    if (argc - i > 1)
        goto invalid;
    int result = run(&h, i < argc ? argv[i] : "local/World Rally Fever", saves);
    guest_destroy(&h.guest);
    if (h.guest.capture)
        capture_destroy(h.guest.capture);
    if (h.gl) {
        vr_destroy(h.vr);
        stereo_quit();
        display_quit();
        SDL_GL_DestroyContext(h.gl);
    }
    SDL_CloseGamepad(h.gamepad);
    SDL_DestroyWindow(h.window);
    SDL_DestroyMutex(h.screen.lock);
    cd_close(&h.cd);
    SDL_Quit();
    return result;
invalid:
    fputs(usage, stderr);
    return 2;
}
