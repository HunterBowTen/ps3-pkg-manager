#!/bin/sh
# Makes the disk images for the synthetic drive tests in $1 (inside the pkgm-drive-tests image; no mounting, so
# no root or FUSE). Each image is one USB drive; tests/drives/drive_tests.cpp says what each one checks.
#   ntfs-mbr.img    MBR, one NTFS partition "PKG NTFS", with files put there by ntfs-3g (ntfscp)
#   ntfs-gpt.img    GPT, one NTFS partition "PKG GPT"
#   ntfs-4k.img     MBR, NTFS on a drive with 4096-byte sectors
#   ntfs-hiber.img  MBR, NTFS left hibernated by Windows (hiberfil.sys starting "hibr")
#   exfat-mbr.img   MBR, one exFAT partition "PKG EXFAT"
#   exfat-sfd.img   exFAT on the whole drive, no partition table (as some sticks come)
#   fat32.img       MBR, FAT32: the PS3 mounts it itself, PKG Manager must leave it alone
#   mixed.img       MBR: FAT32, NTFS "PKG MIXED" and exFAT on one drive
#   *-fail.img      copies of ntfs-mbr and exfat-mbr for the drive-failure test
# ref/ holds the files put on ntfs-mbr.img, to compare with what PKG Manager reads back.
set -eu
dir="$1"
mkdir -p "$dir/ref"
cd "$dir"
MB=$((1024 * 1024))

# Reference files: a package header (content ID at 0x30), 3 MB of a fixed pattern, a name in three scripts.
python3 - <<'EOF'
pkg = bytearray(0x80)
pkg[0:4] = b"\x7fPKG"
cid = b"EP0000-NPEB39901_00-DRIVETEST0000001"
pkg[0x30:0x30 + len(cid)] = cid
open("ref/test.pkg", "wb").write(bytes(pkg) + bytes(range(256)) * 64)
open("ref/data.bin", "wb").write(bytes((i * 31 + 7) & 0xFF for i in range(3 * 1024 * 1024)))
open("ref/name.txt", "wb").write("Ünïcødé 日本 Привіт\n".encode())
open("ref/hiberfil.sys", "wb").write(b"hibr" + bytes(4092))
EOF

# part TABLE IMAGE SIZE_MB [START_SECTOR:SIZE_SECTORS:TYPE ...]: an image with an MBR (dos) or GPT partition table.
part() {
    table="$1" image="$2" size="$3"
    shift 3
    truncate -s $((size * MB)) "$image"
    if [ "$table" = gpt ]; then
        n=1
        for p in "$@"; do
            sgdisk -n "$n:$(echo "$p" | cut -d: -f1):+$(echo "$p" | cut -d: -f2)" -t "$n:$(echo "$p" | cut -d: -f3)" \
                "$image" >/dev/null 2>&1
            n=$((n + 1))
        done
    else
        {
            echo "label: dos"
            for p in "$@"; do
                echo "start=$(echo "$p" | cut -d: -f1), size=$(echo "$p" | cut -d: -f2), type=$(echo "$p" | cut -d: -f3)"
            done
        } | sfdisk -q "$image" >/dev/null
    fi
}
# put IMAGE START_SECTOR FILE SECTOR_SIZE: writes a file system made in FILE into the image at that sector.
put() {
    dd if="$3" of="$1" bs="$4" seek="$2" conv=notrunc status=none
    rm -f "$3"
}
# ntfs FILE SIZE_MB START LABEL [SECTOR]: an NTFS file system for a partition starting at START.
ntfs() {
    truncate -s $(($2 * MB)) "$1"
    mkntfs -q -F -Q -L "$4" -p "$3" -H 255 -S 63 -s "${5:-512}" "$1" >/dev/null 2>&1
}

# NTFS on MBR, with files from ntfs-3g.
ntfs p1 62 2048 "PKG NTFS"
ntfscp -q p1 ref/test.pkg "test.pkg"
ntfscp -q p1 ref/data.bin "data.bin"
ntfscp -q p1 ref/name.txt "Ünïcødé 日本 Привіт.txt"
part dos ntfs-mbr.img 64 "2048:126976:7"
put ntfs-mbr.img 2048 p1 512

# NTFS on GPT.
ntfs p1 62 2048 "PKG GPT"
ntfscp -q p1 ref/test.pkg "test.pkg"
part gpt ntfs-gpt.img 64 "2048:126976:0700"
put ntfs-gpt.img 2048 p1 512

# NTFS on a 4096-byte-sector drive: the MBR counts in 4 KB sectors.
ntfs p1 62 256 "PKG 4K" 4096
ntfscp -q p1 ref/test.pkg "test.pkg"
truncate -s $((64 * MB)) ntfs-4k.img
python3 - <<'EOF'
import struct
mbr = bytearray(4096)
mbr[446:462] = bytes([0, 0, 0, 0, 7, 0, 0, 0]) + struct.pack("<II", 256, 62 * 1024 * 1024 // 4096)
mbr[510:512] = b"\x55\xaa"
with open("ntfs-4k.img", "r+b") as f:
    f.write(mbr)
EOF
put ntfs-4k.img 256 p1 4096

# NTFS left hibernated.
ntfs p1 62 2048 "PKG HIBER"
ntfscp -q p1 ref/hiberfil.sys "hiberfil.sys"
part dos ntfs-hiber.img 64 "2048:126976:7"
put ntfs-hiber.img 2048 p1 512

# exFAT on MBR, and on the whole drive.
truncate -s $((62 * MB)) p1
mkfs.exfat -q -L "PKG EXFAT" p1 >/dev/null
part dos exfat-mbr.img 64 "2048:126976:7"
put exfat-mbr.img 2048 p1 512
truncate -s $((64 * MB)) exfat-sfd.img
mkfs.exfat -q -L "PKG SFD" exfat-sfd.img >/dev/null

# FAT32 on MBR.
truncate -s $((62 * MB)) p1
mkfs.vfat -F 32 -n "PKG FAT32" p1 >/dev/null
part dos fat32.img 64 "2048:126976:c"
put fat32.img 2048 p1 512

# FAT32, NTFS and exFAT on one drive.
truncate -s $((40 * MB)) p1
mkfs.vfat -F 32 -n "PKG FAT32" p1 >/dev/null
part dos mixed.img 128 "2048:81920:c" "83968:20480:7" "104448:20480:7"
put mixed.img 2048 p1 512
ntfs p1 10 83968 "PKG MIXED"
put mixed.img 83968 p1 512
truncate -s $((10 * MB)) p1
mkfs.exfat -q -L "PKG MIX EX" p1 >/dev/null
put mixed.img 104448 p1 512

# Copies for the drive-failure test: what a failed write leaves is not checked with fsck.
cp ntfs-mbr.img ntfs-fail.img
cp exfat-mbr.img exfat-fail.img

ls -1 *.img | tr '\n' ' '
echo
