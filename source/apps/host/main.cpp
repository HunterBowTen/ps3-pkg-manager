#include <string.h>

#include <string>

#include "apps/common/run.h"
#include "content/api/backend.h"
#include "pal/services.h"
#include "platform/host.h"
#include "platform/services.h"

int main(int argc, char** argv) {
    std::string script, shots = "build/host/shots";
    for (int i = 1; i + 1 < argc; ++i) {
        if (!strcmp(argv[i], "--script")) script = argv[++i];
        else if (!strcmp(argv[i], "--shots")) shots = argv[++i];
    }
    const pal::Services services = platform::services();
    apps::Options options;
    options.check_for_update = true;
    options.on_platform_ready = [&script, &shots] { host::set_script(script, shots); };
    apps::run(services, content::platform_backend(), options);
}
