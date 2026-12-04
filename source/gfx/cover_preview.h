#pragma once
#include <string>

#include "gfx/image.h"

namespace gfx {

constexpr int kPreviewW = 6, kPreviewH = 8;

void preview_set_file(const std::string& path);
void preview_note(const std::string& source, const Image& cover);
const Image* preview_get(const std::string& source);
void preview_reset();

}
