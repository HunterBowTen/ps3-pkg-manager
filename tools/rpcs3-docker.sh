#!/usr/bin/env bash
set -uo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
HERE="$REPO/tools/rpcs3-docker"
COMPOSE=(docker compose -f "$HERE/docker-compose.yml")
C=pkg-manager-rpcs3
TITLE=PKG228000
NATIVE="${RPCS3_NATIVE:-$HOME/Library/Application Support/rpcs3}"
G=/config/.config/rpcs3
GAME="$G/dev_hdd0/game/$TITLE"
DATA="$GAME/USRDIR/data"
APPLOG="$DATA/pkg-manager.log"
RLOG=/config/.cache/rpcs3/RPCS3.log
TTYLOG=/config/.cache/rpcs3/TTY.log
XAUTH=/config/.XDG/Xauthority
STDOUT=/config/rpcs3-stdout.log
SETUP_VERSION=1

say() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*" >&2; }
die() { say "error: $1"; exit "${2:-2}"; }

tmo() {
  local secs="$1"; shift
  perl -e '$s = shift; $pid = fork; if (!$pid) { exec @ARGV; exit 127 }
           $SIG{ALRM} = sub { kill "KILL", $pid; waitpid $pid, 0; exit 124 }; alarm $s;
           waitpid $pid, 0; exit($? & 127 ? 128 + ($? & 127) : $? >> 8)' "$secs" "$@"
}
dx() { tmo "${DX_TIMEOUT:-60}" docker exec -e XAUTHORITY="$XAUTH" "$C" "$@"; }
ux() { tmo "${DX_TIMEOUT:-60}" docker exec -u abc -e HOME=/config -e DISPLAY=:1 -e XAUTHORITY="$XAUTH" "$C" "$@"; }

running() { [ "$(docker inspect -f '{{.State.Running}}' "$C" 2>/dev/null)" = true ]; }
need_up() { running || die "the container is not running (tools/rpcs3-docker.sh up)"; }
emu_pid() { dx pgrep -x AppRun.wrapped 2>/dev/null | head -1; }
oom_kills() { dx sh -c 'awk "/^oom_kill /{print \$2}" /sys/fs/cgroup/memory.events' 2>/dev/null || echo 0; }

display_ready() { dx sh -c 'DISPLAY=:1 xdpyinfo >/dev/null 2>&1' 2>/dev/null; }

cmd_up() {
  docker info >/dev/null 2>&1 || die "Docker is not running (or the sandbox blocks it)"
  if ! running; then
    say "starting the container"
    tmo 600 "${COMPOSE[@]}" up -d --wait --wait-timeout 180 >&2 ||
      die "docker compose up failed (docker logs $C; a port in use? RPCS3_HTTPS_PORT=...)"
  fi
  local i
  for i in $(seq 1 60); do display_ready && break; sleep 2; done
  display_ready || die "the container's X display never came up (docker logs $C)"
  setup
  say "up: web desktop https://localhost:${RPCS3_HTTPS_PORT:-3301} (self-signed certificate)"
}

setup() {
  dx sh -c 'mkdir -p /config/.config/openbox && printf "#!/bin/sh\n# PKG Manager: RPCS3 is started by tools/rpcs3-docker.sh boot\n" > /config/.config/openbox/autostart && chown -R abc:abc /config/.config/openbox' ||
    die "could not write the desktop autostart"
  dx sh -c 'for p in $(pgrep -x AppRun.wrapped); do tr "\0" " " < /proc/$p/cmdline | grep -q -- --no-gui || kill -9 $p; done; true'
  dx mkdir -p "$G/dev_flash" "$G/dev_hdd0/game" "$G/custom_configs" "$G/input_configs/global" \
    "$G/input_configs/$TITLE" "$G/GuiConfigs" /usr/local/bin || die "mkdir failed in the container"

  if ! dx test -f "$G/dev_flash/vsh/module/vsh.self"; then
    [ -f "$NATIVE/dev_flash/vsh/module/vsh.self" ] ||
      die "no PS3 firmware in $NATIVE/dev_flash (install it in the native RPCS3 once, or set RPCS3_NATIVE)"
    say "copying the firmware (dev_flash) from the native RPCS3"
    tmo 300 docker cp "$NATIVE/dev_flash/." "$C:$G/dev_flash/" || die "copying dev_flash failed"
  fi
  if ! dx test -f "$GAME/PARAM.SFO"; then copy_game; fi

  local config res_line="" fps="${RPCS3_FPS:-30}"
  case "${RPCS3_RES:-720}" in
    720) ;;
    1080) res_line="  Resolution: 1920x1080" ;;
    *) die "RPCS3_RES must be 720 or 1080" ;;
  esac
  case "$fps" in 30|60) ;; *) die "RPCS3_FPS must be 30 or 60" ;; esac
  config="$(mktemp "${TMPDIR:-/tmp}/rpcs3-config.XXXXXX")"
  awk -v res="$res_line" -v fps="$fps" \
    '{ print } /^Video:/ { if (res != "") print res; print "  Frame limit: " fps }' "$HERE/config_$TITLE.yml" > "$config"
  say "video mode: ${RPCS3_RES:-720}p, ${fps} fps"
  tmo 60 docker cp "$config" "$C:$G/custom_configs/config_$TITLE.yml" &&
  tmo 60 docker cp "$HERE/input_Default.yml" "$C:$G/input_configs/global/Default.yml" &&
  tmo 60 docker cp "$HERE/input_Default.yml" "$C:$G/input_configs/$TITLE/Default.yml" &&
  tmo 60 docker cp "$HERE/xwd2png.py" "$C:/usr/local/bin/xwd2png.py" || die "copying the config failed"
  dx sh -c "printf 'Active Configurations:\n  global: Default\n  $TITLE: Default\n' > '$G/input_configs/active_input_configurations.yml'"
  dx sh -c "f='$G/GuiConfigs/CurrentSettings.ini'; touch \"\$f\";
    if grep -q '^infoBoxEnabledWelcome=' \"\$f\"; then sed -i 's/^infoBoxEnabledWelcome=.*/infoBoxEnabledWelcome=false/' \"\$f\";
    elif grep -q '^\[Meta\]' \"\$f\"; then sed -i '/^\[Meta\]/a infoBoxEnabledWelcome=false' \"\$f\";
    else printf '\n[Meta]\ninfoBoxEnabledWelcome=false\n' >> \"\$f\"; fi"
  dx sh -c "echo $SETUP_VERSION > /config/.pkg-manager-setup && chown -R abc:abc /config/.config /config/.pkg-manager-setup" ||
    die "chown failed in the container"
}

copy_game() {
  local staged="$REPO/build/ps3/pkgwork/pkg"
  if [ -f "$staged/PARAM.SFO" ]; then
    say "copying the game folder $TITLE from the package build ($staged)"
    dx mkdir -p "$GAME" || die "mkdir failed in the container"
    tmo 300 docker cp "$staged/." "$C:$GAME/" || die "copying the game folder failed"
  else
    [ -f "$NATIVE/dev_hdd0/game/$TITLE/PARAM.SFO" ] ||
      die "no $TITLE in $NATIVE/dev_hdd0/game and no package build (tools/build-ps3.sh)"
    say "copying the game folder $TITLE from the native RPCS3"
    dx rm -rf "$GAME"
    tmo 300 docker cp "$NATIVE/dev_hdd0/game/$TITLE" "$C:$G/dev_hdd0/game/" || die "copying the game folder failed"
  fi
  dx chown -R abc:abc "$GAME"
}

cmd_install() {
  local eboot="$REPO/build/ps3/out/EBOOT.BIN" fresh=0 flags=()
  while [ $# -gt 0 ]; do
    case "$1" in
      --flag) [ $# -ge 2 ] || die "--flag needs a name"; flags+=("$2"); shift 2 ;;
      --fresh) fresh=1; shift ;;
      -*) die "install: unknown option $1" ;;
      *) eboot="$1"; shift ;;
    esac
  done
  [ -f "$eboot" ] || die "no EBOOT at $eboot (make ps3?)"
  need_up
  [ -z "$(emu_pid)" ] || cmd_stop
  [ $fresh = 1 ] && copy_game
  dx test -f "$GAME/PARAM.SFO" || copy_game
  tmo 120 docker cp "$eboot" "$C:$GAME/USRDIR/EBOOT.BIN" || die "copying the EBOOT failed"
  local want got
  want="$(shasum -a 256 "$eboot" | awk '{print $1}')"
  got="$(dx sha256sum "$GAME/USRDIR/EBOOT.BIN" | awk '{print $1}')"
  [ "$want" = "$got" ] || die "the EBOOT in the container does not match $eboot"
  dx sh -c "mkdir -p '$GAME/USRDIR/assets/i18n' && rm -f '$GAME/USRDIR/assets/i18n/'*.po"
  local po
  for po in "$REPO"/assets/i18n/*.po; do
    tmo 60 docker cp "$po" "$C:$GAME/USRDIR/assets/i18n/$(basename "$po")" || die "copying $(basename "$po") failed"
  done
  dx sh -c "mkdir -p '$GAME/USRDIR/assets/music' && rm -f '$GAME/USRDIR/assets/music/'*"
  local song
  for song in "$REPO"/assets/music/*; do
    [ -f "$song" ] || continue
    tmo 60 docker cp "$song" "$C:$GAME/USRDIR/assets/music/$(basename "$song")" || die "copying $(basename "$song") failed"
  done
  dx sh -c "cd '$DATA' 2>/dev/null || exit 0; [ -f .rpcs3-docker-flags ] && while read -r f; do [ -n \"\$f\" ] && rm -f \"./\$f\"; done < .rpcs3-docker-flags; : > .rpcs3-docker-flags"
  local f
  for f in "${flags[@]+"${flags[@]}"}"; do
    case "$f" in */*|.*|"") die "bad flag name: $f" ;; esac
    dx sh -c "mkdir -p '$DATA' && : > '$DATA/$f' && echo '$f' >> '$DATA/.rpcs3-docker-flags'"
  done
  dx chown -R abc:abc "$GAME"
  say "installed $(basename "$eboot") (${want:0:12}, $(wc -c < "$eboot" | tr -d ' ') bytes)${flags[*]:+, flags: ${flags[*]}}"
}

cmd_stop() {
  need_up
  local pid i
  pid="$(emu_pid)"
  if [ -n "$pid" ]; then
    dx pkill -TERM -x AppRun.wrapped >/dev/null 2>&1
    for i in $(seq 1 16); do [ -z "$(emu_pid)" ] && break; sleep 0.5; done
    if [ -n "$(emu_pid)" ]; then
      say "RPCS3 did not end in 8 s; killing it"
      dx pkill -KILL -x AppRun.wrapped >/dev/null 2>&1
      for i in $(seq 1 20); do [ -z "$(emu_pid)" ] && break; sleep 0.5; done
    fi
    [ -z "$(emu_pid)" ] || die "RPCS3 (pid $pid) would not die; tools/rpcs3-docker.sh down, then up" 3
    say "stopped RPCS3"
  fi
  dx pkill -KILL -x AppRun >/dev/null 2>&1
  return 0
}

app_started() { dx test -s "$APPLOG" 2>/dev/null; }
first_display() { dx grep -m1 -E 'display: [0-9]+ flips in 10 s' "$APPLOG" 2>/dev/null; }

BOOT_T0=0 BOOT_STARTED=0 BOOT_DISPLAY=0
cmd_boot() {
  local wait_s=300
  while [ $# -gt 0 ]; do
    case "$1" in
      --wait) wait_s="$2"; shift 2 ;;
      *) die "boot: unknown option $1" ;;
    esac
  done
  need_up
  cmd_stop >/dev/null
  dx test -f "$GAME/USRDIR/EBOOT.BIN" || die "nothing installed (tools/rpcs3-docker.sh install)"
  dx sh -c "[ -f '$APPLOG' ] && mv -f '$APPLOG' '$DATA/pkg-manager.before-boot.log'; rm -f '$RLOG' '$TTYLOG'; true"
  local ooms
  ooms="$(oom_kills)"
  BOOT_T0=$(date +%s)
  dx sh -c 'W=$(DISPLAY=:1 xdotool search --name "^Welcome to RPCS3" 2>/dev/null); for w in $W; do DISPLAY=:1 xdotool windowclose $w; done; true'
  tmo 30 docker exec -d -u abc -e HOME=/config -e DISPLAY=:1 -e XAUTHORITY="$XAUTH" "$C" sh -c \
    "cd /config && exec /opt/rpcs3/AppRun --no-gui '$GAME/USRDIR/EBOOT.BIN' > '$STDOUT' 2>&1" ||
    die "could not start RPCS3"
  say "booting $TITLE (first boot of a new EBOOT compiles it: 1-3 min)"
  local now line
  while :; do
    now=$(date +%s)
    if [ -z "$(emu_pid)" ]; then
      sleep 1
      if [ -z "$(emu_pid)" ]; then
        [ "$(oom_kills)" != "$ooms" ] && die "RPCS3 was killed for memory (the 4 GB cap) while booting" 1
        say "RPCS3 ended while booting; last lines:"; dx tail -5 "$STDOUT" >&2; dx tail -5 "$RLOG" >&2
        exit 1
      fi
    fi
    if [ $BOOT_STARTED = 0 ] && app_started; then BOOT_STARTED=$now; say "the app is running ($((now - BOOT_T0)) s)"; fi
    line="$(first_display)"
    if [ -n "$line" ]; then BOOT_DISPLAY=$now; say "first display line ($((now - BOOT_T0)) s): ${line#*] }"; break; fi
    if [ $((now - BOOT_T0)) -ge "$wait_s" ]; then
      say "no display line in $wait_s s; stopping RPCS3"; cmd_stop >/dev/null; exit 3
    fi
    sleep 2
  done
  dx sh -c 'W=$(DISPLAY=:1 xdotool search --name "^Welcome to RPCS3" 2>/dev/null); for w in $W; do DISPLAY=:1 xdotool windowclose $w; done; true'
  return 0
}

keysym() {
  case "$(echo "$1" | tr '[:upper:]' '[:lower:]')" in
    cross|x) echo Home ;; circle|o) echo End ;; square) echo Prior ;; triangle) echo Next ;;
    start) echo Return ;; select) echo space ;; ps) echo BackSpace ;;
    l1) echo q ;; r1) echo e ;; l2) echo w ;; r2) echo r ;; l3) echo v ;; r3) echo f ;;
    up) echo Up ;; down) echo Down ;; left) echo Left ;; right) echo Right ;;
    *) echo "$1" ;;
  esac
}

send_keys() {
  local hold="$1"; shift
  local list=() k n i
  for k in "$@"; do
    n=1
    if [[ "$k" == *"*"* ]]; then n="${k##*\*}"; k="${k%\**}"; fi
    [[ "$n" =~ ^[0-9]+$ ]] || die "bad repeat in $k*$n"
    for ((i = 0; i < n; i++)); do list+=("$(keysym "$k")"); done
  done
  [ ${#list[@]} -gt 0 ] || die "keys: no keys given"
  [ -n "$(emu_pid)" ] || die "the emulator is not running (tools/rpcs3-docker.sh boot)" 1
  DX_TIMEOUT=$((30 + ${#list[@]} * 2)) ux sh -c '
    hold=$1; shift
    win=$(xdotool search --name "\['"$TITLE"'\]" 2>/dev/null | head -1)
    [ -n "$win" ] || { echo "no game window" >&2; exit 1; }
    xdotool windowactivate --sync "$win" >/dev/null 2>&1 || xdotool windowfocus --sync "$win"
    for k in "$@"; do
      xdotool keydown "$k" && sleep "$(awk "BEGIN{print $hold/1000}")" && xdotool keyup "$k" || exit 1
      sleep 0.35
    done' keys "$hold" "${list[@]}" || die "sending keys failed" 1
}
cmd_keys() { need_up; send_keys 120 "$@"; }

cmd_shot() {
  [ $# -eq 1 ] || die "usage: shot <file.png>"
  need_up
  local out="$1"
  mkdir -p "$(dirname "$out")"
  ux sh -c 'xwd -root -silent | /lsiopy/bin/python3 /usr/local/bin/xwd2png.py /tmp/pkg-manager-shot.png' ||
    die "screenshot failed" 1
  tmo 30 docker cp -q "$C:/tmp/pkg-manager-shot.png" "$out" || die "copying the screenshot failed" 1
  echo "$out"
}

cmd_log() {
  local file="$APPLOG" n=""
  while [ $# -gt 0 ]; do
    case "$1" in
      --rpcs3) file="$RLOG"; shift ;;
      --tty) file="$TTYLOG"; shift ;;
      --stdout) file="$STDOUT"; shift ;;
      -n) n="$2"; shift 2 ;;
      *) die "log: unknown option $1" ;;
    esac
  done
  need_up
  if [ -n "$n" ]; then dx tail -n "$n" "$file"; else dx cat "$file"; fi
}

collect_logs() {
  local dir="$1" f
  mkdir -p "$dir"
  for f in "$APPLOG" "$DATA/pkg-manager.prev.log" "$DATA/pkg-manager.before-boot.log" "$DATA/crash.log" \
           "$RLOG" "$TTYLOG" "$STDOUT"; do
    tmo 60 docker cp -q "$C:$f" "$dir/$(basename "$f")" 2>/dev/null || true
  done
}
cmd_logs() { [ $# -eq 1 ] || die "usage: logs <dir>"; need_up; collect_logs "$1"; ls -l "$1" >&2; }

cmd_status() {
  if ! running; then echo "container: not running"; return 1; fi
  echo "container: running ($(docker inspect -f '{{.State.Health.Status}}' "$C" 2>/dev/null))"
  echo "memory: $(dx sh -c 'echo $(( $(cat /sys/fs/cgroup/memory.current) / 1048576 )) MB of $(( $(cat /sys/fs/cgroup/memory.max) / 1048576 )) MB, oom kills: $(awk "/^oom_kill /{print \$2}" /sys/fs/cgroup/memory.events)')"
  local pid
  pid="$(emu_pid)"
  if [ -n "$pid" ]; then
    echo "emulator: pid $pid; window: $(ux xdotool search --name "\[$TITLE\]" getwindowname 2>/dev/null | head -1)"
  else
    echo "emulator: not running"
  fi
  echo "app log: $(dx tail -n 1 "$APPLOG" 2>/dev/null)"
}

cmd_down() {
  if [ "${1:-}" = "--volume" ]; then tmo 120 "${COMPOSE[@]}" down -v >&2; else tmo 120 "${COMPOSE[@]}" down >&2; fi
}

flip_summary() {
  awk '/display: [0-9]+ flips in 10 s/ { for (i = 1; i <= NF; i++) if ($i == "display:") { v = $(i + 1); n++; s += v;
         if (min == "" || v < min) min = v; if (v > max) max = v; if (v == 0) z++ } }
       END { if (n) printf "%d lines, min %d, avg %.0f, max %d flips per 10 s (%d with 0)\n", n, min, s / n, max, z;
             else print "no display lines" }' "$1"
}

cmd_run() {
  local eboot="" script="$HERE/smoke.script" out="" boot_timeout=300 install=1 flags=()
  while [ $# -gt 0 ]; do
    case "$1" in
      --eboot) eboot="$2"; shift 2 ;;
      --flag) flags+=(--flag "$2"); shift 2 ;;
      --script) script="$2"; shift 2 ;;
      --out) out="$2"; shift 2 ;;
      --boot-timeout) boot_timeout="$2"; shift 2 ;;
      --no-install) install=0; shift ;;
      --res) RPCS3_RES="$2"; export RPCS3_RES; shift 2 ;;
      --fps) RPCS3_FPS="$2"; export RPCS3_FPS; shift 2 ;;
      *) die "run: unknown option $1" ;;
    esac
  done
  [ -f "$script" ] || die "no script at $script"
  out="${out:-${OUT:-$HOME/.playwright-mcp/output/rpcs3-docker-$(date +%Y-%m-%d)/run-$(date +%H%M%S)}}"
  mkdir -p "$out" || die "cannot create $out"
  exec 3>&2 2> >(tee -a "$out/run.txt" >&3)
  say "run: script $(basename "$script"), out $out"

  cmd_up
  if [ $install = 1 ]; then cmd_install ${eboot:+"$eboot"} "${flags[@]+"${flags[@]}"}"; fi
  local ooms verdict=0 reason="" t_run
  ooms="$(oom_kills)"
  t_run=$(date +%s)
  ( cmd_boot --wait "$boot_timeout" ); local rc=$?
  if [ $rc != 0 ]; then
    verdict=$rc; reason="boot failed (exit $rc)"
  else
    BOOT_DISPLAY=$(date +%s)
    local n=0 line cmd args mark=0
    mark="$(dx sh -c "wc -l < '$APPLOG'" | tr -d ' ')"
    while IFS= read -r line || [ -n "$line" ]; do
      n=$((n + 1))
      line="${line%%#*}"; line="$(echo "$line" | awk '{$1=$1; print}')"
      [ -z "$line" ] && continue
      cmd="${line%% *}"; args=""; [ "$cmd" != "$line" ] && args="${line#* }"
      if [ "$cmd" != expect ] && [ -z "$(emu_pid)" ]; then
        verdict=1; reason="the emulator stopped before line $n ($line)"; break
      fi
      case "$cmd" in
        wait) sleep "$args" ;;
        keys) mark="$(dx sh -c "wc -l < '$APPLOG'" | tr -d ' ')"
              # shellcheck disable=SC2086
              ( send_keys 120 $args ) || { verdict=1; reason="line $n: keys failed"; break; } ;;
        hold) mark="$(dx sh -c "wc -l < '$APPLOG'" | tr -d ' ')"
              # shellcheck disable=SC2086
              set -- $args; ( send_keys "$2" "$1" ) || { verdict=1; reason="line $n: hold failed"; break; } ;;
        shot) ( cmd_shot "$out/$args.png" >/dev/null ) && say "shot $args.png" || { verdict=1; reason="line $n: shot failed"; break; } ;;
        alive) ;;
        expect)
          local re secs t0 hit=""
          if [[ "$args" == \"* ]]; then re="${args#\"}"; re="${re%%\"*}"; secs="${args##*\"}"; else re="${args%% *}"; secs="${args#"$re"}"; fi
          secs="$(echo "$secs" | tr -d ' ')"; secs="${secs:-20}"
          t0=$(date +%s)
          while [ $(( $(date +%s) - t0 )) -lt "$secs" ]; do
            hit="$(dx sh -c "tail -n +$((mark + 1)) '$APPLOG' | grep -m1 -E \"\$1\"" sh "$re" 2>/dev/null)"
            [ -n "$hit" ] && break
            sleep 1
          done
          if [ -n "$hit" ]; then say "expect ok: ${hit#*] }"; else verdict=1; reason="line $n: no log line matching /$re/ in $secs s"; break; fi ;;
        *) verdict=2; reason="line $n: unknown step '$cmd'"; break ;;
      esac
    done < "$script"
  fi

  local quit=0 i
  if dx grep -q 'quit: leaving' "$APPLOG" 2>/dev/null; then
    quit=1
    for i in $(seq 1 30); do [ -z "$(emu_pid)" ] && break; sleep 0.5; done
    [ -n "$(emu_pid)" ] && say "the app left but RPCS3 still runs; stopping it"
  fi
  if [ -n "$(emu_pid)" ]; then
    ( cmd_shot "$out/zz-last.png" ) >/dev/null 2>&1
    cmd_stop >/dev/null
  fi
  [ "$(oom_kills)" != "$ooms" ] && { verdict=1; reason="RPCS3 was OOM-killed (4 GB cap)${reason:+; $reason}"; }
  collect_logs "$out/logs"

  local flips="no app log"
  [ -f "$out/logs/pkg-manager.log" ] && flips="$(flip_summary "$out/logs/pkg-manager.log")"
  if [ $verdict = 0 ]; then
    case "$flips" in
      "no app log"|"no display lines") verdict=1; reason="no display lines in the app log" ;;
      *"(0 with 0)") ;;
      *) verdict=1; reason="the display showed 0 flips in a 10 s window" ;;
    esac
  fi
  if [ $verdict = 0 ] && [ $quit = 0 ] && grep -q '^expect.*quit: leaving' "$script"; then verdict=1; reason="the app never left"; fi
  local boot_line=""
  [ -f "$out/logs/pkg-manager.log" ] && boot_line="$(grep -m1 -E 'display: [0-9]+ flips' "$out/logs/pkg-manager.log" | awk '{print $2}' | tr -d ']')"
  {
    echo "verdict: $([ $verdict = 0 ] && echo PASS || echo "FAIL ($verdict)")${reason:+: $reason}"
    echo "boot: $((BOOT_DISPLAY - t_run)) s to the first display line (app clock at that line: ${boot_line:-?} s)"
    echo "flips: $flips"
    echo "app left cleanly: $([ $quit = 1 ] && echo yes || echo no)"
    [ -f "$out/logs/pkg-manager.log" ] && grep -E 'quit: ' "$out/logs/pkg-manager.log" | sed 's/^/  /'
    echo "out: $out"
  } | tee "$out/verdict.txt" >&2
  exit $verdict
}

usage() {
  cat <<'TXT'
usage: tools/rpcs3-docker.sh COMMAND [ARGS]
Runs PKG Manager in RPCS3 inside Docker.
  up                          start the container
  install [EBOOT] [--flag NAME] [--fresh]
                              install the app (default build/ps3/out/EBOOT.BIN)
  boot [--wait S]             start the app and wait for its first frame
  keys KEY...                 press keys (up down left right x o square triangle start select ps ...)
  shot FILE.png               save a screenshot
  log [--tty|--stdout] [-n N] print the app log (or RPCS3's TTY or stdout)
  logs DIR                    copy all logs into DIR
  status                      container health and memory
  stop                        stop the emulator
  down [--volume]             remove the container (and its volume)
  run [--eboot F] [--script F] [--out DIR] [--flag NAME] [--boot-timeout S]
      [--no-install] [--res 720|1080] [--fps N]
                              install, boot, play a script, write verdict.txt
TXT
}

[ $# -ge 1 ] || { usage; exit 2; }
command -v docker >/dev/null || die "docker is not installed"
cmd="$1"; shift
case "$cmd" in
  up) cmd_up ;;
  install) cmd_install "$@" ;;
  boot) cmd_boot "$@" ;;
  keys) cmd_keys "$@" ;;
  shot) cmd_shot "$@" ;;
  log) cmd_log "$@" ;;
  logs) cmd_logs "$@" ;;
  status) cmd_status ;;
  stop) cmd_stop ;;
  down) cmd_down "$@" ;;
  run) cmd_run "$@" ;;
  -h|--help|help) usage ;;
  *) die "unknown command $cmd (tools/rpcs3-docker.sh help)" ;;
esac
