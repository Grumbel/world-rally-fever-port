# World Rally Fever on Linux

The Linux host runs the original programs of World Rally Fever in its
own CPU emulator. C code handles the calls to DOS and the DOS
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

Without a directory, the port uses `$WRF_DATA` or `local/World Rally Fever`, or
asks for the directory in a window and remembers it.

- `--skip-intro` skips the logos and the intro. Esc skips the intro, but not the
  first two logos. In the main menu it quits.
- F12 pauses the game and opens a menu with [saved states](#saved-states),
  [cheats](#cheats), [graphics](#graphics), the picture and the volume. On a
  gamepad it is the Start button.
- Press F11 or Alt+Enter to toggle fullscreen.
- `--gles2` uses OpenGL ES 2.0 instead of OpenGL 3.3.
- The controls are listed in [key bindings](docs/keybindings.md).

The host reads the game directory as drive C and the CD image in it as
drive D. It redirects writes to `~/.local/state/wrf/files/`
(`$XDG_STATE_HOME`), so the installation never changes. `--state-dir DIR`
is for another location, and `--show-paths` prints them all.

The original settings play effects with 8 bits at 22 kHz. On the first
start the host changes them to a Sound Blaster 16 at 44 kHz. Your own
choice in **Setup** stays.

## Saved states

A state keeps the whole game at any moment, also in the middle of a race.
In the menu (F12), **Save** makes a new one or replaces one from the list,
and **Load** goes back to one. The newest comes first, and each shows its
picture. F5 saves at once and F9 loads that. This quick save has its own place
and leaves the others alone.

States are `state-1.wrf` to `state-99.wrf` in `~/.local/state/wrf/savestates/`, with
3 to 4 MB each, and `state-0.wrf` is the quick save. `--load-state FILE` starts with one. High scores and the
choices in **Setup** are files of the game and stay as they are. A later
version of the host may refuse old states.

The menu keeps its settings in `~/.config/wrf/config`. Options on the command
line go first.

## Cheats

**Cheats** in the menu (F12) makes the game easier. All are off at first, can
change during a race and stay for the next start.

| Cheat | Effect |
| --- | --- |
| Endless credits | Nine credits before each part of the game, so you can always continue |
| Always win | The first place, whenever you reach the finish |
| Your speed | Up to 200%, also for the acceleration |
| Rivals' speed | Down to 50% |
| Ignore cars | You and the others drive through each other |
| Ignore obstacles | You drive through walls, plants, gates and barrels, but not over a cliff. Power-ups still work. |
| Short crashes | You go on at once, with half of the speed |
| Always shielded | The shield of the game without the flashing. Weapons, crates and signs that swap left and right do nothing. |
| Endless weapon | A new one of this kind half a second after each use |
| Next track | One of the 16 tracks for practice, from the next race on. The cup counts it as its own track. |

Scores from races with cheats enter the high scores like others.

## Graphics

**Graphics** in the menu (F12) has the options of the same name from **Setup**.
There they need a new race, here they act at once, in all views.

| Option | Effect |
| --- | --- |
| Rotation | How far the picture tilts in bends |
| Camera pan | How far the camera turns with the car |
| Road depth | How far you see |
| 3D objects | Textures on walls and houses, or plain colors |
| Road mapping | The same for the road |
| Dust | Behind driving cars. Spinning wheels always make some. |

Both menus change the same file of the game, `SETUP.CFG`. While **Setup** is
open, its own choices win when you save there.

## 3D

```sh
nix run . -- --vr
nix run . -- --view side-by-side
```

`--vr` shows the game on a virtual screen, 3.2 m wide and 3 m away, in an
OpenXR headset. Races have depth behind the screen. Menus are flat. The
runtime has to be active before the start. Press Ctrl+R to move the runtime's
origin to where you look.

`--view` selects the picture in the window, as does **Races** in the menu. Alt+G switches
between `original` and the last other one:

- `native`, the default: races drawn at the resolution of the window
- `original`: the 320×200 pixels of the game, also `--original`
- `side-by-side`: one half for each eye, for 3D displays
- `anaglyph`: for red and cyan glasses

`--depth 50` halves the 3D effect.

In a wide window, up to 21:9, all of them except `original` show more of the
race at the sides, with the gauges at the edges. `--narrow` keeps races at 4:3.
Menus, the intro and the headset are always 4:3.

## Development

```sh
nix develop
wrf-run "local/World Rally Fever"
make -C src check
tests/play.sh /tmp/wrf-build/wrf "local/World Rally Fever"
```

`wrf-build` builds, `wrf-run` builds and starts it and `wrf-run-gdb` does so in
the debugger; the files go to `/tmp/wrf-build` or `$WRF_BUILD_DIR`.

`tests/play.sh` plays fixed scenes and compares pictures. It needs the
game, so `nix flake check` leaves it out. The pictures are the game's
own, so it also checks that taking races apart for 3D leaves them unchanged;
`--original` at the end leaves that out. These options help with tests:

- `--headless --virtual-clock` runs without a window, as fast as possible.
  Every run gives the same pictures.
- `--snapshot MS FILE.png` saves the original 320×200 pixels.
- `--replay FILE` plays input, see `tests/lose.txt` for the format. It also
  ignores a connected gamepad, which would end a `--demo`.
- `--demo 32` shows a race: cup 0 to 3 and stage 0 to 3.
- `--save-state MS FILE` saves a state, `--load-state FILE` continues it.
- `--set cheat-speed=150` changes a setting, with the names of that file.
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

`nix run .#wrf-dosbox` runs the game in DOSBox-X for comparison.

[How it works](docs/emulation.md) describes the programs and the
hardware they use.

## License

GPL-3.0-or-later, see [LICENSES](LICENSES). The original game is not part of this
repository and stays under its own license.
