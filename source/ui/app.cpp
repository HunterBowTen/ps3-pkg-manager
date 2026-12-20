#include "ui/app.h"

#include "ui/theme.h"
#include "ui/i18n.h"

#include <algorithm>
#include <map>
#include <string>
#include <typeinfo>

#include "core/fs.h"
#include "core/log.h"
#include "core/worker.h"
#include "gfx/draw_stats.h"
#include "gfx/font.h"
#include "gfx/frame_sink.h"
#include "gfx/gpu.h"
#include "gfx/image_cache.h"
#include "net/http.h"
#include "core/redraw.h"
#include "core/startup_step.h"
#include "pal/services.h"
#include "store/catalog.h"
#include "store/cover_warmer.h"
#include "store/downloads.h"
#include "store/installer.h"
#include "store/updater.h"
#include "ui/widgets.h"
#include "ui/overlays.h"
#include "ui/sound.h"
#include "store/prefetch.h"


namespace ui {

namespace {
bool g_sound_played = false;
}

void sound(Sfx s) {
    lib::audio::play(s);
    g_sound_played = true;
}

bool take_sound_played() {
    const bool played = g_sound_played;
    g_sound_played = false;
    return played;
}

void apply_sound(const store::Config& cfg) {
    lib::audio::set_effects(cfg.sound_effects);
    lib::audio::set_track(lib::audio::track_from_name(cfg.music));
    lib::audio::set_music_volume(cfg.music_volume);
}

using namespace pal::buttons;

namespace {
bool g_fill_traced = false;
enum Stage { kWork, kUpdate, kDraw, kPresent, kStages };
const char* const kStageNames[kStages] = {"work", "update", "draw", "show"};
const char* const kPartNames[gfx::draw_stats::kKinds] = {"images", "text", "fills", "image lookups",
                                                          "backdrop rebuilds", "text measuring", "circles and lines"};
const char* const kSectionNames[gfx::draw_stats::kSections] = {"screen", "header and footer", "layers", "pictures",
                                                                "tiles", "placeholders", "status", "covers ahead",
                                                                "backdrop"};
struct FrameProfile {
    uint64_t frames = 0, loops = 0, fs_calls = 0;
    uint64_t sum[kStages] = {}, max[kStages] = {};
    uint64_t part_sum[gfx::draw_stats::kKinds] = {}, part_max[gfx::draw_stats::kKinds] = {},
             part_calls[gfx::draw_stats::kKinds] = {};
    uint64_t sec_sum[gfx::draw_stats::kSections] = {}, sec_max[gfx::draw_stats::kSections] = {},
             sec_calls[gfx::draw_stats::kSections] = {};
    uint64_t blended_px = 0, solid_px = 0;
    uint64_t held_frames = 0, held_us = 0, held_max_gap = 0;
    uint64_t presses = 0, press_sum = 0, press_max = 0;
};
std::map<std::string, FrameProfile> g_profile;

struct JobSeen {
    store::JobState state;
    store::DownloadInstallState install;
};
std::map<uint64_t, JobSeen> g_jobs_seen;
uint64_t g_jobs_revision = ~0ull;
bool g_jobs_known = false;

void download_sounds(store::Downloads& downloads) {
    const uint64_t revision = downloads.revision();
    if (revision == g_jobs_revision) return;
    g_jobs_revision = revision;
    std::map<uint64_t, JobSeen> now;
    Sfx pick = Sfx::Count;
    int rank = 0;
    const auto want = [&](Sfx s, int r) {
        if (r > rank) {
            pick = s;
            rank = r;
        }
    };
    for (const store::Job& job : downloads.snapshot()) {
        now[job.id] = {job.state, job.install_state};
        if (!g_jobs_known) continue;
        const auto seen = g_jobs_seen.find(job.id);
        if (seen == g_jobs_seen.end()) {
            if (job.state == store::JobState::Queued || job.state == store::JobState::Downloading) want(Sfx::Queued, 1);
            continue;
        }
        if (job.state != seen->second.state) {
            if (job.state == store::JobState::Done) want(Sfx::Done, 2);
            if (job.state == store::JobState::Failed) want(Sfx::Error, 3);
        }
        if (job.install_state != seen->second.install) {
            if (job.install_state == store::DownloadInstallState::Installed) want(Sfx::Done, 2);
            if (job.install_state == store::DownloadInstallState::Failed) want(Sfx::Error, 3);
        }
    }
    g_jobs_seen.swap(now);
    g_jobs_known = true;
    if (pick != Sfx::Count) lib::audio::play(pick);
}

void profile_report(const char* when) {
    for (const auto& [name, p] : g_profile) {
        if (!p.loops) continue;
        std::string line;
        for (int s = 0; s < kStages; ++s) {
            const uint64_t n = (s == kDraw || s == kPresent) ? p.frames : p.loops;
            char part[96];
            snprintf(part, sizeof part, "%s %.1f/%.1f ms", kStageNames[s], n ? p.sum[s] / 1000.0 / n : 0.0,
                     p.max[s] / 1000.0);
            line += (line.empty() ? "" : ", ") + std::string(part);
        }
        LOGD("profile (%s) %s: %llu frames drawn of %llu loops, %llu disk calls; avg/max %s", when, name.c_str(),
             (unsigned long long)p.frames, (unsigned long long)p.loops, (unsigned long long)p.fs_calls, line.c_str());
        if (p.frames) {
            std::string parts;
            for (int k = 0; k < gfx::draw_stats::kKinds; ++k) {
                if (!p.part_calls[k]) continue;
                char part[128];
                snprintf(part, sizeof part, "%s %.1f/%.1f ms (%.1f calls)", kPartNames[k],
                         p.part_sum[k] / 1000.0 / p.frames, p.part_max[k] / 1000.0, (double)p.part_calls[k] / p.frames);
                parts += (parts.empty() ? "" : ", ") + std::string(part);
            }
            LOGD("profile (%s) %s: drawing per frame, avg/max: %s; fills cover %llu K pixels blended, %llu K plain",
                 when, name.c_str(), parts.c_str(), (unsigned long long)(p.blended_px / p.frames / 1000),
                 (unsigned long long)(p.solid_px / p.frames / 1000));
            std::string sections;
            for (int k = 0; k < gfx::draw_stats::kSections; ++k) {
                if (!p.sec_calls[k]) continue;
                char part[128];
                snprintf(part, sizeof part, "%s %.1f/%.1f ms (%.1f calls)", kSectionNames[k],
                         p.sec_sum[k] / 1000.0 / p.frames, p.sec_max[k] / 1000.0, (double)p.sec_calls[k] / p.frames);
                sections += (sections.empty() ? "" : ", ") + std::string(part);
            }
            if (!sections.empty())
                LOGD("profile (%s) %s: parts of the drawing per frame (inclusive), avg/max: %s", when, name.c_str(),
                     sections.c_str());
        }
        if (p.held_frames || p.presses)
            LOGD("profile (%s) %s: pad held: %llu frames, %.1f a second (longest gap %.0f ms); press to screen: %llu, "
                 "avg/max %.0f/%.0f ms",
                 when, name.c_str(), (unsigned long long)p.held_frames,
                 p.held_us ? p.held_frames * 1e6 / p.held_us : 0.0, p.held_max_gap / 1000.0,
                 (unsigned long long)p.presses, p.presses ? p.press_sum / 1000.0 / p.presses : 0.0,
                 p.press_max / 1000.0);
    }
    g_profile.clear();
    for (const std::string& line : gfx::image_timing_take()) LOGD("%s (%s)", line.c_str(), when);
}
}

std::string screen_name(const Screen& s) {
    std::string raw = typeid(s).name(), out, word;
    for (size_t i = 0; i < raw.size();) {
        if (raw[i] >= '0' && raw[i] <= '9') {
            size_t n = 0;
            while (i < raw.size() && raw[i] >= '0' && raw[i] <= '9') n = n * 10 + (size_t)(raw[i++] - '0');
            word = raw.substr(i, n);
            i += n;
        } else {
            ++i;
        }
    }
    out = word.empty() ? raw : word;
    return out;
}

App::App(const pal::Services& services, content::Backend& content, store::Store& store)
    : metrics_(make_metrics(profile_)), ctx_{services, content, store, *this, metrics_},
      input_(*services.input, *services.clock) {
    bind_widgets(*services.clock, *services.system, *services.input);
    targets_.reserve(64);
}

void App::set_profile(const Profile& profile) {
    profile_ = profile;
    metrics_ = make_metrics(profile_);
    lib::request_redraw();
}

void App::sync_profile() {
    if (!ctx_.services.display) return;
    const pal::ScreenKind screen = ctx_.display().screen();
    if (screen.layout == profile_.layout && screen.pointer == profile_.pointer && screen.touch == profile_.touch) return;
    set_profile(profile_for(screen));
    LOG("layout: %s, %dx%d logical", profile_.layout == pal::Layout::Compact ? "compact" : "TV", profile_.width,
        profile_.height);
}

void App::push(std::unique_ptr<Screen> screen) { pending_push_.push_back(std::move(screen)); }
void App::pop() { ++pending_pops_; }
void App::switch_tab(int tab) {
    const int n = (int)tab_names(ctx_).size();
    pending_root_ = make_tab_screen(ctx_, n ? ((tab % n) + n) % n : 0);
}

void App::toast(const std::string& message) {
    if (message.empty()) return;
    toast_ = T(message);
    toast_until_ = ctx_.clock().now_ms() + std::min<uint64_t>(10000, 3200 + 45 * (uint64_t)message.size());
    lib::request_redraw();
}

Screen* App::below(const Screen* s) {
    for (size_t i = 1; i < stack_.size(); ++i)
        if (stack_[i].get() == s) return stack_[i - 1].get();
    return nullptr;
}

void App::apply_pending() {
    bool changed = false;
    if (pending_root_) {
        std::vector<std::unique_ptr<Screen>> kept;
        for (auto& s : stack_)
            if (s && s->keep_on_root_change()) kept.push_back(std::move(s));
        stack_.clear();
        stack_.push_back(std::move(pending_root_));
        for (auto& s : kept) stack_.push_back(std::move(s));
        pending_pops_ = 0;
        changed = true;
    }
    for (; pending_pops_ > 0 && !stack_.empty(); --pending_pops_) {
        stack_.pop_back();
        changed = true;
        if (stack_.empty()) break;
    }
    pending_pops_ = 0;
    for (auto& s : pending_push_) {
        stack_.push_back(std::move(s));
        changed = true;
    }
    const bool pushed = !pending_push_.empty();
    pending_push_.clear();
    if (changed) {
        ++stack_generation_;
        hover_layer_ = kFooterLayer - 1;
        input_.reset();
        if (!pushed && !stack_.empty()) stack_.back()->resumed();
        lib::request_redraw();
    }
    if (stack_.empty()) stack_.push_back(make_tab_screen(ctx_, 0));
}

DiagnosticsMode App::diagnostics_mode() const {
    const DiagnosticsMode mode = ui::diagnostics_mode(ctx_.store.catalog()->config().diagnostics);
    const bool covered = !stack_.empty() && stack_.back()->overlay();
    return mode == DiagnosticsMode::Full && covered ? DiagnosticsMode::Compact : mode;
}

void App::draw() {
    sync_profile();
    tickers_new_frame();
    gfx::FrameSink& sink = ctx_.display().sink();
    static bool decode_limited = false;
    if (!decode_limited) {
        decode_limited = true;
        gfx::image_set_decode_limits(ctx_.limits().max_decode_pixels, ctx_.limits().picture_max_bytes);
        gfx::image_set_load_limits(ctx_.limits().image_loads, ctx_.limits().image_disk_jobs);
        store::cover_warmer::set_pace(ctx_.limits().cover_warm_threads, ctx_.limits().cover_warm_batch,
                                      ctx_.limits().cover_warm_pause_ms);
    }
    static bool limited = false;
    if (!limited && sink.pixel_height() > 720) {
        limited = true;
        const pal::Limits& l = ctx_.limits();
        gfx::image_set_limits(l.image_budget_hd_bytes, l.image_max_entries);
    }
    sink.draw([this](gfx::Canvas& c) { draw_frame(c); });
}

void App::draw_frame(gfx::Canvas& c) {
    const Metrics& m = metrics_;
    targets_.clear();
    targets_generation_ = stack_generation_;
    size_t first = stack_.size() - 1;
    while (first > 0 && stack_[first]->overlay()) --first;
    Screen* base = stack_[first].get();
    if (!base->own_background()) draw_background(c);
    target_layer_ = (int)first;
    {
        gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecScreen);
        base->draw(c);
    }
    if (!base->fullscreen()) {
        gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecChrome);
        target_layer_ = kHeaderLayer;
        draw_header(c, ctx_, base->tab());
        if (first == stack_.size() - 1) draw_footer(c, m, base->hints(), this, base->footer_note());
    }
    for (size_t i = first + 1; i < stack_.size(); ++i) {
        target_layer_ = (int)i;
        stack_[i]->draw(c);
    }
    target_layer_ = kHeaderLayer;
    if (stack_.size() - 1 > first) draw_footer(c, m, stack_.back()->hints(), this);

    if (diagnostics_mode() == DiagnosticsMode::Full) draw_diagnostics_panel(c, ctx_);
    if (dim_shown_) c.fill({0, 0, m.w, m.h}, gfx::with_alpha(gfx::rgb(0x000000), FramePacer::kDimAlpha));

    if (!toast_.empty() && ctx_.clock().now_ms() < toast_until_) {
        const Theme& t = theme();
        const int px = m.body_px;
        const int max_w = m.toast_max_w;
        std::vector<std::string> lines = gfx::wrap_text(gfx::Face::Sans, px, toast_, max_w, 6);
        for (auto& line : lines)
            if (gfx::text_width(gfx::Face::Sans, px, line) > max_w) line = gfx::ellipsize(gfx::Face::Sans, px, line, max_w);
        const int lh = gfx::font_metrics(gfx::Face::Sans, px).line_height;
        int widest = 0;
        for (const auto& line : lines) widest = std::max(widest, gfx::text_width(gfx::Face::Sans, px, line));
        const int w = widest + 72, h = (int)lines.size() * lh + 36;
        const gfx::Rect r{(m.w - w) / 2, m.footer_top - 38 - h, w, h};
        c.fill_rounded(r, std::min(36, h / 2), gfx::with_alpha(t.surface_hi, 245));
        for (size_t i = 0; i < lines.size(); ++i)
            gfx::draw_text(c, gfx::Face::Sans, px, r.x + 36, r.y + 18 + (int)i * lh, lines[i], t.text);
    }
}

void App::open() {
    switch_tab(0);
    apply_pending();
}

void App::handle(const Input& in) {
    Screen* top = stack_.back().get();
    ctx_.system().mark("update");
    const int tabs = (int)tab_names(ctx_).size();
    take_sound_played();
    const size_t depth = stack_.size();
    const uint64_t generation = stack_generation_;
    bool tab = false;
    if (stack_.size() == 1 && top->tab() >= 0 && tabs > 1 && (in.press(kL1) || in.press(kR1))) {
        switch_tab(top->tab() + (in.press(kR1) ? 1 : -1));
        tab = true;
    } else {
        top->update(in);
    }
    ctx_.system().mark("screen change");
    apply_pending();
    if (!take_sound_played()) {
        if (tab) sound(Sfx::Tab);
        else if (in.press(kCross)) sound(Sfx::Select);
        else if (stack_generation_ != generation) sound(in.press(kCircle) || stack_.size() < depth ? Sfx::Back : Sfx::Select);
    }
    ctx_.system().mark("decide");
}

const App::Target* App::hit(int x, int y) const {
    if (targets_generation_ != stack_generation_ || stack_.empty()) return nullptr;
    const int top_layer = (int)stack_.size() - 1;
    const bool tabs = stack_.size() == 1 && stack_.back()->tab() >= 0;
    const gfx::Rect p{x, y, 1, 1};
    for (int pass = 0; pass < 3; ++pass) {
        const int layer = pass == 0 ? kFooterLayer : pass == 1 ? kHeaderLayer : top_layer;
        if (layer == kHeaderLayer && !tabs) continue;
        for (size_t i = targets_.size(); i-- > 0;) {
            const Target& t = targets_[i];
            if (t.layer == layer && !t.r.intersect(p).empty()) return &t;
        }
    }
    return nullptr;
}

void App::press_button(uint32_t button) {
    if (stack_.empty()) return;
    Input in;
    in.held = in.pressed = in.repeated = in.digital = button;
    handle(in);
    lib::request_redraw();
}

void App::activate(const Target& t, int x, int y) {
    if (t.layer == kFooterLayer) {
        uint32_t b = (uint32_t)t.id;
        if (b & kRight) b = kRight;
        else if (b & kDown) b = kDown;
        press_button(b);
        return;
    }
    if (t.layer == kHeaderLayer) {
        if (t.id != stack_.back()->tab()) {
            sound(Sfx::Tab);
            switch_tab(t.id);
            apply_pending();
        }
        return;
    }
    Screen* top = stack_.back().get();
    if (top->click(t.id, x, y)) {
        apply_pending();
        lib::request_redraw();
    } else if (top->point_at(t.id)) {
        press_button(kCross);
    }
}

void App::pointer(const pal::PointerEvent& e) {
    using Kind = pal::PointerEvent::Kind;
    if (stack_.empty()) return;
    switch (e.kind) {
    case Kind::Wheel: {
        const int notches = std::min(10, e.wheel < 0 ? -e.wheel : e.wheel);
        for (int i = 0; i < notches; ++i) press_button(e.wheel > 0 ? kDown : kUp);
        return;
    }
    case Kind::Cancel: press_ = Press(); return;
    case Kind::Down: {
        press_ = Press();
        press_.down = true;
        press_.secondary = e.secondary;
        press_.touch = e.touch;
        press_.x0 = e.x;
        press_.y0 = press_.anchor_y = e.y;
        if (const Target* t = hit(e.x, e.y)) {
            press_.on_target = true;
            press_.target = *t;
        }
        int pitch = 0;
        if (press_.touch && press_.on_target && press_.target.layer >= 0) {
            if (!press_.target.partial) pitch = press_.target.r.h;
            for (size_t i = 0; !pitch && i < targets_.size(); ++i)
                if (targets_[i].layer == press_.target.layer && !targets_[i].partial) pitch = targets_[i].r.h;
        }
        press_.pitch = std::max(48, pitch ? pitch : 120);
        return;
    }
    case Kind::Up: {
        if (!press_.down) return;
        const Press p = press_;
        press_ = Press();
        if (p.secondary) {
            press_button(kCircle);
            return;
        }
        if (p.dragging || !p.on_target) return;
        const Target* t = hit(e.x, e.y);
        if (!t || t->layer != p.target.layer || t->id != p.target.id) return;
        const Target target = *t;
        activate(target, e.x, e.y);
        return;
    }
    case Kind::Move: {
        if (press_.down) {
            if (!press_.touch || press_.secondary) return;
            constexpr int kSlop = 24;
            if (!press_.dragging) {
                const int dx = e.x - press_.x0, dy = e.y - press_.y0;
                if (dx * dx + dy * dy < kSlop * kSlop) return;
                press_.dragging = true;
            }
            while (e.y - press_.anchor_y >= press_.pitch) {
                press_.anchor_y += press_.pitch;
                press_button(kUp);
            }
            while (press_.anchor_y - e.y >= press_.pitch) {
                press_.anchor_y -= press_.pitch;
                press_button(kDown);
            }
            return;
        }
        if (e.touch) return;
        const Target* t = hit(e.x, e.y);
        if (!t || t->layer < 0 || t->partial) {
            if (!t) hover_layer_ = kFooterLayer - 1;
            return;
        }
        if (t->layer == hover_layer_ && t->id == hover_id_) return;
        hover_layer_ = t->layer;
        hover_id_ = t->id;
        if (stack_.back()->point_at(t->id)) lib::request_redraw();
        return;
    }
    }
}

void App::run() {
    LOG("settings: background %s", ctx_.store.catalog()->config().background.c_str());
    sync_profile();
    open();
    bool toast_visible = false, first_frame_shown = false;
    uint64_t last_progress = 0;
    uint64_t stats_since = ctx_.clock().now_ms(), draw_ms = 0, present_ms = 0, worst_ms = 0;
    int frames = 0;
    uint64_t busy_since = ctx_.clock().now_ms(), slept_ms = 0;
    pacer_.note_activity(ctx_.clock().now_ms());
    bool dim_logged = false;
    uint64_t dimmed_frames_before = 0;
    while (!quit_) {
        if (ctx_.system().exit_requested()) break;
        if (ctx_.clock().now_ms() - busy_since >= 10000) {
            const uint64_t span = ctx_.clock().now_ms() - busy_since;
            LOGD("main thread: busy %d%% of the last %d s%s", (int)(100 - std::min<uint64_t>(100, slept_ms * 100 / span)),
                 (int)(span / 1000), ctx_.system().overlay_shown() ? " (system menu up)" : "");
            busy_since = ctx_.clock().now_ms();
            slept_ms = 0;
        }
        lib::audio::set_muted(ctx_.system().overlay_shown());
        if (ctx_.system().overlay_shown()) {
            input_.read();
            for (pal::PointerEvent e; ctx_.services.input->next_pointer(e);) {}
            ctx_.system().mark("overlay");
            ctx_.clock().sleep_ms(20);
            slept_ms += 20;
            continue;
        }
        const Input in = input_.read();
        lib::fs_calls_take();
        pacer_.set_dim_after_ms((uint64_t)ctx_.store.catalog()->config().idle_dim_minutes * 60000);
        const bool was_dimmed = pacer_.dimmed(ctx_.clock().now_ms());
        bool woke = false;
        if (in.pressed || in.repeated || in.held || in.rx || in.ry || in.lx || in.ly) {
            pacer_.note_activity(ctx_.clock().now_ms());
            woke = was_dimmed;
        }
        const uint64_t frame_start = ctx_.clock().now_ms();
        const bool profiling = lib::log_debug();
        gfx::image_timing_enable(profiling);
        const uint64_t frame_start_us = profiling ? ctx_.clock().now_us() : 0;
        FrameProfile& prof = g_profile[screen_name(*stack_.back())];
        uint64_t mark_us = profiling ? ctx_.clock().now_us() : 0;
        auto lap = [&](Stage s) {
            if (!profiling) return;
            const uint64_t now = ctx_.clock().now_us(), took = now - mark_us;
            prof.sum[s] += took;
            prof.max[s] = std::max(prof.max[s], took);
            mark_us = now;
        };
        ctx_.system().mark("completions");
        const bool worked = lib::run_completions();
        ctx_.system().mark("installed scan");
        store::refresh_installed();
        ctx_.system().mark("ticks");
        for (const std::string& m : ctx_.store.downloads().tick()) toast(m);
        for (const std::string& m : store::installer_tick()) toast(m);
        const bool at_root = stack_.size() == 1 && pending_push_.empty();
        if (const std::string queued = ctx_.store.updater().queue_for_xmb(); !queued.empty() && !at_root) toast(queued);
        download_sounds(ctx_.store.downloads());
        static bool update_offered = false;
        if (!update_offered && at_root && ctx_.store.updater().state() == store::updater::State::Available) {
            update_offered = true;
            offer_update(ctx_);
        }
        static bool update_ready_shown = false;
        if (ctx_.store.updater().state() != store::updater::State::Downloaded) {
            update_ready_shown = false;
        } else if (!update_ready_shown && at_root) {
            update_ready_shown = true;
            show_update_ready(ctx_);
        }
        static uint32_t usb_asked = ~0u;
        if (stack_.size() == 1 && pending_push_.empty() && usb_asked != store::installed_generation() &&
            ctx_.store.catalog() && ctx_.store.catalog()->loaded()) {
            usb_asked = store::installed_generation();
            offer_usb_cleanup(ctx_);
        }
        send_finished_downloads(ctx_);
        lap(kWork);

        bool pointed = false;
        for (pal::PointerEvent e; ctx_.services.input->next_pointer(e);) {
            pacer_.note_activity(ctx_.clock().now_ms());
            if (was_dimmed) {
                woke = true;
                continue;
            }
            pointer(e);
            pointed = true;
        }
        if (woke) {
            LOG("idle: woken by input; %llu frames drawn while dimmed",
                (unsigned long long)(pacer_.dimmed_frames() - dimmed_frames_before));
            dim_logged = false;
            lib::request_redraw();
        } else if (pending_push_.empty()) {
            handle(in);
        } else {
            apply_pending();
        }
        lap(kUpdate);

        const bool toast_now = !toast_.empty() && ctx_.clock().now_ms() < toast_until_;
        bool progress = false;
        const auto update_state = ctx_.store.updater().state();
        const bool updating = update_state == store::updater::State::Checking ||
                              update_state == store::updater::State::Downloading;
        if ((ctx_.store.downloads().active() > 0 || updating) && ctx_.clock().now_ms() - last_progress >= 500) {
            last_progress = ctx_.clock().now_ms();
            progress = true;
        }
        static store::updater::State last_update_state = update_state;
        if (update_state != last_update_state) {
            last_update_state = update_state;
            progress = true;
        }
        const bool input = in.pressed || in.repeated || in.held || in.rx || in.ry || in.lx || in.ly;
        if (input || pointed) ctx_.store.prefetch().note_input();
        static size_t cache_seen = (size_t)-1;
        const auto cache = ctx_.store.prefetch().progress();
        const size_t cache_now = cache.running ? cache.done : (size_t)-2;
        const bool cache_moved = cache_now != cache_seen;
        cache_seen = cache_now;
        bool sampled = false;
        if (diagnostics_mode() != DiagnosticsMode::Off && diagnostics_.due(ctx_.clock().now_ms())) {
            uint64_t download_bps = 0;
            if (ctx_.store.downloads().active() > 0)
                for (const auto& job : ctx_.store.downloads().snapshot())
                    if (job.state == store::JobState::Downloading) download_bps += (uint64_t)job.speed;
            diagnostics_.sample(ctx_.clock().now_ms(), ctx_.display().sink().animation_interval_ms(),
                                ctx_.sensors() ? ctx_.sensors()->read() : pal::Vitals(), ctx_.memory().free_bytes(),
                                download_bps);
            sampled = true;
        }
        bool dirty = input || lib::take_redraw() || worked || sampled || stack_.back()->animating() || tickers_animating() || cache_moved ||
                     toast_now != toast_visible || lib::jobs_in_flight() > 0 || progress;
        static uint64_t last_drawn = 0;
        const bool dim_now = !woke && pacer_.dimmed(ctx_.clock().now_ms());
        if (dim_now && !dim_logged) {
            dim_logged = true;
            dimmed_frames_before = pacer_.dimmed_frames();
            LOG("idle: no input for %llu s; screen dimmed, at most one frame a second",
                (unsigned long long)(pacer_.idle_ms(ctx_.clock().now_ms()) / 1000));
        }
        const int spacing = ctx_.display().sink().animation_interval_ms();
        const bool paced = ctx_.display().sink().gpu();
        const bool moving = stack_.back()->moving() || tickers_animating() || motion_noted();
        int early_ms = 0;
        if (dim_now) {
            if (last_drawn < pacer_.dim_started_ms()) {
                dirty = true;
            } else if (dirty && ctx_.clock().now_ms() - last_drawn < (uint64_t)FramePacer::kDimmedIntervalMs) {
                dirty = false;
                lib::request_redraw();
            }
        } else if (paced) {
            pacer_.set_vblank_ms(spacing);
            const int interval = (input || pointed) && !moving ? pacer_.input_interval_ms() : pacer_.interval_ms(moving);
            const uint64_t since = ctx_.clock().now_ms() - last_drawn;
            if (dirty && interval > 0 && since < (uint64_t)interval) {
                dirty = false;
                early_ms = interval - (int)since;
                lib::request_redraw();
            }
        } else {
            const int interval = spacing > 0 && tickers_animating() ? std::min(spacing, 33) : spacing;
            if (dirty && !input && interval > 0 && ctx_.clock().now_ms() - last_drawn < (uint64_t)interval) {
                dirty = false;
                lib::request_redraw();
            }
        }
        if (ctx_.system().overlay_shown()) dirty = false;
        if (dirty) toast_visible = toast_now;
        if (dirty) {
            last_drawn = ctx_.clock().now_ms();
            const uint64_t t0 = ctx_.clock().now_ms();
            ctx_.system().mark("draw");
            if (profiling) mark_us = ctx_.clock().now_us();
            gfx::draw_stats::begin(profiling);
            if (profiling && !g_fill_traced && in.press(kRight))
                if (pal::DevHooks* dev = ctx_.dev())
                    if (const uint64_t min = dev->fill_trace_min()) {
                        g_fill_traced = gfx::draw_stats::g_trace = true;
                        gfx::draw_stats::g_trace_min = min;
                    }
            const uint64_t draw_start_us = ctx_.clock().now_us();
            if (dim_shown_ != dim_now) ctx_.display().sink().set_resting(dim_now);
            dim_shown_ = dim_now;
            if (dim_now) pacer_.note_dimmed_frame();
            draw();
            const uint64_t draw_us = ctx_.clock().now_us() - draw_start_us;
            diagnostics_.note_frame(draw_us);
            lap(kDraw);
            if (profiling) {
                for (int k = 0; k < gfx::draw_stats::kKinds; ++k) {
                    const auto& part = gfx::draw_stats::g_counters[k];
                    prof.part_sum[k] += part.us;
                    prof.part_max[k] = std::max(prof.part_max[k], part.us);
                    prof.part_calls[k] += part.calls;
                }
                for (int k = 0; k < gfx::draw_stats::kSections; ++k) {
                    const auto& part = gfx::draw_stats::g_sections[k];
                    prof.sec_sum[k] += part.us;
                    prof.sec_max[k] = std::max(prof.sec_max[k], part.us);
                    prof.sec_calls[k] += part.calls;
                }
                prof.blended_px += gfx::draw_stats::g_blended_px;
                prof.solid_px += gfx::draw_stats::g_solid_px;
                gfx::draw_stats::g_trace = false;
                gfx::draw_stats::begin(false);
            }
            const uint64_t t1 = ctx_.clock().now_ms();
            ctx_.display().sink().show();
            lap(kPresent);
            if (!first_frame_shown) {
                first_frame_shown = true;
                lib::startup_step::finish();
                lib::log_set_immediate(false);
            }
            if (paced && !dim_now) {
                std::string change;
                if (moving && pacer_.note_draw(draw_us, change)) LOG("video: %s", change.c_str());
                pacer_.note_shown(ctx_.clock().now_us(), moving);
            }
            ++prof.frames;
            if (profiling) {
                const uint64_t shown = ctx_.clock().now_us();
                static uint64_t last_held_frame = 0;
                const bool held = (in.held & (kUp | kDown | kLeft | kRight)) != 0;
                if (held && last_held_frame && shown - last_held_frame < 1000000) {
                    ++prof.held_frames;
                    prof.held_us += shown - last_held_frame;
                    prof.held_max_gap = std::max(prof.held_max_gap, shown - last_held_frame);
                }
                last_held_frame = held ? shown : 0;
                if (in.pressed || in.repeated) {
                    ++prof.presses;
                    prof.press_sum += shown - frame_start_us;
                    prof.press_max = std::max(prof.press_max, shown - frame_start_us);
                }
            }
            const uint64_t t2 = ctx_.clock().now_ms();
            draw_ms += t1 - t0;
            present_ms += t2 - t1;
            worst_ms = std::max(worst_ms, t1 - t0);
            ++frames;
        } else {
            ctx_.display().sink().idle();
            ctx_.system().mark("sleep");
            const int nap = dim_now ? kDimmedNapMs : early_ms > 0 ? std::min(early_ms, 8) : 8;
            ctx_.clock().sleep_ms(nap);
            slept_ms += nap;
        }
        const uint64_t frame_fs = lib::fs_calls_take();
        ++prof.loops;
        prof.fs_calls += frame_fs;
        if (const uint64_t frame_ms = ctx_.clock().now_ms() - frame_start; frame_ms >= 100)
            LOGD("slow frame: %d ms, %d file-system calls on the UI thread%s (%s)", (int)frame_ms, (int)frame_fs,
                 dirty ? "" : " (nothing drawn)", screen_name(*stack_.back()).c_str());
        static uint64_t next_pacing_report = ctx_.clock().now_ms() + 10000;
        if (paced && ctx_.clock().now_ms() >= next_pacing_report) {
            next_pacing_report = ctx_.clock().now_ms() + 10000;
            LOG("%s", pacer_.take_report().c_str());
        }
        if (ctx_.clock().now_ms() - stats_since >= 20000) {
            if (frames > 0)
                LOGD("frames: %d in 20 s, drawing %.1f ms each (worst %d ms), showing %.1f ms each", frames,
                     (double)draw_ms / frames, (int)worst_ms, (double)present_ms / frames);
            profile_report("20 s");
            stats_since = ctx_.clock().now_ms();
            draw_ms = present_ms = worst_ms = 0;
            frames = 0;
        }
    }
    profile_report("exit");
}

void App::shutdown() {
    pal::System& system = ctx_.system();
    store::Store& store = ctx_.store;
    system.quit_deadline(6000);
    const auto step = [&system](const char* what) {
        system.mark(what);
        LOG("quit: %s", what);
        lib::log_flush();
    };
    step("closing the screens");
    close_all();
    step("stopping the cover cache");
    store.cover_warmer().stop();
    step("stopping the update check");
    store.updater().shutdown();
    store.downloads().request_stop();
    step("cutting off the network");
    lib::http_abort_all();
    step("stopping downloads");
    store.downloads().stop();
    if (system.exit_requested()) LOG("exit requested by the system");
    step("stopping the sound");
    lib::audio::stop();
    step("closing the display");
    system.shutdown();
    step("leaving");
}

}
