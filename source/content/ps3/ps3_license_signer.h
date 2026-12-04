#pragma once
#include <stdint.h>

namespace store::license {
bool sign_rif_digest(const uint8_t digest[20], uint8_t signature[40]);
}
