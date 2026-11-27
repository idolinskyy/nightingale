#!/usr/bin/env python3
"""Пише піктограму пакунка без сторонніх бібліотек."""

import struct
import sys
import zlib


def chunk(tag, data):
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def pixel(x, y, size):
    blue = (29, 78, 216, 255)
    white = (255, 255, 255, 255)
    margin = size // 6
    left = margin
    right = size - margin
    top = size // 3
    bottom = size - margin
    mid = size // 2
    if left <= x < right and top <= y < bottom and (abs(x - mid) > size // 28 or y > top + size // 10):
        if abs(x - mid) < size // 18 and y > top + size // 8:
            return blue
        return white
    return blue


def main():
    size = 256
    path = sys.argv[1]
    rows = []
    for y in range(size):
        row = bytearray(b"\x00")
        for x in range(size):
            row.extend(pixel(x, y, size))
        rows.append(row)
    raw = b"".join(rows)
    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as output:
        output.write(png)


if __name__ == "__main__":
    main()
