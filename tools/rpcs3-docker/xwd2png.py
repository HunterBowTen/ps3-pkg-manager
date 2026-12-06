import struct
import sys
import zlib


def png_chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)


def rgb_rows(pixels: bytes, width: int, height: int, bytes_per_line: int, bits_per_pixel: int, byte_order: int):
    step = bits_per_pixel // 8
    if bits_per_pixel == 32:
        offsets = (2, 1, 0) if byte_order == 0 else (1, 2, 3)
    else:
        offsets = (2, 1, 0) if byte_order == 0 else (0, 1, 2)
    r, g, b = offsets
    for y in range(height):
        line = pixels[y * bytes_per_line:y * bytes_per_line + width * step]
        row = bytearray(width * 3)
        row[0::3] = line[r::step]
        row[1::3] = line[g::step]
        row[2::3] = line[b::step]
        yield bytes(row)


def write_png(path: str, width: int, height: int, rows) -> None:
    raw = b"".join(b"\x00" + row for row in rows)
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(png_chunk(b"IHDR", header))
        out.write(png_chunk(b"IDAT", zlib.compress(raw, 6)))
        out.write(png_chunk(b"IEND", b""))


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: xwd -root -silent | xwd2png.py out.png", file=sys.stderr)
        return 2
    data = sys.stdin.buffer.read()
    if len(data) < 100:
        print("xwd2png: no dump on stdin", file=sys.stderr)
        return 1
    f = struct.unpack(">25I", data[:100])
    header_size, version = f[0], f[1]
    width, height = f[4], f[5]
    byte_order, bits_per_pixel, bytes_per_line = f[7], f[11], f[12]
    ncolors = f[19]
    if version != 7 or bits_per_pixel not in (24, 32):
        print(f"xwd2png: unsupported dump (version {version}, {bits_per_pixel} bpp)", file=sys.stderr)
        return 1
    start = header_size + ncolors * 12
    pixels = data[start:start + bytes_per_line * height]
    if len(pixels) < bytes_per_line * height:
        print("xwd2png: dump is short", file=sys.stderr)
        return 1
    write_png(sys.argv[1], width, height, rgb_rows(pixels, width, height, bytes_per_line, bits_per_pixel, byte_order))
    return 0


if __name__ == "__main__":
    sys.exit(main())
