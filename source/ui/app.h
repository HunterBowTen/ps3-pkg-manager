#pragma once
#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/context.h"
#include "ui/diagnostics.h"
#include "ui/frame_pacer.h"
#include "ui/metrics.h"
#include "ui/screen.h"

namespace ui {

class App {
public:
    App(const pal::Services& services, content::Backend& content, store::Store& store);
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    const Context& context() const { return ctx_; }

    const Profile& profile() const { return profile_; }
    const Metrics& metrics() const { return metrics_; }
    const Diagnostics& diagnostics() const { return diagnostics_; }
    DiagnosticsMode diagnostics_mode() const;
    void set_profile(const Profile& profile);
    void render(gfx::Canvas& c) { draw_frame(c); }

    static constexpr int kHeaderLayer = -1, kFooterLayer = -2;
    struct Target {
        gfx::Rect r;
        int layer;
        int id;
        bool partial;
    };
    void add_target(const gfx::Rect& r, int id = -1, bool partial = false) {
        targets_.push_back({r, target_layer_, id, partial});
    }
    void add_hint_target(const gfx::Rect& r, uint32_t button) {
        targets_.push_back({r, kFooterLayer, (int)button, false});
    }
    const std::vector<Target>& targets() const { return targets_; }
    void pointer(const pal::PointerEvent& e);

    void run();
    void open();
    void handle(const Input& in);
    Screen* top() { return stack_.empty() ? nullptr : stack_.back().get(); }

    void push(std::unique_ptr<Screen> screen);
    void pop();
    void switch_tab(int tab);
    int root_tab() const { return stack_.empty() ? -1 : stack_.front()->tab(); }
    void toast(const std::string& message);
    void quit() { quit_ = true; }
    void close_all() {
        pending_push_.clear();
        pending_root_.reset();
        while (!stack_.empty()) stack_.pop_back();
    }
    Screen* below(const Screen* s);

    void shutdown();

private:
    void apply_pending();
    void draw();
    void draw_frame(gfx::Canvas& c);
    void sync_profile();
    const Target* hit(int x, int y) const;
    void press_button(uint32_t button);
    void activate(const Target& t, int x, int y);

    Profile profile_;
    Metrics metrics_;
    Context ctx_;
    std::vector<std::unique_ptr<Screen>> stack_;
    FramePacer pacer_;
    Diagnostics diagnostics_;
    std::vector<std::unique_ptr<Screen>> pending_push_;
    int pending_pops_ = 0;
    std::unique_ptr<Screen> pending_root_;
    std::string toast_;
    uint64_t toast_until_ = 0;
    bool quit_ = false;
    bool dim_shown_ = false;
    static constexpr int kDimmedNapMs = 32;
    InputReader input_;
    std::vector<Target> targets_;
    int target_layer_ = kHeaderLayer;
    uint64_t stack_generation_ = 0, targets_generation_ = ~0ull;
    struct Press {
        bool down = false, secondary = false, touch = false, dragging = false, on_target = false;
        int x0 = 0, y0 = 0, anchor_y = 0, pitch = 0;
        Target target{};
    };
    Press press_;
    int hover_layer_ = kFooterLayer - 1, hover_id_ = -1;
};

std::string screen_name(const Screen& s);

struct TabInfo {
    const char* name;
    const char* icon;
    bool store;
};
std::vector<TabInfo> tab_list(const Context& ctx);
std::vector<std::string> tab_names(const Context& ctx);
std::unique_ptr<Screen> make_tab_screen(const Context& ctx, int tab);

}
