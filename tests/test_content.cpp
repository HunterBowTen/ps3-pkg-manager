#include <string.h>

#include <memory>
#include <string>
#include <vector>

#include "content/api/backend.h"
#include "content/desktop/backend_desktop.h"
#include "content/host/backend_host.h"
#include "content/ps3/rules_ps3.h"
#include "core/fs.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "store/installer.h"
#include "store/sfo.h"
#include "test.h"

namespace {

using store::Category;
using store::Item;

Item titled(const std::string& name, const std::string& title_id, Category category = Category::Games) {
    Item item;
    item.name = name;
    item.title_id = title_id;
    item.category = category;
    return item;
}

std::string ps3_header(const std::string& content_id) {
    std::string b(0x80, '\0');
    memcpy(&b[0], "\x7F" "PKG", 4);
    memcpy(&b[0x30], content_id.data(), content_id.size());
    return b;
}

class TempStorage final : public pal::Storage {
public:
    explicit TempStorage(pal::Storage& real) : real_(real) {}
    std::string data_root() override { return lib::join_path(test::temp_dir(), "content-data"); }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
};
struct Restore {
    ~Restore() { pal::install(platform::services()); }
};

}

TEST(content_backend_is_installed_for_the_tests) {
    CHECK(content::installed());
    CHECK(&content::backend() == &content::platform_backend());
}

TEST(content_host_backend_plays_the_ps3) {
    const content::Backend& backend = content::backend();
    const content::Capabilities& caps = backend.caps();
    CHECK(caps.installs);
    CHECK(!caps.pending_tasks && !caps.background_download && !caps.licenses && !caps.copy_from_ext_drives);
    CHECK(!caps.github_releases && !caps.self_update);
    const content::Strings& words = backend.strings();
    CHECK(std::string(words.console_name) == "PS3" && std::string(words.games_tab) == "PS3");
    CHECK(std::string(words.install_label) == "Send to XMB");
    CHECK(std::string(backend.self_title_id()) == "PKG228000");
    CHECK(std::string(backend.package_magic()) == "\x7F" "PKG");
    CHECK(backend.rescan_interval_ms() == 4000);
    CHECK(backend.tab_order() == content::ps3::tab_order());
    const std::string data = pal::storage().data_root();
    CHECK(store::console_download_path() == lib::join_path(data, "Downloads/"));
    CHECK(content::backend().system_root() == lib::join_path(data, "system"));
    CHECK(content::backend().box(titled("Okage (PS2 Classic)", "NPUD20001")) == content::Box::PS2);
    CHECK(content::backend().box(titled("Flower", "NPUA80083")) == content::Box::PS3);
}

TEST(content_package_headers_are_the_ps3s) {
    store::PackageHeader header;
    CHECK(content::backend().parse_package_header(ps3_header("UP0001-NPUB31842_00-RATCHETQUEST0000"), header));
    CHECK(header.content_id == "UP0001-NPUB31842_00-RATCHETQUEST0000" && header.package_type == "PS3");
    std::string cnt(0x80, '\0');
    memcpy(&cnt[0], "\x7F" "CNT", 4);
    CHECK(!content::backend().parse_package_header(cnt, header));
    CHECK(!content::ps3::parse_package_header(std::string("\x7F" "PKG", 4), header));
}

TEST(imported_classics_are_games_even_with_non_network_title_ids) {
    using content::ps3::classify_game;
    Item disc = titled("Example (Vault)", "SLUS20152");
    disc.content_id = "UP0000-SLUS20152_00-PS2CLASSICS00000";
    CHECK(classify_game(disc) == Category::PS2);
    CHECK(content::ps3::box(disc) == content::Box::PS2);
    Item custom = titled("Example", "CUSTOM123");
    custom.content_id = "UP0000-CUSTOM123_00-PS2CLASSICS00000";
    CHECK(classify_game(custom) == Category::PS2);
    Item original = titled("Example", "SCUS94423");
    original.content_id = "UP9000-SCUS94423_00-0000000000000001";
    CHECK(classify_game(original) == Category::PS1);
    CHECK(content::ps3::box(original) == content::Box::PS1);
    Item app = titled("Utility", "CUSTOM123");
    app.content_id = "UP9000-CUSTOM123_00-0000000000000001";
    CHECK(classify_game(app) == Category::Apps);
    app.name = "Example (PSVault)";
    CHECK(classify_game(app) == Category::PS1);
    Item game = titled("Example", "NPUB30001");
    game.content_id = "UP9000-NPUB30001_00-0000000000000001";
    CHECK(classify_game(game) == Category::Games);
}

TEST(content_ps3_games_list_is_split_into_tabs) {
    using content::ps3::classify_game;
    CHECK(classify_game(titled("Crash Bandicoot (PSX)", "NPUJ00143")) == Category::PS1);
    CHECK(classify_game(titled("Okage: Shadow King (PS2 Classic)", "NPUD20001")) == Category::PS2);
    CHECK(classify_game(titled("Echoshift (Minis)", "NPUZ00001")) == Category::PSP);
    CHECK(classify_game(titled("Final Fantasy VII", "NPUJ00001")) == Category::PS1);
    CHECK(classify_game(titled("Dark Cloud", "NPED00001")) == Category::PS2);
    CHECK(classify_game(titled("Lumines", "ULUS10046")) == Category::PSP);
    CHECK(classify_game(titled("Infamous demo", "NPUA80001")) == Category::Demos);
    CHECK(classify_game(titled("Gundemonium Recollection", "NPUB30001")) == Category::Games);
    CHECK(classify_game(titled("Killzone\xC2\xAE" "2 \xEC\xB2\xB4\xED\x97\x98\xED\x8C\x90 (ASIA)", "NPHA80060")) == Category::Demos);
    CHECK(classify_game(titled("Castle Crashers (Trial to Full)", "NPUB30002")) == Category::Games);
    CHECK(classify_game(titled("YouTube", "NPUP10028")) == Category::Apps);
    CHECK(classify_game(titled("Journey", "NPUA80069")) == Category::Games);
    CHECK(classify_game(titled("Spyro The Dragon", "NPEE00076")) == Category::PS1);
    CHECK(classify_game(titled("Driver", "NPEF00021")) == Category::PS1);
    CHECK(classify_game(titled("Dungeon Explorer (TurboGrafx-16)", "NPUF30011")) == Category::Games);
    CHECK(classify_game(titled("Killzone: Liberation", "NPEG00007")) == Category::PSP);
    CHECK(classify_game(titled("Rock Band Unplugged", "NPEH00012")) == Category::PSP);
    const auto& tabs = content::ps3::tab_order();
    CHECK(tabs.size() == (size_t)Category::Count - 1 && tabs[0] == Category::Homebrew && tabs[1] == Category::Games && tabs[2] == Category::PS2 && tabs[3] == Category::PS1);
    CHECK(content::ps3::box(titled("Crash Bandicoot (PSX)", "NPUJ00143")) == content::Box::PS1);
    CHECK(content::ps3::box(titled("Okage (PS2 Classic)", "NPUD20001")) == content::Box::PS2);
    CHECK(content::ps3::box(titled("Journey", "NPUA80069")) == content::Box::PS3);
    CHECK(std::string(content::ps3::license_label("")) == "Not supplied by list");
    CHECK(std::string(content::ps3::license_label("NOT REQUIRED")) == "Not required by list");
    CHECK(std::string(content::ps3::license_label("0123456789abcdef0123456789abcdef")) == "Supplied by list");
    CHECK(std::string(content::ps3::license_label("xyz")) == "Invalid in list");
}

TEST(content_host_backend_installs_lists_and_deletes) {
    Restore restore;
    TempStorage storage(pal::storage());
    pal::Services services = pal::services();
    services.storage = &storage;
    pal::install(services);
    content::Backend& backend = content::backend();

    Item item = titled("Test Game", "NPUB30001", Category::Games);
    const std::string downloads = store::console_download_path();
    lib::make_dirs(downloads);
    const std::string pkg = lib::join_path(downloads, store::package_file_name(item));
    CHECK(lib::write_file_atomic(pkg, ps3_header("UP0000-NPUB30001_00-TESTGAME00000000") + std::string(256, 'x')));
    CHECK(store::is_package_file(pkg));
    CHECK(!store::is_installed(item));

    const store::InstallResult result = backend.install_local(pkg, item);
    CHECK(result.ok && result.task_id > 0);
    CHECK(lib::dir_exists(lib::join_path(content::backend().system_root(), "game/NPUB30001")));
    CHECK(store::is_installed(item));
    CHECK(backend.query_task(result.task_id).state == store::InstallTaskState::Complete);
    content::host::set_install_task_result(result.task_id, store::InstallTaskState::Failed, false);
    std::string problem;
    CHECK(backend.query_task(result.task_id).state == store::InstallTaskState::Failed);
    CHECK(!backend.release_task(result.task_id, true, problem) && !problem.empty());
    content::host::set_install_task_result(result.task_id, store::InstallTaskState::Complete, true);
    CHECK(backend.release_task(result.task_id, false, problem));

    const std::string junk = lib::join_path(downloads, "junk.pkg");
    CHECK(lib::write_file_atomic(junk, std::string(0x80, 'j')));
    const store::InstallResult refused = backend.install_local(junk, item);
    CHECK(!refused.ok && refused.message == "This file is not a PS3 package.");

    CHECK(backend.pending_installs().empty());
    CHECK(std::string(backend.start_place(item)) == "Game");
    CHECK(backend.start_place(titled("Patch", "NPUB30001", Category::Updates)) == nullptr);

    CHECK(!store::app_delete_problem(titled("PKG Manager", "PKG228000", Category::Games)).empty());
    CHECK(!store::app_delete_problem(titled("Pack", "NPUB30001", Category::DLC)).empty());
    CHECK(store::app_delete_problem(item).empty());
    const store::InstallResult removed = content::backend().remove(item);
    CHECK(removed.ok);
    store::refresh_installed(true);
    CHECK(!store::is_installed(item));
    CHECK(store::app_delete_problem(item) == "This title is not installed.");
}

namespace {
struct DesktopFixture {
    std::string folder = lib::join_path(test::temp_dir(), "desktop-downloads");
    std::vector<std::string> shown;
    std::unique_ptr<content::Backend> backend;
    DesktopFixture() {
        content::desktop::Desktop d;
        d.downloads = folder;
        d.show_in_folder = [this](const std::string& path, std::string&) {
            shown.push_back(path);
            return true;
        };
        backend = content::desktop::make_backend(std::move(d));
    }
};
}

TEST(content_desktop_backend_only_downloads) {
    DesktopFixture f;
    const content::Capabilities& caps = f.backend->caps();
    CHECK(!caps.installs);
    CHECK(!caps.pending_tasks && !caps.background_download && !caps.licenses && !caps.copy_from_ext_drives);
    CHECK(!caps.usb_destination && !caps.self_update);
    CHECK(caps.title_id_covers);
    CHECK(caps.github_releases);
    const content::Strings& words = f.backend->strings();
    CHECK(std::string(words.console_name) == "PS3" && std::string(words.games_tab) == "PS3");
    CHECK(std::string(words.install_label) == "Show in folder");
    CHECK(std::string(f.backend->package_magic()) == "\x7F" "PKG");
    CHECK(std::string(f.backend->self_title_id()) == "PKG228000");
    CHECK(f.backend->download_root() == f.folder + "/");
    CHECK(f.backend->system_root().empty());
}

TEST(content_desktop_backend_has_the_ps3_tabs) {
    DesktopFixture f;
    CHECK(f.backend->tab_order() == content::ps3::tab_order());
    const auto& tabs = f.backend->tab_order();
    CHECK(tabs.size() == (size_t)Category::Count - 1 && tabs[0] == Category::Homebrew && tabs[1] == Category::Games && tabs[2] == Category::PS2 && tabs[3] == Category::PS1 &&
          tabs[4] == Category::PSP);
    CHECK(f.backend->classify_game(titled("Crash Bandicoot (PSX)", "NPUJ00143")) == Category::PS1);
    CHECK(f.backend->classify_game(titled("Infamous demo", "NPUA80001")) == Category::Demos);
    CHECK(f.backend->classify_game(titled("Flower", "NPUA80083")) == Category::Games);
    CHECK(f.backend->box(titled("Okage (PS2 Classic)", "NPUD20001")) == content::Box::PS2);
    CHECK(f.backend->box(titled("Flower", "NPUA80083")) == content::Box::PS3);
    store::PackageHeader header;
    CHECK(f.backend->parse_package_header(ps3_header("UP9000-NPUA80083_00-FLOWER0000000001"), header));
    CHECK(header.content_id == "UP9000-NPUA80083_00-FLOWER0000000001");
}

TEST(content_installed_titles_name_their_xmb_column_and_content_id) {
    const auto sfo = [](const std::string& category) {
        const auto le = [](uint32_t value, int bytes) {
            std::string out;
            for (int i = 0; i < bytes; ++i) out += (char)(value >> (8 * i));
            return out;
        };
        const std::string key("CATEGORY\0", 9), value = category + std::string(1, '\0');
        const uint32_t keys = 36, data = keys + 12;
        return std::string("\0PSF", 4) + le(0x101, 4) + le(keys, 4) + le(data, 4) + le(1, 4) + le(0, 2) + le(0x0204, 2) +
               le((uint32_t)value.size(), 4) + le(4, 4) + le(0, 4) + key + std::string(3, '\0') + value;
    };
    const Item tool = titled("Tool", "BLES80608");
    CHECK(std::string(content::ps3::start_place(tool, sfo("HG"))) == "Game");
    CHECK(std::string(content::ps3::start_place(tool, sfo("CB"))) == "Network");
    CHECK(std::string(content::ps3::start_place(tool, "")) == "Game");
    CHECK(content::ps3::start_place(titled("Pack", "BLES80608", Category::DLC), sfo("HG")) == nullptr);

    const std::string root = lib::join_path(pal::storage().data_root(), "content-id-root");
    lib::remove_tree(root);
    CHECK(lib::make_dirs(lib::join_path(root, "game/BLES80608/USRDIR")));
    CHECK(content::ps3::installed_content_id(root, tool).empty());
    CHECK(lib::write_file_atomic(lib::join_path(root, "game/BLES80608/USRDIR/EBOOT.BIN"),
                                 std::string(1072, '\0') + "UP0001-BLES80608_00-MULTIMANAGER0470" + std::string(64, '\0')));
    CHECK(content::ps3::installed_content_id(root, tool) == "UP0001-BLES80608_00-MULTIMANAGER0470");
    CHECK(content::ps3::installed_content_id(root, titled("Other", "NPUB30001")).empty());
    lib::remove_tree(root);
}

TEST(content_desktop_backend_installs_nothing_and_shows_the_folder) {
    DesktopFixture f;
    const Item item = titled("Flower", "NPUA80083");
    CHECK(f.backend->scan_installed().apps.empty());
    CHECK(f.backend->start_place(item) == nullptr);
    CHECK(!f.backend->delete_problem(item).empty());
    CHECK(!f.backend->install_local(lib::join_path(f.folder, "x.pkg"), item).ok);
    CHECK(f.backend->installed_sfo(item).empty());
    lib::make_dirs(f.folder);
    const std::string pkg = lib::join_path(f.folder, "Flower.pkg");
    CHECK(lib::write_file_atomic(pkg, ps3_header("UP9000-NPUA80083_00-FLOWER0000000001")));
    std::string problem;
    CHECK(f.backend->show_in_folder(pkg, problem));
    CHECK(f.backend->show_in_folder(lib::join_path(f.folder, "sub/Gone.pkg"), problem));
    CHECK(f.backend->show_in_folder(f.backend->download_root(), problem));
    CHECK(f.shown.size() == 3);
    CHECK(f.shown[0] == pkg);
    CHECK(f.shown[1] == lib::join_path(f.folder, "sub") && lib::dir_exists(f.shown[1]));
    CHECK(f.shown[2] == f.folder + "/");
    content::desktop::Desktop bare;
    bare.downloads = f.folder;
    auto none = content::desktop::make_backend(std::move(bare));
    CHECK(!none->show_in_folder(pkg, problem) && !problem.empty());
    lib::remove_file(pkg);
}

namespace {
class UsbStorage final : public pal::Storage {
public:
    UsbStorage(pal::Storage& real, std::vector<std::string> drives) : real_(real), drives_(std::move(drives)) {}
    std::string data_root() override { return lib::join_path(test::temp_dir(), "usb-packages-data"); }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return drives_; }

private:
    pal::Storage& real_;
    std::vector<std::string> drives_;
};
}

TEST(content_usb_packages_are_found_with_their_licences) {
    Restore restore;
    const std::string root = lib::join_path(test::temp_dir(), "usb-packages");
    const std::string a = lib::join_path(root, "usb0"), b = lib::join_path(root, "usb1");
    lib::make_dirs(lib::join_path(b, "packages"));
    lib::make_dirs(lib::join_path(b, "exdata"));
    lib::make_dirs(lib::join_path(a, "some folder.pkg"));
    UsbStorage storage(pal::storage(), {a, b});
    pal::Services services = pal::services();
    services.storage = &storage;
    pal::install(services);

    const std::string body(256, 'x');
    CHECK(lib::write_file_atomic(lib::join_path(a, "Zeta Game.pkg"), ps3_header("UP0000-NPUB30002_00-USBGAME000000000") + body));
    CHECK(lib::write_file_atomic(lib::join_path(b, "packages/alpha.PKG"), ps3_header("EP0000-NPEB30003_00-USBGAME000000001") + body));
    CHECK(lib::write_file_atomic(lib::join_path(b, "exdata/EP0000-NPEB30003_00-USBGAME000000001.rap"), std::string(16, 'r')));
    CHECK(lib::write_file_atomic(lib::join_path(a, "notes.pkg"), std::string(0x80, 'n')));
    CHECK(lib::write_file_atomic(lib::join_path(a, ".hidden.pkg"), ps3_header("UP0000-NPUB30004_00-USBGAME000000002") + body));

    const auto found = store::find_usb_packages(nullptr);
    CHECK(found.size() == 2);
    if (found.size() != 2) return;
    CHECK(found[0].item.name == "alpha" && found[0].item.title_id == "NPEB30003");
    CHECK(found[0].item.content_id == "EP0000-NPEB30003_00-USBGAME000000001" && found[0].licence_on_usb);
    CHECK(found[0].path == lib::join_path(lib::join_path(b, "packages"), "alpha.PKG"));
    CHECK(found[1].item.name == "Zeta Game" && found[1].item.title_id == "NPUB30002" && !found[1].licence_on_usb);
    CHECK(!found[0].from_list && !found[1].from_list);
    CHECK(found[1].item.size == 0x80 + body.size());
}
