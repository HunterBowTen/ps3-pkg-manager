#include <string>

#include "store/catalog.h"
#include "test.h"

namespace {

std::string url(const store::Config& c, store::Category k) { return c.content_urls[(int)k]; }

}

TEST(sources_import_whole_config) {
    store::Config c;
    c.content_urls[(int)store::Category::Themes] = "http://kept.example/themes.tsv";
    std::string problem;
    const int n = store::import_content_urls(
        R"({"PREFERENCES": {"CONTENT_URLS": {"PS1": "", "games": "http://a.example/PS3_GAMES.tsv",
            "DLC": "https://b.example/dlcs.csv", "demos": "ftp://no.example/x", "unknown": "http://x"}}})",
        c, problem);
    CHECK(n == 2);
    CHECK(url(c, store::Category::Games) == "http://a.example/PS3_GAMES.tsv");
    CHECK(url(c, store::Category::DLC) == "https://b.example/dlcs.csv");
    CHECK(url(c, store::Category::Demos).empty());
    CHECK(url(c, store::Category::PS1).empty());
    CHECK(url(c, store::Category::Themes) == "http://kept.example/themes.tsv");
}

TEST(sources_import_object_and_members) {
    std::string problem;
    store::Config a;
    CHECK(store::import_content_urls(R"({"CONTENT_URLS": {"avatars": "http://n.example/PS3_AVATARS.tsv"}})", a,
                                     problem) == 1);
    CHECK(url(a, store::Category::Avatars) == "http://n.example/PS3_AVATARS.tsv");
    store::Config b;
    CHECK(store::import_content_urls("\"games\": \"http://n.example/PS3_GAMES.tsv\",\n"
                                     "\"demos\": \"http://n.example/PS3_DEMOS.tsv\",\n",
                                     b, problem) == 2);
    CHECK(url(b, store::Category::Demos) == "http://n.example/PS3_DEMOS.tsv");
}

TEST(sources_import_rejects) {
    std::string problem;
    store::Config c;
    CHECK(store::import_content_urls("not json at all", c, problem) == -1 && problem == "not valid JSON");
    CHECK(store::import_content_urls(R"({"games": ""})", c, problem) == 0 && !problem.empty());
}

TEST(importing_multiple_sources_preserves_legacy_settings) {
    store::Config config;
    const auto emulators = store::Category::Emulators;
    std::string problem;
    CHECK(store::import_content_urls(R"({"emulators":["https://a.test/a","https://b.test/b"],"games":"https://g.test"})",
                                     config, problem) == 3);
    CHECK(config.content_urls[(int)emulators] == "https://a.test/a");
    CHECK(store::import_content_urls(R"({"emulators":"https://c.test/c"})", config, problem) == 1);
    const auto sources = config.sources(emulators);
    CHECK(sources.size() == 2 && sources[0].url == "https://c.test/c" && sources[1].url == "https://b.test/b");
    CHECK(store::import_content_urls(R"({"emulators":["ftp://invalid"]})", config, problem) == 0);
    CHECK(config.sources(emulators).size() == 2);
    CHECK(config.content_urls[(int)store::Category::Games] == "https://g.test");
}
