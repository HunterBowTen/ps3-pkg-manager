#!/usr/bin/env bash
set -uo pipefail
cd "$(dirname "$0")/.."

OUT="${SMOKE_OUT:-build/smoke}"
PORT="${SMOKE_PORT:-8765}"
WITH_PS3=0
WITH_SDL=0
ONLY=()
for a in "$@"; do
  case "$a" in
    --ps3) WITH_PS3=1 ;;
    --sdl) WITH_SDL=1 ;;
    --all) WITH_PS3=1; WITH_SDL=1 ;;
    S[0-9][0-9]) ONLY+=("$a") ;;
    *) echo "usage: tools/smoke.sh [--sdl] [--ps3] [--all] [S01 S02 ...]" >&2; exit 2 ;;
  esac
done

RUN_DIR="$OUT/run"
DATA="$RUN_DIR/data"
LOG="$DATA/pkg-manager.log"
DL="$DATA/Downloads"
SHOTS="$OUT/shots"
RESULTS=()
FAILED=0

wanted() {
  [ ${#ONLY[@]} -eq 0 ] && return 0
  local id
  for id in "${ONLY[@]}"; do [ "$id" = "$1" ] && return 0; done
  return 1
}
pass() { RESULTS+=("PASS  $1  $2"); echo "PASS  $1  $2"; }
fail() { RESULTS+=("FAIL  $1  $2"); echo "FAIL  $1  $2"; FAILED=1; }
skip() { RESULTS+=("SKIP  $1  $2"); }

app() {
  local id="$1" script="$2"
  rm -f "$RUN_DIR/shots/"*.png "$DATA/crash.log"
  RUN_DIR="$RUN_DIR" LISTS="$OUT/lists" PKGM_USB_ROOT="$PWD/$OUT/usb" tools/mac-run.sh "$script" >/dev/null 2>&1
  local f
  for f in "$RUN_DIR/shots/"*.png; do [ -f "$f" ] && cp "$f" "$SHOTS/$id-$(basename "$f")"; done
  if [ -f "$DATA/crash.log" ]; then fail "$id" "crash.log written"; return 1; fi
  if ! grep -q 'quit: leaving' "$LOG"; then fail "$id" "the app did not quit cleanly"; return 1; fi
  return 0
}
pkg() { echo "$DL/[NPUB9000$1] Test Title $1.pkg"; }
same() { cmp -s "$(pkg "$1")" "$OUT/www/T$1.pkg"; }

stop_server() { [ -n "${SERVER:-}" ] && kill "$SERVER" 2>/dev/null; }
trap stop_server EXIT

if wanted S01; then
  if make -j8 host tests sdl >"$OUT.build.log" 2>&1 && ./build/host/tests >"$OUT.tests.log" 2>&1 &&
     python3 -I -m unittest discover -s tools -p 'test_*.py' >>"$OUT.tests.log" 2>&1 &&
     python3 -I tools/i18n.py check >>"$OUT.tests.log" 2>&1 && tools/check-layers.sh >>"$OUT.tests.log" 2>&1; then
    pass S01 "build, unit tests, translation and layer checks"
  else
    fail S01 "build or tests failed (see $OUT.build.log, $OUT.tests.log)"
  fi
else
  make -j8 host sdl >"$OUT.build.log" 2>&1 || { echo "build failed: $OUT.build.log" >&2; exit 1; }
  skip S01 "not selected"
fi

rm -rf "$OUT"
mkdir -p "$SHOTS"
python3 -I tools/smoke/fixtures.py "$OUT" "$PORT"
SMOKE_THROTTLE=0.05 python3 -I tools/smoke/serve.py "$OUT/www" "$PORT" &
SERVER=$!
for _ in $(seq 1 50); do curl -s -o /dev/null "http://127.0.0.1:$PORT/T2.pkg" -r 0-0 && break; sleep 0.1; done

FRESH=1 RUN_DIR="$RUN_DIR" LISTS="$OUT/lists" tools/mac-run.sh "wait:300 quit" >/dev/null 2>&1

if wanted S02 && app S02 "wait:800 idle shot:grid x wait:500 idle shot:details quit"; then
  if grep -q 'catalog: 3 titles' "$LOG" && [ -f "$SHOTS/S02-details.png" ]; then
    pass S02 "list loads (3 titles), store grid and details page"
  else
    fail S02 "the test list did not load as 3 titles"
  fi
elif ! wanted S02; then skip S02 "not selected"; fi

if wanted S03 && app S03 "wait:800 idle x wait:300 idle x wait:5000 idle shot:downloaded quit"; then
  if same 0; then pass S03 "download completes, file identical to the server's"; else fail S03 "T0 missing or different"; fi
elif ! wanted S03; then skip S03 "not selected"; fi

if wanted S04 && app S04 "wait:800 idle right idle x wait:300 idle x wait:2500 idle quit"; then
  if [ -f "$(pkg 1).part" ] && [ ! -f "$(pkg 1)" ]; then
    pass S04 "quitting mid-download keeps the .part file"
  else
    fail S04 "no .part file after quitting mid-download"
  fi
elif ! wanted S04; then skip S04 "not selected"; fi

if wanted S05 && app S05 "wait:800 idle right idle x wait:300 idle x wait:16000 idle shot:resumed quit"; then
  if grep -q 'restored 1 saved download' "$LOG" && same 1 && [ ! -f "$(pkg 1).part" ]; then
    pass S05 "download resumes after a restart and completes identical"
  else
    fail S05 "resume did not finish with an identical file"
  fi
elif ! wanted S05; then skip S05 "not selected"; fi

if wanted S06 && app S06 "wait:800 idle r1 idle shot:list x wait:1500 idle shot:sent quit"; then
  if grep -q 'installer: task [0-9]* completed' "$LOG"; then
    pass S06 "Downloads list and Send to XMB (install task written)"
  else
    fail S06 "no install task written"
  fi
elif ! wanted S06; then skip S06 "not selected"; fi

if wanted S07; then
  before=$(ls "$DL"/*.pkg 2>/dev/null | wc -l)
  if app S07 "wait:800 idle r1 idle square wait:300 idle shot:confirm down idle x wait:800 idle shot:deleted quit"; then
    after=$(ls "$DL"/*.pkg 2>/dev/null | wc -l)
    if [ "$before" -gt 0 ] && [ "$after" -eq $((before - 1)) ]; then
      pass S07 "Delete file through the confirm dialog removes one PKG"
    else
      fail S07 "PKG count went from $before to $after"
    fi
  fi
else skip S07 "not selected"; fi

if wanted S08 && app S08 "wait:800 idle r1 r1 idle down idle x idle x wait:300 idle x wait:1500 idle shot:imported quit"; then
  if grep -q 'list addresses imported from .*/usb0/pkg-manager-sources.json' "$LOG"; then
    pass S08 "Import from USB reads pkg-manager-sources.json"
  else
    fail S08 "pkg-manager-sources.json was not imported"
  fi
elif ! wanted S08; then skip S08 "not selected"; fi

if wanted S09 && app S09 "wait:800 idle r1 r1 idle down down down down down x down x idle shot:about right right right right right right right right idle shot:credits quit"; then
  if [ -f "$SHOTS/S09-about.png" ] && [ -f "$SHOTS/S09-credits.png" ]; then
    pass S09 "About and Credits pages open (review S09-*.png)"
  else
    fail S09 "About or Credits screenshot missing"
  fi
elif ! wanted S09; then skip S09 "not selected"; fi

if wanted S10; then
  bad=""
  for po in assets/i18n/*.po; do
    lang="$(basename "$po" .po)"
    python3 -I - "$DATA/config.json" "$lang" <<'EOF'
import json, sys
c = json.load(open(sys.argv[1]))
c.setdefault("PKGMANAGER", {})["language"] = sys.argv[2]
json.dump(c, open(sys.argv[1], "w"))
EOF
    app "S10-$lang" "wait:600 idle r1 idle shot:downloads r1 idle shot:settings quit" >/dev/null || bad="$bad $lang"
  done
  python3 -I - "$DATA/config.json" <<'EOF'
import json, sys
c = json.load(open(sys.argv[1]))
c.setdefault("PKGMANAGER", {})["language"] = "en"
json.dump(c, open(sys.argv[1], "w"))
EOF
  if [ -z "$bad" ]; then pass S10 "every language starts and draws (review S10-*.png)"; else fail S10 "failed in:$bad"; fi
else skip S10 "not selected"; fi

if [ "$WITH_SDL" = 1 ] && wanted S11; then
  SDL_DATA="$PWD/$OUT/sdl-data"
  mkdir -p "$SDL_DATA" "$SHOTS/sdl"
  PKGM_DATA="$SDL_DATA" PKGM_ASSETS="$RUN_DIR/assets" PKGM_EXIT_AT_END=1 \
    ./build/host/pkg-manager-sdl --script "wait:1500 idle shot:S11-sdl quit" --shots "$PWD/$SHOTS" >/dev/null 2>&1
  if grep -q 'quit: leaving' "$SDL_DATA/pkg-manager.log" 2>/dev/null && [ -f "$SHOTS/S11-sdl.png" ]; then
    pass S11 "SDL desktop app opens a window, draws and quits"
  else
    fail S11 "SDL app did not start or quit cleanly"
  fi
elif ! wanted S11; then skip S11 "not selected"
else skip S11 "needs --sdl"; fi

if [ "$WITH_PS3" = 1 ] && wanted S12; then
  rm -rf build/ps3
  if tools/build-ps3.sh >"$OUT/ps3-build.log" 2>&1 && ls dist/ps3/UP0001-PKG228000_00-PKGMANAGERPS3001.pkg >/dev/null 2>&1; then
    pass S12 "clean PS3 build with the native toolchain"
  else
    fail S12 "PS3 build failed (see $OUT/ps3-build.log)"
  fi
elif ! wanted S12; then skip S12 "not selected"
else skip S12 "needs --ps3"; fi

if [ "$WITH_PS3" = 1 ] && wanted S13; then
  tools/rpcs3-docker.sh run --out "$PWD/$OUT/rpcs3" >"$OUT/rpcs3.log" 2>&1
  if grep -q 'verdict: PASS' "$OUT/rpcs3/verdict.txt" 2>/dev/null; then
    pass S13 "RPCS3 boot, browse, details, quit dialog ($(sed -n 's/^flips: .*avg \([0-9]*\).*/avg \1 flips per 10 s/p' "$OUT/rpcs3/verdict.txt"))"
  else
    fail S13 "RPCS3 smoke run failed (see $OUT/rpcs3)"
  fi
  tools/rpcs3-docker.sh down >/dev/null 2>&1
elif ! wanted S13; then skip S13 "not selected"
else skip S13 "needs --ps3"; fi

echo
echo "Smoke results ($(date '+%Y-%m-%d %H:%M')), screenshots in $SHOTS"
printf '%s\n' "${RESULTS[@]}" | tee "$OUT/results.txt"
exit $FAILED
