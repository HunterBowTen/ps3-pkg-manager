#!/usr/bin/env bash
set -uo pipefail

HOST="${PS3_HOST:-192.168.8.152}"
TITLE="PKG228000"
APP="/dev_hdd0/game/$TITLE/USRDIR"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${OUT:-$HOME/.playwright-mcp/output/ps3-run-$(date +%Y-%m-%d)}"
BACKUP_DIR="${BACKUP_DIR:-${TMPDIR:-/tmp}}"
STALL="${STALL:-30}"
POLL="${POLL:-3}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/ps3-run.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

while [ $# -gt 0 ]; do
  case "$1" in
    --host) HOST="$2"; shift 2 ;;
    *) break ;;
  esac
done

say() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*" >&2; }
die() { say "error: $1"; exit "${2:-2}"; }

ftp_url() { echo "ftp://$HOST$1"; }
ftp_get() { curl -sf --connect-timeout 5 -m "${3:-60}" "$(ftp_url "$1")" -o "$2"; }
ftp_put() { curl -sf --connect-timeout 5 -m 300 -T "$1" "$(ftp_url "$2")"; }
ftp_ls() { curl -sf --connect-timeout 5 -m 20 -l "$(ftp_url "$1/")" | tr -d '\r' | grep -v '^\.\.\?$'; }
ftp_del() { curl -sf --connect-timeout 5 -m 20 "$(ftp_url "$(dirname "$1")/")" -Q "DELE $1" -o /dev/null; }
ftp_exists() { ftp_ls "$(dirname "$1")" 2>/dev/null | grep -qx "$(basename "$1")"; }
ftp_up() { curl -sf --connect-timeout 3 -m 8 -l "$(ftp_url /)" -o /dev/null; }
http() { curl -sf --connect-timeout 5 -m "${2:-15}" "http://$HOST$1"; }
http_up() { curl -sf --connect-timeout 3 -m 8 "http://$HOST/cpursx.ps3" -o /dev/null; }
text_of() { sed -e 's/<[^>]*>/ /g' | tr -s ' \t' ' '; }
urlenc() { python3 -c 'import sys,urllib.parse;print(urllib.parse.quote(sys.argv[1]))' "$1"; }

need_console() { ftp_up || die "no FTP answer from $HOST (tools/ps3-run.sh find, or PS3_HOST=...)"; }

cmd_find() {
  local base ip
  base="$(echo "$HOST" | cut -d. -f1-3)"
  say "scanning $base.0/24 for FTP (port 21)"
  for i in $(seq 1 254); do echo "$base.$i"; done |
    xargs -P 64 -I{} sh -c 'nc -z -G 1 {} 21 >/dev/null 2>&1 && echo {}' > "$WORK/ftp" 2>/dev/null
  local found=""
  while read -r ip; do
    if curl -sf --connect-timeout 3 -m 8 -l "ftp://$ip/dev_hdd0/game/" 2>/dev/null | tr -d '\r' | grep -qx "$TITLE"; then
      say "$ip: PS3 with $TITLE"
      found="$found $ip"
    else
      say "$ip: FTP, but no /dev_hdd0/game/$TITLE"
    fi
  done < <(sort -t. -k4 -n "$WORK/ftp")
  [ -n "$found" ] || die "no console found" 1
  for ip in $found; do echo "$ip"; done
  [ "$(echo $found | wc -w)" -eq 1 ] && say "use: export PS3_HOST=$(echo $found)"
  return 0
}

game_process() {
  local page
  page="$(http /home.ps3mapi)" || return 2
  echo "$page" | grep -o '<option value="0x[0-9a-fA-F]*"/>[^<]*' | sed 's/.*>//' |
    grep -v 'main_vsh.self' | head -1 | grep . || return 1
}
cmd_running() {
  local p rc
  p="$(game_process)"; rc=$?
  case $rc in
    0) echo "running: $p" ;;
    1) echo "XMB (no game running)" ;;
    *) die "webMAN does not answer at http://$HOST/" ;;
  esac
  return $rc
}

cmd_status() {
  need_console
  say "console $HOST answers (FTP)"
  cmd_running
  local local_eboot="$REPO/build/ps3/out/EBOOT.BIN"
  if ftp_get "$APP/EBOOT.BIN" "$WORK/eboot" 120 && [ -f "$local_eboot" ]; then
    if cmp -s "$WORK/eboot" "$local_eboot"; then echo "EBOOT: same as build/ps3/out/EBOOT.BIN"
    else echo "EBOOT: differs from build/ps3/out/EBOOT.BIN ($(wc -c < "$WORK/eboot" | tr -d ' ') bytes on the console)"; fi
  fi
  echo "data/: $(ftp_ls "$APP/data" | tr '\n' ' ')"
  http /cpursx.ps3 | text_of | grep -o 'CPU: [0-9]*°C[^F]*RSX: [0-9]*°C\|MEM: [^H]*' | head -2
}

cmd_deploy() {
  local eboot="" assets=1 build=1
  while [ $# -gt 0 ]; do
    case "$1" in
      --no-assets) assets=0; shift ;;
      --no-build) build=0; shift ;;
      --*) die "deploy: unknown option $1" ;;
      *) eboot="$1"; shift ;;
    esac
  done
  if [ -z "$eboot" ] && [ $build = 1 ]; then
    say "building (tools/build-ps3.sh: only what changed)"
    "$REPO/tools/build-ps3.sh" >&2 || die "the build failed; nothing deployed"
  fi
  eboot="${eboot:-$REPO/build/ps3/out/EBOOT.BIN}"
  [ -f "$eboot" ] || die "no $eboot"
  deploy_eboot "$eboot" || return $?
  [ $assets = 1 ] || return 0
  deploy_assets || return $?
  deploy_xmb_files
}

deploy_xmb_files() {
  local game="${APP%/USRDIR}" f sent=0
  for f in ICON0.PNG PIC1.PNG SND0.AT3; do
    [ -f "$REPO/assets/ps3/$f" ] || continue
    if ftp_get "$game/$f" "$WORK/xmb-$f" 30 && cmp -s "$WORK/xmb-$f" "$REPO/assets/ps3/$f"; then continue; fi
    ftp_put "$REPO/assets/ps3/$f" "$game/$f" || { say "upload failed: $f"; return 1; }
    sent=$((sent + 1))
  done
  say "XMB files: $sent sent (ICON0.PNG, PIC1.PNG, SND0.AT3)"
}

ASSETS_LIST="assets/.deployed.sha256"
deploy_assets() {
  local root="$REPO/build/ps3/pkgfiles/USRDIR"
  if [ ! -d "$root/assets" ]; then
    say "no $root/assets: assets not synced (tools/build-ps3.sh pkg makes them)"
    return 0
  fi
  local stale="" s
  for s in "$REPO"/assets/i18n/*.po "$REPO"/assets/cacert.pem "$REPO"/assets/ratings.tsv; do
    [ -f "$s" ] || continue
    cmp -s "$s" "$root/assets/${s#"$REPO"/assets/}" || stale="$stale ${s#"$REPO"/}"
  done
  [ -n "$stale" ] && say "warning: the staged package is older than:$stale (run tools/build-ps3.sh pkg)"
  (cd "$root" && find assets licenses -type f ! -name "$(basename "$ASSETS_LIST")" | LC_ALL=C sort |
    while read -r f; do printf '%s  %s\n' "$(shasum -a 256 "$f" | cut -d' ' -f1)" "$f"; done) > "$WORK/assets.new"
  ftp_get "$APP/$ASSETS_LIST" "$WORK/assets.old" 30 || : > "$WORK/assets.old"
  local sent=0 failed=0 f tries
  : > "$WORK/assets.done"
  while read -r line; do
    f="${line#*  }"
    if grep -qxF "$line" "$WORK/assets.old"; then echo "$line" >> "$WORK/assets.done"; continue; fi
    for tries in 1 2 3; do
      if curl -sf --connect-timeout 5 -m 300 --ftp-create-dirs -T "$root/$f" "$(ftp_url "$APP/$f")"; then
        echo "$line" >> "$WORK/assets.done"; sent=$((sent + 1)); break
      fi
      [ $tries = 3 ] && { failed=$((failed + 1)); say "upload failed: $f"; }
      sleep 2
    done
  done < "$WORK/assets.new"
  ftp_put "$WORK/assets.done" "$APP/$ASSETS_LIST" || say "warning: could not save $ASSETS_LIST (the next deploy sends everything again)"
  say "assets: $sent sent, $(($(wc -l < "$WORK/assets.new") - sent - failed)) unchanged, $failed failed"
  [ $failed = 0 ] || return 1
}

deploy_eboot() {
  local eboot="$1"
  need_console
  if ftp_exists "$APP/data/renderer_rsx" && [ "${ALLOW_RSX:-0}" != 1 ]; then
    die "data/renderer_rsx is on the console (an RSX diagnostic set-up); not deploying (ALLOW_RSX=1 overrides)"
  fi
  if game_process >/dev/null; then die "a game is running; quit it first (tools/ps3-run.sh quit)"; fi
  ftp_get "$APP/EBOOT.BIN" "$WORK/old" 120 || die "could not read the console's EBOOT.BIN"
  if cmp -s "$WORK/old" "$eboot"; then say "the console already has this EBOOT; nothing to do"; return 0; fi
  mkdir -p "$BACKUP_DIR"
  local backup="$BACKUP_DIR/EBOOT.console-$(date +%Y%m%d-%H%M%S).BIN"
  cp "$WORK/old" "$backup"
  say "previous console EBOOT kept as $backup"
  ftp_put "$eboot" "$APP/EBOOT.BIN" || die "upload failed (backup: $backup)" 1
  ftp_get "$APP/EBOOT.BIN" "$WORK/check" 120 || die "could not read the EBOOT back (backup: $backup)" 1
  cmp -s "$WORK/check" "$eboot" || die "uploaded EBOOT differs from $eboot (backup: $backup)" 1
  say "deployed $eboot ($(wc -c < "$eboot" | tr -d ' ') bytes), verified"
}

cmd_flag() {
  local mode="${1:-}" name="${2:-}"
  [ -n "$name" ] && [[ "$name" != */* ]] || die "usage: flag on|off <name>"
  need_console
  case "$mode" in
    on) : > "$WORK/empty"; ftp_put "$WORK/empty" "$APP/data/$name" || die "could not create data/$name" 1
        ftp_exists "$APP/data/$name" || die "data/$name is not there after the upload" 1
        say "data/$name on" ;;
    off) if ftp_exists "$APP/data/$name"; then ftp_del "$APP/data/$name" || die "could not remove data/$name" 1; fi
         ftp_exists "$APP/data/$name" && die "data/$name is still there" 1
         say "data/$name off" ;;
    *) die "usage: flag on|off <name>" ;;
  esac
}
cmd_flags() { need_console; ftp_ls "$APP/data"; }

cmd_launch() {
  need_console
  local p
  if p="$(game_process)"; then die "already running: $p (quit first)" 1; fi
  ftp_get "$APP/data/pkg-manager.log" "$WORK/before.log" || : > "$WORK/before.log"
  local deadline=$((SECONDS + 150)) next_send=0 sent=0
  while [ $SECONDS -lt $deadline ]; do
    if [ $SECONDS -ge $next_send ] && ! game_process > /dev/null; then
      sent=$((sent + 1))
      say "launching $TITLE (/play.ps3?$TITLE, try $sent)"
      http "/play.ps3?$TITLE" 30 > /dev/null || say "webMAN did not answer /play.ps3?$TITLE"
      next_send=$((SECONDS + 30))
    fi
    sleep 2
    ftp_get "$APP/data/pkg-manager.log" "$WORK/now.log" 20 || continue
    [ -s "$WORK/now.log" ] || continue
    if [ ! -s "$WORK/before.log" ]; then break; fi
    if ftp_get "$APP/data/pkg-manager.prev.log" "$WORK/prev.log" 20 && cmp -s "$WORK/prev.log" "$WORK/before.log" &&
       ! cmp -s "$WORK/now.log" "$WORK/before.log"; then break; fi
  done
  [ $SECONDS -lt $deadline ] || die "no fresh log within 150 s ($(game_process || echo 'no game process'))" 1
  say "started: $(sed -n 3p "$WORK/now.log")"
  p="$(game_process)" && say "process: $p"
  return 0
}

cmd_watch() {
  local secs=60 until="" fail="" all=0
  while [ $# -gt 0 ]; do
    case "$1" in
      --until) until="$2"; shift 2 ;;
      --fail) fail="$2"; shift 2 ;;
      --all) all=1; shift ;;
      [0-9]*) secs="$1"; shift ;;
      *) die "watch: unknown argument $1" ;;
    esac
  done
  local shown=0 zero=0 last_new=$SECONDS deadline=$((SECONDS + secs)) misses=0
  if [ $all = 0 ] && ftp_get "$APP/data/pkg-manager.log" "$WORK/w.log" 20; then
    shown=$(wc -l < "$WORK/w.log" | tr -d ' ')
    tail -n 3 "$WORK/w.log"
  fi
  say "watching for ${secs}s${until:+, until /$until/}${fail:+, fail on /$fail/}"
  while [ $SECONDS -lt $deadline ]; do
    sleep "$POLL"
    if ! ftp_get "$APP/data/pkg-manager.log" "$WORK/w.log" 20; then
      misses=$((misses + 1))
      if [ $misses -ge 5 ] && ! http_up; then say "the console stopped answering (FTP and HTTP)"; return 4; fi
      continue
    fi
    misses=0
    local total
    total=$(wc -l < "$WORK/w.log" | tr -d ' ')
    [ "$total" -lt "$shown" ] && { say "the log started over (a new run?)"; shown=0; }
    if [ "$total" -gt "$shown" ]; then
      tail -n +"$((shown + 1))" "$WORK/w.log" | head -n "$((total - shown))" > "$WORK/new"
      shown=$total
      last_new=$SECONDS
      cat "$WORK/new"
      while IFS= read -r line; do
        case "$line" in
          *"display: "*" flips in 10 s"*)
            if [[ "$line" == *"display: 0 flips in 10 s"* ]]; then zero=$((zero + 1)); else zero=0; fi ;;
        esac
      done < "$WORK/new"
      if [ -n "$fail" ] && grep -Eq -- "$fail" "$WORK/new"; then say "fail pattern seen: /$fail/"; return 1; fi
      if [ -n "$until" ] && grep -Eq -- "$until" "$WORK/new"; then say "until pattern seen: /$until/"; return 0; fi
      if grep -q 'quit: leaving' "$WORK/new"; then say "the app left"; return 1; fi
      if [ $zero -ge 2 ]; then say "hung: 0 flips twice in a row"; return 3; fi
    elif [ $((SECONDS - last_new)) -ge "$STALL" ]; then
      say "hung: no new log line for $((SECONDS - last_new)) s"
      return 3
    fi
  done
  if [ -n "$until" ]; then say "timed out without /$until/"; return 1; fi
  say "${secs}s up, no hang"
  return 0
}

cmd_shot() {
  local name="${1:-}" count="${2:-1}" interval="${3:-1000}"
  [ -n "$name" ] || die "usage: shot <name> [count interval_ms]"
  need_console
  mkdir -p "$OUT"
  if [ "$count" -gt 1 ]; then echo "$name $count $interval" > "$WORK/req"; else echo "$name" > "$WORK/req"; fi
  local files="" i
  if [ "$count" -gt 1 ]; then for i in $(seq 1 "$count"); do files="$files $(printf '%s-%02d.bmp' "$name" "$i")"; done
  else files="$name.bmp"; fi
  for f in $files; do ftp_exists "$APP/data/shots/$f" && ftp_del "$APP/data/shots/$f"; done
  ftp_put "$WORK/req" "$APP/data/shot_req.txt" || die "could not write data/shot_req.txt" 1
  local deadline=$((SECONDS + 15 + count * interval / 1000)) got=0
  for f in $files; do
    while [ $SECONDS -lt $deadline ] && ! ftp_exists "$APP/data/shots/$f"; do sleep 1; done
    sleep 1
    if ftp_get "$APP/data/shots/$f" "$OUT/$f" 60; then
      got=$((got + 1))
      if command -v sips >/dev/null; then
        sips -s format png "$OUT/$f" --out "$OUT/${f%.bmp}.png" >/dev/null 2>&1 && echo "$OUT/${f%.bmp}.png" || echo "$OUT/$f"
      else echo "$OUT/$f"; fi
    else
      say "no $f (is the app running with the debug log on?)"
    fi
  done
  [ $got -gt 0 ] || return 1
}

cmd_popup() { http "/popup.ps3?$(urlenc "$*")" > /dev/null || die "webMAN did not take the popup" 1; say "popup shown"; }

cmd_press() {
  [ $# -gt 0 ] || die "usage: press <button[*n]>..."
  local b n i
  for b in "$@"; do
    n=1; [[ "$b" == *"*"* ]] && { n="${b#*\*}"; b="${b%%\**}"; }
    for (( i = 0; i < n; i++ )); do
      http "/pad.ps3?$b" > /dev/null || die "webMAN did not take $b" 1
      sleep "$(awk "BEGIN{print ${PRESS_MS:-250}/1000}")"
    done
  done
  say "pressed: $*"
}

cmd_quit() {
  local p rc
  p="$(game_process)"; rc=$?
  [ $rc = 2 ] && die "webMAN does not answer"
  [ $rc = 1 ] && { say "nothing running"; return 0; }
  say "quitting $p (/xmb.ps3\$exit)"
  http '/xmb.ps3$exit' 20 > /dev/null || say "webMAN did not answer /xmb.ps3\$exit"
  local deadline=$((SECONDS + 40))
  while [ $SECONDS -lt $deadline ]; do
    sleep 2
    game_process > /dev/null; local rc=$?
    [ $rc = 1 ] && { say "back on the XMB"; return 0; }
  done
  say "still running after 40 s"
  return 1
}

wait_up() {
  local limit="$1" deadline=$((SECONDS + $1))
  while [ $SECONDS -lt $deadline ]; do
    if ftp_up && http_up; then return 0; fi
    sleep 5
  done
  return 1
}
cmd_reboot() {
  http_up || ftp_up || die "the console does not answer; it needs the power button" 4
  say "rebooting (/restart.ps3)"
  http /restart.ps3 10 > /dev/null || true
  local deadline=$((SECONDS + 90))
  while [ $SECONDS -lt $deadline ] && ftp_up; do sleep 3; done
  ftp_up && say "FTP never went away; the reboot may not have started"
  say "waiting for the console to come back (up to 4 min)"
  wait_up 240 || die "the console did not come back after the reboot; it needs the power button" 4
  sleep 20
  say "back: $(cmd_running 2>/dev/null)"
}

cmd_logs() {
  local dir="${1:-$OUT/logs-$(date +%H%M%S)}"
  need_console
  mkdir -p "$dir"
  local f
  for f in pkg-manager.log pkg-manager.prev.log crash.log crash.prev.log config.json download-queue.json; do
    ftp_get "$APP/data/$f" "$dir/$f" && say "$dir/$f"
  done
  ftp_ls "$APP/data" > "$dir/data-listing.txt"
  curl -sf --connect-timeout 5 -m 20 "$(ftp_url "$APP/data/")" > "$dir/data-listing-long.txt" || true
  http /cpursx.ps3 | text_of | grep -o 'CPU: .*' > "$dir/cpursx.txt" || true
  echo "$dir"
}

cmd_run() {
  local secs="${1:-}"; [[ "$secs" =~ ^[0-9]+$ ]] || die "usage: run <seconds> [options]"; shift
  local deploy=0 eboot="" noassets="" flags="" until="" fail="" shots="" keep=0 noquit=0
  while [ $# -gt 0 ]; do
    case "$1" in
      --deploy) deploy=1; if [ $# -gt 1 ] && [[ "$2" != --* ]]; then eboot="$2"; shift; fi; shift ;;
      --no-assets) noassets="--no-assets"; shift ;;
      --flag) flags="$flags $2"; shift 2 ;;
      --until) until="$2"; shift 2 ;;
      --fail) fail="$2"; shift 2 ;;
      --shot) shots="$shots $2"; shift 2 ;;
      --out) OUT="$2"; shift 2 ;;
      --keep-flags) keep=1; shift ;;
      --no-quit) noquit=1; shift ;;
      *) die "run: unknown option $1" ;;
    esac
  done
  need_console
  mkdir -p "$OUT"
  [ $deploy = 1 ] && { cmd_deploy $eboot $noassets || return $?; }
  local added="" f
  for f in $flags; do
    ftp_exists "$APP/data/$f" || added="$added $f"
    cmd_flag on "$f" || return $?
  done
  cmd_launch || { cmd_logs "$OUT/logs" >/dev/null; return 1; }
  local args=("$secs")
  [ -n "$until" ] && args+=(--until "$until")
  [ -n "$fail" ] && args+=(--fail "$fail")
  cmd_watch "${args[@]}" | tee "$OUT/watch.log"
  local verdict=${PIPESTATUS[0]}
  if [ $verdict = 0 ] || [ $verdict = 1 ]; then
    for f in $shots; do cmd_shot "$f" || true; done
  fi
  cmd_logs "$OUT/logs" >/dev/null
  case $verdict in
    3) say "hung: logs in $OUT/logs; rebooting"
       cmd_reboot || verdict=4
       [ $verdict = 3 ] && ftp_get "$APP/data/pkg-manager.log" "$OUT/logs/after-reboot.pkg-manager.log" ;;
    4) say "the console is gone; it needs the power button" ;;
    *) [ $noquit = 1 ] || cmd_quit || { say "quit failed; rebooting"; cmd_reboot || verdict=4; } ;;
  esac
  if [ $keep = 0 ] && [ $verdict != 4 ]; then for f in $added; do cmd_flag off "$f" || true; done; fi
  local word="exit $verdict"
  case $verdict in 0) word=pass ;; 1) word=fail ;; 3) word=hung ;; 4) word="console gone" ;; esac
  say "verdict: $word (logs: $OUT/logs)"
  return $verdict
}

cmd="${1:-}"; [ $# -gt 0 ] && shift
case "$cmd" in
  find) cmd_find ;;
  status) cmd_status ;;
  deploy) cmd_deploy "$@" ;;
  flag) cmd_flag "$@" ;;
  flags) cmd_flags ;;
  launch) cmd_launch ;;
  watch) cmd_watch "$@" ;;
  shot) cmd_shot "$@" ;;
  popup) cmd_popup "$@" ;;
  press) cmd_press "$@" ;;
  running) cmd_running ;;
  quit) cmd_quit ;;
  reboot) cmd_reboot ;;
  logs) cmd_logs "$@" ;;
  run) cmd_run "$@" ;;
  *) sed -n '6,47p' "$0" | sed 's/^# \{0,1\}//'; [ -z "$cmd" ] || exit 2 ;;
esac
