#include <stdlib.h>

#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_license.h"
#include "core/fs.h"
#include "test.h"

namespace {
void restore_keys() {
    const char* keys = getenv("PKGM_KEYS_FILE");
    if (keys && *keys) store::ps3keys::load(keys);
    else store::ps3keys::clear();
}
}

TEST(keys_file_rejects_wrong_values_and_unknown_names) {
    using namespace store::ps3keys;
    const Status s = load_text(
        "# a comment\n"
        "\n"
        "pkg_key_ps3 = 00000000000000000000000000000000   # right length, wrong checksum\n"
        "pkg_key_psp = 1234\n"
        "rap_e1 = zz000000000000000000000000000000\n"
        "not_a_key = 00\n"
        "a line without an equals sign\n",
        "test");
    CHECK(s.found && s.loaded == 0 && s.rejected == 4 && s.unknown == 1);
    CHECK(!have(Id::PkgPs3) && get(Id::PkgPs3) == nullptr);
    CHECK(!packages() && !licences() && !npdrm_files());
    CHECK(size(Id::RifSignPrivate) == 20 && size(Id::PkgPs3) == 16);
    CHECK(std::string(name(Id::EdatDataKey1)) == "edat_data_key_1");
    restore_keys();
}

TEST(keys_file_missing_is_not_an_error) {
    using namespace store::ps3keys;
    const Status s = load(test::temp_dir() + "/no-such-keys.txt");
    CHECK(!s.found && s.loaded == 0 && s.rejected == 0);
    restore_keys();
}

TEST(licence_without_keys_saves_the_rap_only) {
    using namespace store;
    using namespace store::license;
    store::ps3keys::clear();
    const std::string root = test::temp_dir() + "/keys-licence", home = root + "/home", raps = root + "/exdata";
    std::string act(0x1038, '\0');
    act[8] = 1;
    lib::make_dirs(home + "/00000001/exdata");
    lib::write_file_atomic(home + "/00000001/exdata/act.dat", act);
    Item item;
    item.title_id = "NPUB31842";
    item.content_id = "UP4040-NPUB31842_00-99VIDAS000000000";
    item.rap = "00112233445566778899aabbccddeeff";
    const Result r = prepare_at(item, raps, home, [](Key& idps) {
        idps.fill(1);
        return true;
    });
    CHECK(r.ok && r.message.find("keys file") != std::string::npos);
    CHECK(lib::file_size(raps + "/" + item.content_id + ".rap") == 16);
    CHECK(!lib::file_exists(home + "/00000001/exdata/" + item.content_id + ".rif"));
    restore_keys();
}
