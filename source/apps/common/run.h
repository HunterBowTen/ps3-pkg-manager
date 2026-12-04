#pragma once
#include <functional>

namespace pal {
struct Services;
}
namespace content {
class Backend;
}

namespace apps {

struct Options {
    bool check_for_update = false;
    std::function<void()> on_platform_ready;
};

[[noreturn]] void run(const pal::Services& services, content::Backend& backend, const Options& options);

}
