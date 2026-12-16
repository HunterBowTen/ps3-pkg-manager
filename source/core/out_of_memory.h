#pragma once

#include <stdlib.h>

#include <new>
#include <utility>

namespace lib {

template <class Work>
bool ran_out_of_memory(Work&& work) {
    try {
        std::forward<Work>(work)();
    } catch (const std::bad_alloc&) {
        return true;
    }
    return false;
}

inline bool block_fits(size_t bytes) {
    void* probe = malloc(bytes ? bytes : 1);
    if (!probe) return false;
    free(probe);
    return true;
}

}
