# World Rally Fever on Linux

The Linux host runs the original programs of World Rally Fever in the
Unicorn CPU emulator. C code handles the calls to DOS and the DOS
extender, the timer, VGA and Sound Blaster hardware, and the CD with its
music. SDL3 plays audio and handles the keyboard and gamepad. OpenGL 3.3
or GLES2 shows the picture.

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

## Development

```sh
nix develop -c make -C src -j8
nix develop -c make -C src check
nix develop -c tests/play.sh src/build/wrf "local/World Rally Fever"
```

`tests/play.sh` plays fixed scenes and compares pictures. It needs the
game, so `nix flake check` leaves it out. These options help with tests:

- `--headless --virtual-clock` runs without a window, as fast as possible.
  Every run gives the same pictures.
- `--snapshot MS FILE.png` saves the original 320×200 pixels.
- `--replay FILE` plays input, see `tests/lose.txt` for the format.
- `--demo 32` shows a race: cup 0 to 3 and stage 0 to 3.
- `--run CREDITS/CREDITS.EXE` runs a single program.
- `WRF_TRACE=1` prints programs, files and music.

`nix run .#dosbox` runs the game in DOSBox-X for comparison.

[How it works](docs/emulation.md) describes the programs and the
hardware they use.
