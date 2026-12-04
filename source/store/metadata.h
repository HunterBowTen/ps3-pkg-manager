#pragma once
#include <string>
#include <vector>
#include "core/json.h"
#include "store/catalog.h"

namespace store {
struct MetadataMatch { std::string id, name, description; };
struct MetadataSearch { std::vector<MetadataMatch> matches; std::string problem; };
struct MetadataResult {
    lib::Json fields;
    std::string problem;
    bool retry_later = false;
    bool saved = false;
};
MetadataSearch search_game_metadata(const Item& item, const std::string& name);
std::string game_metadata_query(const std::string& name);
bool needs_game_metadata(const Item& item);
uint64_t store_refusal_ms_left();
MetadataResult auto_game_metadata(const Item& item, bool quick = false);
MetadataResult fetch_game_metadata(const Item& item, const std::string& content_id);
MetadataResult parse_game_metadata(const std::string& content_id, const lib::Json& product);
std::string store_cover_url(const Item& item);
std::string store_cover_image_url(const Item& item, int size);
std::string store_description_text(const std::string& html);
bool save_game_metadata(const Item& item, const lib::Json& fields);
bool save_game_metadata_batch(const std::vector<std::pair<std::string, lib::Json>>& entries);
lib::Json load_game_metadata(const Item& item);
bool peek_game_metadata(const Item& item, lib::Json& out);
void apply_game_metadata(Item& item, const lib::Json& fields);
void set_local_metadata(const lib::Json& root);
}
