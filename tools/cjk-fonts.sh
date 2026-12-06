#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

NOTO_COMMIT=f8d157532fbfaeda587e826d4cd5b21a49186f7c
FONTTOOLS=4.55.0
IMAGE=python:3.12-slim

command -v docker >/dev/null && docker info >/dev/null 2>&1 || { echo "cjk-fonts: Docker is not running" >&2; exit 2; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
python3 -I - "$work" <<'EOF'
import sys
work = sys.argv[1]
def chars(path):
    with open(path, encoding="utf-8") as f:
        return {c for c in f.read() if ord(c) >= 0x2000}
sets = {
    "JP": chars("assets/i18n/ja.po") | set("日本語"),
    "KR": chars("assets/i18n/ko.po") | set("한국어"),
    "SC": chars("assets/i18n/zh-Hans.po") | set("简体中文"),
    "TC": chars("assets/i18n/zh-Hant.po") | set("繁體中文"),
}
for name, s in sets.items():
    with open("%s/%s.txt" % (work, name), "w", encoding="utf-8") as f:
        f.write("".join(sorted(s)))
    print("cjk-fonts: %s: %d characters" % (name, len(s)))
EOF

docker run --rm --platform linux/amd64 -v "$work:/work" -w /work "$IMAGE" bash -euc "
    pip install --quiet --disable-pip-version-check fonttools==$FONTTOOLS
    python - <<'PY'
import urllib.request
for r in ('JP', 'KR', 'SC', 'TC'):
    url = 'https://raw.githubusercontent.com/notofonts/noto-cjk/$NOTO_COMMIT/Sans/SubsetOTF/%s/NotoSans%s-Regular.otf' % (r, r)
    urllib.request.urlretrieve(url, 'NotoSans%s-Regular.otf' % r)
PY
    for r in JP KR SC TC; do
        pyftsubset NotoSans\$r-Regular.otf --text-file=\$r.txt --output-file=NotoSans\$r-Subset.otf \
            --no-hinting --desubroutinize --name-IDs='*' --name-languages='*' --notdef-outline \
            --layout-features='*'
    done
"
for r in JP KR SC TC; do
    cp "$work/NotoSans$r-Subset.otf" third_party/fonts/
    echo "cjk-fonts: third_party/fonts/NotoSans$r-Subset.otf, $(($(wc -c < "third_party/fonts/NotoSans$r-Subset.otf") / 1024)) KB"
done
