#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/worker.h"
#include "pal/services.h"
#include "gfx/font.h"
#include "test.h"
#include "ui/i18n.h"

namespace {

struct InLanguage {
    explicit InLanguage(const char* code) { ui::set_language(code); }
    ~InLanguage() { ui::set_language("en"); }
};

std::string po_path(const std::string& code) { return "assets/i18n/" + code + ".po"; }

std::vector<uint32_t> code_points(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        out.push_back(cp);
        i += (size_t)n;
    }
    return out;
}

const char* const kTestPo = R"po(# A test language.
msgid ""
msgstr ""
"Language: x-test\n"
"Plural-Forms: nplurals=3; plural=(n==1 ? 0 : n%10>=2 && n%10<=4 && (n%100<12 || n%100>14) ? 1 : 2);\n"

#: source/somewhere.cpp
msgid "Settings"
msgstr "Einstellungen"

#, c-format
msgid "{1} of {2}"
msgstr "{2}: {1}"

msgid ""
"A text on "
"two lines"
msgstr "Ein \"Text\"\n"
"auf zwei Zeilen"

#, c-format
msgid "{1} title"
msgid_plural "{1} titles"
msgstr[0] "{1} tytuł"
msgstr[1] "{1} tytuły"
msgstr[2] "{1} tytułów"

#, fuzzy
msgid "Downloads"
msgstr "Not sure yet"

msgid "Store"
msgstr ""

#~ msgid "Gone"
#~ msgstr "Weg"
)po";

}

TEST(i18n_english_is_the_text_itself) {
    InLanguage en("en");
    CHECK(ui::language() == "en");
    CHECK(std::strcmp(ui::T("Settings"), "Settings") == 0);
    CHECK(ui::T(std::string("Downloads")) == "Downloads");
    CHECK(ui::Tf("Downloading {1}", {"Flower"}) == "Downloading Flower");
    CHECK(ui::Tn(1, "{1} title", "{1} titles", {"1"}) == "1 title");
    CHECK(ui::Tn(5, "{1} title", "{1} titles", {"5"}) == "5 titles");
    CHECK(ui::Tn(0, "{1} title", "{1} titles", {"0"}) == "0 titles");
    ui::set_language("xx");
    CHECK(ui::language() == "en");
    CHECK(std::strcmp(ui::T("Settings"), "Settings") == 0);
    lib::set_language_directory("no/such/folder");
    ui::set_language("de");
    CHECK(ui::language() == "en");
    CHECK(std::strcmp(ui::T("Settings"), "Settings") == 0);
    lib::set_language_directory("assets/i18n");
}

TEST(i18n_ukrainian_translates) {
    InLanguage uk("uk");
    CHECK(ui::language() == "uk");
    CHECK(std::strcmp(ui::T("Settings"), "Налаштування") == 0);
    CHECK(std::strcmp(ui::T("Downloads"), "Завантаження") == 0);
    CHECK(std::strcmp(ui::T("Sort & filter"), "Сортування й фільтр") == 0);
    CHECK(std::strcmp(ui::T("Open · ready to install"), "Відкрити · готово до встановлення") == 0);
    CHECK(ui::T(std::string("Download")) == "Завантажити");
    CHECK(ui::Tf("Downloading {1}", {"Flower"}) == "Завантаження Flower");
    CHECK(ui::Tf("Downloads will be saved to: {1}", {ui::T("Console")}) == "Завантаження зберігатимуться: Консоль");
    CHECK(std::strcmp(ui::T("Name A\xE2\x80\x93Z"), "Назва A\xE2\x80\x93Z") == 0);
    CHECK(ui::Tf("{1} of {2}", {"1.2 GB", "4.0 GB"}) == "1.2 GB з 4.0 GB");
    CHECK(std::strcmp(ui::T("Not enough free space on {1}: {2} still to download, {3} free. Free at least {4}, then "
                            "retry. The partial download is kept."),
                      "Недостатньо місця на {1}: ще завантажити {2}, вільно {3}. Звільніть щонайменше {4} і "
                      "повторіть. Часткове завантаження збережено.") == 0);
}

TEST(i18n_ukrainian_counts) {
    InLanguage uk("uk");
    auto titles = [](uint64_t n) { return ui::Tn(n, "{1} title", "{1} titles", {std::to_string(n)}); };
    CHECK(titles(1) == "1 назва");
    CHECK(titles(21) == "21 назва");
    CHECK(titles(2) == "2 назви");
    CHECK(titles(24) == "24 назви");
    CHECK(titles(0) == "0 назв");
    CHECK(titles(5) == "5 назв");
    CHECK(titles(11) == "11 назв");
    CHECK(titles(12) == "12 назв");
    CHECK(titles(111) == "111 назв");
    CHECK(titles(1253) == "1253 назви");
}

TEST(i18n_unknown_text_stays_english) {
    InLanguage uk("uk");
    CHECK(std::strcmp(ui::T("Flower"), "Flower") == 0);
    CHECK(ui::T(std::string("/dev_hdd0/packages")) == "/dev_hdd0/packages");
    CHECK(ui::Tf("No such entry {1}", {"x"}) == "No such entry x");
    CHECK(ui::Tn(3, "{1} widget", "{1} widgets", {"3"}) == "3 widgets");
    CHECK(ui::Tn(1, "{1} widget", "{1} widgets", {"1"}) == "1 widget");
    CHECK(std::strcmp(ui::T("Налаштування"), "Налаштування") == 0);
    CHECK(std::strcmp(ui::T(nullptr), "") == 0);
}

TEST(i18n_fill) {
    CHECK(ui::fill("{2} before {1}", {"a", "b"}) == "b before a");
    CHECK(ui::fill("{1}{1}", {"x"}) == "xx");
    CHECK(ui::fill("{3} and {x} stay", {"a"}) == "{3} and {x} stay");
    CHECK(ui::fill("100%", {}) == "100%");
}

TEST(i18n_reads_a_language_file) {
    std::string problem;
    CHECK(lib::load_language("x-test", kTestPo, &problem));
    CHECK(problem.empty());
    InLanguage test("x-test");
    CHECK(ui::language() == "x-test");
    CHECK(std::strcmp(ui::T("Settings"), "Einstellungen") == 0);
    CHECK(ui::Tf("{1} of {2}", {"1 GB", "4 GB"}) == "4 GB: 1 GB");
    CHECK(std::strcmp(ui::T("A text on two lines"), "Ein \"Text\"\nauf zwei Zeilen") == 0);
    auto titles = [](uint64_t n) { return ui::Tn(n, "{1} title", "{1} titles", {std::to_string(n)}); };
    CHECK(titles(1) == "1 tytuł");
    CHECK(titles(3) == "3 tytuły");
    CHECK(titles(22) == "22 tytuły");
    CHECK(titles(5) == "5 tytułów");
    CHECK(titles(12) == "12 tytułów");
    CHECK(titles(0) == "0 tytułów");
    CHECK(std::strcmp(ui::T("Downloads"), "Downloads") == 0);
    CHECK(std::strcmp(ui::T("Store"), "Store") == 0);
    CHECK(std::strcmp(ui::T("Gone"), "Gone") == 0);
    std::string fixed = kTestPo;
    fixed.replace(fixed.find("Einstellungen"), std::strlen("Einstellungen"), "Optionen");
    CHECK(lib::load_language("x-test", fixed));
    CHECK(std::strcmp(ui::T("Settings"), "Optionen") == 0);
}

TEST(i18n_refuses_a_broken_file) {
    InLanguage en("en");
    const char* const broken[] = {
        "msgid \"Settings\"\nmsgstr \"X\"\n",
        "msgid \"\"\nmsgstr \"Language: x\\n\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=2; plural=(n !! 1);\\n\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=2; plural=(n ? 1);\\n\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=0; plural=0;\\n\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=1; plural=0;\\n\"\nmsgctxt \"a\"\nmsgid \"b\"\nmsgstr \"c\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=1; plural=0;\\n\"\nmsgfoo \"b\"\n",
        "\"loose\"\nmsgid \"\"\nmsgstr \"Plural-Forms: nplurals=1; plural=0;\\n\"\n",
        "msgid \"\"\nmsgstr \"Plural-Forms: nplurals=1; plural=0;\\n\"\nmsgid Settings\nmsgstr \"X\"\n",
    };
    for (const char* text : broken) {
        std::string problem;
        if (lib::load_language("x-broken", text, &problem)) test::fail(__FILE__, __LINE__, text);
        CHECK(!problem.empty());
    }
    ui::set_language("x-broken");
    CHECK(ui::language() == "en");
}

TEST(i18n_plural_rules) {
    const uint64_t n[] = {0, 1, 2, 3, 5, 11, 12, 14, 21, 22, 25, 101, 102, 111, 112, 1000};
    const std::vector<int> two = {1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    const std::vector<int> two_zero = {0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    const std::vector<int> one = std::vector<int>(16, 0);
    const std::vector<int> slavic_uk = {2, 0, 1, 1, 2, 2, 2, 2, 0, 1, 2, 0, 1, 2, 2, 2};
    const std::vector<int> slavic_pl = {2, 0, 1, 1, 2, 2, 2, 2, 2, 1, 2, 2, 1, 2, 2, 2};
    const std::vector<int> czech = {2, 0, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
    const std::vector<int> filipino = {0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0};
    const std::map<std::string, std::vector<int>> expected = {
        {"uk", slavic_uk}, {"de", two},          {"fr", two_zero}, {"es", two},  {"it", two},
        {"pt-PT", two},    {"pt-BR", two_zero},  {"pl", slavic_pl}, {"cs", czech}, {"nl", two},
        {"ru", slavic_uk}, {"ja", one},          {"ko", one},       {"zh-Hans", one}, {"zh-Hant", one},
        {"vi", one},       {"fil", filipino},    {"id", one}};
    size_t count = 0;
    const lib::Language* all = lib::languages(count);
    CHECK(count == 19);
    for (size_t i = 0; i < count; ++i) {
        const std::string code = all[i].code;
        if (code == "en") continue;
        std::string text;
        if (!lib::read_file(po_path(code), text)) {
            test::fail(__FILE__, __LINE__, ("no file for " + code).c_str());
            continue;
        }
        const size_t at = text.find("Plural-Forms:");
        const std::string header = at == std::string::npos ? "" : text.substr(at, text.find('\n', at) - at);
        const auto want = expected.find(code);
        if (want == expected.end()) {
            test::fail(__FILE__, __LINE__, ("no expected plural rule for " + code).c_str());
            continue;
        }
        for (size_t k = 0; k < 16; ++k)
            if (lib::plural_form(header, n[k]) != want->second[k])
                test::fail(__FILE__, __LINE__, (code + ": plural form of " + std::to_string(n[k])).c_str());
    }
    CHECK(lib::plural_form("nplurals=2; plural=(n != 1);", 1) == 0);
    CHECK(lib::plural_form("nplurals=2; plural=n>1;", 2) == 1);
    CHECK(lib::plural_form("nplurals=2; plural=(n % 0);", 7) == 0);
    CHECK(lib::plural_form("nplurals=2; plural=n+5;", 1) == -1);
    CHECK(lib::plural_form("plural=n;", 1) == -1);
}

TEST(i18n_every_language_file_is_read) {
    size_t count = 0;
    const lib::Language* all = lib::languages(count);
    for (size_t i = 0; i < count; ++i) {
        const std::string code = all[i].code;
        CHECK(lib::supported_language(code) == code);
        if (code == "en") continue;
        std::string text, problem;
        CHECK(lib::read_file(po_path(code), text));
        if (!lib::load_language(code, text, &problem)) {
            test::fail(__FILE__, __LINE__, (po_path(code) + ": " + problem).c_str());
            continue;
        }
        InLanguage in(code.c_str());
        CHECK(ui::language() == code);
        if (std::strcmp(ui::T("Settings"), "Settings") == 0)
            test::fail(__FILE__, __LINE__, (code + ": Settings is not translated").c_str());
        for (uint64_t n = 0; n < 130; ++n) {
            const std::string s = ui::Tn(n, "{1} title", "{1} titles", {std::to_string(n)});
            if (s.find(std::to_string(n)) == std::string::npos)
                test::fail(__FILE__, __LINE__, (code + ": " + s).c_str());
        }
    }
}

TEST(i18n_system_languages) {
    CHECK(lib::supported_language("en") == "en");
    CHECK(lib::supported_language("de_AT.UTF-8") == "de");
    CHECK(lib::supported_language("fr-CA") == "fr");
    CHECK(lib::supported_language("pt") == "pt-BR");
    CHECK(lib::supported_language("pt-PT") == "pt-PT");
    CHECK(lib::supported_language("pt_PT") == "pt-PT");
    CHECK(lib::supported_language("pt_BR") == "pt-BR");
    CHECK(lib::supported_language("pt-AO") == "pt-BR");
    CHECK(lib::supported_language("cs_CZ") == "cs");
    CHECK(lib::supported_language("ru") == "ru");
    CHECK(lib::supported_language("ru-RU.UTF-8") == "ru");
    CHECK(lib::supported_language("vi") == "vi");
    CHECK(lib::supported_language("vi_VN") == "vi");
    CHECK(lib::supported_language("fil") == "fil");
    CHECK(lib::supported_language("fil-PH") == "fil");
    CHECK(lib::supported_language("tl") == "fil");
    CHECK(lib::supported_language("tl_PH") == "fil");
    CHECK(lib::supported_language("id") == "id");
    CHECK(lib::supported_language("id-ID") == "id");
    CHECK(lib::supported_language("in") == "id");
    CHECK(lib::supported_language("sv").empty());
    CHECK(lib::supported_language("sv_SE").empty());
    CHECK(lib::supported_language("tr").empty());
    CHECK(lib::supported_language("tr-TR").empty());
    CHECK(lib::supported_language("zh") == "zh-Hans");
    CHECK(lib::supported_language("zh-CN") == "zh-Hans");
    CHECK(lib::supported_language("zh-Hans") == "zh-Hans");
    CHECK(lib::supported_language("zh-TW") == "zh-Hant");
    CHECK(lib::supported_language("zh_HK") == "zh-Hant");
    CHECK(lib::supported_language("zh-Hant-TW") == "zh-Hant");
    CHECK(lib::supported_language("KO") == "ko");
    CHECK(lib::supported_language("uk") == "uk");
    CHECK(lib::supported_language("fi").empty());
    CHECK(lib::supported_language("").empty());
}

TEST(i18n_every_glyph_draws) {
    if (!gfx::fonts_init("third_party/fonts")) {
        printf("    no fonts in third_party/fonts: skipped\n");
        return;
    }
    size_t count = 0;
    const lib::Language* all = lib::languages(count);
    for (size_t i = 0; i < count; ++i) {
        const std::string code = all[i].code;
        std::string text = all[i].name;
        if (code != "en" && !lib::read_file(po_path(code), text)) continue;
        InLanguage in(code.c_str());
        std::set<uint32_t> missing;
        for (uint32_t cp : code_points(text))
            if (cp >= 0x20 && !gfx::has_glyph(cp)) missing.insert(cp);
        for (size_t k = 0; k < count; ++k)
            for (uint32_t cp : code_points(all[k].name))
                if (!gfx::has_glyph(cp)) missing.insert(cp);
        if (!missing.empty()) {
            char what[96];
            snprintf(what, sizeof what, "%s: %zu characters without a glyph, first U+%04X", code.c_str(),
                     missing.size(), *missing.begin());
            test::fail(__FILE__, __LINE__, what);
        }
    }
}

TEST(i18n_game_names_use_the_console_fonts) {
    const char* system_fonts = getenv("PKGM_PS3_FONTS");
    if (!system_fonts || !*system_fonts) {
        printf("    PKGM_PS3_FONTS not set: skipped\n");
        return;
    }
    CHECK(gfx::fonts_init("third_party/fonts", system_fonts));
    for (const char* code : {"ja", "ko", "zh-Hans"}) gfx::fonts_preload_system(code);
    InLanguage in("en");
    for (uint32_t cp : code_points("龍が如く 鉄拳 魔界戦記ディスガイア 테일즈 오브 베스페리아 仙剑奇侠传 軒轅劍 섬의 궤적Ⅱ ①"))
        if (cp != ' ') CHECK(gfx::has_glyph(cp));
    CHECK(gfx::fonts_init("third_party/fonts"));
}

TEST(i18n_system_font_loads_once_without_blocking_a_frame) {
    const auto dir = lib::join_path(test::temp_dir(), "fallback-font");
    CHECK(lib::make_dirs(dir));
    std::string data;
    for (const char* file : {"NotoSans-Regular.ttf", "NotoSans-SemiBold.ttf", "NotoSans-Bold.ttf"}) {
        CHECK(lib::read_file(lib::join_path("third_party/fonts", file), data));
        CHECK(lib::write_file_atomic(lib::join_path(dir, file), data));
    }
    CHECK(lib::read_file("third_party/fonts/NotoSansJP-Subset.otf", data));
    CHECK(lib::write_file_atomic(lib::join_path(dir, "SCE-PS3-NR-R-JPN.TTF"), data));
    CHECK(gfx::fonts_init(dir, dir));
    InLanguage in("en");
    gfx::DrawList list;
    const auto draw = [&] {
        gfx::Canvas canvas(list, nullptr, 128, 64, 128, 64);
        return gfx::draw_text(canvas, gfx::Face::Sans, 24, 0, 0, "日本", gfx::rgb(0xFFFFFF));
    };
    lib::workers_start(0);
    CHECK(draw() == 48);
    CHECK(list.quads().empty());
    CHECK(gfx::text_width(gfx::Face::Sans, 24, "日本") == 48);
    CHECK(lib::jobs_in_flight() == 1);
    lib::workers_start(1);
    for (int i = 0; i < 1000 && lib::jobs_in_flight(); ++i) pal::clock().sleep_ms(2);
    lib::workers_stop();
    CHECK(draw() == gfx::text_width(gfx::Face::Sans, 24, "日本"));
    CHECK(list.quads().size() == 2);
    CHECK(gfx::fonts_init("third_party/fonts"));
}
