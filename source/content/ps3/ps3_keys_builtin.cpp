#include "content/ps3/ps3_keys_builtin.h"

namespace store::ps3keys {

// The values are not in the repository: tools/make-builtin-keys.py writes them to
// build/generated/ps3_keys_builtin.inc from a keys file. Without it the table is empty.
const Builtin kBuiltin[] = {
#if __has_include("../../../build/generated/ps3_keys_builtin.inc")
#include "../../../build/generated/ps3_keys_builtin.inc"
#endif
    {Id::Count, {}},
};

const size_t kBuiltinCount = sizeof kBuiltin / sizeof kBuiltin[0] - 1;

}
