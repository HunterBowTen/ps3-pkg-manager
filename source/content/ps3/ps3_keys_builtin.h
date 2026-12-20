#pragma once
#include <stddef.h>
#include <stdint.h>

#include "content/ps3/ps3_keys.h"

namespace store::ps3keys {

struct Builtin {
    Id id;
    uint8_t value[20];
};

extern const Builtin kBuiltin[];
extern const size_t kBuiltinCount;

}
