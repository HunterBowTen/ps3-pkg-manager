#pragma once
#include "content/api/backend.h"
#include "pal/services.h"
#include "store/store.h"
#include "ui/metrics.h"

namespace ui {

class App;

struct Context {
    const pal::Services& services;
    content::Backend& content;
    store::Store& store;
    App& app;
    const Metrics& metrics;

    pal::Clock& clock() const { return *services.clock; }
    pal::System& system() const { return *services.system; }
    pal::Storage& storage() const { return *services.storage; }
    pal::Threads& threads() const { return *services.threads; }
    pal::Memory& memory() const { return *services.memory; }
    pal::Display& display() const { return *services.display; }
    pal::Input& input() const { return *services.input; }
    const pal::Limits& limits() const { return *services.limits; }
    pal::DevHooks* dev() const { return services.dev; }
    pal::Sensors* sensors() const { return services.sensors; }
};

}
