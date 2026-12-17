#pragma once
#include <string>
#include <vector>

#include "gfx/image.h"
#include "store/catalog.h"

namespace store {

void covers_init();
std::string cover_source(const std::string& cover_url);
std::string cover_source(const Item& item);
std::string cover_cache_path(const std::string& cover_url);
gfx::Image icon_on_ground(const gfx::Image& icon, int max_size);
gfx::Image icon_on_art(const gfx::Image& icon, const gfx::Image& art, int max_size);
gfx::Image ps2_case_from_icon(const gfx::Image& icon);

constexpr int kShotWidth = 1600, kShotHeight = 900;
constexpr int kThumbWidth = 395, kThumbHeight = 222;
std::string screenshot_source(const std::string& picture);
void forget_full_pictures();
std::string thumbnail_source(const std::string& picture, int w, int h);
bool package_has_background(const std::string& url);
bool cache_picture(const std::string& source);
bool cover_cached(const std::string& source);

// A cover for a title whose own region has none: the same game (same tab, same name) on the US store.
void index_region_twins(const std::vector<Item>* lists, size_t count);
std::string region_twin(Category c, const std::string& name);

}
