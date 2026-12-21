// Forced into every libntfs_ext file in the synthetic drive tests (gcc -include): what PSL1GHT's headers
// define and glibc's do not, and glibc types that libntfs_ext defines itself.
#pragma once
#define __fsblkcnt_t_defined 1
#define __fsfilcnt_t_defined 1
typedef double f64;
typedef float f32;
// glibc defines HDIO_GETGEO, so device.c builds its geometry query; the call is never made here.
struct hd_geometry { unsigned char heads, sectors; unsigned short cylinders; unsigned long start; };
// usb_ext_ps3.cpp's seek() clears newlib's FILE buffer and offset flags; glibc's __fpurge does the first, and
// glibc keeps no such flags.
#include <stdio_ext.h>
#define fpurge __fpurge
#define __SOFF 0
#define __SEOF 0
