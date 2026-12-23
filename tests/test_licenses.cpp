#include "core/fs.h"
#include "content/ps3/ps3_license.h"
#include "test.h"

TEST(licenses_for_every_account_and_never_overwritten) {
    NEED_KEYS();
    using namespace store;
    using namespace store::license;
    const std::string root = test::temp_dir() + "/licenses", home = root + "/home", raps = root + "/exdata";
    std::string act(0x1038, '\0');
    for (int i = 8; i < 16; ++i) act[i] = (char)(0x10 + i);
    for (const char* user : {"00000001", "00000002"}) {
        lib::make_dirs(home + "/" + user + "/exdata");
        lib::write_file_atomic(home + "/" + user + "/exdata/act.dat", act);
    }
    lib::make_dirs(home + "/00000003/exdata");
    Item item;
    item.title_id = "NPUB31842";
    item.content_id = "UP4040-NPUB31842_00-99VIDAS000000000";
    item.rap = "0123456789ABCDEF0123456789ABCDEF";
    auto idps = [](Key& k) {
        for (int i = 0; i < 16; ++i) k[i] = (uint8_t)(i + 1);
        return true;
    };
    const std::string rif1 = home + "/00000001/exdata/" + item.content_id + ".rif";
    const std::string rif2 = home + "/00000002/exdata/" + item.content_id + ".rif";

    Result r = prepare_at(item, raps, home, idps);
    CHECK(r.ok && lib::file_size(rif1) == 0x98 && lib::file_size(rif2) == 0x98);
    CHECK(!lib::file_exists(home + "/00000003/exdata/" + item.content_id + ".rif"));

    lib::write_file_atomic(rif2, std::string(50, 'x'));
    r = prepare_at(item, raps, home, idps);
    CHECK(r.ok && lib::file_size(rif2) == 0x98);

    lib::write_file_atomic(rif2, std::string(0x98, 'y'));
    prepare_at(item, raps, home, idps);
    std::string back;
    lib::read_file(rif2, back);
    CHECK(back == std::string(0x98, 'y'));

    lib::write_file_atomic(raps + "/" + item.content_id + ".rap", std::string(8, 'z'));
    prepare_at(item, raps, home, idps);
    CHECK(lib::file_size(raps + "/" + item.content_id + ".rap") == 16);
}

TEST(text_in_place_of_a_licence_does_not_stop_the_download) {
    using namespace store;
    using namespace store::license;
    const std::string root = test::temp_dir() + "/licence-text", raps = root + "/exdata";
    Item item;
    item.title_id = "SLUS00001";
    item.content_id = "UP0000-SLUS00001_00-PS2CLASSICS00000";
    auto idps = [](Key&) { return false; };
    for (const char* text : {"THIS=TEXT!IS_NOT_A_LICENCE_KEY!!", "UNLOCK/LICENSE BY DLC", "00de0f00", "MISSING"}) {
        item.rap = text;
        CHECK(rap_absent(text) && rap_missing(text) && !rap_not_required(text));
        const Result r = prepare_at(item, raps, root + "/home", idps);
        CHECK(r.ok && !r.message.empty());
    }
    for (const char* text : {"NOT REQUIRED", "not needed", "NO RAP REQUIRED"}) {
        item.rap = text;
        CHECK(rap_absent(text) && !rap_missing(text) && rap_not_required(text));
        const Result r = prepare_at(item, raps, root + "/home", idps);
        CHECK(r.ok && r.message.empty());
    }
    CHECK(rap_absent("") && !rap_missing(""));
    CHECK(!rap_absent("0123456789ABCDEF0123456789ABCDEF") && !rap_missing("0123456789ABCDEF0123456789ABCDEF"));
    CHECK(!lib::file_exists(raps + "/" + item.content_id + ".rap"));
}
