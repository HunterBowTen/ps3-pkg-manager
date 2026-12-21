// Host stand-in for PSL1GHT's ppu-lv2.h (synthetic drive tests only). An lv2 system call goes to
// lv2_host_syscall(), which serves the storage calls from disk image files (lv2_host.c).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int8_t s8;
typedef uint8_t u8;
typedef int16_t s16;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;
typedef int64_t s64;
typedef uint64_t u64;
uint64_t lv2_host_syscall(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                          uint64_t a6, uint64_t a7, uint64_t a8);
extern __thread uint64_t lv2_host_ret;
#ifdef __cplusplus
}
#endif
#define LV2_ARG(x) ((uint64_t)(uintptr_t)(x))
#define lv2syscall0(n) lv2_host_ret = lv2_host_syscall((n), 0, 0, 0, 0, 0, 0, 0, 0)
#define lv2syscall1(n, a) lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), 0, 0, 0, 0, 0, 0, 0)
#define lv2syscall2(n, a, b) lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), 0, 0, 0, 0, 0, 0)
#define lv2syscall3(n, a, b, c) lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), 0, 0, 0, 0, 0)
#define lv2syscall4(n, a, b, c, d) \
    lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), LV2_ARG(d), 0, 0, 0, 0)
#define lv2syscall5(n, a, b, c, d, e) \
    lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), LV2_ARG(d), LV2_ARG(e), 0, 0, 0)
#define lv2syscall6(n, a, b, c, d, e, f) \
    lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), LV2_ARG(d), LV2_ARG(e), LV2_ARG(f), 0, 0)
#define lv2syscall7(n, a, b, c, d, e, f, g)                                                                    \
    lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), LV2_ARG(d), LV2_ARG(e), LV2_ARG(f), \
                                    LV2_ARG(g), 0)
#define lv2syscall8(n, a, b, c, d, e, f, g, h)                                                                 \
    lv2_host_ret = lv2_host_syscall((n), LV2_ARG(a), LV2_ARG(b), LV2_ARG(c), LV2_ARG(d), LV2_ARG(e), LV2_ARG(f), \
                                    LV2_ARG(g), LV2_ARG(h))
#define return_to_user_prog(type) return (type)(int64_t)(int32_t)lv2_host_ret
