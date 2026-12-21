#!/usr/bin/env bash
# Synthetic drive tests: PKG Manager's exFAT and NTFS code, as built for the PS3, run on disk images instead of
# USB drives (tests/drives). On Linux with the disk tools installed it runs here; elsewhere (the Mac) in Docker.
#   tools/drive-tests.sh [TEST-NAME]
# Then the written images are checked with ntfs-3g's and exfatprogs' own tools, which share no code with ours.
set -euo pipefail
cd "$(dirname "$0")/.."

tools=(mkntfs ntfscp ntfscat ntfsfix mkfs.exfat fsck.exfat mkfs.vfat sfdisk sgdisk gcc g++ python3)
local_ok=1
[ "$(uname)" = Linux ] || local_ok=0
for t in "${tools[@]}"; do command -v "$t" >/dev/null || local_ok=0; done

if [ "$local_ok" = 0 ] && [ "${DRIVE_TESTS_INSIDE:-}" != 1 ]; then
    command -v docker >/dev/null && docker info >/dev/null 2>&1 ||
        { echo "drive tests: need Linux with ${tools[*]}, or Docker" >&2; exit 3; }
    image=pkgm-drive-tests
    docker build -q -t "$image" tests/drives >/dev/null
    exec docker run --rm -e DRIVE_TESTS_INSIDE=1 -e DRIVE_TESTS_BUILD=build/drive-tests/linux \
        -v "$PWD:/src" -w /src "$image" tools/drive-tests.sh "$@"
fi

export DRIVE_TESTS_BUILD="${DRIVE_TESTS_BUILD:-build/drive-tests}"
sh tests/drives/build.sh
images="$(mktemp -d)"
trap 'rm -rf "${images:?}"' EXIT
sh tests/drives/make-images.sh "$images" >/dev/null
"$DRIVE_TESTS_BUILD/drive_tests" "$images" "${1:-}"
[ -n "${1:-}" ] && exit 0

echo "checking the written images with ntfs-3g and exfatprogs"
fail=0
check() {  # check NAME COMMAND...
    if out="$("${@:2}" 2>&1)"; then
        echo "ok    $1"
    else
        echo "FAIL  $1"
        echo "$out" | tail -5 | sed 's/^/      /'
        fail=1
    fi
}
cd "$images"
dd if=ntfs-mbr.img of=ntfs.part bs=512 skip=2048 count=126976 status=none
dd if=exfat-mbr.img of=exfat.part bs=512 skip=2048 count=126976 status=none
check "ntfs: consistent after our writes (ntfsfix -n)" ntfsfix -n ntfs.part
expected="$(python3 -c '
import hashlib, sys
size = 20 * 1024 * 1024 + 123
sys.stdout.write(hashlib.sha256(bytes((i * 13 + 5) & 0xFF for i in range(size))).hexdigest())')"
check "ntfs: ntfs-3g reads our download back" \
    sh -c "[ \"\$(ntfscat ntfs.part packages/stream.bin | sha256sum | cut -c1-64)\" = $expected ]"
check "ntfs: ntfs-3g reads our licence back" \
    sh -c "ntfscat ntfs.part exdata/EP0000-NPEB39901_00-DRIVETEST0000001.rap | od -An -tx1 | tr -d ' \n' |
           grep -qx '5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a'"
check "ntfs: ntfs-3g sees our non-ASCII name" sh -c "ntfsls ntfs.part | grep -qx 'Ünïcødé 日本 Привіт.txt'"
check "ntfs: no .part file or deleted folder left" sh -c "! ntfsls -a ntfs.part packages | grep -q part &&
                                                    ! ntfsls ntfs.part | grep -qx gone"
check "exfat (MBR): consistent after our writes (fsck.exfat -n)" fsck.exfat -n exfat.part
check "exfat (no partition table): consistent after our writes" fsck.exfat -n exfat-sfd.img
exit $fail
