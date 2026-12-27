#!/usr/bin/env bash
# The first-run checks of a packed desktop app (Linux, Windows in MSYS2, macOS), driven by the app's --script
# player against throwaway data folders and a local list server:
#   start   a fresh start draws, writes a vanilla config (no list URLs but the built-in homebrew catalog)
#   help    the PS3 and PSP tabs show the setup help (screenshots)
#   way 3   a list file in ContentJSONs: GAMES.json, pkgi_games.txt, PSP.json
#   way 2   config.json with a list URL (games, PSP)
#   way 1   Settings > Content > Content sources > PS3 > Add source: the URL typed, Enter; saved and loaded without a restart
#   https   the built-in homebrew catalog loads over HTTPS (on Windows through the bundled cacert.pem)
#   restart the way-1 folder started again keeps its link and loads the list
#   download a title with a licence downloads into <data>/Downloads, its RAP saved in exdata/<content id>.rap
#   default with SETUP_TEST_DEFAULT_DATA=1, one run without PKGM_DATA must create the platform's own data folder;
#           only for a fresh machine (CI), since it writes there
# usage: tools/desktop-setup-test.sh APP_BINARY OUT_DIR   (screenshots and every run's data folder in OUT_DIR)
# On Linux run it under xvfb-run. Needs python3 for the list server and the network for the homebrew catalog.
# On Windows (MSYS2) the app runs with only Windows' own folders on PATH, so a DLL missing from the zip fails it.
set -uo pipefail

app="${1:?usage: desktop-setup-test.sh APP_BINARY OUT_DIR}"
out="${2:?usage: desktop-setup-test.sh APP_BINARY OUT_DIR}"
port="${SETUP_TEST_PORT:-8770}"
mkdir -p "$out/shots" "$out/www"
out="$(cd "$out" && pwd)"

# MSYS2 rewrites arguments that look like POSIX paths (a typed URL included): turn that off, pass native paths.
export MSYS2_ARG_CONV_EXCL='*'
native() { if command -v cygpath > /dev/null; then cygpath -m "$1"; else printf '%s' "$1"; fi; }
# limit SECONDS CMD...: run CMD, killed after SECONDS. macOS has no timeout(1) unless coreutils is installed; its
# Perl does the same (an alarm survives exec). Resolved here, since the app runs with a shorter PATH on Windows.
if timeout_bin="$(command -v timeout || command -v gtimeout)"; then
  limit() { "$timeout_bin" "$@"; }
else
  perl_bin="$(command -v perl)" || { echo "need timeout, gtimeout or perl" >&2; exit 2; }
  limit() { local seconds="$1"; shift; "$perl_bin" -e 'alarm shift; exec @ARGV or exit 127' "$seconds" "$@"; }
fi
app_path="$PATH"
if command -v cygpath > /dev/null; then
  windir="$(cygpath -u "${SYSTEMROOT:-C:\\Windows}")"
  app_path="$windir/System32:$windir:$windir/System32/Wbem"
fi

failed=0
pass() { echo "PASS  $1"; }
fail() { echo "FAIL  $1"; failed=1; }

# Two small made-up lists, one title each: a PKGi-style TSV and a JSON list.
tsv="$out/list.tsv"; json="$out/list.json"
printf 'Title ID\tRegion\tName\tPKG direct link\tRAP\tContent ID\tLast Modification Date\tDownload .RAP file\tFile Size\tSHA256\n' > "$tsv"
printf 'NPEB99901\tEU\tSetup Test Game\thttp://127.0.0.1:%s/pkg/NPEB99901.pkg\t\tEP9999-NPEB99901_00-SETUPTEST0000001\t2026-01-01 00:00:00\t\t1048576\t\n' "$port" >> "$tsv"
cat > "$json" <<'JSON'
{"DATA": {"http://127.0.0.1:PORT/pkg/NPEB99902.pkg": {"title_id": "NPEB99902", "content_id": "EP9999-NPEB99902_00-SETUPTEST0000002",
  "name": "Setup Test Game Two", "size": 1048576, "region": "EUR"}}}
JSON
sed -i.bak "s/PORT/$port/" "$json" && rm -f "$json.bak"
cp "$tsv" "$out/www/list.tsv"
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$(native "$out/www")" > "$out/www.log" 2>&1 &
server=$!
trap 'kill $server 2> /dev/null' EXIT
for _ in $(seq 50); do python3 -c "import urllib.request as u; u.urlopen('http://127.0.0.1:$port/list.tsv')" 2> /dev/null && break; sleep 0.2; done
url="http://127.0.0.1:$port/list.tsv"

# run NAME SCRIPT: one app run against $out/NAME (create files there first to seed it).
run() {
  local name="$1" steps="$2"
  mkdir -p "$out/$name"
  PATH="$app_path" PKGM_DATA="$(native "$out/$name")" PKGM_EXIT_AT_END=1 SDL_AUDIODRIVER=dummy \
    limit 180 "$app" --script "$steps" --shots "$(native "$out/shots")" > "$out/$name.stdout" 2>&1
  local code=$?
  [ $code -eq 0 ] || echo "      ($name: the app exited with $code; log: $out/$name/pkg-manager.log)"
}
logged() { grep -q -E "$2" "$out/$1/pkg-manager.log" 2> /dev/null; }

# start and help
run fresh "wait:2500 idle shot:start r1 wait:800 idle shot:help-ps3 r1 r1 r1 wait:800 idle shot:help-psp quit"
if [ -s "$out/shots/start.png" ]; then pass "start: the app draws"; else fail "start: no screenshot"; fi
if python3 -I -c 'import json,sys; c=json.load(open(sys.argv[1])); u={k:v for k,v in c.get("PREFERENCES",{}).get("CONTENT_URLS",{}).items() if v and not (k=="homebrew" and "/ps3-homebrew-catalog/" in v)}; sys.exit("list URLs in a fresh config: %s" % u if u else 0)' "$(native "$out/fresh/config.json")"; then
  pass "start: vanilla config"
else
  fail "start: vanilla config"
fi
if [ -s "$out/shots/help-ps3.png" ] && [ -s "$out/shots/help-psp.png" ] && logged fresh "games split: 0 PS3, 0 PS2, 0 PS1, 0 PSP"; then
  pass "help: empty PS3 and PSP tabs drawn (see shots/help-*.png)"
else
  fail "help: no lists expected, and screenshots of the PS3 and PSP tabs"
fi

if logged fresh "catalog: Homebrew: [1-9][0-9]* titles from the web"; then
  pass "https: the homebrew catalog loaded"
else
  fail "https: the homebrew catalog did not load (TLS certificates, or no network)"
fi

# way 3: list files
mkdir -p "$out/file-games/ContentJSONs" "$out/file-pkgi/ContentJSONs" "$out/file-psp/ContentJSONs"
cp "$json" "$out/file-games/ContentJSONs/GAMES.json"
cp "$tsv" "$out/file-pkgi/ContentJSONs/pkgi_games.txt"
cp "$json" "$out/file-psp/ContentJSONs/PSP.json"
for n in file-games file-pkgi file-psp; do run $n "wait:2500 idle quit"; done
if logged file-games "catalog: PS3: [1-9][0-9]* titles"; then pass "way 3: GAMES.json"; else fail "way 3: GAMES.json"; fi
if logged file-pkgi "catalog: PS3: [1-9][0-9]* titles"; then pass "way 3: pkgi_games.txt"; else fail "way 3: pkgi_games.txt"; fi
if logged file-psp "catalog: PSP: [1-9][0-9]* titles"; then pass "way 3: PSP.json"; else fail "way 3: PSP.json"; fi

# way 2: config.json
mkdir -p "$out/config-games" "$out/config-psp"
printf '{"PREFERENCES": {"CONTENT_URLS": {"games": "%s"}}}\n' "$url" > "$out/config-games/config.json"
printf '{"PREFERENCES": {"CONTENT_URLS": {"PSP": "%s"}}}\n' "$url" > "$out/config-psp/config.json"
for n in config-games config-psp; do run $n "wait:3000 idle quit"; done
if logged config-games "catalog: PS3: [1-9][0-9]* titles from the web"; then pass "way 2: games URL"; else fail "way 2: games URL"; fi
if logged config-psp "catalog: PSP: [1-9][0-9]* titles from the web"; then pass "way 2: PSP URL"; else fail "way 2: PSP URL"; fi

# way 1: Settings (Homebrew, PS3, PS2, PS1, PSP, Downloads, Settings), Content, Content sources, PS3 (the fifth row), Add source
run settings "wait:2500 idle r1 r1 r1 r1 r1 r1 wait:600 idle down x wait:400 x wait:600 down down down down x wait:600 x wait:800 type:$url wait:400 shot:settings-typed key:Return wait:5000 idle shot:settings-saved quit"
if grep -q "\"games\": *\"$url\"" "$out/settings/config.json" 2> /dev/null; then pass "way 1: URL saved"; else fail "way 1: URL saved in config.json"; fi
if logged settings "catalog: PS3: [1-9][0-9]* titles from the web"; then pass "way 1: list loaded without a restart"; else fail "way 1: list loaded"; fi

# restart: the way-1 data folder started again keeps its saved link and loads the list (on Windows the config is
# replaced in place, which once failed).
mv "$out/settings/pkg-manager.log" "$out/settings/pkg-manager.first.log" 2> /dev/null
mv "$out/settings.stdout" "$out/settings.first.stdout" 2> /dev/null
run settings "wait:3000 idle r1 wait:800 idle shot:restart-ps3 quit"
if grep -q "\"games\": *\"$url\"" "$out/settings/config.json" 2> /dev/null && logged settings "catalog: PS3: [1-9][0-9]* titles"; then
  pass "restart: the saved link is kept and its list loads"
else
  fail "restart: the saved link or its list was lost"
fi

# download: a title with a licence, from a list in config.json; x opens its details, x again is Download. The
# package lands in <data>/Downloads with the licence beside it in exdata/<content id>.rap. Three regions are
# chosen so the runner's own region does not hide the title.
cid="EP9999-NPEB99903_00-SETUPTEST0000003"; rap="0123456789abcdef0123456789abcdef"
mkdir -p "$out/www/pkg" "$out/download"
python3 -I -c 'import sys; cid=sys.argv[2].encode(); h=bytearray(1048576); h[0:4]=b"\x7fPKG"; h[0x30:0x30+len(cid)]=cid; open(sys.argv[1],"wb").write(h)' \
  "$(native "$out/www/pkg/NPEB99903.pkg")" "$cid"
printf 'Title ID\tRegion\tName\tPKG direct link\tRAP\tContent ID\tLast Modification Date\tDownload .RAP file\tFile Size\tSHA256\n' > "$out/www/download.tsv"
printf 'NPEB99903\tEU\tSetup Download Game\thttp://127.0.0.1:%s/pkg/NPEB99903.pkg\t%s\t%s\t2026-01-01 00:00:00\t\t1048576\t\n' \
  "$port" "$rap" "$cid" >> "$out/www/download.tsv"
printf '{"PREFERENCES": {"CONTENT_URLS": {"games": "http://127.0.0.1:%s/download.tsv"}}, "FILTERING": {"REGIONS": ["Europe", "USA", "Asia"]}}\n' \
  "$port" > "$out/download/config.json"
run download "wait:3000 idle r1 wait:1000 idle x wait:1500 idle shot:download-details x wait:5000 idle shot:download-done quit"
pkg_file="$(find "$out/download/Downloads" -maxdepth 1 -iname '*.pkg' 2> /dev/null | head -1)"
if [ -n "$pkg_file" ] && python3 -I -c 'import sys; sys.exit(open(sys.argv[1],"rb").read() != open(sys.argv[2],"rb").read())' \
    "$(native "$pkg_file")" "$(native "$out/www/pkg/NPEB99903.pkg")"; then
  pass "download: the package is in Downloads, byte for byte"
else
  fail "download: no complete package in $out/download/Downloads (see shots/download-*.png)"
fi
if [ "$(od -An -tx1 "$out/download/Downloads/exdata/$cid.rap" 2> /dev/null | tr -d ' \n')" = "$rap" ]; then
  pass "download: the licence is saved as exdata/$cid.rap"
else
  fail "download: no licence in Downloads/exdata/$cid.rap"
fi

# The platform's own data folder (no PKGM_DATA), on a fresh machine only.
if [ "${SETUP_TEST_DEFAULT_DATA:-}" = 1 ]; then
  if command -v cygpath > /dev/null; then default="$(cygpath -u "$APPDATA")/HunterBowTen/PKG Manager"
  elif [ "$(uname)" = Darwin ]; then default="$HOME/Library/Application Support/HunterBowTen/PKG Manager"
  else default="${XDG_DATA_HOME:-$HOME/.local/share}/HunterBowTen/PKG Manager"; fi
  if [ -e "$default" ]; then
    fail "default data folder: $default exists before the first start (not a fresh machine)"
  else
    PATH="$app_path" PKGM_EXIT_AT_END=1 SDL_AUDIODRIVER=dummy limit 180 "$app" \
      --script "wait:2500 idle r1 wait:800 idle shot:default-help-ps3 quit" --shots "$(native "$out/shots")" \
      > "$out/default.stdout" 2>&1
    if [ -s "$default/config.json" ]; then pass "default data folder: $default"; else fail "default data folder: no config.json in $default"; fi
    cp -R "$default" "$out/default-data" 2> /dev/null || true
  fi
fi

echo "list server requests: $(grep -c 'GET /list.tsv' "$out/www.log")"
[ $failed -eq 0 ] && echo "all setup checks passed" || echo "some setup checks failed (screenshots and logs in $out)"
exit $failed
