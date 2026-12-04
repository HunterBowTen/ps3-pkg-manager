#include <stdlib.h>
#include <string.h>

#include <vector>

#include "content/api/backend.h"
#include "store/installer.h"
#include "content/ps3/ps3_pkg.h"
#include "test.h"

namespace {
void put_be64(uint8_t* p, uint64_t v) {
    for (int i = 7; i >= 0; --i) { p[i] = (uint8_t)(v & 0xFF); v >>= 8; }
}
bool header_is_damaged(uint64_t offset, uint64_t size) {
    std::vector<uint8_t> f(4096, 0);
    memcpy(f.data(), "\x7FPKG", 4);
    put_be64(&f[0x20], offset);
    put_be64(&f[0x28], size);
    memcpy(&f[0x30], "UP0001-BLUS30000_00-TESTTESTTESTTEST", 36);
    store::ps3pkg::Reader read = [&](uint64_t at, size_t n, uint8_t* out) {
        if (at > f.size() || n > f.size() - at) return false;
        memcpy(out, &f[at], n);
        return true;
    };
    store::ps3pkg::Info info;
    std::string problem;
    return !store::ps3pkg::read_info(read, f.size(), info, problem) && problem.find("damaged") != std::string::npos;
}
}

TEST(pkg_header_sizes_are_checked_without_overflow) {
    CHECK(header_is_damaged(0x100, 0xFFFFFFFFFFFFFF80ull));
    CHECK(header_is_damaged(0x2000, 0x10));
    CHECK(!header_is_damaged(0x100, 4096 - 0x100));
}

TEST(package_names_are_safe_on_every_drive) {
    using namespace store;
    const std::string usb = test::temp_dir() + "/usb0/";
    setenv("PKGM_USB_ROOT", usb.c_str(), 1);
    setenv("PKGM_USB_FAT32", "1", 1);
    Item it;
    it.title_id = "NPUB31842";
    it.name = "Ratchet & Clank: Quest for Booty? <Deluxe> \"PS3\"";
    const std::string on_usb = package_file_name(it, usb);
    CHECK(package_file_name(it, console_download_path()) == package_file_name(it));
    CHECK(on_usb.find_first_of(":?<>\"") == std::string::npos);
    Item hostile = it;
    hostile.title_id = "x/../../game/ABCD12345";
    CHECK(package_file_name(hostile).find('/') == std::string::npos);
    CHECK(content::backend().on_fat32_drive(usb + "x.pkg") && !content::backend().on_fat32_drive(console_download_path() + "x.pkg"));
    CHECK(5000000000ull > kFat32MaxFile && 4294967295ull <= kFat32MaxFile);
    unsetenv("PKGM_USB_FAT32");
    unsetenv("PKGM_USB_ROOT");
}

TEST(downloads_list_only_own_package_names) {
    using store::own_package_file_name;
    store::Item it;
    it.title_id = "NPUZ00300";
    it.name = "Knight Fortix 2 (US)";
    const std::string ours = store::package_file_name(it);
    CHECK(own_package_file_name(ours));
    CHECK(own_package_file_name(ours + ".part"));
    CHECK(own_package_file_name("[NPUB30001] Name.pkg"));
    CHECK(!own_package_file_name("PKGManager.pkg"));
    CHECK(!own_package_file_name("UP0001-PKG228000_00-PKGMANAGERPS3001.pkg"));
    CHECK(!own_package_file_name("IV0002-NPIA00010_00-PS3HEN.pkg"));
    CHECK(!own_package_file_name("[] Name.pkg"));
    CHECK(!own_package_file_name("[NPUB30001].pkg"));
    CHECK(!own_package_file_name("[NPUB30001]Name.pkg"));
    CHECK(!own_package_file_name("[NPUB/30001] Name.pkg"));
    CHECK(!own_package_file_name("[NPUB30001] Name.zip"));
    CHECK(!own_package_file_name("[NPUB30001] Name.pkg.tmp"));
}
