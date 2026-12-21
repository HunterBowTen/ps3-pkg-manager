// Synthetic drive tests: PKG Manager's exFAT and NTFS code (usb_ext_ps3.cpp with libntfs_ext and FatFs, all
// unchanged) on disk images made by make-images.sh, with the PS3's USB storage calls served from those images
// (shim/lv2_host.c). tools/drive-tests.sh builds and runs them in Docker, then checks the written images with
// ntfs-3g's and exfatprogs' own tools.
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "content/ps3/ps3_pkg_install.h"
#include "core/fs.h"
#include "core/usb_ext.h"
#include "lv2_host.h"
#include "package_builder.h"
#include "pal/services.h"

namespace {

std::string g_images;
int g_failed = 0, g_checks = 0;
std::string g_test;

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        ++g_checks;                                                                         \
        if (!(cond)) {                                                                      \
            ++g_failed;                                                                     \
            fprintf(stderr, "FAIL  %s: %s (line %d)\n", g_test.c_str(), #cond, __LINE__); \
        }                                                                                   \
    } while (0)

class TestClock final : public pal::Clock {
public:
    uint64_t now_us() override {
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }
    void sleep_ms(int ms) override { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
};
class TestThreads final : public pal::Threads {
public:
    void set_background_priority() override {}
};

std::string image(const std::string& name) { return g_images + "/" + name; }

std::string pattern(size_t size, int a, int b) {
    std::string s(size, '\0');
    for (size_t i = 0; i < size; ++i) s[i] = (char)((i * a + b) & 0xFF);
    return s;
}

// Every port empty, then these images plugged in and the drives probed as when PKG Manager starts.
void plug(const std::vector<std::pair<int, std::string>>& drives, uint32_t sector = 512, uint64_t sectors = 0,
          bool read_only = false) {
    lib::usb_ext::shutdown();
    for (int p = 0; p < 8; ++p) lv2_host_pull(p);
    lib::usb_ext::start();  // every port empty: forgets drives already tried
    lib::usb_ext::shutdown();
    for (const auto& [port, name] : drives)
        if (!lv2_host_plug(port, image(name).c_str(), sector, sectors, read_only)) {
            fprintf(stderr, "cannot open %s\n", image(name).c_str());
            ++g_failed;
        }
    lib::usb_ext::start();
}

std::vector<lib::usb_ext::Volume> volumes() { return lib::usb_ext::volumes(); }

const lib::usb_ext::Volume* volume(const std::string& root) {
    static std::vector<lib::usb_ext::Volume> list;
    list = volumes();
    for (const auto& v : list)
        if (v.root == root) return &v;
    return nullptr;
}

std::vector<std::string> names(const std::string& dir) {
    std::vector<lib::DirEntry> entries;
    std::vector<std::string> out;
    if (lib::usb_ext::list(dir, entries))
        for (const auto& e : entries) out.push_back(e.name + (e.is_dir ? "/" : ""));
    return out;
}
bool has(const std::vector<std::string>& list, const std::string& name) {
    for (const auto& n : list)
        if (n == name) return true;
    return false;
}
std::string read_ref(const std::string& name) {
    std::string out;
    lib::read_file(image("ref/" + name), out);
    return out;
}

// Writes like a download: a .part file in 256 KB pieces through a FILE*, then renamed over an older copy.
bool download(const std::string& dir, const std::string& name, const std::string& data) {
    const std::string part = dir + "/" + name + ".part";
    FILE* f = lib::usb_ext::open_write(part);
    if (!f) return false;
    bool ok = true;
    for (size_t at = 0; ok && at < data.size(); at += 256 * 1024) {
        const size_t n = std::min<size_t>(256 * 1024, data.size() - at);
        ok = fwrite(data.data() + at, 1, n, f) == n;
    }
    ok = fclose(f) == 0 && ok;
    return ok && lib::usb_ext::rename(part, dir + "/" + name);
}

// What Install from USB reads of a package: its first bytes (the header's content ID at 0x30).
std::string content_id(const std::string& path) {
    FILE* f = lib::usb_ext::open_read(path);
    if (!f) return "";
    char head[0x80] = {};
    const size_t n = fread(head, 1, sizeof head, f);
    fclose(f);
    if (n < 0x80 || memcmp(head, "\x7FPKG", 4) != 0) return "";
    return std::string(head + 0x30, strnlen(head + 0x30, 36));
}

// The writes PKG Manager makes on a drive: folders, a download, a licence, a record file, deletes, free space.
void write_and_read_back(const std::string& root) {
    CHECK(lib::usb_ext::make_dir(root + "/packages"));
    CHECK(lib::usb_ext::make_dir(root + "/exdata"));
    CHECK(lib::usb_ext::is_dir(root + "/packages"));
    uint64_t free_before = 0, free_after = 0;
    CHECK(lib::usb_ext::free_space(root, free_before) && free_before > 20u * 1024 * 1024);

    const std::string data = pattern(20 * 1024 * 1024 + 123, 13, 5);
    CHECK(lib::usb_ext::write_all(root + "/packages/stream.bin", "an older copy, replaced by the rename"));
    CHECK(download(root + "/packages", "stream.bin", data));
    CHECK(lib::usb_ext::size(root + "/packages/stream.bin") == data.size());
    CHECK(!has(names(root + "/packages"), "stream.bin.part"));
    std::string back;
    CHECK(lib::usb_ext::read_all(root + "/packages/stream.bin", back, 64ull * 1024 * 1024) && back == data);

    // Reading from the middle of a big file, as resuming a copy does.
    FILE* f = lib::usb_ext::open_read(root + "/packages/stream.bin");
    CHECK(f != nullptr);
    if (f) {
        bool handled = false;
        CHECK(lib::usb_ext::seek(f, 15 * 1024 * 1024 + 7, handled) && handled);
        char piece[4096];
        CHECK(fread(piece, 1, sizeof piece, f) == sizeof piece);
        CHECK(memcmp(piece, data.data() + 15 * 1024 * 1024 + 7, sizeof piece) == 0);
        fclose(f);
    }

    // A licence beside the package, and a package Install from USB recognises.
    const std::string rap(16, '\x5A');
    CHECK(lib::usb_ext::write_all(root + "/exdata/EP0000-NPEB39901_00-DRIVETEST0000001.rap", rap));
    std::string rap_back;
    CHECK(lib::usb_ext::read_all(root + "/exdata/EP0000-NPEB39901_00-DRIVETEST0000001.rap", rap_back, 64) &&
          rap_back == rap);
    CHECK(lib::usb_ext::write_all(root + "/packages/[NPEB39901] Drive Test.pkg", read_ref("test.pkg")));
    CHECK(content_id(root + "/packages/[NPEB39901] Drive Test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");

    // A name in three scripts.
    const std::string unicode = "Ünïcødé 日本 Привіт.txt";
    CHECK(lib::usb_ext::write_all(root + "/" + unicode, "names"));
    CHECK(has(names(root), unicode));

    // Deleting a file and an empty folder, and space coming back.
    CHECK(lib::usb_ext::make_dir(root + "/gone"));
    CHECK(lib::usb_ext::write_all(root + "/gone/x.bin", pattern(1024 * 1024, 3, 1)));
    CHECK(lib::usb_ext::remove_file(root + "/gone/x.bin"));
    CHECK(lib::usb_ext::remove_dir(root + "/gone"));
    CHECK(!lib::usb_ext::is_dir(root + "/gone"));
    CHECK(lib::usb_ext::free_space(root, free_after) && free_after < free_before);
    CHECK(free_before - free_after >= data.size() && free_before - free_after < data.size() + 4u * 1024 * 1024);

    // The same files again through PKG Manager's own file helpers, which route these paths to the drive code.
    std::string via_lib;
    CHECK(lib::read_file(root + "/exdata/EP0000-NPEB39901_00-DRIVETEST0000001.rap", via_lib) && via_lib == rap);
    CHECK(lib::file_exists(root + "/packages/stream.bin") && lib::dir_exists(root + "/exdata"));
}

// Installs a package from a USB volume as the console does: read through the drive code's streams, unpacked into a
// host folder standing in for /dev_hdd0/game. pull_at: pull the drive out after that many bytes.
bool direct_install_from(const std::string& package, const std::string& out, std::string& problem,
                         uint64_t pull_at = UINT64_MAX) {
    namespace pkg = store::ps3pkg;
    FILE* in = lib::usb_ext::open_read(package);
    if (!in) { problem = "cannot open"; return false; }
    const pkg::Reader read = [in](uint64_t at, size_t size, uint8_t* to) {
        return lib::seek_file(in, at) && fread(to, 1, size, in) == size;
    };
    pkg::Info info;
    bool ok = pkg::read_info(read, lib::usb_ext::size(package), info, problem);
    pkg::direct::Progress progress;
    progress.step = [pull_at](uint64_t done, uint64_t) { if (done >= pull_at) lv2_host_pull(0); };
    if (ok) ok = pkg::direct::install(read, info, out + "/staging", out + "/game", progress, problem);
    fclose(in);
    return ok;
}

std::string host_text(const std::string& path) {
    std::string s;
    lib::read_file(path, s);
    return s;
}

struct Test {
    const char* name;
    std::function<void()> run;
};

const std::vector<Test> kTests = {
    {"ntfs_mbr_mounts_with_its_label", [] {
         plug({{0, "ntfs-mbr.img"}});
         const auto* v = volume("/ntfs0a:");
         CHECK(v != nullptr);
         if (!v) return;
         CHECK(v->kind == "NTFS" && v->label == "PKG NTFS" && v->writable && v->port == 0);
         CHECK(volumes().size() == 1);
     }},
    {"ntfs_reads_files_written_by_ntfs_3g", [] {
         plug({{0, "ntfs-mbr.img"}});
         const auto list = names("/ntfs0a:/");
         CHECK(has(list, "test.pkg") && has(list, "data.bin") && has(list, "Ünïcødé 日本 Привіт.txt"));
         std::string data;
         CHECK(lib::usb_ext::read_all("/ntfs0a:/data.bin", data, 8u * 1024 * 1024) && data == read_ref("data.bin"));
         CHECK(lib::usb_ext::size("/ntfs0a:/data.bin") == read_ref("data.bin").size());
         std::string name;
         CHECK(lib::usb_ext::read_all("/ntfs0a:/Ünïcødé 日本 Привіт.txt", name, 1024) && name == read_ref("name.txt"));
         CHECK(content_id("/ntfs0a:/test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
     }},
    {"ntfs_writes_like_pkg_manager", [] {
         plug({{0, "ntfs-mbr.img"}});
         if (volume("/ntfs0a:")) write_and_read_back("/ntfs0a:");
         else CHECK(!"mounted");
     }},
    {"ntfs_gpt_mounts", [] {
         plug({{2, "ntfs-gpt.img"}});
         const auto* v = volume("/ntfs2a:");
         CHECK(v && v->label == "PKG GPT" && v->writable);
         CHECK(content_id("/ntfs2a:/test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
     }},
    {"ntfs_4096_byte_sectors", [] {
         plug({{1, "ntfs-4k.img"}}, 4096);
         const auto* v = volume("/ntfs1a:");
         CHECK(v && v->label == "PKG 4K");
         CHECK(content_id("/ntfs1a:/test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
     }},
    {"ntfs_hibernated_is_read_only", [] {
         plug({{0, "ntfs-hiber.img"}});
         const auto* v = volume("/ntfs0a:");
         CHECK(v && !v->writable);
         CHECK(has(names("/ntfs0a:/"), "hiberfil.sys"));
         CHECK(!lib::usb_ext::write_all("/ntfs0a:/new.txt", "x"));
         CHECK(lib::usb_ext::open_write("/ntfs0a:/new.txt") == nullptr);
     }},
    {"exfat_mbr_mounts_and_writes", [] {
         plug({{0, "exfat-mbr.img"}});
         const auto* v = volume("/exfat0:");
         CHECK(v && v->kind == "exFAT" && v->label == "PKG EXFAT" && v->writable);
         if (v) write_and_read_back("/exfat0:");
     }},
    {"exfat_without_partition_table", [] {
         plug({{3, "exfat-sfd.img"}});
         const auto* v = volume("/exfat3:");
         CHECK(v && v->label == "PKG SFD" && v->writable);
         if (v) write_and_read_back("/exfat3:");
     }},
    {"exfat_over_2_tb_is_read_only", [] {
         plug({{0, "exfat-sfd.img"}}, 512, 0x100000000ull + 2048);
         const auto* v = volume("/exfat0:");
         CHECK(v && !v->writable);
         CHECK(!lib::usb_ext::write_all("/exfat0:/new.txt", "x"));
         CHECK(content_id("/exfat0:/packages/[NPEB39901] Drive Test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
     }},
    {"fat32_is_left_to_the_ps3", [] {
         plug({{0, "fat32.img"}});
         CHECK(volumes().empty());
     }},
    {"mixed_drive_mounts_its_ntfs_partition", [] {
         // Today only the NTFS partitions of a drive are mounted when it has any; the exFAT one beside it is not
         // (see the handover's pitfalls). This test pins that down: change it with the code, not around it.
         plug({{0, "mixed.img"}});
         const auto list = volumes();
         CHECK(list.size() == 1 && list[0].root == "/ntfs0a:" && list[0].label == "PKG MIXED");
     }},
    {"two_drives_at_once", [] {
         plug({{0, "ntfs-gpt.img"}, {5, "exfat-mbr.img"}});
         CHECK(volumes().size() == 2 && volume("/ntfs0a:") && volume("/exfat5:"));
         CHECK(content_id("/ntfs0a:/test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
         CHECK(content_id("/exfat5:/packages/[NPEB39901] Drive Test.pkg") == "EP0000-NPEB39901_00-DRIVETEST0000001");
     }},
    {"sector_size_the_drive_code_refuses", [] {
         plug({{0, "exfat-sfd.img"}}, 8192);
         CHECK(volumes().empty());
     }},
    {"pulled_out_while_reading", [] {
         for (const char* name : {"ntfs-mbr.img", "exfat-mbr.img"}) {
             plug({{0, name}});
             const std::string root = volumes().empty() ? "" : volumes()[0].root;
             CHECK(!root.empty());
             if (root.empty()) continue;
             const std::string file = root + (root[1] == 'n' ? "/data.bin" : "/packages/stream.bin");
             FILE* f = lib::usb_ext::open_read(file);
             CHECK(f != nullptr);
             if (!f) continue;
             char buf[65536];
             CHECK(fread(buf, 1, sizeof buf, f) == sizeof buf);
             lv2_host_pull(0);
             size_t got = 0, n;
             while ((n = fread(buf, 1, sizeof buf, f)) > 0) got += n;
             CHECK(ferror(f) || got < 2u * 1024 * 1024);  // stops early instead of reading made-up data
             fclose(f);
             std::this_thread::sleep_for(std::chrono::milliseconds(3600));  // the port check runs every 3 s
             CHECK(volumes().empty());
         }
     }},
    {"drive_failing_mid_write", [] {
         for (const char* name : {"ntfs-fail.img", "exfat-fail.img"}) {
             plug({{0, name}});
             const std::string root = volumes().empty() ? "" : volumes()[0].root;
             CHECK(!root.empty());
             if (root.empty()) continue;
             lv2_host_fail_after(0, 40);
             CHECK(!download(root, "broken.bin", pattern(8 * 1024 * 1024, 7, 3)));
             CHECK(!lib::usb_ext::is_dir(root + "/broken.bin"));
         }
     }},
    {"direct_install_from_ntfs_and_exfat", [] {
         const std::string eboot = pattern(5 * 1024 * 1024 + 11, 17, 3);
         const auto bytes = test_pkg::make_package({{"USRDIR", "", 4}, {"PARAM.SFO", "sfo"}, {"USRDIR/EBOOT.BIN", eboot},
                                                    {"USRDIR/data/level1.dat", "level"}});
         const std::string package(bytes.begin(), bytes.end());
         for (const char* name : {"ntfs-mbr.img", "exfat-sfd.img"}) {
             plug({{0, name}});
             const std::string root = volumes().empty() ? "" : volumes()[0].root;
             CHECK(!root.empty());
             if (root.empty()) continue;
             if (!lib::usb_ext::is_dir(root + "/packages")) CHECK(lib::usb_ext::make_dir(root + "/packages"));
             CHECK(lib::usb_ext::write_all(root + "/packages/[NPEB99904] Direct.pkg", package));
             const std::string out = std::string("/tmp/direct-") + name;
             lib::remove_tree(out);
             std::string problem;
             CHECK(direct_install_from(root + "/packages/[NPEB99904] Direct.pkg", out, problem));
             CHECK(host_text(out + "/game/NPEB99904/USRDIR/EBOOT.BIN") == eboot);
             CHECK(host_text(out + "/game/NPEB99904/USRDIR/data/level1.dat") == "level");
             CHECK(host_text(out + "/game/NPEB99904/PARAM.SFO") == "sfo");
             // pulled out halfway: nothing lands in the game folder, the staging is gone
             lib::remove_tree(out);
             CHECK(!direct_install_from(root + "/packages/[NPEB99904] Direct.pkg", out, problem, 2 * 1024 * 1024));
             CHECK(!lib::dir_exists(out + "/game/NPEB99904"));
             std::vector<lib::DirEntry> left;
             CHECK(!lib::list_dir(out + "/staging", left, false) || left.empty());
             lib::remove_tree(out);
         }
     }},
};

}

// The drive code uses only the clock and threads of the platform services; this stands in for
// source/pal/services.cpp, which wants the whole platform.
namespace pal {
namespace {
Services g_services;
}
void install(const Services& services) { g_services = services; }
bool installed() { return g_services.clock != nullptr; }
const Services& services() { return g_services; }
}

int main(int argc, char** argv) {
    // ps3_io.c keeps heap pointers in int file handles, as the PS3 can: every allocation stays on the low brk heap
    // of this non-PIE binary.
    mallopt(M_MMAP_MAX, 0);
    mallopt(M_ARENA_MAX, 1);
    void* probe = malloc(64 * 1024 * 1024);
    if ((uintptr_t)probe >= 0x7FFFFFFFu) {
        fprintf(stderr, "the heap is above 2 GB (%p); the drive code cannot run here\n", probe);
        return 2;
    }
    free(probe);
    g_images = argc > 1 ? argv[1] : "/tmp/drive-images";
    TestClock clock;
    TestThreads threads;
    pal::Services services;
    services.clock = &clock;
    services.threads = &threads;
    pal::install(services);

    const std::string only = argc > 2 ? argv[2] : "";
    int run = 0;
    for (const auto& test : kTests) {
        if (!only.empty() && only != test.name) continue;
        g_test = test.name;
        const int before = g_failed;
        test.run();
        ++run;
        printf("%s  %s\n", g_failed == before ? "ok  " : "FAIL", test.name);
    }
    lib::usb_ext::shutdown();
    for (int p = 0; p < 8; ++p) lv2_host_pull(p);
    printf("%d drive tests, %d checks, %d failed (%llu sector reads, %llu writes)\n", run, g_checks, g_failed,
           (unsigned long long)lv2_host_reads(), (unsigned long long)lv2_host_writes());
    return g_failed ? 1 : 0;
}
