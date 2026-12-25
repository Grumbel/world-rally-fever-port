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

## Faults of the original

- `BOINK` and `SPLIT` install their timer handler four bytes early, at a
  counter. Its zeros run as `add [eax], al` and damage random memory.
  The host corrects the address.
- A race reads through empty pointers before it starts. Reads outside
  the memory return ones, as on a PC.
- The sound card starts before anything is mixed. The host mutes blocks
  with a constant level, which would be a loud thump.
