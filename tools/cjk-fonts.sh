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
def legacy(codec, his, los):
    out = set()
    for hi in his:
        for lo in los:
            try:
                out.add(bytes([hi, lo]).decode(codec))
            except UnicodeDecodeError:
                pass
    return out
kana = {chr(c) for c in range(0x3000, 0x3100)} | {chr(c) for c in range(0xFF00, 0xFFF0)}
jis = legacy("euc_jp", range(0xA1, 0xFF), range(0xA1, 0xFF))
gb = legacy("gb2312", range(0xB0, 0xF8), range(0xA1, 0xFF))
big5 = legacy("big5", range(0xA4, 0xC7), list(range(0x40, 0x7F)) + list(range(0xA1, 0xFF)))
hangul = set()
for hi in range(0xB0, 0xC9):
    for lo in range(0xA1, 0xFF):
        try:
            hangul.add(bytes([hi, lo]).decode("euc_kr"))
        except UnicodeDecodeError:
            pass
sets = {
    "JP": chars("assets/i18n/ja.po") | kana | jis | gb | big5 | set("日本語"),
    "KR": chars("assets/i18n/ko.po") | hangul | set("한국어"),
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
