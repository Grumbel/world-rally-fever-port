#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract the files on the CD of World Rally Fever, and convert its pictures
to PNG and its music to WAV. docs/assets.md describes the formats."""

import argparse
import re
import struct
import sys
import wave
import zlib
from pathlib import Path

SECTOR = 2352
MAGIC = b"mhwanh\0\4"
CAR_FRAMES = 27


class FormatError(Exception):
    pass


class Disc:
    """A raw image with a cue sheet: one data track and audio"""

    def __init__(self, game):
        cue = (game / "WRF.DAT").read_text("ascii")
        self.file = open(game / re.search(r'FILE "([^"/\\]+)"', cue)[1], "rb")
        self.sectors = self.file.seek(0, 2) // SECTOR
        self.tracks = []  # Number, whether it is audio, start of each index
        for line in cue.splitlines():
            if m := re.match(r"\s*TRACK (\d+) (\S+)", line):
                self.tracks.append((int(m[1]), m[2] == "AUDIO", {}))
            elif m := re.match(r"\s*INDEX (\d+) (\d+):(\d+):(\d+)", line):
                minute, second, frame = map(int, m.groups()[1:])
                self.tracks[-1][2][int(m[1])] = (minute * 60 + second) * 75 + frame

    def raw(self, first, count):
        self.file.seek(first * SECTOR)
        return self.file.read(count * SECTOR)

    def data(self, first, size):
        raw = self.raw(first, (size + 2047) // 2048)
        # Mode 2, form 1: 24 bytes before the data
        return b"".join(raw[i + 24:i + 2072] for i in range(0, len(raw), SECTOR))[:size]

    def files(self, entry=None, path=""):
        entry = entry or self.data(16, 2048)[156:190]
        directory = self.data(*struct.unpack_from("<I4xI", entry, 2))
        at = 0
        while at < len(directory):
            size = directory[at]
            if not size:  # Entries do not cross sectors.
                at = (at // 2048 + 1) * 2048
                continue
            e = directory[at:at + size]
            at += size
            name = e[33:33 + e[32]]
            if name in (b"\0", b"\1"):
                continue
            name = name.decode("ascii").split(";")[0]
            if not re.fullmatch(r"[\w!#$%&'()@^{}~-][\w!#$%&'()@^{}~.-]*", name):
                raise FormatError(f"Unexpected file name {name!r}")
            if e[25] & 2:
                yield from self.files(e, path + name + "/")
            else:
                yield path + name, self.data(*struct.unpack_from("<I4xI", e, 2))

    def audio(self):
        for i, (number, audio, index) in enumerate(self.tracks):
            if audio:
                following = self.tracks[i + 1][2] if i + 1 < len(self.tracks) else {}
                end = following.get(0, following.get(1, self.sectors))
                yield number, self.raw(index[1], end - index[1])


class Picture:
    """Color numbers. Without a palette it needs the one of a race."""

    def __init__(self, width, height, pixels, palette=None, clear=None):
        if not (0 < width <= 4096 and 0 < height <= 4096) or len(pixels) < width * height:
            raise FormatError(f"{width}x{height} pixels do not fit")
        self.width, self.height = width, height
        self.pixels = bytes(pixels[:width * height])
        self.palette, self.clear = palette, clear

    def png(self, palette):
        def chunk(kind, data):
            return (struct.pack(">I", len(data)) + kind + data +
                    struct.pack(">I", zlib.crc32(kind + data)))
        rows = b"".join(b"\0" + self.pixels[i:i + self.width]
                        for i in range(0, len(self.pixels), self.width))
        alpha = b"" if self.clear is None else chunk(b"tRNS", b"\xff" * self.clear + b"\0")
        return (b"\x89PNG\r\n\x1a\n" +
                chunk(b"IHDR", struct.pack(">2I5B", self.width, self.height, 8, 3, 0, 0, 0)) +
                chunk(b"PLTE", self.palette or palette) + alpha +
                chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def joined(rows):
    width = max(map(len, rows), default=0)
    return Picture(width, len(rows), b"".join(r.ljust(width, b"\0") for r in rows), clear=0)


def raw_picture(data, clear=0):
    """RAW: a header, 256 colors, pixels"""
    if data[:8] != MAGIC:
        raise FormatError("no picture")
    width, height, colors = struct.unpack_from(">3H", data, 8)
    if colors != 256 or len(data) < 800 + width * height:
        raise FormatError("not a single picture")
    palette = data[32:800]
    # Some have other data in place of the colors. They appear in races.
    if palette[:4] == b"TANG":
        palette = None
    screen = width >= 320 or width * height >= 30000
    return Picture(width, height, data[800:], palette, None if screen else clear)


def objects(data):
    """OBJS: a number, 29 offsets, RAW pictures"""
    count, = struct.unpack_from("<H", data)
    for i, offset in enumerate(struct.unpack_from("<29I", data, 4)[:count]):
        picture = raw_picture(data[120 + offset:], 0)
        picture.clear, picture.palette = 0, None
        yield f"{i:02}", picture


def textures(data):
    """TEXT: a number, 101 offsets, pictures with only 40 bytes of the colors"""
    count, = struct.unpack_from("<H", data)
    for i, offset in enumerate(struct.unpack_from("<101I", data, 4)[:count]):
        at = 408 + offset
        if data[at:at + 8] == MAGIC:
            width, height = struct.unpack_from(">2H", data, at + 8)
            yield f"{i:02}", Picture(width, height, data[at + 72:], clear=0)


def cars(files):
    """CARS: pictures without colors, each followed by its rows of a first
    pixel, a number of pixels and the rest. The engine and the four tires are
    pasted in."""
    data, at = files["DATA/CARS.MAW"], 0
    tires, engines = files["DATA/TYRES.256"], files["DATA/ENGINES.256"]
    for i in range(CAR_FRAMES):
        if data[at:at + 8] != MAGIC:
            raise FormatError(f"no car {i}")
        width, height = struct.unpack_from(">2H", data, at + 8)
        pixels = bytearray(data[at + 12:at + 12 + width * height])
        rows = at + 12 + width * height
        at = rows + 6 * height

        def paste(source, start, x, y, w, h):
            for row in range(h):
                to = (y + row) * width + x
                pixels[to:to + w] = source[start + row * w:start + row * w + w]

        part = files["DATA/TYRES.OFF"][i * 36:]
        start, = struct.unpack_from("<I", part)
        for tire in range(4):
            x, y, w, h = struct.unpack_from("<4H", part, 4 + tire * 8)
            if x != 0xffff:
                paste(tires, start, x, y, w, h)
                start += 2 * w * h  # Two pictures for the rotation
        paste(engines, *struct.unpack_from("<I4H", files["DATA/ENGINES.OFF"], i * 12))
        for y in range(height):
            first, count, _ = struct.unpack_from("<3H", data, rows + y * 6)
            line = y * width
            pixels[line:line + first] = bytes(first)
            pixels[line + first + count:line + width] = bytes(width - first - count)
        yield f"{i:02}", Picture(width, height, pixels, clear=0)


def drivers(data):
    """HERO: width, height and pixels, one after the other"""
    at = 0
    for i in range(CAR_FRAMES):
        width, height = struct.unpack_from(">2H", data, at)
        yield f"{i:02}", Picture(width, height, data[at + 4:], clear=0)
        at += 4 + width * height


def parallax(data):
    """PAR: linked rows of runs that alternate between clear and pixels, with
    about 2000h clear pixels at both ends. The rest of a row's header is where
    the game continues to scroll."""
    rows, at = [], 0
    while True:
        following, = struct.unpack_from("<I", data, at)
        solid, p, row = False, at + 20, bytearray()
        while len(row) < 0x3fff:
            length, = struct.unpack_from("<2xH", data, p)
            p += 4
            row += data[p:p + length] if solid else bytes(length)
            p += length if solid else 0
            solid = not solid
        rows.append(row)
        if following == 0xffffffff:
            break
        if following <= at:
            raise FormatError("rows out of order")
        at = following
    left = min(len(row) - len(row.lstrip(b"\0")) for row in rows)
    return joined([row.rstrip(b"\0")[left:] for row in rows])


def program(data, source, code):
    """Run x86 code that copies pixels to the screen."""
    rows, row = [], bytearray()
    while True:
        op = data[code]
        if op in (0xa4, 0xa5):  # MOVSB, MOVSD
            size = 1 if op == 0xa4 else 4
            row += data[source:source + size]
            source += size
            code += 1
        elif op == 0x47:  # INC EDI
            row += b"\0"
            code += 1
        elif op == 0x83 and data[code + 1] == 0xc7:  # ADD EDI, byte
            row += bytes(data[code + 2])
            code += 3
        elif op == 0x81 and data[code + 1] == 0xc7:  # ADD EDI, dword
            row += bytes(min(struct.unpack_from("<I", data, code + 2)[0], 4096))
            code += 6
        elif op == 0x03 and data[code + 1] == 0xfa:  # ADD EDI, EDX: next row
            rows.append(row)
            row = bytearray()
            code += 2
        elif op == 0xc3:  # RET
            break
        else:
            raise FormatError(f"unknown code {op:02x}")
    if row:
        rows.append(row)
    return joined(rows)


def programs(data):
    """COD: a table with the places of pixels and code for each picture,
    counted from its end"""
    table, last = [], -1
    for source, code in struct.iter_unpack("<2I", data[:len(data) // 8 * 8]):
        if not last < source <= code < len(data):
            break
        table.append((source, code))
        last = code
    base = 8 * len(table)
    for i, (source, code) in enumerate(table):
        if data[base + code] == 0xc3:  # The space of a font
            continue
        yield f"{i:02}", program(data, base + source, base + code)


def convert(files, stage):
    """All pictures as a path without extension, the picture and its palette"""
    race = {name[9:11]: data[32:800] for name, data in files.items()
            if re.fullmatch(r"BACK/BLOX\d\d\.RAW", name)}
    if stage not in race:
        raise FormatError(f"no stage {stage}")
    for name, data in files.items():
        base, extension = name.rsplit(".", 1)
        palette = race[stage]
        if extension == "RAW":
            parts = [("", raw_picture(data))]
        elif re.fullmatch(r"OBJS/OBJS\d\d\.MAW", name):
            parts, palette = objects(data), race[name[9:11]]
        elif re.fullmatch(r"TEXT/TEXT\d\d\.MAW", name):
            parts, palette = textures(data), race[name[9:11]]
        elif name == "DATA/CARS.MAW":
            parts = cars(files)
        elif re.fullmatch(r"DATA/HERO..\.MAW", name):
            parts = drivers(data)
        elif extension == "PAR":
            parts, palette = [("", parallax(data))], files["BIGI/INTROP3.RAW"][32:800]
        elif extension == "COD" and name.startswith("DATA/"):
            parts = programs(data)
        else:
            continue
        for part, picture in parts:
            yield base + (f"/{part}" if part else ""), picture, palette


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "xb") as f:
        f.write(data)


def main():
    parser = argparse.ArgumentParser(prog="wrf-assets", description=__doc__)
    parser.add_argument("--png", action="store_true", help="convert the pictures")
    parser.add_argument("--wav", action="store_true", help="convert the music (650 MB)")
    parser.add_argument("--stage", default="00", metavar="XY",
                        help="cup and stage, 00 to 33, whose colors the cars get")
    parser.add_argument("game", nargs="?", default="local/World Rally Fever", type=Path)
    parser.add_argument("destination", nargs="?", default="local/assets", type=Path)
    args = parser.parse_args()
    if args.destination.exists():
        sys.exit(f"Refusing to overwrite {args.destination}. Specify a new destination.")
    try:
        disc = Disc(args.game)
        files = dict(disc.files())
        for name, data in files.items():
            write(args.destination / "files" / name, data)
        print(f"{len(files)} files")
        if args.png:
            count = 0
            for name, picture, palette in convert(files, args.stage):
                write(args.destination / "png" / (name + ".png"), picture.png(palette))
                count += 1
            print(f"{count} pictures")
        if args.wav:
            for number, samples in disc.audio():
                path = args.destination / "wav" / f"track{number:02}.wav"
                path.parent.mkdir(parents=True, exist_ok=True)
                with wave.open(str(path), "wb") as out:
                    out.setparams((2, 2, 44100, 0, "NONE", None))
                    out.writeframes(samples)
                print(path.name)
    except (OSError, FormatError, KeyError, TypeError, struct.error, IndexError) as e:
        sys.exit(f"Extraction failed: {e}")


if __name__ == "__main__":
    main()
