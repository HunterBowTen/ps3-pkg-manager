#!/usr/bin/env bash
set -uo pipefail
cd "$(dirname "$0")/.."

ALL=(layers desktop cmake scripts linux-gcc drives ps3)
JOBS="${JOBS:-$( (sysctl -n hw.ncpu || nproc) 2>/dev/null || echo 4)}"
PS3DK_REF="${PS3DK_REF:-$(sed -n 's/^ARG PS3DK_REF=//p' tools/ps3-build.Dockerfile)}"
IMAGE="${PS3_IMAGE:-pkg-manager-ps3-build:$PS3DK_REF}"
LOGS="build/ci-local"

usage() {
    cat <<'TXT'
usage: tools/ci-local.sh [--quick] [STEP ...]
Runs CI's checks locally; logs go to build/ci-local/.
  steps: layers desktop cmake scripts linux-gcc drives ps3 (default: all)
  --quick   layers desktop cmake scripts (no Docker)
  env: JOBS, PS3DK_REF, PS3_IMAGE
TXT
}

steps=()
for arg in "$@"; do
    case "$arg" in
        --quick) steps=(layers desktop cmake scripts) ;;
        -h|--help) usage; exit 0 ;;
        layers|desktop|cmake|scripts|linux-gcc|drives|ps3) steps+=("$arg") ;;
        *) echo "ci-local: unknown step or option: $arg (see --help)" >&2; exit 2 ;;
    esac
done
[ ${#steps[@]} -eq 0 ] && steps=("${ALL[@]}")
mkdir -p "$LOGS"

have_docker() { command -v docker >/dev/null && docker info >/dev/null 2>&1; }

step_layers() { tools/check-layers.sh --check; }

step_desktop() { make -j"$JOBS" host && make -j"$JOBS" tests; }

step_cmake() {
    command -v cmake >/dev/null || { echo "cmake not installed"; return 3; }
    cmake -S . -B build/cmake-local -DPKGM_SDL=AUTO >/dev/null &&
        cmake --build build/cmake-local -j"$JOBS" &&
        build/cmake-local/pkg-manager-tests
}

step_scripts() {
    python3 -I tools/test_ratings_maps.py || return 1
    python3 -I tools/test_changelog.py || return 1
    python3 -I tools/test_site.py || return 1
    python3 -I tools/test_i18n.py || return 1
    python3 -I tools/i18n.py check || return 1
}

step_linux_gcc() {
    have_docker || { echo "Docker is not running"; return 3; }
    docker image inspect "$IMAGE" >/dev/null 2>&1 ||
        { echo "no image $IMAGE: run tools/build-ps3.sh once to build it"; return 3; }
    docker run --rm --platform "${PS3_PLATFORM:-linux/amd64}" -v "$PWD:/src:ro" -w /src "$IMAGE" bash -c '
        fail=0 n=0
        while IFS= read -r f; do
            n=$((n + 1))
            if ! g++ -std=c++17 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
                    -DLIB_HOST -I. -Isource -Ithird_party -Ithird_party/miniz -Ithird_party/libwebp \
                    -Ithird_party/libwebp/src "$f" 2>/tmp/gcc.log; then
                echo "FAIL $f"; grep -m5 "error" /tmp/gcc.log; fail=1
            elif grep -q "warning:" /tmp/gcc.log; then
                echo "warnings in $f:"; grep -m5 "warning:" /tmp/gcc.log
            fi
        done < <(find source tests -name "*.cpp" -not -path "*/ps3/*" -not -path "*/sdl/*" -not -path "tests/drives/*" \
                     -not -name "*ps3*" -not -name "rsx*" -not -name "*_curl.cpp" | sort)
        echo "$(g++ --version | head -1): $n files"
        exit $fail'
}

# The exFAT and NTFS drive code on synthetic disk images (tests/drives), in Docker.
step_drives() {
    have_docker || { echo "Docker is not running"; return 3; }
    tools/drive-tests.sh
}

step_ps3() {
    have_docker || { echo "Docker is not running"; return 3; }
    PS3_BUILD=docker JOBS="$JOBS" tools/build-ps3.sh pkg
}

declare -a results=()
failed=0
for s in "${steps[@]}"; do
    log="$LOGS/$s.log"
    printf '%-10s ... ' "$s"
    start=$SECONDS
    "step_${s//-/_}" >"$log" 2>&1
    status=$?
    took=$((SECONDS - start))
    case $status in
        0) result="ok" ;;
        3) result="skipped ($(tail -1 "$log"))" ;;
        *) result="FAILED"; failed=1 ;;
    esac
    echo "$result (${took}s)"
    results+=("$(printf '%-10s %s' "$s" "$result")")
    if [ "$result" = FAILED ]; then
        echo "---- last lines of $log"
        tail -20 "$log" | sed 's/^/    /'
        echo "----"
    fi
done

echo
echo "summary (logs in $LOGS/):"
printf '  %s\n' "${results[@]}"
exit $failed
