#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
BASELINE=tools/layers-baseline.txt
mode=${1:-}

modules=(core gfx net store ui pal content/api content/ps3 content/host content/desktop)
targets=(core gfx net store ui pal content/api content/ps3 content/host content/desktop apps)
allowed() {
    case $1 in
    pal) echo "pal" ;;
    core) echo "pal core" ;;
    gfx) echo "pal core gfx" ;;
    net) echo "pal core net" ;;
    store) echo "pal core gfx net store content/api" ;;
    ui) echo "pal core gfx net store ui content/api" ;;
    content/api) echo "pal core gfx net store content/api" ;;
    content/ps3) echo "pal core gfx net store content/api content/ps3" ;;
    content/host) echo "pal core gfx net store content/api content/ps3 content/host" ;;
    content/desktop) echo "pal core gfx net store content/api content/ps3 content/desktop" ;;
    esac
}

count() {
    { rg -c --no-filename "$1" "$2" 2>/dev/null || true; } | awk '{s+=$1} END {print s+0}'
}
code_count() {
    { rg --no-filename "$1" "$2" 2>/dev/null || true; } | { rg -v '^\s*//' || true; } | wc -l | tr -d ' '
}
GLOBALS='pal::(services|clock|system|storage|threads|memory|display|input|limits)\(\)|content::backend\(\)|store::(catalog|set_catalog|downloads|current)\(|(^|[^.>:\w])(catalog|downloads)\(\)'
files() {
    { rg -l "$1" "$2" 2>/dev/null || true; } | wc -l | tr -d ' '
}

report=""
for m in "${modules[@]}"; do
    dir=source/$m
    cond=$(count '^\s*#\s*(if|ifdef|ifndef|elif).*(LIB_PS3|LIB_HOST|__PPU__)' "$dir")
    plat=$(files '#include "platform/' "$dir")
    ok=$(allowed "$m")
    up=0
    for other in "${targets[@]}"; do
        case " $ok " in *" $other "*) continue ;; esac
        n=$(files "#include \"$other/" "$dir")
        up=$((up + n))
    done
    glob=$(code_count "$GLOBALS" "$dir")
    report+="$m conditionals $cond"$'\n'"$m platform $plat"$'\n'"$m upward $up"$'\n'"$m globals $glob"$'\n'
    if [ "$mode" = --list ]; then
        rg -n '^\s*#\s*(if|ifdef|ifndef|elif).*(LIB_PS3|LIB_HOST|__PPU__)' "$dir" || true
        rg -n '#include "platform/' "$dir" || true
        { rg -n "$GLOBALS" "$dir" || true; } | { rg -v ':\s*//' || true; }
        for other in "${targets[@]}"; do
            case " $ok " in *" $other "*) continue ;; esac
            rg -n "#include \"$other/" "$dir" || true
        done
    fi
done
plat_up=$(files '#include "apps/' source/platform)
report+="platform upward $plat_up"$'\n'
[ "$mode" = --list ] && { rg -n '#include "apps/' source/platform || true; }
report=${report%$'\n'}

printf '%s\n' "$report" | awk '{printf "%-16s %-13s %s\n", $1, $2, $3}'
total=$(printf '%s\n' "$report" | awk '{s+=$3} END {print s+0}')
echo "total $total"

if [ "$mode" = --update ]; then
    printf '%s\n' "$report" > "$BASELINE"
    echo "baseline written to $BASELINE"
elif [ "$mode" = --check ]; then
    [ -f "$BASELINE" ] || { echo "no $BASELINE: run with --update first" >&2; exit 2; }
    worse=0
    while read -r m what n; do
        was=$(awk -v m="$m" -v w="$what" '$1 == m && $2 == w {print $3}' "$BASELINE")
        if [ -n "$was" ] && [ "$n" -gt "$was" ]; then
            echo "worse: $m $what $was -> $n" >&2
            worse=1
        fi
    done <<< "$report"
    [ $worse = 0 ] || exit 1
    echo "no count went up"
fi
