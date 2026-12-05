# games/voltswarm/make_assets.py: writes the game's baked texture assets (assets/img/*.png).
# Python standard library only (zlib + struct). Run from anywhere: python games/voltswarm/make_assets.py
# The output is checked in; rerun only to change the art.
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "assets", "img")


def write_png(path, width, height, rgba_rows):
    raw = b"".join(b"\x00" + bytes(row) for row in rgba_rows)

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def hash01(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def floor_tile():
    # 64 x 64: a dark hex-tech floor plate, tileable, drawn 2 x 2 m in game.
    size = 64
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            n = hash01(x // 2, y // 2, 7) * 0.5 + hash01(x, y, 3) * 0.5
            r, g, b = 14 + n * 6, 17 + n * 7, 30 + n * 10
            # plate seams on the tile edges
            edge = min(x, y, size - 1 - x, size - 1 - y)
            if edge == 0:
                r, g, b = 30, 40, 66
            elif edge == 1:
                r, g, b = 9, 11, 20
            # inner panel bevel
            if edge in (6, 7) and 6 <= x <= size - 7 and 6 <= y <= size - 7:
                r, g, b = r + 6, g + 8, b + 14
            # corner bolts
            for cx, cy in ((3, 3), (size - 4, 3), (3, size - 4), (size - 4, size - 4)):
                if (x - cx) ** 2 + (y - cy) ** 2 <= 2:
                    r, g, b = 52, 64, 96
            # a faint center glyph: a small diamond
            if abs(x - 31.5) + abs(y - 31.5) in (9.0, 10.0):
                r, g, b = r + 8, g + 14, b + 22
            row += [int(min(255, r)), int(min(255, g)), int(min(255, b)), 255]
        rows.append(row)
    return size, size, rows


def main():
    os.makedirs(OUT, exist_ok=True)
    w, h, rows = floor_tile()
    write_png(os.path.join(OUT, "floor.png"), w, h, rows)
    print("wrote", os.path.join(OUT, "floor.png"))


if __name__ == "__main__":
    main()
