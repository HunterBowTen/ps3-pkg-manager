#include <algorithm>
#include <string>
#include <vector>

#include "core/fs.h"
#include "store/ratings.h"
#include "test.h"

namespace {

const char* kFile =
    "# pkg-manager-ratings 1\tgenerated=2026-12-02T06:09:52Z\tsources=Metacritic,PlayStation Store\n"
    "# title_id\tcritic\tcritic_n\tflags\tuser\tuser_n\tpop\tstars\tvotes\tyear\tgenres\n"
    "NPUB30638\t95\t73\tM\t90\t10655\t97\t482\t6740\t2010\taction,open-world,shooter\n"
    "NPEB00596\t69\t18\tS\t52\t412\t41\t431\t1290\t2010\tpuzzle,platformer\r\n"
    "NPUA90001\t61\t12\tOD\t0\t0\t0\t0\t0\t2014\tpuzzle\n"
    "BAD\t1\t2\n"
    "NPUB31864\tx\t0\t\t62\t210\t55\t0\t0\t2017\n";

using store::Score;
using store::ScoreSort;

}

TEST(ratings_parse) {
    std::vector<store::RatingRow> rows;
    std::string generated;
    CHECK(store::parse_ratings(kFile, rows, &generated));
    CHECK(generated == "2026-12-02T06:09:52Z");
    CHECK(rows.size() == 4);
    CHECK(std::is_sorted(rows.begin(), rows.end(), [](const store::RatingRow& a, const store::RatingRow& b) {
        return std::string(a.title_id) < b.title_id;
    }));
    const Score* rdr = store::find_rating(rows, "NPUB30638");
    CHECK(rdr && rdr->critic == 95 && rdr->critic_n == 73 && rdr->user == 90 && rdr->user_n == 10655);
    CHECK(rdr && rdr->pop == 97 && rdr->stars == 482 && rdr->year == 2010);
    CHECK(rdr && (rdr->flags & Score::kMustPlay) && !(rdr->flags & Score::kDemo));
    CHECK(rdr && rdr->genres == ((1u << store::genre_bit("action")) | (1u << store::genre_bit("shooter"))));
    const Score* max = store::find_rating(rows, "NPEB00596");
    CHECK(max && max->genres == ((1u << store::genre_bit("puzzle")) | (1u << store::genre_bit("platformer"))));
    CHECK(max && (max->flags & Score::kBorrowed));
    const Score* demo = store::find_rating(rows, "NPUA90001");
    CHECK(demo && (demo->flags & Score::kOtherPlatform) && (demo->flags & Score::kDemo));
    const Score* bad_number = store::find_rating(rows, "NPUB31864");
    CHECK(bad_number && bad_number->critic == 0 && bad_number->user == 62 && bad_number->genres == 0);
    CHECK(store::find_rating(rows, "NPUB99999") == nullptr);
    CHECK(store::find_rating(rows, "") == nullptr);
}

TEST(ratings_need_the_header) {
    std::vector<store::RatingRow> rows;
    CHECK(!store::parse_ratings("NPUB30638\t95\t73\t\t90\t1\t1\t0\t0\t2010\t\n", rows));
    CHECK(rows.empty());
}

TEST(ratings_sort_values_and_filters) {
    Score a, b, none;
    a.critic = 80;
    a.user = 60;
    a.pop = 40;
    a.year = 2010;
    a.genres = 1u << store::genre_bit("rpg");
    b.critic = 55;
    b.user = 90;
    b.flags = Score::kDemo;
    CHECK(store::score_sort("critic") == ScoreSort::Critic);
    CHECK(store::score_sort("popularity") == ScoreSort::Popularity);
    CHECK(store::score_sort("name") == ScoreSort::None);
    CHECK(store::score_value(a, ScoreSort::Critic) == 80);
    CHECK(store::score_value(b, ScoreSort::User) == 90);
    CHECK(store::score_value(a, ScoreSort::Year) == 2010);
    CHECK(store::score_value(none, ScoreSort::Critic) == 0);

    store::ScoreFilter f;
    CHECK(store::score_passes(none, f));
    f.min_score = 70;
    CHECK(store::score_passes(a, f) && !store::score_passes(b, f) && !store::score_passes(none, f));
    Score users_only;
    users_only.user = 75;
    CHECK(store::score_passes(users_only, f));
    f = {};
    f.genre = store::genre_bit("rpg");
    CHECK(store::score_passes(a, f) && !store::score_passes(b, f));
    f = {};
    f.hide_demos = true;
    CHECK(store::score_passes(a, f) && !store::score_passes(b, f));
    f = {};
    f.only_rated = true;
    CHECK(store::score_passes(a, f) && !store::score_passes(none, f));

    CHECK(store::score_band(90) == 2 && store::score_band(75) == 2 && store::score_band(74) == 1);
    CHECK(store::score_band(50) == 1 && store::score_band(49) == 0);
    CHECK(std::string(store::genre_label(store::genre_bit("rpg"))) == "RPG");
    CHECK(store::genre_bit("nope") == -1 && std::string(store::genre_key(-1)).empty());
}

TEST(ratings_shipped_file) {
    std::string text;
    if (!lib::read_file("assets/ratings.tsv", text)) return;
    std::vector<store::RatingRow> rows;
    CHECK(store::parse_ratings(text, rows));
    CHECK(rows.size() > 1000);
}
