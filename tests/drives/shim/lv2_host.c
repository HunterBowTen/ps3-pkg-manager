// The PS3's storage system calls served from disk image files, for the synthetic drive tests. libntfs_ext's
// ps3_io.c and storage.h are compiled unchanged; their lv2syscallN() macros land in lv2_host_syscall() (see
// ppu-lv2.h), which plays USB ports 0 to 7 with the images a test plugs in (lv2_host.h).
#define _GNU_SOURCE
#include "lv2_host.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ppu-lv2.h"
#include "sys/file.h"

__thread uint64_t lv2_host_ret;

enum { kPorts = 8 };
static const uint32_t kNoDevice = 0x80010002;  // what the console answers for a port with nothing plugged in
static const uint32_t kIoError = 0x8001002B;

typedef struct {
    char path[1024];
    int file;          // the image, open while plugged in
    int opened;        // sys_storage_open was called
    uint32_t sector;   // sector size the drive reports
    uint64_t sectors;  // sector count the drive reports (may claim more than the image holds: sparse)
    int read_only;     // writes fail, as on a write-protected stick
    int fail_after;    // reads and writes left before every one fails (-1: never)
} Port;

static Port g_ports[kPorts];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_reads, g_writes;

static int port_of(uint64_t id) {
    for (int p = 0; p < kPorts; ++p)
        if (id == 0x010300000000000AULL + (uint64_t)(p + 0xF * (p >= 6))) return p;
    return -1;
}

int lv2_host_plug(int port, const char* image, uint32_t sector_size, uint64_t sectors, int read_only) {
    if (port < 0 || port >= kPorts) return 0;
    lv2_host_pull(port);
    const int file = open(image, read_only ? O_RDONLY : O_RDWR);
    if (file < 0) return 0;
    struct stat st;
    fstat(file, &st);
    pthread_mutex_lock(&g_lock);
    Port* p = &g_ports[port];
    snprintf(p->path, sizeof p->path, "%s", image);
    p->file = file;
    p->opened = 0;
    p->sector = sector_size ? sector_size : 512;
    p->sectors = sectors ? sectors : (uint64_t)st.st_size / p->sector;
    p->read_only = read_only;
    p->fail_after = -1;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

void lv2_host_pull(int port) {
    if (port < 0 || port >= kPorts) return;
    pthread_mutex_lock(&g_lock);
    if (g_ports[port].file > 0) close(g_ports[port].file);
    memset(&g_ports[port], 0, sizeof g_ports[port]);
    pthread_mutex_unlock(&g_lock);
}

void lv2_host_fail_after(int port, int operations) {
    pthread_mutex_lock(&g_lock);
    if (port >= 0 && port < kPorts) g_ports[port].fail_after = operations;
    pthread_mutex_unlock(&g_lock);
}

uint64_t lv2_host_reads(void) { return g_reads; }
uint64_t lv2_host_writes(void) { return g_writes; }

static uint64_t transfer(uint64_t fd, uint64_t start, uint64_t count, uint8_t* buffer, uint32_t* done, int write) {
    if (done) *done = 0;
    const int port = (int)fd;
    pthread_mutex_lock(&g_lock);
    Port* p = port >= 0 && port < kPorts ? &g_ports[port] : NULL;
    uint64_t result = 0;
    if (!p || p->file <= 0 || !p->opened) {
        result = kNoDevice;
    } else if (p->fail_after == 0) {
        result = kIoError;
    } else if (write && p->read_only) {
        result = kIoError;
    } else if (start + count > p->sectors) {
        result = kIoError;
    } else {
        if (p->fail_after > 0) --p->fail_after;
        const size_t bytes = (size_t)(count * p->sector);
        const off_t at = (off_t)(start * p->sector);
        const ssize_t n = write ? pwrite(p->file, buffer, bytes, at) : pread(p->file, buffer, bytes, at);
        if (!write && n >= 0 && (size_t)n < bytes) memset(buffer + n, 0, bytes - (size_t)n);  // past a sparse end
        if (n < 0 || (write && (size_t)n != bytes)) result = kIoError;
        else if (done) *done = (uint32_t)count;
        if (write) ++g_writes;
        else ++g_reads;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

uint64_t lv2_host_syscall(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                          uint64_t a6, uint64_t a7, uint64_t a8) {
    (void)a7;
    (void)a8;
    switch (number) {
        case 600: {  // sys_storage_open(id, 0, &fd, 0): the fd is the port
            const int port = port_of(a1);
            pthread_mutex_lock(&g_lock);
            const int ok = port >= 0 && g_ports[port].file > 0;
            if (ok) g_ports[port].opened = 1;
            pthread_mutex_unlock(&g_lock);
            if (!ok) return kNoDevice;
            *(int*)(uintptr_t)a3 = port;
            return 0;
        }
        case 601:  // sys_storage_close(fd)
            pthread_mutex_lock(&g_lock);
            if ((int)a1 >= 0 && (int)a1 < kPorts) g_ports[(int)a1].opened = 0;
            pthread_mutex_unlock(&g_lock);
            return 0;
        case 602:  // sys_storage_read(fd, 0, start, count, buffer, &read, 0)
            return transfer(a1, a3, a4, (uint8_t*)(uintptr_t)a5, (uint32_t*)(uintptr_t)a6, 0);
        case 603:  // sys_storage_write(fd, 0, start, count, buffer, &written, 0)
            return transfer(a1, a3, a4, (uint8_t*)(uintptr_t)a5, (uint32_t*)(uintptr_t)a6, 1);
        case 609: {  // sys_storage_get_device_info(id, &info)
            const int port = port_of(a1);
            pthread_mutex_lock(&g_lock);
            const Port p = port >= 0 ? g_ports[port] : (Port){0};
            pthread_mutex_unlock(&g_lock);
            if (port < 0 || p.file <= 0) return kNoDevice;
            uint8_t* info = (uint8_t*)(uintptr_t)a2;
            // device_info_t: total_sectors at 0x28, sector_size at 0x30, writable at 0x38.
            memcpy(info + 0x28, &p.sectors, 8);
            memcpy(info + 0x30, &p.sector, 4);
            info[0x38] = p.read_only ? 0 : 1;
            return 0;
        }
        default:
            return kNoDevice;
    }
}

int32_t lv2error(int32_t error) {
    errno = EIO;
    return error < 0 ? -1 : error;
}

// The console's own file system: never reached by the tests (NTFS paths only).
#define NO_LV2FS return (int32_t)kNoDevice
int32_t sysLv2FsOpen(const char* path, int32_t oflags, int32_t* fd, uint32_t mode, const void* arg, uint64_t n) { NO_LV2FS; }
int32_t sysLv2FsClose(int32_t fd) { NO_LV2FS; }
int32_t sysLv2FsRead(int32_t fd, void* ptr, uint64_t len, uint64_t* read) { NO_LV2FS; }
int32_t sysLv2FsWrite(int32_t fd, const void* ptr, uint64_t len, uint64_t* written) { NO_LV2FS; }
int32_t sysLv2FsLSeek64(int32_t fd, int64_t offset, int32_t whence, uint64_t* position) { NO_LV2FS; }
int32_t sysLv2FsFStat(int32_t fd, sysFSStat* stat) { NO_LV2FS; }
int32_t sysLv2FsStat(const char* path, sysFSStat* stat) { NO_LV2FS; }
int32_t sysLv2FsLink(const char* from, const char* to) { NO_LV2FS; }
int32_t sysLv2FsUnlink(const char* path) { NO_LV2FS; }
int32_t sysLv2FsRmdir(const char* path) { NO_LV2FS; }
int32_t sysLv2FsRename(const char* from, const char* to) { NO_LV2FS; }
int32_t sysLv2FsMkdir(const char* path, int32_t mode) { NO_LV2FS; }
int32_t sysLv2FsOpenDir(const char* path, int32_t* fd) { NO_LV2FS; }
int32_t sysLv2FsReadDir(int32_t fd, sysFSDirent* entry, uint64_t* read) { NO_LV2FS; }
int32_t sysLv2FsCloseDir(int32_t fd) { NO_LV2FS; }
int32_t sysLv2FsChmod(const char* path, int32_t mode) { NO_LV2FS; }
int32_t sysLv2FsFsync(int32_t fd) { NO_LV2FS; }
int32_t sysLv2FsFtruncate(int32_t fd, uint64_t size) { NO_LV2FS; }
int32_t sysLv2FsTruncate(const char* path, uint64_t size) { NO_LV2FS; }
int32_t sysLv2FsUtime(const char* path, const void* times) { NO_LV2FS; }
int32_t sysLv2FsGetFreeSize(const char* path, uint32_t* block_size, uint64_t* free_blocks) { NO_LV2FS; }

// PSL1GHT's C library keeps the process umask here; libntfs_ext's ps3_io.c applies it to new files and folders.
mode_t g_umask = 022;

// libext2fs is left out of the drive tests (PKG Manager mounts NTFS and exFAT only); ntfs.c's ext2 calls in
// ntfsMountAll and friends find no ext2 volume.
struct _DISC_INTERFACE_STRUCT;
int ext2Mount(const char* name, const void* interface, uint32_t start, uint32_t pages, uint32_t page_size,
              uint32_t flags) {
    (void)name; (void)interface; (void)start; (void)pages; (void)page_size; (void)flags;
    return 0;
}
void ext2Unmount(const char* name) { (void)name; }
const char* ext2GetVolumeName(const char* name) { (void)name; return NULL; }
