#include "pal/services.h"

#include <stdio.h>
#include <stdlib.h>

namespace pal {

namespace {
Services g_services;
bool g_installed = false;
}

void install(const Services& services) {
    g_services = services;
    g_installed = services.clock && services.system && services.storage && services.threads && services.memory && services.display && services.input &&
                  services.limits;
    if (!g_installed) {
        fprintf(stderr, "pal::install: a platform service is missing\n");
        abort();
    }
}

bool installed() { return g_installed; }

const Services& services() {
    if (!g_installed) {
        fprintf(stderr, "pal::services: no platform installed (pal::install in main)\n");
        abort();
    }
    return g_services;
}

}
