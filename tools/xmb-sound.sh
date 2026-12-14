#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
enc="${ATRACDENC:-$(command -v atracdenc || true)}"
[ -x "$enc" ] || { echo "xmb-sound: no atracdenc (set ATRACDENC)" >&2; exit 2; }
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT

track="chiptune" song="" length=5
if [ $# -gt 0 ] && [ "$1" = "--track" ]; then track="${2:?--track needs a name}"; shift 2
elif [ $# -gt 0 ]; then track=""; song="$1"; shift; fi
start="${1:-0}"

if [ -n "$track" ]; then
  clang++ -std=c++17 -O2 -Isource -Ithird_party tools/render-track.cpp source/core/audio.cpp \
    source/core/audio_music.cpp source/core/audio_songs.cpp -o "$tmp/render-track"
  "$tmp/render-track" "$track" "$(awk "BEGIN{print $start + $length + 1}")" "$tmp/music.f32"
  input=(-f f32le -ar 48000 -ac 2 -i "$tmp/music.f32")
else
  input=(-i "$song")
fi
ffmpeg -v error -y -ss "$start" -t "$length" "${input[@]}" \
  -af "loudnorm=I=-16:TP=-1.5:LRA=11,afade=t=in:d=0.3,afade=t=out:st=$(awk "BEGIN{print $length - 1}"):d=1" \
  -ar 48000 -ac 2 -c:a pcm_s16le "$tmp/snd0-48k.wav"
python3 -I tools/xmb-at3.py relabel "$tmp/snd0-48k.wav" "$tmp/snd0.wav"
"$enc" -e atrac3 --container oma -i "$tmp/snd0.wav" -o "$tmp/snd0.oma" > /dev/null
python3 -I tools/xmb-at3.py wrap "$tmp/snd0.oma" "$tmp/snd0.wav" assets/ps3/SND0.AT3
ffprobe -v error -show_entries stream=codec_name,sample_rate,channels,bit_rate -of csv=p=0 assets/ps3/SND0.AT3
echo "assets/ps3/SND0.AT3: ${track:-$song}, $(wc -c < assets/ps3/SND0.AT3) bytes"
