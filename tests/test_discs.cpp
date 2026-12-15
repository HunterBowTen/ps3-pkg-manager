#include <string.h>

#include <string>
#include <vector>

#include "content/ps3/discs_ps3.h"
#include "core/fs.h"
#include "core/text.h"
#include "test.h"

namespace {

std::string sfo_with_title(const std::string& id) {
    std::string sfo(0x14, '\0');
    const auto put32 = [&sfo](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) sfo[at + i] = (char)(v >> (8 * i));
    };
    const auto put16 = [&sfo](size_t at, uint16_t v) {
        sfo[at] = (char)(v & 0xFF);
        sfo[at + 1] = (char)(v >> 8);
    };
    memcpy(&sfo[0], "\0PSF", 4);
    put32(4, 0x0101);
    const uint32_t keys = 0x14 + 16, data = keys + 16;
    put32(8, keys);
    put32(12, data);
    put32(16, 1);
    sfo.resize(data + 16, '\0');
    put16(0x14, 0);
    put16(0x16, 0x0204);
    put32(0x18, (uint32_t)id.size() + 1);
    put32(0x1C, 16);
    put32(0x20, 0);
    memcpy(&sfo[keys], "TITLE_ID", 8);
    memcpy(&sfo[data], id.data(), id.size());
    return sfo;
}

struct FakeCobra : store::ps3::discs::Cobra {
    bool on = true, is_hen = false;
    store::ps3::discs::DiscTypes types;
    std::vector<std::string> calls, mounted;
    std::string bdvd, disc_title = "BLUS30443";
    int mount_result = 0;
    bool appear = true;

    bool present() override { return on; }
    bool hen() override { return is_hen; }
    store::ps3::discs::DiscTypes disc_types() override { return types; }
    int fake_event(uint64_t event, uint64_t param) override {
        calls.push_back("event " + std::to_string(event) + " " + std::to_string(param >> 32));
        if (event == 8) {
            types.effective = 0;
            lib::remove_tree(bdvd);
        }
        if (event == 3 && types.iso && appear) {
            types.effective = types.iso;
            lib::make_dirs(bdvd + "/PS3_GAME");
            lib::write_file_atomic(bdvd + "/PS3_GAME/PARAM.SFO", sfo_with_title(disc_title));
        }
        return 0;
    }
    int mount_ps3(const std::vector<std::string>& parts) override {
        calls.push_back("mount " + std::to_string(parts.size()));
        mounted = parts;
        if (mount_result == 0) types.iso = 0xFF71;
        return mount_result;
    }
    int umount() override {
        calls.push_back("umount");
        types.iso = 0;
        return 0;
    }
    int unmap(const std::string& path) override { return 0; }
    std::string emulated_file() override { return types.iso && !mounted.empty() ? mounted[0] : ""; }
    void sleep_ms(int) override {}
};

struct FakeWebMan : store::ps3::discs::WebMan {
    bool running = true;
    std::vector<std::string> commands, maps;
    bool get(const std::string& command, int) override {
        commands.push_back(command);
        return running;
    }
    std::vector<std::string> map_files() override { return maps; }
};

store::Item game() {
    store::Item item;
    item.title_id = "BLUS30443";
    item.name = "My Game";
    item.format = store::Format::Iso;
    return item;
}

}

TEST(discs_play_mounts_and_checks_the_disc) {
    const std::string root = test::temp_dir() + "/discs-play";
    lib::make_dirs(root + "/PS3ISO");
    const std::string image = root + "/PS3ISO/My Game [BLUS30443].iso";
    lib::write_file_atomic(image + ".0", "a");
    lib::write_file_atomic(image + ".1", "b");
    store::ps3::discs::Places places;
    places.bdvd = root + "/bdvd";
    FakeCobra cobra;
    cobra.bdvd = places.bdvd;
    cobra.types = {0x1, 0x1, 0};
    FakeWebMan webman;
    store::InstallResult r = store::ps3::discs::play(cobra, webman, image, game(), false, places);
    CHECK(r.ok);
    CHECK(lib::icontains(r.message, "is mounted") && lib::icontains(r.message, "Game > "));
    CHECK(cobra.mounted.size() == 2 && lib::ends_with(cobra.mounted[1], ".iso.1"));
    CHECK(cobra.calls.size() >= 4);
    CHECK(cobra.calls[0] == "event 4 0" && cobra.calls[1] == "event 8 0");
    CHECK(cobra.calls[2] == "mount 2");
    CHECK(cobra.calls.back() == "event 3 1");
    CHECK(store::ps3::discs::state(cobra).mounted == image + ".0");

    cobra.calls.clear();
    r = store::ps3::discs::play(cobra, webman, image, game(), false, places);
    CHECK(r.ok);
    CHECK(cobra.calls[0] == "event 4 0" && cobra.calls[2] == "umount" && cobra.calls[3] == "mount 2");

    cobra.disc_title = "BLES00001";
    r = store::ps3::discs::play(cobra, webman, image, game(), false, places);
    CHECK(!r.ok && lib::icontains(r.message, "BLES00001"));
    CHECK(cobra.types.iso == 0);

    cobra.disc_title = "BLUS30443";
    cobra.appear = false;
    r = store::ps3::discs::play(cobra, webman, image, game(), false, places);
    CHECK(!r.ok && lib::icontains(r.message, "did not appear"));

    cobra.appear = true;
    cobra.mount_result = -1;
    r = store::ps3::discs::play(cobra, webman, image, game(), false, places);
    CHECK(!r.ok && lib::icontains(r.message, "could not mount"));
}

TEST(discs_play_refusals) {
    const std::string root = test::temp_dir() + "/discs-refuse";
    lib::make_dirs(root);
    const std::string image = root + "/G [BLUS30443].iso";
    store::ps3::discs::Places places;
    places.bdvd = root + "/bdvd";
    FakeCobra cobra;
    cobra.bdvd = places.bdvd;
    FakeWebMan webman;
    cobra.on = false;
    CHECK(lib::icontains(store::ps3::discs::play(cobra, webman, image, game(), false, places).message, "needs Cobra"));
    cobra.on = true;
    CHECK(lib::icontains(store::ps3::discs::play(cobra, webman, image, game(), false, places).message, "missing"));
    lib::write_file_atomic(image, "x");
    lib::write_file_atomic(root + "/G [BLUS30443].dkey", "00112233445566778899AABBCCDDEEFF");
    cobra.is_hen = true;
    CHECK(lib::icontains(store::ps3::discs::play(cobra, webman, image, game(), false, places).message, "Evilnat"));
    CHECK(cobra.calls.empty());
}

TEST(discs_play_through_webman_on_ntfs) {
    const std::string root = test::temp_dir() + "/discs-webman";
    lib::make_dirs(root);
    store::ps3::discs::Places places;
    places.bdvd = root + "/bdvd";
    places.map_folder = "/dev_hdd0/tmp/wmtmp";
    FakeCobra cobra;
    cobra.bdvd = places.bdvd;
    FakeWebMan webman;
    const std::string image = "/ntfs0a:/PS3ISO/My Game [BLUS30443].iso";
    webman.running = false;
    CHECK(lib::icontains(store::ps3::discs::play(cobra, webman, image, game(), true, places).message, "webMAN MOD"));
    webman.running = true;
    webman.maps = {"Other.ntfs[PS3ISO]"};
    CHECK(lib::icontains(store::ps3::discs::play(cobra, webman, image, game(), true, places).message, "did not find"));
    webman.maps.push_back("My Game [BLUS30443].ntfs[PS3ISO]");
    webman.commands.clear();
    cobra.types.iso = 1;
    cobra.fake_event(3, 0);
    const auto r = store::ps3::discs::play(cobra, webman, image, game(), true, places);
    CHECK(r.ok);
    CHECK(webman.commands.size() == 3);
    CHECK(webman.commands[1] == "/refresh.ps3?prepntfs(0)");
    CHECK(webman.commands[2] == "/mount_ps3/dev_hdd0/tmp/wmtmp/My%20Game%20%5BBLUS30443%5D.ntfs%5BPS3ISO%5D");
}

TEST(discs_unmount_reinserts_a_real_disc) {
    FakeCobra cobra;
    cobra.bdvd = test::temp_dir() + "/discs-unmount";
    store::ps3::discs::Places places;
    places.bdvd = cobra.bdvd;
    cobra.types = {0x10, 0xFF71, 0xFF71};
    const auto r = store::ps3::discs::unmount(cobra, places);
    CHECK(r.ok);
    CHECK(cobra.calls.size() == 5 && cobra.calls[2] == "umount" && cobra.calls[4] == "event 3 16");
}
