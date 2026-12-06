#!/usr/bin/env python3
"""Turns a song (any file ffmpeg reads) into the app's music file: a small
MP3, mono at 22.05 kHz and 24 kbps, which core/audio_mood.cpp decodes with
minimp3 as it plays.

    python3 -I tools/encode-music.py <song> assets/music/mood.mp3

Needs ffmpeg with libmp3lame on the PATH. Silence at either end is cut (the
loop has no gap), and the loudness is evened to about -16 LUFS, near the
synthesized pieces.
"""

import os
import subprocess
import sys

RATE = 22050
BITRATE = "24k"
TRIM = ("silenceremove=start_periods=1:start_threshold=-60dB,areverse,"
        "silenceremove=start_periods=1:start_threshold=-60dB,areverse,")


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    source, target = argv[1], argv[2]
    subprocess.run(
        ["ffmpeg", "-v", "error", "-y", "-i", source, "-vn", "-map_metadata", "-1",
         "-af", TRIM + "loudnorm=I=-16:TP=-1.5:LRA=11", "-ar", str(RATE), "-ac", "1",
         "-c:a", "libmp3lame", "-b:a", BITRATE, "-write_xing", "0", "-id3v2_version", "0", target],
        check=True)
    print("%s: %d bytes" % (target, os.path.getsize(target)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
