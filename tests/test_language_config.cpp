#include <string>

#include "core/fs.h"
#include "pal/services.h"
#include "platform/services.h"
#include "store/catalog.h"
#include "test.h"

namespace {

class DataIn final : public pal::Storage {
public:
    DataIn(pal::Storage& real, std::string root) : real_(real), root_(std::move(root)) {}
    std::string data_root() override { return root_; }
    std::string assets_root() override { return real_.assets_root(); }
    std::vector<std::string> removable_roots() override { return {}; }

private:
    pal::Storage& real_;
    std::string root_;
};

class SpeaksLanguage final : public pal::System {
public:
    SpeaksLanguage(pal::System& real, std::string language) : real_(real), language_(std::move(language)) {}
    bool init() override { return real_.init(); }
    [[noreturn]] void exit_app() override { real_.exit_app(); }
    pal::LocaleInfo locale() override {
        pal::LocaleInfo info = real_.locale();
        info.language = language_;
        return info;
    }
    bool exit_requested() override { return real_.exit_requested(); }
    bool overlay_shown() override { return real_.overlay_shown(); }
    void mark(const char* stage) override { real_.mark(stage); }
    void quit_deadline(int ms) override { real_.quit_deadline(ms); }
    void install_crash_handler() override {}
    void shutdown() override {}
    std::string memory_report() override { return real_.memory_report(); }

private:
    pal::System& real_;
    std::string language_;
};

struct RestoreServices {
    ~RestoreServices() { pal::install(platform::services()); }
};

std::string language_after_launch(const std::string& saved, const std::string& system_language) {
    const std::string data = lib::join_path(test::temp_dir(), "language-config-" + saved + "-" + system_language);
    lib::make_dirs(data);
    lib::write_file_atomic(lib::join_path(data, "config.json"),
                           "{\"PKGMANAGER\":{\"language\":\"" + saved + "\"}}");
    RestoreServices restore;
    pal::Services services = platform::services();
    DataIn storage(*services.storage, data);
    SpeaksLanguage system(*services.system, system_language);
    services.storage = &storage;
    services.system = &system;
    pal::install(services);
    store::Catalog catalog;
    catalog.load();
    return catalog.config().language;
}

}

TEST(language_saved_but_no_longer_offered) {
    CHECK(language_after_launch("uk", "de") == "uk");
    CHECK(language_after_launch("pt-PT", "en") == "pt-PT");
    CHECK(language_after_launch("sv", "de") == "de");
    CHECK(language_after_launch("tr", "ru") == "ru");
    CHECK(language_after_launch("sv", "sv") == "en");
    CHECK(language_after_launch("tr", "tr") == "en");
}

