/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app_icon.h"
#include "game_data.h"
#include "bytes.h"
#include "display.h"
#include "guest.h"
#include "input.h"
#include "launcher.h"
#include "menu.h"
#include "replay.h"
#include "stereo.h"
#include "user_dirs.h"
#include "vr.h"
#include "startup_report.h"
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
    bool es, headless;
    Settings settings;
    struct {
        const char *name;
        int value;
    } given[32]; // Settings from the command line
    int given_count;
    char settings_path[1100], savestates[1100];
    bool changed; // The settings differ from the file.
    Menu menu;
    Request request;
    int request_state; // Its number, or -1 for one from the command line
    Snapshot save, load;
    bool in_vr;
    Vr *vr;
    const char *screenshot;
    int result;
    SDL_AtomicInt finished, configured; // The player has left the setup.
} Host;

/* Pixels of the game that the horizon moves by at a depth of 100% */
static const float parallax = 3.15f;

static float depth(const Host *h)
{
    return parallax * h->settings.depth / 100;
}

static bool ask(Host *h, Request request, int state, const char *path)
{
    if (h->request || !guest_request(&h->guest, request, path))
        return false;
    h->request = request;
    h->request_state = state;
    return true;
}

/* Tell the player how a request ended. */
static void reply(Host *h)
{
    bool ok;
    char text[256], name[16];
    if (!guest_reply(&h->guest, &ok, text))
        return;
    const char *verb = h->request == SAVE_STATE ? "save" : "load";
    if (!ok) {
        fprintf(stderr, "Cannot %s the state: %s\n", verb, text);
        if (h->headless) {
            h->guest.failed = true;
            guest_quit(&h->guest);
        } else
            menu_message(&h->menu, "Cannot %s: %.40s", verb, text);
    } else if (!h->headless && h->request != RESTART && h->request_state >= 0) {
        menu_name(h->request_state, name);
        menu_message(&h->menu, "%s %s", name, h->request == SAVE_STATE ? "written" : "loaded");
    }
    if (h->menu.open)
        menu_refresh(&h->menu);
    h->request = NO_REQUEST;
}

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
    if (h->save.path && ms >= h->save.ms && ask(h, SAVE_STATE, -1, h->save.path))
        h->save.path = NULL;
    if (h->headless)
        reply(h);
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
    app_icon_set(h->window);
    SDL_GL_SetSwapInterval(1);
    report_video(h->window);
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
        report_gamepad(h->gamepad = SDL_OpenGamepad(ids[i]));
    SDL_free(ids);
}

static const char *const view_names[VIEWS] = {"original", "native", "side-by-side", "anaglyph"};

/* Put the settings into effect. */
static void apply(Host *h)
{
    const Settings *s = &h->settings;
    if (s->fullscreen != !!(SDL_GetWindowFlags(h->window) & SDL_WINDOW_FULLSCREEN))
        SDL_SetWindowFullscreen(h->window, s->fullscreen);
    // The menu can turn a view on while the game stands still.
    capture_enable(h->guest.capture, h->vr || s->view || h->menu.open);
    cheats_set(&h->guest, s->cheats);
    graphics_set(&h->guest, s->graphics);
    sound_gain(&h->guest.sound, (float)s->music / LOUDEST, (float)s->effects / LOUDEST);
}

/* A full path, since the guest may have changed its directory */
static uint8_t *load_config(Host *h, size_t *size)
{
    *size = 0;
    return dos_load(&h->guest.dos, "C:/SETUP/SETUP.CFG", size);
}

static void load_graphics(Host *h)
{
    size_t size;
    uint8_t *config = load_config(h, &size);
    graphics_read(h->settings.graphics, config, size);
    free(config);
}

static void save_graphics(Host *h)
{
    size_t size;
    uint8_t *config = load_config(h, &size);
    if (graphics_write(h->settings.graphics, config, size) &&
        !dos_save(&h->guest.dos, "SETUP/SETUP.CFG", config, size))
        perror("SETUP.CFG");
    free(config);
}

/* Replays are tests, which should not depend on settings or change them. */
static void save_settings(Host *h)
{
    if (h->changed && !h->replayed) {
        if (!settings_save(&h->settings, h->settings_path))
            perror(h->settings_path);
        save_graphics(h);
    }
    h->changed = false;
}

static void show_menu(Host *h, bool open)
{
    if (open) {
        input_release(&h->input);
        menu_open(&h->menu);
    } else {
        h->menu.open = false;
        save_settings(h);
    }
    guest_pause(&h->guest, open);
    apply(h);
}

static void act(Host *h, MenuAction action)
{
    char path[1200];
    switch (action) {
    case MENU_NOTHING:
        return;
    case MENU_CHANGED:
        h->changed = true;
        apply(h);
        return;
    case MENU_CENTER:
        if (h->vr)
            vr_recenter(h->vr);
        break;
    case MENU_SAVE:
    case MENU_LOAD:
        menu_path(&h->menu, h->menu.chosen, path);
        if (!ask(h, action == MENU_SAVE ? SAVE_STATE : LOAD_STATE, h->menu.chosen, path))
            return;
        break;
    case MENU_MAIN:
        if (!ask(h, RESTART, -1, NULL))
            return;
        break;
    case MENU_QUIT:
        guest_quit(&h->guest);
        break;
    case MENU_CLOSE:
        break;
    }
    if (h->menu.open)
        show_menu(h, false);
}

/* Keys of the host. Returns false for those of the game. */
static bool host_event(Host *h, const SDL_Event *e)
{
    if (e->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
        e->type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
        h->settings.fullscreen = e->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
        return true;
    }
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
        e->gbutton.button == SDL_GAMEPAD_BUTTON_START) {
        show_menu(h, !h->menu.open);
        return true;
    }
    if (e->type != SDL_EVENT_KEY_DOWN)
        return false;
    char path[1200];
    switch (e->key.scancode) {
    case SDL_SCANCODE_RETURN:
        if (!(e->key.mod & SDL_KMOD_ALT))
            return false;
        // Falls through
    case SDL_SCANCODE_F11:
        if (!e->key.repeat) {
            h->settings.fullscreen = !h->settings.fullscreen;
            act(h, MENU_CHANGED);
        }
        return true;
    case SDL_SCANCODE_F12:
        if (!e->key.repeat)
            show_menu(h, !h->menu.open);
        return true;
    case SDL_SCANCODE_F5:
        if (!e->key.repeat) {
            h->menu.chosen = QUICK_SAVE;
            act(h, MENU_SAVE);
        }
        return true;
    case SDL_SCANCODE_F9:
        if (e->key.repeat)
            return true;
        h->menu.chosen = QUICK_SAVE;
        menu_path(&h->menu, QUICK_SAVE, path);
        if (SDL_GetPathInfo(path, NULL))
            act(h, MENU_LOAD);
        else
            menu_message(&h->menu, "No quick save yet, F5 makes one");
        return true;
    case SDL_SCANCODE_R:
        if (!h->vr || !(e->key.mod & SDL_KMOD_CTRL))
            return false;
        vr_recenter(h->vr);
        return true;
    case SDL_SCANCODE_G:
        if (!(e->key.mod & SDL_KMOD_ALT))
            return false;
        if (!e->key.repeat) {
            // Back to the new view that was on last
            static View last = VIEW_NATIVE;
            View now = h->settings.view;
            if (now)
                last = now;
            h->settings.view = now ? 0 : last;
            act(h, MENU_CHANGED);
        }
        return true;
    default:
        return false;
    }
}

/* Draw the latest page or scene into the window. */
static void draw(Host *h, const Page *page, int width, int height)
{
    static Scene scene;
    View view = h->settings.view;
    const void *overlay = menu_paint(&h->menu);
    bool fresh = false, race = view && capture_take(h->guest.capture, &scene, &fresh);
    display_upload(page);
    stereo_palette(page->palette);
    if (fresh)
        stereo_upload(&scene);
    if (!view) {
        display_draw(width, height);
        if (overlay)
            display_overlay(overlay, width, height);
        return;
    }
    SDL_Rect box = stereo_box(width, height, h->settings.wide);
    bool stereo = view != VIEW_NATIVE;
    for (int eye = stereo ? LEFT_EYE : BOTH_EYES; eye <= stereo; eye += 2) {
        stereo_render(eye, race, depth(h), box.w, box.h);
        if (overlay)
            stereo_overlay(eye, overlay);
    }
    stereo_show(view, h->settings.wide, width, height);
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
    static bool had_overlay;
    const void *overlay = menu_paint(&h->menu);
    // The head moves more often than the game draws.
    if (fresh || turned || overlay || had_overlay) {
        display_upload(page);
        stereo_palette(page->palette);
        for (int eye = LEFT_EYE; eye <= RIGHT_EYE; eye += 2) {
            stereo_render(eye, race, depth(h), WIDTH, HEIGHT);
            if (overlay)
                stereo_overlay(eye, overlay);
        }
    }
    had_overlay = overlay;
    switch (vr_frame(h->vr, draw_screen, h)) {
    case VR_LOST:
        fprintf(stderr, "VR: %s\n", SDL_GetError());
        vr_destroy(h->vr);
        h->vr = NULL;
        h->menu.headset = false;
        SDL_GL_SetSwapInterval(1);
        apply(h);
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
            else if (host_event(h, &e))
                continue;
            else if (h->menu.open)
                act(h, menu_event(&h->menu, &e));
            else if (!h->replayed)
                input_event(&h->input, &e);
        }
        reply(h);
        if (SDL_SetAtomicInt(&h->configured, 0)) {
            load_graphics(h);
            apply(h);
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
    save_settings(h);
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

/* After the setup, on the thread of the guest. The gamepad sends the keys
   that the player chose. */
static void configure(void *user)
{
    Host *h = user;
    size_t size;
    uint8_t *config = load_config(h, &size);
    input_bind(&h->input, config, size);
    free(config);
    if (h->headless) {
        load_graphics(h);
        graphics_set(&h->guest, h->settings.graphics);
    } else // The window has the settings.
        SDL_SetAtomicInt(&h->configured, 1);
}

static bool is_game(const char *path, void *user)
{
    (void)user;
    static Cd cd;
    char cue[1100];
    snprintf(cue, sizeof cue, "%.1000s/WRF.DAT", path);
    bool found = cd_open(&cd, cue);
    if (found)
        cd_close(&cd);
    return found;
}

static int run(Host *h, const char *root, const Settings *given)
{
    Guest *g = &h->guest;
    char cue[1100];
    snprintf(g->dos.root, sizeof g->dos.root, "%s", root);
    const char *config_dir = user_dir(USER_CONFIG), *state_dir = user_dir(USER_STATE);
    if (!config_dir || !state_dir)
        return 1;
    snprintf(g->dos.saves, sizeof g->dos.saves, "%.1000s/files", state_dir);
    snprintf(h->savestates, sizeof h->savestates, "%.1000s/savestates", state_dir);
    snprintf(cue, sizeof cue, "%s/WRF.DAT", root);
    if (!cd_open(&h->cd, cue)) {
        fprintf(stderr,
                "Expected World Rally Fever from GOG in %s\n"
                "Run nix run .#extract or pass the directory of the game.\n",
                root);
        return 1;
    }
    if (!user_dir_create(config_dir) || !user_dir_create(g->dos.saves) || !user_dir_create(h->savestates))
        return 1;
    h->settings = settings_default;
    snprintf(h->settings_path, sizeof h->settings_path, "%.1000s/config", config_dir);
    if (!h->replayed)
        settings_load(&h->settings, h->settings_path);
    if (given->view >= 0)
        h->settings.view = given->view;
    if (given->depth >= 0)
        h->settings.depth = given->depth;
    if (given->wide >= 0)
        h->settings.wide = given->wide;
    if (given->fullscreen >= 0)
        h->settings.fullscreen = given->fullscreen;
    load_graphics(h);
    for (int i = 0; i < h->given_count; i++)
        if (!settings_set(&h->settings, h->given[i].name, h->given[i].value)) {
            fprintf(stderr, "No setting %s=%d\n", h->given[i].name, h->given[i].value);
            return 2;
        }
    cheats_set(g, h->settings.cheats);
    graphics_set(g, h->settings.graphics);
    if (h->headless) // Nobody would read the event of a signal.
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (h->in_vr)
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetAppMetadata("World Rally Fever", WRF_VERSION, "wrf");
    if (!SDL_Init(h->headless ? SDL_INIT_AUDIO : SDL_INIT_VIDEO | SDL_INIT_AUDIO) ||
        (!h->headless && (!open_window(h) || !menu_init(&h->menu, &h->settings, h->savestates)))) {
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
    h->options.setup = configure;
    h->options.user = h;
    if ((!h->headless || h->settings.view) && !(g->capture = capture_create()))
        return 1;
    if (h->in_vr && !h->headless && !(h->vr = vr_create(h->window))) {
        fprintf(stderr, "VR: %s\n", SDL_GetError());
        return 1;
    }
    if (h->vr) // The headset sets the pace.
        SDL_GL_SetSwapInterval(0);
    h->menu.headset = h->vr;
    if (g->capture)
        capture_enable(g->capture, h->vr || h->settings.view);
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

    if (!h->headless)
        apply(h);
    if (h->load.path)
        ask(h, LOAD_STATE, -1, h->load.path);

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
    h.height = 720;
    h.guest.trace = getenv("WRF_TRACE") != NULL;
    user_dirs_init("wrf");
    bool show_paths = false;
    Settings given = {.view = -1, .depth = -1, .wide = -1, .fullscreen = -1};
    static const char usage[] =
        "Usage: wrf [OPTIONS] [GAME_DIRECTORY]\n"
        "Run World Rally Fever from a GOG installation. Without it, use $WRF_DATA\n"
        "or ask for it in a window, and remember the answer.\n"
        "  -g, --geometry WxH  Size of the window\n"
        "  -f, --fullscreen    Start in full screen\n"
        "  --gles2             Use OpenGL ES 2.0 instead of OpenGL 3.3\n"
        "  --view VIEW         Show races as original, native, side-by-side or anaglyph\n"
        "                      (default: native)\n"
        "  --original          The same as --view original; Alt+G switches\n"
        "  --depth PERCENT     Strength of the 3D effect (default: 100)\n"
        "  --narrow            Keep races at 4:3 in a wide window\n"
        "  --vr                Show the game on a screen in an OpenXR headset\n"
        "  --config-dir DIR    Keep the settings here instead of $XDG_CONFIG_HOME/wrf\n"
        "  --state-dir DIR     Keep saves here instead of $XDG_STATE_HOME/wrf\n"
        "  --show-paths        Print these directories and exit\n"
        "  -h, --help          Print this and exit\n"
        "  -v, --version       Print the version and exit\n"
        "  --load-state FILE   Continue from a saved state\n"
        "  --skip-intro        Skip the logos and the intro\n"
        "Tests:\n"
        "  --run PROGRAM       Run one program of the game, such as CREDITS/CREDITS.EXE\n"
        "  --demo TRACK        Show a race, from 00 to 33: cup and stage\n"
        "  --headless          No window\n"
        "  --virtual-clock     Run as fast as possible, always with the same result\n"
        "  --save-state MS FILE\n"
        "                      Save a state at this time\n"
        "  --set NAME=NUMBER   Change a setting, with the names of the config file\n"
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
        if (!strcmp(arg, "--version") || !strcmp(arg, "-v")) {
            puts("wrf " WRF_VERSION);
            return 0;
        }
        if (!strcmp(arg, "--fullscreen") || !strcmp(arg, "-f"))
            given.fullscreen = true;
        else if (!strcmp(arg, "--headless"))
            h.headless = true;
        else if (!strcmp(arg, "--gles2"))
            h.es = true;
        else if (!strcmp(arg, "--original"))
            given.view = VIEW_ORIGINAL;
        else if (!strcmp(arg, "--narrow"))
            given.wide = false;
        else if (!strcmp(arg, "--vr"))
            h.in_vr = true;
        else if (!strcmp(arg, "--skip-intro"))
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
            given.view = view;
        } else if (!strcmp(arg, "--depth") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d%c", &given.depth, &extra) != 1 || given.depth < 0 ||
                given.depth > MAX_DEPTH)
                goto invalid;
        } else if (!strcmp(arg, "--virtual-clock"))
            h.guest.virtual_clock = true;
        else if ((!strcmp(arg, "--geometry") || !strcmp(arg, "-g")) && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d%c", &h.width, &h.height, &extra) != 2 || h.width < 160 ||
                h.height < 120 || h.width > 16384 || h.height > 16384)
                goto invalid;
        } else if (!strcmp(arg, "--load-state") && i + 1 < argc)
            h.load.path = argv[++i];
        else if (!strcmp(arg, "--save-state") && i + 2 < argc) {
            h.save.ms = strtoull(argv[++i], &end, 10);
            h.save.path = argv[++i];
            if (*end)
                goto invalid;
        } else if (!strcmp(arg, "--set") && i + 1 < argc) {
            char *value = strchr(argv[++i], '=');
            int n = h.given_count;
            if (!value || n == SDL_arraysize(h.given) ||
                sscanf(value + 1, "%d%c", &h.given[n].value, &extra) != 1)
                goto invalid;
            *value = 0;
            h.given[h.given_count++].name = argv[i];
        } else if (i + 1 < argc && user_dirs_option(arg, argv[i + 1]))
            i++;
        else if (!strcmp(arg, "--show-paths"))
            show_paths = true;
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
    if (show_paths) {
        user_dirs_show(stdout);
        return 0;
    }
    report_program("wrf", WRF_VERSION);
    user_dirs_show(stderr);
    char *found = NULL;
    if (i == argc) {
        SDL_SetAppMetadata("World Rally Fever", WRF_VERSION, "wrf");
        const GameData wanted = {
            .title = "World Rally Fever",
            .expected = "Choose the directory where the version from GOG is installed. "
                        "It has the file WRF.DAT.",
            .variable = "WRF_DATA",
            .settings = user_dir(USER_CONFIG),
            .key = "game",
            .fullscreen = given.fullscreen > 0,
            .valid = is_game,
        };
        const char *const places[] = {"local/World Rally Fever", NULL};
        if (!(found = game_data_find(&wanted, places, !h.headless && !h.replayed)))
            return 1;
    }
    int result = run(&h, found ? found : argv[i], &given);
    SDL_free(found);
    guest_destroy(&h.guest);
    if (h.guest.capture)
        capture_destroy(h.guest.capture);
    if (h.gl) {
        vr_destroy(h.vr);
        menu_quit(&h.menu);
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
