# How it works

The game is a set of 32-bit programs. `RALLY.EXE` starts them one after
the other, and `src/launcher.c` takes its place. They pass 219 bytes to
each other behind the visible part of the video memory: eight drivers
and a record with the track, the result and the next program.

| Program | Purpose |
| --- | --- |
| `ROAD.EXE`, `ROLLING.EXE` | Race, demonstration race |
| `START`, `SETUP`, `HISCORE` | Menu, settings, high scores |
| `INTRO2`, `BOINK` | Choice of cup and driver, title of a stage |
| `GOV`, `HISORT`, `CREDITS` | Ranking and continue, score table, end |
| `FADE`, `SPLIT`, `BIGI` | Logos and intro |

All but `FADE.EXE` are linear executables with the PMODE/W extender,
which is not run. `src/exe.c` loads the program 16 MiB above its linked
address and `src/dpmi.c` answers int 31h. `FADE.EXE` runs in real mode.

## Hardware

- Mode 13h and the palette, without other VGA registers
- The timer in one-shot mode, set each frame to end just before the
  retrace. Its handler also polls the keyboard.
- The keyboard interrupt, for `SETUP`, which does not poll. The host raises
  it while a key waits and the program has a handler.
- A Sound Blaster with auto-initialized DMA. The game mixes the effects.
- CD audio through MSCDEX. The host reads the sectors of the image.

## Time

The guest has its own clock, which advances with the size of the code it
runs and jumps ahead when a program waits. Once per frame it waits for
the wall clock. If the host stays behind, the guest gets a slower CPU and
the game skips frames, as on an old PC. It catches up with a few slow frames.

A race should take less than a frame of 14 ms on the host. Three things
matter for that:

- `nix/unicorn-fast-writes.patch`: Unicorn checks every write to
  executable memory for changes to code. The patch limits this to pages
  that have code.
- No memory hook may cover the RAM, or each write takes the slow path again.
- `scaler.c` replaces `58048` and `57273`, which write a new program for
  each picture of a car or effect. Translating those took longer than the
  rest of the game. The pixels are the same as those of the game.

## Saved states

`state.c` saves between two blocks of code, when the CPU has stopped:

- The registers, and the pages of memory that are not empty
- The part of `Guest` from `now` to `machine_end`, and that of `Sound` from
  `dma` on. New fields of the machine belong there. The size of both is in
  the file, so a state of another layout is refused.
- Open files by path and position, waiting keys, and what `launcher.c` keeps
  between the programs. A state can be loaded while any program runs.
- The picture on the screen, for the menu

The capture for 3D holds a part of the picture back while the game draws, so
a request waits until it is done. Keys that are held or released since then
are sent after loading. A loaded state gives the same pictures as the
original run, which `tests/play.sh` checks.

The menu pauses the guest at the end of a frame, after four more frames. A
view that needs the capture has a scene by then.

## Cheats

`cheats.c` watches a few places in `ROAD.EXE`. It changes registers there, or
continues at another place, and leaves the code alone. So a saved state does
not depend on the cheats. Addresses are those as linked.

The eight cars are at `5f698` with 148h bytes each: speed (+2C), top speed
(+34, with the ground +3C), flags (+CC, bit 1 is the player, bit 23 a crash),
laps (+A2), distance from the middle of the road (+44), place at the finish (+E4), weapon (+114) and the time left of
turbo, swapped controls and shield (+118, +11A, +11C).

- `600d8` moves the cars. The host sets shield and weapon before that.
- `606b7`, `606be`, `606e5`, `606f5`: top speed and acceleration
- `5d02d` compares two cars. The host puts them far apart.
- `5c3ea`, `5ca34`: the player touches an object of type DI. Types 6 and 8
  are not in the way. Beside a road without ground the host keeps the car on
  it, since the barriers do not.
- `61bbc` gives a car its place.

The rivals adapt their speed to the distance from the player (`6c59a`). Their
cheat acts on the result.

Credits and the track are in the record between the programs, as inverted
numbers. The host changes what a program gets, and puts the track of the cup
back after the race.

## Graphics options

The game reads `SETUP.CFG` when a race starts. `graphics.c` changes them while
it runs. The file has one byte for each from 3Bh on: rotation (0 to 3), camera
pan (1 to 3), road depth (1 to 4), 3D objects, road mapping and dust.

- `581ce` rotation, `58263` its limit in steps of the sine table, `591dc` the
  zoom that hides the corners. Without rotation the game copies the picture in
  another way, which the 3D view cannot take apart. The host uses the
  first level with a limit of zero instead, which moves the picture by a pixel or two.
- `581cf` camera pan, `581d4` depth of the road, `38bf8` textures of objects
- `637ab` and `63785` draw a row of the road with and without its texture. The
  game picks one at the start by changing jumps. The host switches between them.
- `62403` adds the dust of a car. Its pictures are only loaded with the option
  on, so the host turns it on for the start (`328c2`).

## Faults of the original

- `BOINK` and `SPLIT` install their timer handler four bytes early, at a
  counter. Its zeros run as `add [eax], al` and damage random memory.
  The host corrects the address.
- A race reads through empty pointers before it starts. Reads outside
  the memory return ones, as on a PC.
- The sound card starts before anything is mixed. The host mutes blocks
  with a constant level, which would be a loud thump.
