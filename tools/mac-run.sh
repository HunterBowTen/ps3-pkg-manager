#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

RUN_DIR="${RUN_DIR:-build/host/run}"
GAMES="${GAMES:-17500}"
DLC="${DLC:-8000}"
SCRIPT="${1:-wait:500 idle shot:01-games hold:down:1500 idle shot:02-scrolled r1 idle shot:03-dlc x wait:800 idle shot:04-details o idle shot:05-back quit}"

[ "${FRESH:-0}" = 1 ] && rm -rf "$RUN_DIR"
mkdir -p "$RUN_DIR/data/ContentJSONs" "$RUN_DIR/assets" "$RUN_DIR/shots"
RUN_DIR="$(cd "$RUN_DIR" && pwd)"

for f in assets/*; do
  [ -e "$RUN_DIR/assets/$(basename "$f")" ] || ln -s "$(pwd)/$f" "$RUN_DIR/assets/$(basename "$f")"
done
[ -e "$RUN_DIR/assets/fonts" ] || ln -s "$(pwd)/third_party/fonts" "$RUN_DIR/assets/fonts"

make_list() {
  local file="$1" count="$2" prefix="$3" kind="$4"
  [ -s "$file" ] && [ "$(wc -l < "$file")" -eq "$count" ] && return
  awk -v n="$count" -v p="$prefix" -v kind="$kind" 'BEGIN {
    split("UP EP JP HP", regions, " ");
    for (i = 0; i < n; i++) {
      r = regions[i % 4 + 1];
      tid = sprintf("%s%05d", p, i);
      cid = sprintf("%s0000-%s_00-%016d", r, tid, i);
      printf "%s;0;Synthetic %s %05d;A test entry.;0123456789ABCDEF0123456789ABCDEF;http://127.0.0.1:9/pkg/%s.pkg;%d;\n", \
        cid, kind, i, cid, 100000000 + i * 1000;
    }
  }' > "$file"
}
if [ -n "${LISTS:-}" ]; then
  rm -f "$RUN_DIR/data/ContentJSONs/"*
  for f in "$LISTS"/*.json "$LISTS"/pkgi_*.txt; do [ -f "$f" ] && cp "$f" "$RUN_DIR/data/ContentJSONs/"; done
else
  make_list "$RUN_DIR/data/ContentJSONs/pkgi_games.txt" "$GAMES" "NPUB" "Game"
  make_list "$RUN_DIR/data/ContentJSONs/pkgi_dlcs.txt" "$DLC" "NPUA" "DLC"
fi

rm -rf "$RUN_DIR/data/system/vsh"
for root in game_pkg task; do
  for (( i = 1; i <= ${TASKS:-6}; i++ )); do
    d="$RUN_DIR/data/system/vsh/$root/1000000$i"
    mkdir -p "$d"
    : > "$d/d0.pdb"; : > "$d/f0.pdb"; : > "$d/ICON_FILE"
    : > "$d/EP0000-OTHER0000$i""_00-0000000000000000.pkg"
  done
done

export PKGM_DATA="$RUN_DIR/data"
export PKGM_ASSETS="$RUN_DIR/assets"
export PKGM_EXIT_AT_END=1
export PKGM_DEBUG=1
export PKGM_RESOLUTION="${PKGM_RESOLUTION:-720}"

start=$(date +%s)
"./build/host/pkg-manager${APP:+-$APP}" --script "$SCRIPT" --shots "$RUN_DIR/shots" > "$RUN_DIR/stdout.log" 2>&1 || true
echo "ran in $(( $(date +%s) - start )) s; shots in $RUN_DIR/shots, log in $RUN_DIR/data/pkg-manager.log"
