#pragma once
#include <string>
#include <vector>

#include "core/json.h"
#include "store/catalog.h"

namespace store {

lib::Json open_media(const Item& item);

std::string libretro_boxart(const Item& item, bool* answered = nullptr);

std::vector<std::string> gametdb_disc_twins(const Item& item, size_t limit = 3, bool* answered = nullptr);

std::vector<std::string> gametdb_disc_twins_in(const std::string& titles, const Item& item, size_t limit = 3);

std::string libretro_match(const Item& item, const std::vector<std::string>& names);

}
