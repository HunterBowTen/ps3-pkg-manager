#include "apps/common/run.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "content/api/backend.h"
#include "content/ps3/ps3_keys.h"
#include "core/audio.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/worker.h"
#include "gfx/font.h"
#include "net/http.h"
#include "platform/services.h"
#include "store/installer.h"
#include "store/store.h"
#include "ui/app.h"
#include "ui/screens.h"

namespace apps {

void run(const pal::Services& services, content::Backend& backend, const Options& options) {
    pal::install(services);
    content::install(backend);
    store::Store store(services, backend);
    pal::System& system = *services.system;
    lib::log_configure(platform::log_policy());
    lib::fs_configure(platform::fs_policy());
    if (!system.init()) {
        LOG("platform init failed");
        system.exit_app();
    }
    lib::log_previous_crash(lib::join_path(services.storage->data_root(), "crash.log"));
    {
        const char* keys_file = getenv("PKGM_KEYS_FILE");
        store::ps3keys::load(keys_file && *keys_file ? std::string(keys_file)
                                                     : lib::join_path(services.storage->data_root(), "keys.txt"));
    }
    system.install_crash_handler();
    if (options.on_platform_ready) options.on_platform_ready();
    LOG("PKG Manager %s, %s",
#ifdef LIB_VERSION
        LIB_VERSION,
#else
        "dev",
#endif
        system.memory_report().c_str());
    system.emulated();
    if (!gfx::fonts_init(lib::join_path(services.storage->assets_root(), "fonts"),
                         services.storage->system_fonts_root())) LOG("some fonts are missing");
    lib::set_language_directory(lib::join_path(services.storage->assets_root(), "i18n"));
    if (!lib::http_init()) LOG("network init failed");
    services.storage->enable_removable();
    lib::make_dirs(lib::join_path(services.storage->data_root(), "ContentJSONs"));
    lib::make_dirs(lib::join_path(services.storage->data_root(), "Downloads"));
    if (!services.display->start(0)) {
        LOG("video could not start");
        system.exit_app();
    }
    lib::audio::load_mood(lib::join_path(lib::join_path(services.storage->assets_root(), "music"), "mood.mp3"));
    lib::audio::start(services.audio);
    lib::workers_start(12);
    store.open();
    ui::App app(services, backend, store);
    ui::apply_saved_settings(app.context());
    ui::reload_catalog(app.context());
    if (options.check_for_update) store.updater().check(30000);

    app.run();
    app.shutdown();
    system.exit_app();
    __builtin_unreachable();
}

}
