# Asset formats

`nix run .#assets -- --png --wav` writes the files of the CD to
`local/assets/files`, pictures to `png` and the music to `wav`. The tool,
`tools/assets.py`, needs nothing but Python and can also run directly.

Numbers are little-endian unless marked BE. Pictures hold color numbers.
Zero is clear, except in pictures of a whole screen.

| File | Content |
| --- | --- |
| `*.RAW` | Picture: `mhwanh`, 0, 4, then width, height and 256 as 16 bits BE, up to 32 bytes; 256 colors with 8 bits per channel; pixels |
| `BACK/BLOXxy` | 16 ground tiles of 640×32, and the colors of the race |
| `BACK/SKYxyAPn` | Layers of the sky |
| `OBJS/OBJSxy.MAW` | Roadside objects: 16-bit count, 2 bytes, 29 offsets from byte 120, `RAW` pictures |
| `TEXT/TEXTxy.MAW` | Textures of walls and banners: 32-bit count, 101 offsets from byte 408, `RAW` pictures with only 40 bytes of the colors |
| `DATA/CARS.MAW` | 27 views of a car: 12 bytes with the size as above, pixels, and for each row the clear pixels to the left, the pixels, and the clear ones to the right as 16 bits |
| `DATA/TYRES.OFF`, `.256` | For each view a 32-bit offset and x, y, width, height of four tires, −1 for hidden ones. Two pictures of each tire follow each other. |
| `DATA/ENGINES.OFF`, `.256` | The same with one engine |
| `DATA/HERO*.MAW` | 27 views of a driver: width and height as 16 bits BE, pixels |
| `BIGI/*.PAR` | Large pictures in rows of runs, see below |
| `DATA/*.COD` | Fonts, dust and numbers as programs, see below |
| `MAP/LEVELxy.*` | Tracks, not converted |
| `SPL/*.MOD` | Sound effects in ProTracker modules, which most players open |
| `LOGO/LOGO.DAT`, `DATA/SHADOWS.DAT` | Not converted |

`x` is the cup and `y` the stage. Cars, drivers and effects have no colors
of their own and appear with those of `--stage`, 00 by default. The PNG
files of cars include the first picture of the tires and the engine.

**PAR**: a row starts with the 32-bit offset of the next one, −1 in the
last, and 16 bytes that the game uses for scrolling. Then clear pixels and
pixels alternate. Each run has the length of the previous run and its own
as 16 bits. Rows begin and end with about 2000h clear pixels. The colors are
those of `INTROP3.RAW`.

**COD**: a table with a pair of 32-bit offsets for each picture, counted
from the end of the table: pixels, and x86 code that copies them with
`MOVSB` and `MOVSD`, skips clear ones with `ADD EDI`, and goes to the next
row with `ADD EDI, EDX`.

The data track also has the programs, and the 18 audio tracks are music.
