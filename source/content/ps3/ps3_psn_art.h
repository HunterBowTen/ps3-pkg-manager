#pragma once
#include <stdint.h>

#include <functional>
#include <string>

#include "gfx/image.h"
#include "content/ps3/ps3_edat.h"
#include "content/ps3/ps3_pkg.h"

namespace store::psnart {

bool from_package(const ps3pkg::Reader& read, uint64_t package_size, const std::string& rap, std::string& out,
                  std::string& problem);
bool art_keys();
extern const char* const kArtNeedsKeys;

bool background_png(const ps3pkg::Reader& read, uint64_t package_size, std::string* png, std::string& problem);
bool icon_png(const ps3pkg::Reader& read, uint64_t package_size, std::string* png, std::string& problem);

bool avatar_png(const std::string& psna, std::string& png);
using RangeReader = std::function<bool(uint64_t offset, uint64_t length, std::string& out)>;
bool theme_preview(const RangeReader& read_p3t, uint64_t p3t_size, gfx::Image& image, std::string& problem);
bool decode_gim(const std::string& gim, gfx::Image& image, std::string& problem);

}
