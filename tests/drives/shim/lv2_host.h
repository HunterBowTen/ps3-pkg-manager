// Plug disk images into the PS3's USB ports for the synthetic drive tests (lv2_host.c).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// The image plays a drive on USB port 0..7. sectors 0: the image's own size; more claims a bigger drive
// (a sparse end reads as zeros). Returns 0 when the image cannot be opened.
int lv2_host_plug(int port, const char* image, uint32_t sector_size, uint64_t sectors, int read_only);
// The drive is pulled out: every later call for it fails as on the console.
void lv2_host_pull(int port);
// After this many more sector reads and writes, every one fails (a drive going bad mid-copy).
void lv2_host_fail_after(int port, int operations);
uint64_t lv2_host_reads(void);
uint64_t lv2_host_writes(void);
#ifdef __cplusplus
}
#endif
