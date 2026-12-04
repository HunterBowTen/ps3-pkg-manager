#include "store/ratings.h"

#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "pal/services.h"

namespace store {
namespace {

const char* const kGenreKeys[kGenreCount] = {"action", "adventure", "shooter", "rpg", "racing",
                                              "sports", "fighting", "platformer", "puzzle", "strategy",
                                              "simulation", "music", "party", "horror"};
const char* const kGenreLabels[kGenreCount] = {N_("Action"), N_("Adventure"), N_("Shooter"), N_("RPG"), N_("Racing"),
                                                N_("Sports"), N_("Fighting"), N_("Platformer"), N_("Puzzle"), N_("Strategy"),
                                                N_("Simulation"), N_("Music"), N_("Party"), N_("Horror")};

std::string_view field(const char*& p, const char* end) {
    const char* start = p;
    while (p < end && *p != '\t') ++p;
    std::string_view f(start, (size_t)(p - start));
    if (p < end) ++p;
    return f;
}

uint32_t number(std::string_view f, uint32_t max) {
    uint64_t v = 0;
    for (char c : f) {
        if (c < '0' || c > '9') return 0;
        v = v * 10 + (uint64_t)(c - '0');
        if (v > max) return max;
    }
    return (uint32_t)v;
}

}

const char* genre_key(int bit) { return bit >= 0 && bit < kGenreCount ? kGenreKeys[bit] : ""; }
const char* genre_label(int bit) { return bit >= 0 && bit < kGenreCount ? kGenreLabels[bit] : ""; }
int genre_bit(const std::string& key) {
    for (int i = 0; i < kGenreCount; ++i)
        if (key == kGenreKeys[i]) return i;
    return -1;
}

bool parse_ratings(const std::string& text, std::vector<RatingRow>& rows, std::string* generated) {
    rows.clear();
    const char* p = text.data();
    const char* end = p + text.size();
    bool header = false;
    while (p < end) {
        const char* eol = (const char*)memchr(p, '\n', (size_t)(end - p));
        if (!eol) eol = end;
        const char* line_end = eol > p && eol[-1] == '\r' ? eol - 1 : eol;
        std::string_view line(p, (size_t)(line_end - p));
        if (!line.empty() && line[0] == '#') {
            if (line.rfind("# pkg-manager-ratings 1", 0) == 0) {
                header = true;
                const size_t g = line.find("generated=");
                if (g != std::string_view::npos && generated) {
                    const size_t e = line.find('\t', g);
                    *generated = std::string(line.substr(g + 10, e == std::string_view::npos ? e : e - g - 10));
                }
            }
        } else if (header && !line.empty()) {
            const char* q = line.data();
            const char* qe = line_end;
            const std::string_view id = field(q, qe);
            RatingRow row;
            if (id.size() == 9) {
                memcpy(row.title_id, id.data(), 9);
                Score& s = row.score;
                s.critic = (uint8_t)number(field(q, qe), 100);
                s.critic_n = (uint16_t)number(field(q, qe), 65535);
                for (char c : field(q, qe)) {
                    if (c == 'M') s.flags |= Score::kMustPlay;
                    if (c == 'O') s.flags |= Score::kOtherPlatform;
                    if (c == 'D') s.flags |= Score::kDemo;
                    if (c == 'S') s.flags |= Score::kBorrowed;
                }
                s.user = (uint8_t)number(field(q, qe), 100);
                s.user_n = number(field(q, qe), 0xffffffffu);
                s.pop = (uint8_t)number(field(q, qe), 100);
                s.stars = (uint16_t)number(field(q, qe), 500);
                number(field(q, qe), 0xffffffffu);
                s.year = (uint16_t)number(field(q, qe), 2100);
                const std::string_view genres = field(q, qe);
                size_t i = 0;
                while (i < genres.size()) {
                    size_t comma = genres.find(',', i);
                    if (comma == std::string_view::npos) comma = genres.size();
                    const int bit = genre_bit(std::string(genres.substr(i, comma - i)));
                    if (bit >= 0) s.genres |= (uint16_t)(1u << bit);
                    i = comma + 1;
                }
                rows.push_back(row);
            }
        }
        p = eol + 1;
    }
    std::sort(rows.begin(), rows.end(),
              [](const RatingRow& a, const RatingRow& b) { return strcmp(a.title_id, b.title_id) < 0; });
    return header;
}

const Score* find_rating(const std::vector<RatingRow>& rows, const std::string& title_id) {
    if (title_id.size() != 9) return nullptr;
    auto it = std::lower_bound(rows.begin(), rows.end(), title_id, [](const RatingRow& r, const std::string& id) {
        return strcmp(r.title_id, id.c_str()) < 0;
    });
    return it != rows.end() && title_id == it->title_id ? &it->score : nullptr;
}

std::vector<RatingRow> load_ratings_file(std::string* generated) {
    std::vector<RatingRow> best;
    std::string best_generated;
    for (const std::string& path : {lib::join_path(pal::storage().assets_root(), "ratings.tsv"),
                                    lib::join_path(pal::storage().data_root(), "ratings.tsv")}) {
        std::string text;
        if (!lib::read_file(path, text, 16ull << 20)) continue;
        std::vector<RatingRow> rows;
        std::string when;
        if (!parse_ratings(text, rows, &when)) {
            LOG("ratings: %s: not a ratings file", path.c_str());
            continue;
        }
        if (best.empty() || when > best_generated) {
            best.swap(rows);
            best_generated = when;
            LOG("ratings: %s: %zu titles (%s)", path.c_str(), best.size(), when.c_str());
        }
    }
    if (generated) *generated = best_generated;
    return best;
}

ScoreSort score_sort(const std::string& s) {
    if (s == "critic") return ScoreSort::Critic;
    if (s == "user") return ScoreSort::User;
    if (s == "popularity") return ScoreSort::Popularity;
    if (s == "year") return ScoreSort::Year;
    return ScoreSort::None;
}

int score_value(const Score& s, ScoreSort by) {
    switch (by) {
        case ScoreSort::Critic: return s.critic;
        case ScoreSort::User: return s.user;
        case ScoreSort::Popularity: return s.pop;
        case ScoreSort::Year: return s.year;
        default: return 0;
    }
}

bool score_passes(const Score& s, const ScoreFilter& f) {
    if (f.min_critic && s.critic < f.min_critic) return false;
    if (f.min_user && s.user < f.min_user) return false;
    if (f.genre >= 0 && !(s.genres & (1u << f.genre))) return false;
    if (f.hide_demos && (s.flags & Score::kDemo)) return false;
    if (f.only_rated && !s.rated()) return false;
    return true;
}

int score_band(int score) { return score >= 75 ? 2 : score >= 50 ? 1 : 0; }

}
