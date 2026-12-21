#include <string.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_pkg_install.h"
#include "core/fs.h"
#include "core/sha256.h"
#include "package_builder.h"
#include "test.h"

namespace {

namespace pkg = store::ps3pkg;
using test_pkg::File;
using test_pkg::make_package;

pkg::Reader reader(const std::vector<uint8_t>& f, uint64_t fail_after = UINT64_MAX) {
    auto served = std::make_shared<uint64_t>(0);
    return [&f, served, fail_after](uint64_t at, size_t n, uint8_t* out) {
        if (at > f.size() || n > f.size() - at) return false;
        if (*served + n > fail_after) return false;
        *served += n;
        memcpy(out, &f[at], n);
        return true;
    };
}

std::string fresh_dir(const std::string& name) {
    const std::string dir = lib::join_path(test::temp_dir(), name);
    lib::remove_tree(dir);
    lib::make_dirs(dir);
    return dir;
}

std::string text(const std::string& path) {
    std::string out;
    lib::read_file(path, out);
    return out;
}

std::string big(size_t size, int seed) {
    std::string s(size, '\0');
    for (size_t i = 0; i < size; ++i) s[i] = (char)((i * 31 + seed) & 0xFF);
    return s;
}

bool read_package(const std::vector<uint8_t>& f, pkg::Info& info) {
    std::string problem;
    return pkg::read_info(reader(f), f.size(), info, problem);
}

}

TEST(direct_install_unpacks_a_game_into_its_folder) {
    const std::string root = fresh_dir("direct-new"), staging = root + "/staging", games = root + "/game";
    const std::string eboot = big(3 * 1024 * 1024 + 77, 5);  // more than one 1 MB piece
    const auto f = make_package({{"USRDIR", "", 4}, {"PARAM.SFO", std::string("\0PSF sfo", 8)}, {"ICON0.PNG", "png"},
                                 {"USRDIR/EBOOT.BIN", eboot}, {"USRDIR/empty.dat", ""}, {"USRDIR/data/a/b.txt", "deep"}});
    pkg::Info info;
    CHECK(read_package(f, info));
    pkg::direct::Plan plan;
    std::string problem;
    CHECK(pkg::direct::plan(info, plan, problem));
    CHECK(plan.folder == "NPEB99904" && plan.files == 5 && plan.bytes == eboot.size() + 8 + 3 + 4);
    uint64_t last = 0;
    pkg::direct::Progress progress;
    progress.step = [&](uint64_t done, uint64_t total) { last = done; CHECK(total == plan.bytes); };
    CHECK(pkg::direct::install(reader(f), info, staging, games, progress, problem));
    CHECK(last == plan.bytes);
    const std::string game = games + "/NPEB99904";
    CHECK(text(game + "/USRDIR/EBOOT.BIN") == eboot);
    CHECK(text(game + "/PARAM.SFO") == std::string("\0PSF sfo", 8));
    CHECK(text(game + "/USRDIR/data/a/b.txt") == "deep");
    CHECK(lib::file_exists(game + "/USRDIR/empty.dat") && lib::file_size(game + "/USRDIR/empty.dat") == 0);
    std::vector<lib::DirEntry> left;
    CHECK(!lib::list_dir(staging, left, false) || left.empty());
}

TEST(direct_install_updates_keep_files_the_package_may_not_replace) {
    const std::string root = fresh_dir("direct-update"), staging = root + "/staging", games = root + "/game";
    const std::string game = games + "/NPEB99904";
    lib::make_dirs(game + "/USRDIR");
    lib::write_file_atomic(game + "/PARAM.SFO", "game sfo");
    lib::write_file_atomic(game + "/USRDIR/EBOOT.BIN", "old eboot");
    lib::write_file_atomic(game + "/USRDIR/save.dat", "untouched");
    const auto f = make_package({{"PARAM.SFO", "patch sfo"}, {"USRDIR/EBOOT.BIN", "new eboot", 0x80000003u},
                                 {"USRDIR/dlc.edat", "dlc"}}, 4);
    pkg::Info info;
    CHECK(read_package(f, info));
    std::string problem;
    CHECK(pkg::direct::install(reader(f), info, staging, games, {}, problem));
    CHECK(text(game + "/PARAM.SFO") == "game sfo");          // no overwrite flag: kept
    CHECK(text(game + "/USRDIR/EBOOT.BIN") == "new eboot");  // overwrite flag: replaced
    CHECK(text(game + "/USRDIR/save.dat") == "untouched");
    CHECK(text(game + "/USRDIR/dlc.edat") == "dlc");
}

TEST(direct_install_failures_leave_the_game_folder_alone) {
    const std::string root = fresh_dir("direct-fail"), staging = root + "/staging", games = root + "/game";
    const auto f = make_package({{"PARAM.SFO", "sfo"}, {"USRDIR/EBOOT.BIN", big(2 * 1024 * 1024, 9)}});
    pkg::Info info;
    CHECK(read_package(f, info));
    std::string problem;
    // the drive stops answering after the first megabyte
    CHECK(!pkg::direct::install(reader(f, 1024 * 1024 + 100), info, staging, games, {}, problem));
    CHECK(problem.find("could not be read") != std::string::npos);
    CHECK(!lib::dir_exists(games + "/NPEB99904"));
    CHECK(!lib::dir_exists(staging + "/" + info.content_id));
    // stopped by the owner
    std::atomic<bool> stop{false};
    pkg::direct::Progress progress;
    progress.cancel = &stop;
    progress.step = [&](uint64_t done, uint64_t) { if (done >= 1024 * 1024) stop = true; };
    CHECK(!pkg::direct::install(reader(f), info, staging, games, progress, problem));
    CHECK(problem == "stopped");
    CHECK(!lib::dir_exists(games + "/NPEB99904"));
}

TEST(direct_install_refuses_what_it_cannot_lay_out) {
    pkg::Info info;
    pkg::direct::Plan plan;
    std::string problem;
    CHECK(read_package(make_package({{"theme.p3t", "x"}}, 9), info));
    CHECK(!pkg::direct::plan(info, plan, problem) && problem.find("through the XMB") != std::string::npos);
    CHECK(read_package(make_package({{"../../outside", "x"}, {"PARAM.SFO", "s"}}), info));
    CHECK(!pkg::direct::plan(info, plan, problem));
    // no install folder in the metadata: the title ID names the folder
    CHECK(read_package(make_package({{"PARAM.SFO", "s"}}, 5, ""), info));
    CHECK(pkg::direct::plan(info, plan, problem) && plan.folder == "NPEB99904");
    CHECK(read_package(make_package({{"PARAM.SFO", "s"}}, 5, "../x"), info));
    CHECK(pkg::direct::plan(info, plan, problem) && plan.folder == "NPEB99904");
    CHECK(read_package(make_package({{"PARAM.SFO", "s"}}, 5, "", "UP0001-../../x_00-DIRECTINSTALL001"), info));
    CHECK(!pkg::direct::plan(info, plan, problem) && problem.find("content ID") != std::string::npos);
}

TEST(direct_install_keeps_a_content_id_out_of_paths) {
    const std::string root = fresh_dir("direct-id"), staging = root + "/staging", games = root + "/game";
    CHECK(lib::make_dirs(games + "/VICTIM001") && lib::write_file_atomic(games + "/VICTIM001/EBOOT.BIN", "kept"));
    CHECK(lib::make_dirs(staging));
    const auto f = make_package({{"PARAM.SFO", "s"}}, 5, "NPEB99904", "../game/VICTIM001");
    pkg::Info info;
    CHECK(read_package(f, info));
    std::string problem;
    CHECK(!pkg::direct::install(reader(f), info, staging, games, {}, problem));
    CHECK(problem.find("content ID") != std::string::npos);
    CHECK(text(games + "/VICTIM001/EBOOT.BIN") == "kept");
    CHECK(!lib::dir_exists(games + "/NPEB99904"));
}

TEST(direct_install_recovery_finishes_moves_and_drops_unpacking) {
    const std::string root = fresh_dir("direct-recover"), staging = root + "/staging", games = root + "/game";
    // a move cut short: the journal says moving, the staged folder is complete
    lib::make_dirs(staging + "/UP0001-NPEB99905_00-A/files/USRDIR");
    lib::write_file_atomic(staging + "/UP0001-NPEB99905_00-A/files/USRDIR/EBOOT.BIN", "eboot");
    lib::write_file_atomic(staging + "/UP0001-NPEB99905_00-A/pkgm-install.json",
                           "{\"content_id\":\"UP0001-NPEB99905_00-A\",\"folder\":\"NPEB99905\",\"state\":\"moving\","
                           "\"fresh\":true,\"files\":[{\"name\":\"USRDIR/EBOOT.BIN\",\"overwrite\":false}]}");
    // an unpacking cut short
    lib::make_dirs(staging + "/UP0001-NPEB99906_00-B/files");
    lib::write_file_atomic(staging + "/UP0001-NPEB99906_00-B/pkgm-install.json",
                           "{\"content_id\":\"UP0001-NPEB99906_00-B\",\"folder\":\"NPEB99906\",\"state\":\"unpacking\","
                           "\"fresh\":true,\"files\":[]}");
    CHECK(pkg::direct::recover(staging, games) == 2);
    CHECK(text(games + "/NPEB99905/USRDIR/EBOOT.BIN") == "eboot");
    CHECK(!lib::dir_exists(games + "/NPEB99906"));
    std::vector<lib::DirEntry> left;
    CHECK(lib::list_dir(staging, left, false) && left.empty());
}

TEST(registration_package_matches_the_toolchain_pkg_tool) {
    // Reference: PSL1GHT's pkg tool on a folder with these two files (the console's installer accepts its output).
    const std::string pkg_bytes = pkg::direct::write_package(
        "UP0001-PKGT00009_00-REGISTRATIONTEST", 5, {{"ICON0.PNG", "icon-bytes"}, {"PARAM.SFO", "sfo-bytes-17"}});
    lib::Sha256 h;
    h.update(pkg_bytes.data(), pkg_bytes.size());
    CHECK(pkg_bytes.size() == 544);
    CHECK(h.hex() == "2b13faea2e8389d3dac641fa51cb869c7611411e8f78de690b24a85572b05a6b");
}

TEST(registration_package_carries_the_installed_sfo_and_icon) {
    const std::string root = fresh_dir("direct-register"), staging = root + "/staging", games = root + "/game";
    const auto f = make_package({{"PARAM.SFO", "the sfo"}, {"ICON0.PNG", "the icon"}, {"USRDIR/EBOOT.BIN", big(70000, 3)}});
    pkg::Info info;
    CHECK(read_package(f, info));
    CHECK(pkg::direct::needs_registration(info));
    std::string problem, reg;
    CHECK(pkg::direct::install(reader(f), info, staging, games, {}, problem));
    CHECK(pkg::direct::registration_package(info, games + "/NPEB99904", reg, problem));
    // it reads back as a package with only those two files, for the same title
    const std::vector<uint8_t> bytes(reg.begin(), reg.end());
    pkg::Info back;
    CHECK(read_package(bytes, back));
    CHECK(back.content_id == info.content_id && back.debug && back.entries.size() == 2);
    for (const auto& e : back.entries) {
        std::string body(bytes.begin() + back.data_offset + e.offset, bytes.begin() + back.data_offset + e.offset + e.size);
        pkg::crypt(back, false, e.offset, (uint8_t*)&body[0], body.size());
        CHECK((e.name == "PARAM.SFO" && body == "the sfo") || (e.name == "ICON0.PNG" && body == "the icon"));
    }
    // an update or DLC without its own PARAM.SFO goes into a folder the XMB knows already
    CHECK(read_package(make_package({{"USRDIR/dlc.edat", "x"}}, 4), info));
    CHECK(!pkg::direct::needs_registration(info));
}
