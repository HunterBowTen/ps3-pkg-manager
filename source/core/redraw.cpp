#include "core/redraw.h"

#include <atomic>

namespace lib {

namespace {
std::atomic<bool> g_redraw{true};
}

void request_redraw() { g_redraw = true; }
bool take_redraw() { return g_redraw.exchange(false); }

}
