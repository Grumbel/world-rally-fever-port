# World Rally Fever on Linux

The Linux host runs the original programs of World Rally Fever in the
Unicorn CPU emulator. C code handles the calls to DOS and the DOS
extender, the timer, VGA and Sound Blaster hardware, and the CD with its
music. SDL3 plays audio and handles the keyboard and gamepad. OpenGL 3.3
or GLES2 shows the picture. Races can also appear in 3D and at the
resolution of the window, on a monitor or in an OpenXR headset.

## Play

Enable Nix flakes and run these commands from the checkout. Skip the
extraction step if `local/World Rally Fever/` already contains the game.

```sh
nix run .#extract
nix run .
```

The extractor looks for `../setup_world_rally_fever_1.01_gog_v2_(84271).exe`.
To use an existing GOG installation elsewhere, pass its directory.

```sh
nix run . -- "/path/to/World Rally Fever"
```

- `--menu` skips the logos and the intro. Esc skips the intro, but not the
  first two logos. In the main menu it quits.
- F1 pauses the game and opens a menu with [saved states](#saved-states),
  the picture and the volume. On a gamepad it is the guide button or a press
  on the right stick.
- Press Alt+Enter to toggle fullscreen.
- `--gles2` uses OpenGL ES 2.0 instead of OpenGL 3.3.
- The controls are listed in [key bindings](docs/keybindings.md).

The host reads the game directory as drive C and the CD image in it as
drive D. It redirects writes to `wrf-saves/` inside the installation,
keeping changes separate from the original files. Use `--saves DIR` for
another location.

The original settings play effects with 8 bits at 22 kHz. On the first
start the host changes them to a Sound Blaster 16 at 44 kHz. Your own
choice in **Setup** stays.

## Saved states

A state keeps the whole game at any moment, also in the middle of a race.
There are eight slots. Choose one in the menu (F1), which shows its picture.
F5 saves to that slot at once and replaces what is there, F9 loads it.

States are `state-1.wrf` to `state-8.wrf` in the directory for changes, with
3 to 4 MB each. `--load-state FILE` starts with one. High scores and the
choices in **Setup** are files of the game and stay as they are. A later
version of the host may refuse old states.

The menu keeps its settings in `settings.txt` there. Options on the command
line go first.

## 3D

```sh
nix run . -- --vr
nix run . -- --view side-by-side
```

`--vr` shows the game on a virtual screen, 3.2 m wide and 3 m away, in an
OpenXR headset. Races have depth behind the screen. Menus are flat. The
runtime has to be active before the start. Press F11 to move the runtime's
origin to where you look. With a runtime that lacks EGL support, such as
SteamVR, set `SDL_VIDEO_DRIVER=x11`.

`--view` selects the picture in the window, and F12 switches between them:

- `original`: the 320×200 pixels of the game
- `native`: races drawn at the resolution of the window
- `side-by-side`: one half for each eye, for 3D displays
- `anaglyph`: for red and cyan glasses

`--depth 50` halves the 3D effect.

In a wide window, up to 21:9, all of them except `original` show more of the
race at the sides, with the gauges at the edges. `--narrow` keeps races at 4:3.
Menus, the intro and the headset are always 4:3.

## Development

```sh
nix develop -c make -C src -j8
nix develop -c make -C src check
nix develop -c tests/play.sh src/build/wrf "local/World Rally Fever"
```

`tests/play.sh` plays fixed scenes and compares pictures. It needs the
game, so `nix flake check` leaves it out. With `--view native` at the end
it checks that taking races apart for 3D leaves the game's own pictures
unchanged. These options help with tests:

- `--headless --virtual-clock` runs without a window, as fast as possible.
  Every run gives the same pictures.
- `--snapshot MS FILE.png` saves the original 320×200 pixels.
- `--replay FILE` plays input, see `tests/lose.txt` for the format. It also
  ignores a connected gamepad, which would end a `--demo`.
- `--demo 32` shows a race: cup 0 to 3 and stage 0 to 3.
- `--save-state MS FILE` saves a state, `--load-state FILE` continues it.
- `--run CREDITS/CREDITS.EXE` runs a single program.
- `WRF_TRACE=1` prints programs, files and music.

## Assets

```sh
nix run .#assets -- --png --wav
```

This extracts the files of the CD to `local/assets`. `--png` converts 1801
pictures and `--wav` the music, which takes 650 MB. [Asset
formats](docs/assets.md) describes the files.

## Reference

`nix run .#dosbox` runs the game in DOSBox-X for comparison.

[How it works](docs/emulation.md) describes the programs and the
hardware they use.
