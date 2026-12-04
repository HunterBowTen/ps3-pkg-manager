#include "store/store.h"

#include <stdio.h>
#include <stdlib.h>

#include "store/covers.h"

namespace store {

namespace {
Store* g_current = nullptr;
}

Store::Store(const pal::Services& services, content::Backend& content)
    : services_(services), content_(content), catalog_(std::make_shared<Catalog>()), previous_(g_current) {
    g_current = this;
}

Store::~Store() {
    if (g_current == this) g_current = previous_;
}

void Store::open() {
    covers_init();
    downloads_.restore();
}

Store& current() {
    if (!g_current) {
        fprintf(stderr, "store::current: no store (build a store::Store in main)\n");
        abort();
    }
    return *g_current;
}

std::shared_ptr<Catalog> catalog() { return current().catalog(); }
void set_catalog(std::shared_ptr<Catalog> c) { current().set_catalog(std::move(c)); }
Downloads& downloads() { return current().downloads(); }

}
