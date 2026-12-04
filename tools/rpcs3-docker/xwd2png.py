import struct
import sys

from PIL import Image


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
    if bits_per_pixel == 32:
        raw = "BGRX" if byte_order == 0 else "XRGB"
    else:
        raw = "BGR" if byte_order == 0 else "RGB"
    img = Image.frombuffer("RGB", (width, height), pixels, "raw", raw, bytes_per_line, 1)
    img.save(sys.argv[1], "PNG")
    return 0


if __name__ == "__main__":
    sys.exit(main())
