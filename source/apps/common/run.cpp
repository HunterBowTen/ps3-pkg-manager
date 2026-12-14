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
#include "core/startup_step.h"
#include "core/worker.h"
#include "gfx/font.h"
#include "net/http.h"
#include "platform/services.h"
#include "store/installer.h"
#include "store/store.h"
#include "ui/app.h"
#include "ui/overlays.h"
#include "ui/screens.h"

namespace apps {

namespace {
#ifdef LIB_VERSION
const char* const kVersion = LIB_VERSION;
#else
const char* const kVersion = "dev";
#endif
}

void run(const pal::Services& services, content::Backend& backend, const Options& options) {
    pal::install(services);
    content::install(backend);
    store::Store store(services, backend);
    pal::System& system = *services.system;
    lib::log_configure(platform::log_policy());
    lib::fs_configure(platform::fs_policy());
    using lib::startup_step::Step;
    namespace startup = lib::startup_step;
    const std::string data_root = services.storage->data_root();
    lib::make_dirs(data_root);
    const Step stopped_at = startup::begin(lib::join_path(data_root, "startup-step.txt"));
    startup::enter(Step::System);
    if (!system.init()) {
        LOG("platform init failed");
        system.exit_app();
    }
    lib::log_previous_crash(lib::join_path(services.storage->data_root(), "crash.log"));
    if (stopped_at != Step::kCount)
        LOG("startup: the previous launch stopped at \"%s\"", startup::name(stopped_at));
    {
        const char* keys_file = getenv("PKGM_KEYS_FILE");
        store::ps3keys::load(keys_file && *keys_file ? std::string(keys_file)
                                                     : lib::join_path(services.storage->data_root(), "keys.txt"));
    }
    system.install_crash_handler();
    if (options.on_platform_ready) options.on_platform_ready();
    LOG("PKG Manager %s, %s", kVersion, system.memory_report().c_str());
    system.emulated();
    startup::enter(Step::Fonts);
    if (!gfx::fonts_init(lib::join_path(services.storage->assets_root(), "fonts"),
                         services.storage->system_fonts_root())) LOG("some fonts are missing");
    lib::set_language_directory(lib::join_path(services.storage->assets_root(), "i18n"));
    startup::enter(Step::Network);
    if (!lib::http_init()) LOG("network init failed");
    startup::enter(Step::UsbDrives);
    services.storage->enable_removable();
    lib::make_dirs(lib::join_path(services.storage->data_root(), "ContentJSONs"));
    lib::make_dirs(lib::join_path(services.storage->data_root(), "Downloads"));
    startup::enter(Step::Video);
    if (!services.display->start(0)) {
        LOG("video could not start");
        system.exit_app();
    }
    startup::enter(Step::Sound);
    lib::audio::start(services.audio);
    startup::enter(Step::Store);
    lib::workers_start(12);
    store.open();
    ui::App app(services, backend, store);
    startup::enter(Step::Catalog);
    ui::apply_saved_settings(app.context());
    lib::run_async([language = lib::language()] { gfx::fonts_preload_system(language); }, 0);
    ui::reload_catalog(app.context());
    if (options.check_for_update) store.updater().check(10000);
    if (stopped_at != Step::kCount)
        ui::show_startup_report(app.context(), startup::name(stopped_at), kVersion,
                                startup::log_tail(lib::join_path(data_root, "pkg-manager.prev.log"), 20));
    startup::enter(Step::FirstScreen);

    app.run();
    app.shutdown();
    system.exit_app();
    __builtin_unreachable();
}

}
