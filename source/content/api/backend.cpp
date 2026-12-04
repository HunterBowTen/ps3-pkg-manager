#include "content/api/backend.h"

#include <stdio.h>
#include <stdlib.h>

namespace content {

namespace {
Backend* g_backend = nullptr;
}

void install(Backend& backend) { g_backend = &backend; }

bool installed() { return g_backend != nullptr; }

Backend& backend() {
    if (!g_backend) {
        fprintf(stderr, "content::backend: no backend installed (content::install in main)\n");
        abort();
    }
    return *g_backend;
}

}
