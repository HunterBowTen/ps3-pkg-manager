#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace store {

struct Score {
    enum Flags : uint8_t {
        kMustPlay = 1,
        kOtherPlatform = 2,
        kDemo = 4,
        kBorrowed = 8,
    };
    uint8_t critic = 0;
    uint8_t user = 0;
    uint8_t pop = 0;
    uint8_t flags = 0;
    uint16_t stars = 0;
    uint16_t year = 0;
    uint16_t genres = 0;
    uint16_t critic_n = 0;
    uint32_t user_n = 0;
    bool rated() const { return critic || user; }
};

constexpr int kGenreCount = 14;
const char* genre_key(int bit);
const char* genre_label(int bit);
int genre_bit(const std::string& key);

struct RatingRow {
    char title_id[10] = {};
    Score score;
};

bool parse_ratings(const std::string& text, std::vector<RatingRow>& rows, std::string* generated = nullptr);
const Score* find_rating(const std::vector<RatingRow>& rows, const std::string& title_id);
std::vector<RatingRow> load_ratings_file(std::string* generated = nullptr);

enum class ScoreSort { None, Critic, User, Popularity, Year };
ScoreSort score_sort(const std::string& config_sort);
int score_value(const Score& s, ScoreSort by);
// min_score applies to a title's headline score: its critic score, or its user score when it has none.
struct ScoreFilter {
    int min_score = 0;
    int genre = -1;
    bool hide_demos = false;
    bool only_rated = false;
};
bool score_passes(const Score& s, const ScoreFilter& f);
int score_band(int score);

}
