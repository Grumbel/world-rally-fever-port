# How a race is drawn, in the game and in 3D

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
6. **Tilt** (`587c6`): generated code rotates and scales the whole
   picture into the video memory.

All of it uses one palette of 256 colors.

The pictures come from the files in [asset formats](assets.md).

## Layers

The game still draws every race itself. `capture.c` watches its code and
takes the picture apart:

1. Before the game draws an object, the host clears the back buffer to
   color 255. No picture in the tested races uses it.
2. Afterwards the changed part becomes a layer with the depth of the
   object. Hidden parts are complete, so an eye can look behind an edge.
3. After the last layer the host puts all of them together, and the game
   continues with the same picture as without this.

The sky, the ground, the shadow of the car and the text drawn before the
tilt are layers as well. The display is separated from the video memory in
the same way. Walls and gates have a depth at each of their four corners.
`tests/play.sh` with `--view native` proves that the game's pictures stay
the same. Capturing adds about 8% to the time of the emulator and only
runs for a view that needs it.

`capture.c` lists the places in the code for `ROAD.EXE` and `ROLLING.EXE`.
With another version of these programs the host prints a message, and
races stay flat.

## Drawing

`stereo.c` draws the layers from back to front:

- The ground comes from the segments of the track instead of the layer.
  Each is a flat piece 64 units deep with one tile, drawn in perspective
  with mipmaps and anisotropic filtering. The table of rows is too coarse:
  in the distance the texture jumps by any number of rows from one to the
  next. The four depth shades blend into each other.
- Objects, cars, effects, walls and fences come from the picture that the
  game scales, see below.
- The sky and the text keep the pixels of the game.
- The sky and the text keep color numbers in their textures. The shader
  looks up the palette and blends after that.
- The tilt is a rotation by the angle of the game.
- The display lies in the plane of the screen.

Each eye sees a layer moved sideways by
`depth * (1 - nearness / 0.8)` pixels, with a nearness of `64 / z`. The
player's car has a nearness of 1 and stands slightly in front of the
screen, the horizon is behind it. A depth of 3.15 of 320 pixels on the
3.2 m wide screen in the headset is half the distance between the eyes,
so the horizon looks infinitely far away. A monitor is smaller, and the
effect with it. Raise `--depth` there.

## Pictures of objects

The game never draws an object larger than its picture in the files, so
that picture has all the detail there is. `picture.c` finds it in memory
when the game draws an item and computes the place without rounding:

- **Roadside objects**: at the start of a race the game scales each picture
  to 5 to 37 sizes, for distances in steps of 4, and stores rows of runs.
  The first size (`4ed66`) is the picture itself.
- **Cars**: scaled while drawing, after the engine and the tires were
  copied into them. Their pixels identify them. Two more sets of the same
  pictures have other colors or are shadows.
- **Effects**: the same with zero as the clear color.
- **Walls, fences, banners**: textures (`391ed`) on four corners. Those for
  upright edges are stored by columns, from below. The game goes through
  them in even steps instead of perspective, and curved lines in the
  textures make up for that. Strips of 3 pixels do the same here.

The pictures collect in an atlas. The GPU gives it the colors of the
palette and makes smaller versions, which keep distant objects calm. If the
place does not fit what the game drew, the layer with its pixels is used.
A driver's name above a car is always such a layer.

Compared in three races, every pixel of cars, effects and walls that the
game drew was in the picture at that place (99.99%). Roadside objects
reached 90% to 97%, since the prepared sizes are a few pixels off.

## Widescreen

A wide window shows more at the sides. The middle stays the same picture.

- **Sky**: both layers repeat after 320 pixels, so the captured picture
  continues at its own other side.
- **Ground**: more columns of the outer tiles.
- **Items beside the screen**: the game goes through all items and computes
  their places, but draws nothing outside of 320 pixels. `picture_outside`
  takes them unless a hill hides them.
- **Items next to the camera**: the game leaves out those closer than 54
  units (`77960`), which are beside its screen, but not beside a wide one.
  `add_beside` reads them from the lists of the segments (`77a28`), from the
  one at the camera to four behind it. Walls are cut off at a distance of 16.
- **Display**: parts that touch each other form a group. A group within 120
  pixels of a side moves to the edge, the others stay in the middle.

The headset still shows 4:3.

## Headset

`vr.c` shows the two pictures on a flat screen that stays in place in the
room, and draws it again for each frame of the headset. The race itself
moves at the rate of the game. A race that surrounds the player is not
practical: the pictures of cars and objects are flat and face the camera,
and the road is only known in front of the car.

Monado can stand in for a headset. Start `monado-service` with
`XRT_COMPOSITOR_NULL=1 SIMULATED_ENABLE=1` and a private
`XDG_RUNTIME_DIR`, point `XR_RUNTIME_JSON` to its `openxr_monado.json` and
run `wrf --vr --screenshot FILE.png`. Its pixels are not square, so the
picture looks too wide.

## Ideas

- The game counts the retraces since the last frame and moves by as much,
  so its logic runs at up to 70 Hz. Other rates need interpolation
  between two scenes. A display with 60 Hz leaves out every seventh
  picture.
