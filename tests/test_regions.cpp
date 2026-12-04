#include "store/catalog.h"
#include "test.h"

TEST(default_region_from_language_and_time_zone) {
    using store::default_region;
    const int h = 3600;
    CHECK(default_region("ja", 9 * h) == "Japan");
    CHECK(default_region("ja", -5 * h) == "Japan");
    CHECK(default_region("en", -5 * h) == "USA");
    CHECK(default_region("pt-BR", -3 * h) == "USA");
    CHECK(default_region("en", 0) == "Europe");
    CHECK(default_region("en", 2 * h) == "Europe");
    CHECK(default_region("en", 3 * h) == "Europe");
    CHECK(default_region("en", 4 * h) == "Europe");
    CHECK(default_region("en", 8 * h) == "Asia");
    CHECK(default_region("en", 9 * h) == "Asia");
    CHECK(default_region("en", 10 * h) == "Europe");
    CHECK(default_region("en", 12 * h) == "Europe");
    CHECK(default_region("ru", 3 * h) == "Europe");
    CHECK(default_region("cs", 1 * h) == "Europe");
    CHECK(default_region("pt-PT", 0) == "Europe");
    CHECK(default_region("vi", 7 * h) == "Asia");
    CHECK(default_region("fil", 8 * h) == "Asia");
    CHECK(default_region("id", 7 * h) == "Asia");
    CHECK(default_region("id", 9 * h) == "Asia");
}
