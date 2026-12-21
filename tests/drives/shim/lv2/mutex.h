// Host stand-in for PSL1GHT's lightweight mutex: a recursive pthread mutex.
#pragma once
#include <pthread.h>
#include <stdint.h>
#define SYS_LWMUTEX_ATTR_PROTOCOL 0x0002
#define SYS_LWMUTEX_ATTR_RECURSIVE 0x0010
#define SYS_LWMUTEX_PROTOCOL_FIFO 0x0001
#define SYS_LWMUTEX_PROTOCOL_PRIO 0x0002
#define SYS_LWMUTEX_ATTR_NOT_RECURSIVE 0x0020
typedef struct { pthread_mutex_t m; } sys_lwmutex_t;
typedef struct { uint32_t attr_protocol; uint32_t attr_recursive; char name[8]; } sys_lwmutex_attr_t;
static inline int sysLwMutexCreate(sys_lwmutex_t* l, const sys_lwmutex_attr_t* a) {
    (void)a;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&l->m, &attr);
    pthread_mutexattr_destroy(&attr);
    return 0;
}
static inline int sysLwMutexDestroy(sys_lwmutex_t* l) { return pthread_mutex_destroy(&l->m); }
static inline int sysLwMutexLock(sys_lwmutex_t* l, uint64_t timeout) { (void)timeout; return pthread_mutex_lock(&l->m); }
static inline int sysLwMutexUnlock(sys_lwmutex_t* l) { return pthread_mutex_unlock(&l->m); }
static inline int sysLwMutexTryLock(sys_lwmutex_t* l) { return pthread_mutex_trylock(&l->m); }
