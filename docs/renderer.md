# How a race is drawn, and a plan for OpenGL

Addresses are those of `ROLLING.EXE` as linked. `ROAD.EXE` has the same
code at other addresses. Points marked *read* come from the disassembly
only. The others were checked against a running race.

## The original

The game has no 3D models. A race is a road in perspective with scaled
pictures, but every part has a depth.

1. **Sky** (`3ff04`): two layers of run-length encoded rows that scroll at
   different speeds.
2. **Ground** (`631ff`, `634b0`): the track is a loop of 14-byte segments
   at `78482` with curve, height and the tiles on the left, in the middle and
   on the right. They become a table of 200 screen rows at `64ea8`: three
   tiles, texture row, tile width, left edge and a depth shade that is
   added to the color. The tiles left and right repeat up to the edge.
   A tile has 640×32 pixels and is 800 units wide.
3. **Objects** (`4448c`, *read*): pictures in sizes prepared for each
   depth, drawn as run-length encoded rows.
   `x = (X + curve[z]) * 64 / z + 160`,
   `y = (Y + height[z] + slope * (z - 64)) * 64 / z + 100`.
   Rows below the crest of a nearer hill are cut off.
4. **Cars** (`53590`, *read*): the same projection, with the engine and
   the tires copied into the picture first. Another car differs in an offset to the colors.
5. **Display on top**: text, map, speed.
6. **Tilt** (`587c6`, *read*): generated code rotates and scales the whole
   picture into the video memory.

All of it uses one palette of 256 colors.

A script rebuilt the ground of a running race from the table at `64ea8`
and the tiles alone, and it looks the same as in the game.

## Files

| File | Content |
| --- | --- |
| `BACK/BLOXxy.RAW` | 32 bytes header, palette, 16 ground tiles of 640×32 |
| `BACK/SKYxyAPn.RAW` | Sky layer with 320×100 or 320×200 pixels, same header |
| `MAP/LEVELxy.*` | Track, curves and positions of the objects |
| `OBJS/OBJSxy.MAW` | Pictures of the objects |
| `TEXT/TEXTxy.MAW` | Textures of walls, not decoded yet |
| `DATA/*.MAW`, `*.256` | Cars, drivers, tires, engines |

`x` is the cup and `y` the stage.

## Plan for OpenGL

Keep the game logic in the emulator and replace the drawing of a race.
At the start of a frame the host reads the track, the camera and the
objects from memory, and builds a scene with real depth:

- The ground becomes strips of quads between segments, with the curve and
  height of each segment. This removes the limit of one texture row per
  screen row.
- Objects and cars become upright rectangles at their depth, taken from
  the largest prepared size.
- Textures keep color numbers. The shader adds the depth shade, looks up
  the palette and blends after that.
- The tilt becomes a rotation of the camera, without its cost.
- The display on top stays the original pixels, drawn last.

OpenGL 3.3 and GLES2 both suffice, since the shader needs only two
textures and no integers. The original drawing code can then be skipped,
which removes much of the work of the emulator. Menus and the intro
remain 320×200 pictures.

The game counts the retraces since the last frame and moves by as much, so
its logic runs at up to 70 Hz. Higher rates need interpolation between two
scenes.

## Virtual reality

The scene has depth, so two eyes can see it correctly. The pictures of
cars and objects are flat and always face the camera, and the road is only
known in front of the car. A headset that looks to the side or behind
would see nothing. A stereo picture on a large virtual screen avoids that
and fits the menus as well. The renderer should therefore take the camera
as a matrix from the start.
