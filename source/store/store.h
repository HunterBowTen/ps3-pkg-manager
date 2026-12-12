#pragma once
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "store/catalog.h"
#include "store/cover_warmer.h"
#include "store/downloads.h"
#include "store/prefetch.h"
#include "store/updater.h"

namespace pal {
struct Services;
}
namespace content {
class Backend;
}

namespace store {

class Updater {
public:
    void check(int delay_ms = 0) { updater::check(delay_ms); }
    void download() { updater::download(); }
    void cancel() { updater::cancel(); }
    std::string queue_for_xmb() { return updater::queue_for_xmb(); }
    bool queued() { return updater::queued(); }
    Item self_item() { return updater::self_item(); }
    updater::State state() { return updater::state(); }
    std::string available_version() { return updater::available_version(); }
    std::string error() { return updater::error(); }
    void progress(uint64_t& done, uint64_t& total) { updater::progress(done, total); }
    std::string current_version() { return updater::current_version(); }
    void shutdown() { updater::shutdown(); }
};

class Prefetch {
public:
    bool start(const std::vector<Category>& categories, prefetch::Options options = {}) {
        return prefetch::start(categories, options);
    }
    void stop() { prefetch::stop(); }
    prefetch::Progress progress() { return prefetch::progress(); }
    void note_input() { prefetch::note_input(); }
};

class CoverWarmer {
public:
    void set_view(Category category, std::shared_ptr<const std::vector<int>> order, size_t focus) {
        cover_warmer::set_view(category, std::move(order), focus);
    }
    void set_enabled(bool on) { cover_warmer::set_enabled(on); }
    void stop() { cover_warmer::stop(); }
};

class Store {
public:
    Store(const pal::Services& services, content::Backend& content);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    const pal::Services& services() const { return services_; }
    content::Backend& content() const { return content_; }

    std::shared_ptr<Catalog> catalog() const { return catalog_; }
    void set_catalog(std::shared_ptr<Catalog> c) { catalog_ = std::move(c); }

    Downloads& downloads() { return downloads_; }
    Updater& updater() { return updater_; }
    Prefetch& prefetch() { return prefetch_; }
    CoverWarmer& cover_warmer() { return cover_warmer_; }

    void open();

private:
    const pal::Services& services_;
    content::Backend& content_;
    std::shared_ptr<Catalog> catalog_;
    Downloads downloads_;
    Updater updater_;
    Prefetch prefetch_;
    CoverWarmer cover_warmer_;
    Store* previous_;
};

Store& current();

}
