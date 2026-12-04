#include <stdlib.h>
#include <string.h>

#include <memory>
#include <string>

#include "apps/common/run.h"
#include "content/desktop/backend_desktop.h"
#include "pal/services.h"
#include "platform/sdl/sdl.h"
#include "platform/services.h"

int main(int argc, char** argv) {
    std::string script, shots = "shots";
    for (int i = 1; i + 1 < argc; ++i) {
        if (!strcmp(argv[i], "--script")) script = argv[++i];
        else if (!strcmp(argv[i], "--shots")) shots = argv[++i];
    }
    const pal::Services services = platform::services();
    content::desktop::Desktop desktop;
    desktop.downloads = platform::sdl::downloads_folder();
    desktop.show_in_folder = platform::sdl::show_in_folder;
    static std::unique_ptr<content::Backend> backend = content::desktop::make_backend(std::move(desktop));
    apps::Options options;
    options.check_for_update = false;
    options.on_platform_ready = [&script, &shots] { platform::sdl::set_script(script, shots); };
    apps::run(services, *backend, options);
}
