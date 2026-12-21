#!/bin/sh
# Builds the synthetic drive tests inside the pkgm-drive-tests image (tools/drive-tests.sh runs it).
# libntfs_ext, FatFs and PKG Manager's drive code (usb_ext_ps3.cpp, ps3_fatfs_disk.c) are compiled unchanged;
# only the PS3's system calls come from tests/drives/shim.
set -e
cd "$(dirname "$0")/../.."
out="${DRIVE_TESTS_BUILD:-build/drive-tests}"
mkdir -p "$out/obj"
shim=tests/drives/shim
ntfs_flags="-std=gnu17 -O1 -g -fgnu89-inline -D__lv2ppu__ -DPS3_GEKKO -DHAVE_CONFIG_H -w -include $shim/host_compat.h \
  -I$shim -Ithird_party/libntfs_ext/include -Ithird_party/libntfs_ext/source"
cxx_flags="-std=c++17 -DLIB_HOST -O1 -g -Wall -Wno-unused-function -I. -Isource -Ithird_party"
objs=""
add() { objs="$objs $out/obj/$1.o"; }

# Every libntfs_ext source but ps3_io.c, which ntfsinternal.c includes. libext2fs (in the PS3 build) is left out:
# PKG Manager never mounts ext2, and lv2_host.c stubs the three calls ntfs.c makes. Compiled 8 at a time.
ntfs_sources=$(ls third_party/libntfs_ext/source/*.c | grep -v '/ps3_io\.c$')
for f in $ntfs_sources; do add "$(echo "$f" | sed 's#third_party/libntfs_ext/source/#ntfs_#; s#/#_#g; s#\.c$##')"; done
export out ntfs_flags
printf '%s\n' $ntfs_sources | xargs -P 8 -I{} sh -c \
  'gcc $ntfs_flags -c -o "$out/obj/$(echo {} | sed "s#third_party/libntfs_ext/source/#ntfs_#; s#/#_#g; s#\.c\$##").o" {}'

for f in ff ffunicode ffsystem; do
  gcc -std=gnu17 -O1 -g -w -Ithird_party/fatfs -c -o "$out/obj/fatfs_$f.o" "third_party/fatfs/$f.c"
  add "fatfs_$f"
done
gcc -std=gnu17 -O1 -g -w -D__lv2ppu__ -include $shim/host_compat.h -I$shim -Ithird_party/fatfs \
  -Ithird_party/libntfs_ext/source -c -o "$out/obj/ps3_fatfs_disk.o" source/platform/ps3_fatfs_disk.c
add ps3_fatfs_disk
gcc -std=gnu17 -O1 -g -Wall -I$shim -c -o "$out/obj/lv2_host.o" $shim/lv2_host.c
add lv2_host
g++ $cxx_flags -include $shim/host_compat.h -I$shim -Ithird_party/fatfs -Ithird_party/libntfs_ext/include \
  -c -o "$out/obj/usb_ext_ps3.o" source/platform/usb_ext_ps3.cpp
add usb_ext_ps3
for f in core/fs core/text core/log core/worker core/redraw core/sha256 core/json core/i18n \
         content/ps3/ps3_pkg content/ps3/ps3_pkg_install content/ps3/ps3_keys content/ps3/ps3_keys_builtin; do
  name="$(echo "$f" | tr / _)"
  g++ $cxx_flags -c -o "$out/obj/$name.o" "source/$f.cpp"
  add "$name"
done
g++ $cxx_flags -I$shim -Itests -c -o "$out/obj/drive_tests.o" tests/drives/drive_tests.cpp
add drive_tests
# -no-pie keeps the brk heap under 4 GB: ps3_io.c keeps heap pointers in int file handles, as the PS3 can.
g++ -no-pie -o "$out/drive_tests" $objs -lpthread
echo "drive tests: built $out/drive_tests"
