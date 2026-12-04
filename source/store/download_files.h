#pragma once
#include <stdint.h>

#include "store/downloads.h"

namespace store::download_files {

bool lookup(const Item& item, Downloads::FileState& state);
void invalidate();
uint64_t generation();

}
