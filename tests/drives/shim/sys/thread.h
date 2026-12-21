// Host stand-in for PSL1GHT's sys/thread.h: only the types libntfs_ext's storage.h names.
#pragma once
#include <stdint.h>
typedef uint32_t sys_event_queue_t;
typedef uint32_t sys_io_buffer_t;
typedef uint32_t sys_io_block_t;
typedef struct sys_event { uint64_t source, data_1, data_2, data_3; } sys_event_t;
