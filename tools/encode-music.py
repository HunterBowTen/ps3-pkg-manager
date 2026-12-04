#!/usr/bin/env python3
"""Turns a song (any file ffmpeg reads) into the app's music file: 48 kHz
stereo IMA ADPCM, 4 bits a sample, which core/audio_mood.cpp decodes as it
plays (no MP3 or Vorbis decoder on the PS3 side).

    python3 -I tools/encode-music.py <song.mp3> assets/music/mood.pkgm

The file: "PKGMADP1", the rate and the frame count (32-bit big-endian), then
one byte a frame: the left sample's code in the high four bits, the right's
in the low four. Both channels start from a predictor of 0 and step index 0,
and the decoder starts there again when it loops.

Needs ffmpeg on the PATH. Silence at either end is cut (the loop has no gap),
and the loudness is evened to about -16 LUFS, near the synthesized pieces.
"""

import struct
import subprocess
import sys

RATE = 48000
TRIM = ("silenceremove=start_periods=1:start_threshold=-60dB,areverse,"
        "silenceremove=start_periods=1:start_threshold=-60dB,areverse,")

STEPS = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724,
    796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026,
    4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
    20350, 22385, 24623, 27086, 29794, 32767,
]
INDEX_MOVE = [-1, -1, -1, -1, 2, 4, 6, 8]


def encode_channel(samples):
    predictor, index = 0, 0
    codes = bytearray(len(samples))
    steps, moves = STEPS, INDEX_MOVE
    for i, sample in enumerate(samples):
        step = steps[index]
        diff = sample - predictor
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        delta = step >> 3
        if diff >= step:
            code |= 4
            diff -= step
            delta += step
        if diff >= step >> 1:
            code |= 2
            diff -= step >> 1
            delta += step >> 1
        if diff >= step >> 2:
            code |= 1
            delta += step >> 2
        predictor = predictor - delta if code & 8 else predictor + delta
        if predictor > 32767:
            predictor = 32767
        elif predictor < -32768:
            predictor = -32768
        index += moves[code & 7]
        if index < 0:
            index = 0
        elif index > 88:
            index = 88
        codes[i] = code
    return codes


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    source, target = argv[1], argv[2]
    pcm = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", source, "-vn", "-af", TRIM + "loudnorm=I=-16:TP=-1.5:LRA=11",
         "-ar", str(RATE), "-ac", "2", "-f", "s16le", "-"],
        check=True, stdout=subprocess.PIPE).stdout
    frames = len(pcm) // 4
    samples = struct.unpack("<%dh" % (2 * frames), pcm[:4 * frames])
    left = encode_channel(samples[0::2])
    right = encode_channel(samples[1::2])
    body = bytes((l << 4) | r for l, r in zip(left, right))
    with open(target, "wb") as f:
        f.write(b"PKGMADP1" + struct.pack(">II", RATE, frames) + body)
    print("%s: %d frames, %.1f s, %d bytes" % (target, frames, frames / RATE, 16 + len(body)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
