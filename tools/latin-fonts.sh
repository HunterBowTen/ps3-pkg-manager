#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
SOURCE_COMMIT=e148e7c
FONTTOOLS=4.55.0
IMAGE=python:3.12-slim
UNICODES="U+0000-024F,U+0250-02FF,U+0300-036F,U+0370-03FF,U+0400-052F,U+1AB0-1AFF,U+1C80-1C8F,U+1D00-1DBF,\
U+1DC0-1DFF,U+1E00-1EFF,U+1F00-1FFF,U+2000-206F,U+2070-209F,U+20A0-20CF,U+2100-214F,U+2150-218F,U+2190-21FF,\
U+2200-22FF,U+2460-24FF,U+25A0-25FF,U+2600-26FF,U+2C60-2C7F,U+2DE0-2DFF,U+2E00-2E7F,U+A640-A69F,U+A720-A7FF,U+FB00-FB06,U+FFFD"
command -v docker >/dev/null && docker info >/dev/null 2>&1 || { echo "latin-fonts: Docker is not running" >&2; exit 2; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
for w in Regular SemiBold Bold; do
    git show "$SOURCE_COMMIT:third_party/fonts/NotoSans-$w.ttf" > "$work/NotoSans-$w-full.ttf"
done
docker run --rm --platform linux/amd64 -v "$work:/work" -w /work "$IMAGE" bash -euc "
    pip install --quiet --disable-pip-version-check --root-user-action=ignore fonttools==$FONTTOOLS
    for w in Regular SemiBold Bold; do
        pyftsubset NotoSans-\$w-full.ttf --unicodes='$UNICODES' --output-file=NotoSans-\$w.ttf \
            --no-hinting --name-IDs='*' --name-languages='*' --notdef-outline --layout-features='kern'
    done
"
for w in Regular SemiBold Bold; do
    cp "$work/NotoSans-$w.ttf" third_party/fonts/
    echo "latin-fonts: third_party/fonts/NotoSans-$w.ttf, $(($(wc -c < "third_party/fonts/NotoSans-$w.ttf") / 1024)) KB"
done
