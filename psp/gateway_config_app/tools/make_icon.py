#!/usr/bin/env python3
"""Generate the app's small XMB icon using its native pixel/vector style."""
from pathlib import Path
import struct
import zlib

width, height = 144, 80
pixels = bytearray(bytes((14, 18, 25)) * width * height)


def rect(x, y, w, h, color):
    for row in range(max(y, 0), min(y + h, height)):
        for col in range(max(x, 0), min(x + w, width)):
            at = (row * width + col) * 3
            pixels[at:at + 3] = bytes(color)


accent, text, panel = (79, 208, 220), (231, 241, 247), (26, 33, 43)
rect(13, 23, 118, 43, panel)
rect(19, 18, 106, 53, panel)
rect(35, 24, 74, 41, accent)
rect(38, 27, 68, 35, (14, 18, 25))
rect(19, 40, 12, 4, text)
rect(23, 36, 4, 12, text)
rect(117, 37, 4, 4, text)
rect(113, 45, 4, 4, text)
rect(115, 4, 22, 3, accent)
rect(112, 7, 3, 14, accent)
rect(137, 7, 3, 14, accent)
rect(115, 16, 4, 8, accent)
rect(133, 16, 4, 8, accent)
glyphs = {
    'P': (30, 17, 17, 30, 16, 16, 16),
    'I': (31, 4, 4, 4, 4, 4, 31),
    'C': (14, 17, 16, 16, 16, 17, 14),
    'O': (14, 17, 17, 17, 17, 17, 14),
}
for index, letter in enumerate('PICO'):
    for row, bits in enumerate(glyphs[letter]):
        for col in range(5):
            if bits & (16 >> col):
                rect(49 + index * 12 + col * 2, 36 + row * 2, 2, 2, text)


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


rows = b''.join(b'\0' + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))
png = b'\x89PNG\r\n\x1a\n'
png += chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')
Path(__file__).resolve().parents[1].joinpath('assets/ICON0.PNG').write_bytes(png)
