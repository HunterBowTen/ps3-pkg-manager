#include "core/json.h"
#include "core/text.h"
#include "test.h"

TEST(to_utf8_keeps_utf8_and_reads_windows_bytes) {
    CHECK(lib::to_utf8("Halo") == "Halo");
    CHECK(lib::to_utf8("Pok\xC3\xA9mon") == "Pok\xC3\xA9mon");
    CHECK(lib::to_utf8("Pok\xE9mon \x99") == "Pok\xC3\xA9mon \xE2\x84\xA2");
    CHECK(lib::to_utf8("Pok\xC3\xA9mon \x96 Caf\xE9") == "Pok\xC3\xA9mon \xE2\x80\x93 Caf\xC3\xA9");
    CHECK(lib::to_utf8("Caf\xC3") == "Caf\xC3\x83");
    CHECK(lib::to_utf8("\xC1\xA9") == "\xC3\x81\xC2\xA9");
    CHECK(lib::to_utf8("\xE0\x80\x80") == "\xC3\xA0\xE2\x82\xAC\xE2\x82\xAC");
    CHECK(lib::to_utf8("\xED\xA0\x80") == "\xC3\xAD\xC2\xA0\xE2\x82\xAC");
    CHECK(lib::to_utf8("\xE2\x84\xA2") == "\xE2\x84\xA2");
}

TEST(json_repeated_keys_keep_the_last_value) {
    bool ok = false;
    lib::Json a = lib::Json::parse("{\"b\":1,\"a\":2,\"b\":3}", &ok);
    CHECK(ok && a.size() == 2 && a["b"].integer() == 3 && a.members()[0].first == "b");
    std::string big = "{";
    for (int i = 0; i < 40; ++i) big += (i ? "," : "") + std::string("\"k") + std::to_string(i) + "\":" + std::to_string(i);
    big += ",\"k3\":99,\"k30\":77,\"new\":5}";
    lib::Json b = lib::Json::parse(big, &ok);
    CHECK(ok && b.size() == 41 && b["k3"].integer() == 99 && b["k30"].integer() == 77 && b["new"].integer() == 5);
    bool order = true;
    for (int i = 0; i < 40; ++i) order = order && b.members()[i].first == "k" + std::to_string(i);
    CHECK(order && b.members()[40].first == "new");
    CHECK(lib::Json::parse(big + "x", &ok).is_null() || !ok);
}

TEST(json_round_trip) {
    bool ok = false;
    lib::Json c = lib::Json::parse("{\"x\":{\"y\":[1,{\"z\":true}]},\"s\":\"a\\\"b\\u00e9\"}", &ok);
    CHECK(ok && c["x"]["y"][1]["z"].boolean());
    CHECK(c["s"].str() == "a\"b\xC3\xA9");
    CHECK(lib::Json::parse(c.dump()).dump() == c.dump());
}

#include "store/catalog.h"

TEST(pkgi_db_lists_with_comments_and_byte_order_mark) {
    const std::string row =
        "UP0001-BLUS30443_00-GAMEGAMEGAMEGAME;0;Game;;;http://host/game.pkg;12345;;;US\n";
    for (const std::string& head : {std::string(), std::string("# my list\n\n"), std::string("; note\n"),
                                    std::string("\xEF\xBB\xBF")}) {
        std::vector<store::Item> items;
        std::string problem;
        const bool ok = store::parse_content(head + row, store::Category::Games, items, problem);
        CHECK(ok && items.size() == 1);
        if (!items.empty()) CHECK(items[0].title_id == "BLUS30443" && items[0].size == 12345);
    }
}

TEST(emulator_tsv_sizes_respect_headers_dates_and_legacy_rows) {
    const std::string columns = "Title ID\tRegion\tName\tURL\tRAP\tContent ID\t";
    const std::string row = "ABCD00001\tUS\tEmulator\thttps://example.org/a.pkg\t\tUP0001-ABCD00001_00-0000000000000001\t";
    auto check = [&](const std::string& header, const std::string& tail, uint64_t bytes, const std::string& date) {
        const std::string list = (header.empty() ? "" : columns + header + "\r\n") + row + tail + "\r\n";
        std::vector<store::Item> items;
        std::string problem;
        CHECK(store::parse_content(list, store::Category::Emulators, items, problem));
        CHECK(items.size() == 1 && problem.empty());
        if (items.empty()) return;
        CHECK(items[0].size == bytes && items[0].size_exact == (bytes != 0));
        CHECK(items[0].release == date);
    };
    check("", "12345678", 12345678, "");
    check("", "12345678\t\t", 12345678, "");
    check("", "12345678\t0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 12345678, "");
    check("", "2025-03-01", 0, "2025-03-01");
    check("", "20250301", 0, "20250301");
    check("", "20250301\t\t4294967300", 4294967300ULL, "20250301");
    check("File Size (Bytes)", "20250301", 20250301, "");
    check("Last Modification Date", "12345678", 0, "12345678");
    check("Size\tLast Modification Date\tOther", "500\t2025-03-01\t625", 500, "2025-03-01");
}

TEST(seven_column_tsv_reads_date_like_sizes_when_other_rows_hold_sizes) {
    auto row = [](int n, const std::string& tail) {
        const std::string id = "ABCD0000" + std::to_string(n);
        return id + "\tALL\tEmulator " + std::to_string(n) + "\thttps://example.org/" + std::to_string(n) +
               ".pkg\t\tUP0001-" + id + "_00-0000000000000000\t" + tail + "\n";
    };
    auto parse = [](const std::string& list) {
        std::vector<store::Item> items;
        std::string problem;
        CHECK(store::parse_content(list, store::Category::Emulators, items, problem));
        return items;
    };
    const auto mixed = parse(row(1, "20250301") + row(2, "164160") + row(3, "20991231"));
    CHECK(mixed.size() == 3);
    if (mixed.size() == 3) {
        CHECK(mixed[0].size == 20250301 && mixed[0].release.empty());
        CHECK(mixed[1].size == 164160 && mixed[1].release.empty());
        CHECK(mixed[2].size == 20991231 && mixed[2].release.empty());
    }
    const auto dates = parse(row(1, "20250301") + row(2, "20240115"));
    CHECK(dates.size() == 2);
    if (dates.size() == 2) {
        CHECK(dates[0].size == 0 && dates[0].release == "20250301");
        CHECK(dates[1].size == 0 && dates[1].release == "20240115");
    }
    const auto dashed = parse(row(1, "2025-03-01") + row(2, "164160"));
    CHECK(dashed.size() == 2);
    if (dashed.size() == 2) {
        CHECK(dashed[0].size == 0 && dashed[0].release == "2025-03-01");
        CHECK(dashed[1].size == 164160);
    }
}

TEST(tab_separated_content_id_lists) {
    const std::string header = "contentid\ttype\tname\tdescription\trap\turl\tsize\tchecksum\r\n";
    const std::string row = "EP0001-ABCD00001_00-0000000000000001\t1\tExample\t\t\thttps://example.org/a.pkg\t12345\t\r\n";
    for (const auto& prefix : {header, std::string("\xEF\xBB\xBF# list\r\n") + header}) {
        std::vector<store::Item> items;
        std::string problem;
        CHECK(store::parse_content(prefix + row, store::Category::Games, items, problem));
        CHECK(problem.empty() && items.size() == 1);
        if (items.empty()) continue;
        CHECK(items[0].title_id == "ABCD00001" && items[0].region == "EUR");
        CHECK(items[0].name == "Example" && items[0].url == "https://example.org/a.pkg");
        CHECK(items[0].size == 12345);
    }
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(header, store::Category::Emulators, items, problem));
    CHECK(problem.empty() && items.empty());
}

TEST(comma_separated_lists_in_every_layout) {
    const std::string db =
        "UP0000-ABCD00001_00-0000000000000001,1,\"Name, with comma\",Desc,,http://h/a.pkg,1234,\n"
        "EP0000-ABCD00002_00-0000000000000002,1,Plain,,,\"http://h/b.pkg\",5678,,2020-01-02,\n"
        "UP0000-ABCD00003_00-0000000000000003,1,No link,,,MISSING,0,\n";
    const std::string header =
        "Title ID,Name,File Size,PKG direct link,Region\n"
        "ABCD00004,\"Say \"\"hi\"\", world\",42,http://h/c.pkg,EU\n";
    const std::string bare = "ABCD00005,US,Bare row,http://h/d.pkg,,,,,77,\n";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(db, store::Category::Games, items, problem) && items.size() == 2);
    if (items.size() == 2) {
        CHECK(items[0].title_id == "ABCD00001" && items[0].name == "Name, with comma" && items[0].size == 1234);
        CHECK(items[0].url == "http://h/a.pkg" && items[0].region == "USA");
        CHECK(items[1].url == "http://h/b.pkg" && items[1].release == "2020-01-02" && items[1].region == "EUR");
    }
    items.clear();
    CHECK(store::parse_content(header, store::Category::Games, items, problem) && items.size() == 1);
    if (items.size() == 1) {
        CHECK(items[0].title_id == "ABCD00004" && items[0].name == "Say \"hi\", world");
        CHECK(items[0].size == 42 && items[0].url == "http://h/c.pkg" && items[0].region == "EUR");
    }
    items.clear();
    CHECK(store::parse_content(bare, store::Category::Games, items, problem) && items.size() == 1);
    if (items.size() == 1) CHECK(items[0].name == "Bare row" && items[0].size == 77 && items[0].region == "USA");
}

TEST(json_lists_drop_csv_quoting_from_names) {
    const std::string list =
        "{\"DATA\":{\"http://host/a.pkg\":{\"title_id\":\"NPJB00752\",\"name\":\"\\\"STEINS;GATE 0 (JP)\\\"\",\"size\":10},"
        "\"http://host/b.pkg\":{\"title_id\":\"BLJM60055\",\"name\":\"\\\"KOF \\\"\\\"A\\\"\\\" (JP)\\\"\",\"size\":10},"
        "\"http://host/c.pkg\":{\"title_id\":\"BLUS30443\",\"name\":\"Plain \\\"quoted\\\" word\",\"size\":10}}}";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem) && items.size() == 3);
    if (items.size() == 3) {
        CHECK(items[0].name == "STEINS;GATE 0 (JP)");
        CHECK(items[1].name == "KOF \"A\" (JP)");
        CHECK(items[2].name == "Plain \"quoted\" word");
    }
}

TEST(json_lists_regions_as_converted_lists_spell_them) {
    const std::string list =
        "{\"DATA\":{\"http://h/1.pkg\":{\"title_id\":\"NPJB00752\",\"region\":\"JPN\",\"name\":\"A\",\"size\":1},"
        "\"http://h/2.pkg\":{\"title_id\":\"NPHB00001\",\"region\":\"ASA\",\"name\":\"B\",\"size\":1},"
        "\"http://h/3.pkg\":{\"title_id\":\"NPUB00001\",\"region\":\"INT\",\"name\":\"C\",\"size\":1},"
        "\"http://h/4.pkg\":{\"title_id\":\"NPEB00001\",\"content_id\":\"EP0001-NPEB00001_00-AAAAAAAAAAAAAAAA\",\"name\":\"D\",\"size\":1}}}";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem) && items.size() == 4);
    if (items.size() == 4) {
        CHECK(items[0].region == "JAP");
        CHECK(items[1].region == "ASIA");
        CHECK(items[2].region == "ALL");
        CHECK(items[3].region == "EUR");
    }
}

TEST(text_sizes_are_not_held_to_the_byte) {
    const std::string list =
        "{\"DATA\":{\"http://h/1.pkg\":{\"title_id\":\"NPUB00001\",\"name\":\"A\",\"size\":\"1.2 GB\"},"
        "\"http://h/2.pkg\":{\"title_id\":\"NPUB00002\",\"name\":\"B\",\"size\":12345}}}";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(list, store::Category::Games, items, problem) && items.size() == 2);
    if (items.size() == 2) {
        CHECK(!items[0].size_exact && items[0].size > 1000000000ull);
        CHECK(items[1].size_exact && items[1].size == 12345);
    }
}
