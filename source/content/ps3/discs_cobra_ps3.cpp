#include "content/ps3/discs_ps3.h"

#include <ppu-lv2.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "core/fs.h"
#include "core/log.h"
#include "net/client.h"
#include "net/http.h"

namespace store::ps3::discs {

namespace {

constexpr uint64_t kGetVersion = 0x7000, kIsHen = 0x1337, kGetDiscType = 0x7020, kFakeStorageEvent = 0x7022,
                   kGetEmuState = 0x7023, kMountPs3 = 0x7024, kUmount = 0x702C, kMapPaths = 0x7964;
constexpr uint64_t kBdvdDrive = 0x101000000000006ULL;
constexpr size_t kMaxPath = 0x420;

uint64_t address(const void* p) { return (uint64_t)(uint32_t)(uintptr_t)p; }

int syscall8(uint64_t op) {
    lv2syscall1(8, op);
    return_to_user_prog(int);
}
int syscall8(uint64_t op, uint64_t a) {
    lv2syscall2(8, op, a);
    return_to_user_prog(int);
}
int syscall8(uint64_t op, uint64_t a, uint64_t b) {
    lv2syscall3(8, op, a, b);
    return_to_user_prog(int);
}
int syscall8(uint64_t op, uint64_t a, uint64_t b, uint64_t c) {
    lv2syscall4(8, op, a, b, c);
    return_to_user_prog(int);
}

struct EmuState {
    int32_t size;
    int32_t disc_emulation;
    char first_file[kMaxPath];
} __attribute__((packed));

class ConsoleCobra : public Cobra {
public:
    bool present() override {
        uint32_t version = 0;
        const int r = syscall8(kGetVersion, address(&version));
        if (!logged_) {
            logged_ = true;
            LOG("discs: Cobra version call 0x%x, version 0x%x", (unsigned)r, (unsigned)version);
        }
        return r == 0 && version != 0;
    }
    bool hen() override { return syscall8(kIsHen) == 0x1337; }
    DiscTypes disc_types() override {
        uint32_t real = 0, effective = 0, iso = 0;
        syscall8(kGetDiscType, address(&real), address(&effective), address(&iso));
        return {real, effective, iso};
    }
    int fake_event(uint64_t event, uint64_t param) override {
        return syscall8(kFakeStorageEvent, event, param, kBdvdDrive);
    }
    int mount_ps3(const std::vector<std::string>& parts) override {
        std::vector<uint32_t> table;
        for (const auto& part : parts) table.push_back((uint32_t)address(part.c_str()));
        return syscall8(kMountPs3, (uint64_t)table.size(), address(table.data()));
    }
    int umount() override { return syscall8(kUmount); }
    int unmap(const std::string& path) override {
        uint32_t from[1] = {(uint32_t)address(path.c_str())}, to[1] = {0};
        return syscall8(kMapPaths, address(from), address(to), 1);
    }
    std::string emulated_file() override {
        static EmuState state;
        memset(&state, 0, sizeof state);
        state.size = sizeof state;
        if (syscall8(kGetEmuState, address(&state)) != 0 || state.disc_emulation == 0) return "";
        return std::string(state.first_file, strnlen(state.first_file, sizeof state.first_file));
    }
    void sleep_ms(int ms) override { usleep((useconds_t)ms * 1000); }

private:
    bool logged_ = false;
};

class ConsoleWebMan : public WebMan {
public:
    bool get(const std::string& command, int timeout_seconds) override {
        lib::HttpRequest request = lib::make_request(lib::Fetch::Probe, "http://127.0.0.1" + command);
        request.timeout_seconds = timeout_seconds;
        request.max_bytes = 4 << 20;
        const lib::HttpResponse r = lib::http_request(request);
        LOG("discs: webMAN MOD %s: HTTP %d", command.c_str(), r.status);
        return r.status >= 200 && r.status < 400;
    }
    std::vector<std::string> map_files() override {
        std::vector<std::string> out;
        std::vector<lib::DirEntry> entries;
        if (lib::list_dir("/dev_hdd0/tmp/wmtmp", entries, false))
            for (const auto& e : entries)
                if (!e.is_dir) out.push_back(e.name);
        return out;
    }
};

}

Cobra& console_cobra() {
    static ConsoleCobra cobra;
    return cobra;
}

WebMan& console_webman() {
    static ConsoleWebMan webman;
    return webman;
}

}
