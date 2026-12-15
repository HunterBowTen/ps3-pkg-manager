#include "ui/screens/common.h"
#include "core/i18n.h"
#include "store/disc_image.h"

namespace ui {
namespace detail {

const char* box_tag(const Item& item) {
    if (item.disc_image()) return "ISO";
    switch (item.category) {
        case Category::DLC: return "DLC";
        case Category::Demos: return "DEMO";
        case Category::Themes: return "THEME";
        case Category::Avatars: return "AVATAR";
        case Category::Updates: return "UPDATE";
        default: return nullptr;
    }
}

bool has_scores(Category c) {
    return c == Category::Games || c == Category::PS1 || c == Category::PS2 || c == Category::PSP ||
           c == Category::Demos;
}

gfx::Color score_color(int score) {
    static const gfx::Color kBands[] = {gfx::rgb(0xF03E3E), gfx::rgb(0xFFBD3F), gfx::rgb(0x00CE7A)};
    return kBands[store::score_band(score)];
}

int cover_aspect(Category c) { return c == Category::PS2 ? 1418 : 1000; }

BoxStyle box_style(const Context& ctx, const Item& item) {
    switch (item.category) {
    case Category::PS1: return BoxStyle::PS1;
    case Category::PS2: return BoxStyle::PS2;
    case Category::PSP: return BoxStyle::PSP;
    default:
        switch (ctx.content.box(item)) {
            case content::Box::PS1: return BoxStyle::PS1;
            case content::Box::PS2: return BoxStyle::PS2;
            case content::Box::PSP: return BoxStyle::PSP;
            case content::Box::PS3: break;
        }
        return BoxStyle::PS3;
    }
}

bool g_loading = false;
std::string g_search;
uint32_t g_lucky = 0;

namespace {

std::string download_folder(const Context& ctx) {
    const auto& cfg = ctx.store.catalog()->config();
    if (!cfg.download_path.empty()) return cfg.download_path;
    return cfg.download_to_usb ? std::string() : store::console_download_path();
}

bool download_free_space(const Context& ctx, uint64_t& bytes) {
    static std::string dir;
    static uint64_t at = 0, value = 0;
    static bool asked = false, known = false, asking = false;
    const std::string now_dir = download_folder(ctx);
    const uint64_t now = ctx.clock().now_ms();
    if (now_dir != dir) {
        dir = now_dir;
        known = asked = false;
    }
    if (!asking && !dir.empty() && (!asked || now - at >= 3000)) {
        asked = asking = true;
        at = now;
        lib::run_async([asked_dir = dir] {
            uint64_t free_bytes = 0;
            const bool ok = lib::free_space(asked_dir, free_bytes);
            lib::post([asked_dir, free_bytes, ok] {
                asking = false;
                if (asked_dir != dir) return;
                if (known != ok || value != free_bytes) lib::request_redraw();
                known = ok;
                value = free_bytes;
            });
        });
    }
    bytes = value;
    return known;
}

void queue_item(const Context& ctx, const Item& item) {
    uint64_t free_bytes = 0;
    const std::string dir = download_folder(ctx);
    if (item.size && !dir.empty() && lib::free_space(dir, free_bytes)) {
        const std::string path = store::package_path(item);
        const uint64_t saved = path.empty() ? 0 : lib::http_partial_bytes(path);
        const uint64_t need = item.size > saved ? item.size - saved : 0;
        if (free_bytes < need + store::kStorageReserve) {
            open_menu(ctx, item.name, {{N_("Close"), nullptr, [] {}, nullptr}},
                      Tf("Not enough free space for {1}: it needs {2}, {3} is free.",
                         {item.name, lib::format_bytes(need), lib::format_bytes(free_bytes)}));
            return;
        }
    }
    const bool waits = ctx.store.downloads().active() > 0;
    if (!ctx.store.downloads().add(item)) {
        ctx.app.toast(Tf("Could not queue {1}. Check its download destination.", {item.name}));
        return;
    }
    ctx.app.toast(Tf(waits ? N_("Queued {1}") : N_("Downloading {1}"), {item.name}));
}

void get_item_unchecked(const Context& ctx, const Item& item) {
    const auto queue = [item, &ctx = ctx] { queue_item(ctx, item); };
    auto cat = ctx.store.catalog();
    if (cat->config().download_to_usb &&
        !store::resolve_download_destination(cat->config(), store::connected_usb_drives())) {
        choose_usb_drive(ctx, queue);
        return;
    }
    queue();
}

}

FooterNote free_space_note(const Context& ctx, const Item* item) {
    uint64_t free_bytes = 0;
    if (!download_free_space(ctx, free_bytes)) return {};
    FooterNote note;
    note.text = Tf("{1} free", {lib::format_bytes(free_bytes)});
    if (!item || !item->size) return note;
    if (store::is_installed(*item) && !store::update_available(*item)) return note;
    if (file_state(ctx, *item) == store::Downloads::FileState::Complete) return note;
    uint64_t need = item->size;
    if (ctx.store.downloads().contains(item->url))
        for (const auto& job : ctx.store.downloads().snapshot())
            if (job.item.url == item->url) {
                const uint64_t total = job.total ? job.total : item->size;
                need = total > job.done ? total - job.done : 0;
                break;
            }
    note.warn = free_bytes < need + store::kStorageReserve;
    return note;
}

void get_item_direct(const Context& ctx, const Item& item) {
    for (const auto& job : ctx.store.downloads().snapshot()) {
        if (job.item.url == item.url && (job.state == store::JobState::Paused ||
            job.state == store::JobState::Queued || job.state == store::JobState::Downloading)) {
            queue_item(ctx, item);
            return;
        }
    }
    if (ctx.content.in_downloads(item)) {
        confirm(ctx, N_("Already downloading in the XMB"), item.name + "\n" +
            T("The XMB's Download Manager is downloading it in the background. Download it here as well?"),
            N_("Download here too"), [item, &ctx = ctx] { get_item_unchecked(ctx, item); });
        return;
    }
    get_item_unchecked(ctx, item);
}

std::vector<Category> visible_categories(const Context& ctx) {
    std::vector<Category> out;
    const auto cat = ctx.store.catalog();
    if (!cat->loaded()) return out;
    for (Category c : ctx.content.tab_order())
        if (!cat->items(c).empty()) out.push_back(c);
    return out;
}

std::string size_text(uint64_t bytes) { return lib::format_bytes(bytes); }

std::string titles_text(uint64_t n) { return Tn(n, "{1} title", "{1} titles", {lib::format_count(n)}); }

std::string version_text(const Item& item) {
    std::string v = item.version;
    if (v.empty() || v == "?.??") return "";
    if (v.size() > 1 && v[0] == '0' && v[1] != '.') v = v.substr(1);
    return "v" + v;
}

std::string duration_text(double seconds) {
    if (seconds <= 0 || seconds > 360000) return "";
    const int s = (int)seconds;
    char minutes[8];
    snprintf(minutes, sizeof minutes, "%02d", (s % 3600) / 60);
    if (s >= 3600) return Tf("{1} h {2} min", {std::to_string(s / 3600), minutes});
    if (s >= 60) return Tf("{1} min", {std::to_string(s / 60)});
    return Tf("{1} s", {std::to_string(s)});
}

std::string time_left_text(double seconds) {
    const std::string d = duration_text(seconds);
    return d.empty() ? d : Tf("{1} left", {d});
}

namespace {

StatusInfo status_of(const Item& item, const std::vector<store::Job>& jobs) {
    StatusInfo s;
    const std::string install_path = store::installations_pending() ? item_install_path(item, jobs) : std::string();
    if (!install_path.empty() && store::installation_uses_file(install_path)) {
        const auto attention = store::installation_progress(install_path).attention;
        if (attention != store::InstallAttention::ReleaseStalled) {
            s.status = attention == store::InstallAttention::None ? Status::Installing : Status::InstallIssue;
            return s;
        }
    }
    for (const auto& j : jobs) {
        if (j.item.url != item.url) continue;
        if (j.state == store::JobState::Downloading) {
            s.status = Status::Downloading;
            s.progress = j.total ? (float)((double)j.done / (double)j.total) : 0.f;
            return s;
        }
        if (j.state == store::JobState::Paused) {
            s.status = Status::Paused;
            s.progress = j.total ? (float)((double)j.done / (double)j.total) : 0.f;
            return s;
        }
        if (j.state == store::JobState::Queued) {
            s.status = Status::Queued;
            return s;
        }
    }
    if (store::is_installed(item)) s.status = store::update_available(item) ? Status::UpdateAvailable : Status::Installed;
    return s;
}

std::map<std::string, store::Downloads::FileState> g_file_states;

}

store::Downloads::FileState file_state(const Context& ctx, const Item& item) {
    static uint64_t revision = 0, generation = 0;
    const uint64_t current = ctx.store.downloads().revision();
    if (revision != current) {
        g_file_states.clear();
        store::download_files::invalidate();
        revision = current;
    }
    if (generation != store::download_files::generation()) {
        g_file_states.clear();
        generation = store::download_files::generation();
    }
    auto found = g_file_states.find(item.url);
    if (found != g_file_states.end()) return found->second;
    store::Downloads::FileState s;
    if (!store::download_files::lookup(item, s)) return s;
    g_file_states[item.url] = s;
    return s;
}
void forget_file_states() {
    g_file_states.clear();
    store::download_files::invalidate();
}

StatusInfo full_status(const Context& ctx, const Item& item, const std::vector<store::Job>& jobs) {
    gfx::draw_stats::SectionScope timed(gfx::draw_stats::kSecStatus);
    StatusInfo s = status_of(item, jobs);
    const bool update = s.status == Status::UpdateAvailable;
    if (s.status != Status::None && !update) return s;
    content::Backend& backend = ctx.content;
    if (backend.waiting_install(item)) {
        s.status = Status::InXmb;
        return s;
    }
    if (backend.in_downloads(item)) {
        s.status = Status::InXmbDownload;
        return s;
    }
    const auto f = file_state(ctx, item);
    if (f == store::Downloads::FileState::Complete) s.status = item.disc_image() ? Status::Ready : Status::Downloaded;
    else if (f == store::Downloads::FileState::Partial && !update) s.status = Status::Partial;
    return s;
}

bool needs_real_ps3(const Context& ctx, const Item& item) {
    return item.details().console_only && ctx.system().emulated();
}

void draw_real_ps3_shade(Canvas& c, const Rect& r, int radius) {
    c.fill_rounded(r, radius, gfx::with_alpha(gfx::rgb(0x0A0F1C), 150));
    const int px = std::max(16, r.w / 14);
    draw_chip(c, r.x + 12, r.y + 12, T("Real PS3"), gfx::rgb(0x0A0F1C), theme().warning, px);
}

const char* status_label(Status s) {
    switch (s) {
        case Status::Installed: return T("Installed");
        case Status::UpdateAvailable: return T("Update available");
        case Status::Installing: return T("Installing");
        case Status::InstallIssue: return T("Install needs attention");
        case Status::Downloaded: return T("Downloaded");
        case Status::InXmb: return T("Install from the XMB");
        case Status::InXmbDownload: return T("Downloading in the XMB");
        case Status::Partial: return T("Partly downloaded");
        case Status::Queued: return T("Queued");
        case Status::Downloading: return T("Downloading");
        case Status::Paused: return T("Paused");
        case Status::Ready: return T("Ready to play");
        default: return "";
    }
}

bool ready_to_play(const Context& ctx, const Item& item) {
    return item.disc_image() && file_state(ctx, item) == store::Downloads::FileState::Complete;
}

void play_disc_image(const Context& ctx, const Item& item) {
    if (ctx.system().emulated()) {
        const std::string path = store::located_image(item);
        open_menu(ctx, T("Play"), {{N_("Close"), nullptr, [] {}, nullptr}},
                  store::image_parts(path).size() > 1
                      ? Tf("RPCS3 cannot play an image split into parts. Join the parts of {1} into one file on "
                           "your computer first.", {path})
                      : Tf("In RPCS3, add {1} to the game list from the File menu, then start it there.", {path}));
        return;
    }
    ctx.app.toast(Tf("Mounting {1}...", {item.name}));
    const std::string path = store::located_image(item);
    lib::run_async([item, path, &ctx = ctx] {
        const store::InstallResult r = ctx.content.play_disc(path, item);
        lib::post([r, &ctx = ctx] {
            if (!r.ok) {
                open_menu(ctx, T("Play"), {{N_("Close"), nullptr, [] {}, nullptr}}, T(r.message));
                return;
            }
            std::string text = T(r.message);
            std::vector<MenuItem> items;
            MenuItem leave{N_("Quit"), nullptr, [&ctx = ctx] { ctx.app.quit(); }, nullptr};
            if (ctx.store.downloads().active() > 0) {
                text += std::string("\n") +
                        T("Quitting pauses the downloads: they continue the next time you open PKG Manager.");
                items.push_back({N_("Stay"), nullptr, [] {}, nullptr});
                items.push_back(std::move(leave));
            } else {
                items.push_back(std::move(leave));
                items.push_back({N_("Stay"), nullptr, [] {}, nullptr});
            }
            open_menu(ctx, T("Play"), std::move(items), text);
        });
    });
}

std::string install_progress_text(const store::InstallTaskProgress& progress) {
    switch (progress.attention) {
        case store::InstallAttention::VerificationStalled: return T("Downloaded - installation not verified; PKG kept");
        case store::InstallAttention::ReleaseStalled: return T("Installed - install task not released; PKG kept");
        case store::InstallAttention::FailedTaskHeld: return T("Downloaded - installation failed; task not released; PKG kept");
        default: break;
    }
    if (progress.state == store::InstallTaskState::Complete) return T("Installed");
    if (progress.message == "Finalizing installation...") return T(progress.message);
    if (progress.percent < 0) return T(progress.state == store::InstallTaskState::Unknown ? N_("Checking installation...") : N_("Preparing installation..."));
    const std::string percent = std::to_string(progress.percent);
    if (!progress.total) return Tf("Installing {1}%", {percent});
    return Tf("Installing {1}% - {2} of {3}",
              {percent, lib::format_bytes(std::min(progress.done, progress.total)), lib::format_bytes(progress.total)});
}

std::string item_install_path(const Item& item, const std::vector<store::Job>& jobs) {
    const std::string path = store::package_path(item);
    if (store::installation_uses_file(path)) return path;
    for (const auto& job : jobs)
        if (job.item.title_id == item.title_id && store::installation_uses_file(job.path)) return job.path;
    return path;
}

Color status_color(Status s) {
    const Theme& t = theme();
    switch (s) {
        case Status::Installed:
        case Status::Ready: return t.success;
        case Status::UpdateAvailable:
        case Status::InstallIssue:
        case Status::Downloaded: return t.warning;
        case Status::Partial: return gfx::rgb(0xE59A5C);
        case Status::Paused: return t.muted;
        default: return t.accent;
    }
}

bool badge_shown(Status s) { return s != Status::None && s != Status::Downloading; }

void draw_badge(Canvas& c, int cx, int cy, int r, Status s) {
    if (!badge_shown(s)) return;
    const Color col = status_color(s);
    c.fill_circle(cx, cy, r + 3, gfx::rgb(0x0A0F1C));
    c.fill_circle(cx, cy, r, col);
    const Color ink = gfx::rgb(0x0A0F1C);
    const float th = std::max(2.f, r / 4.f);
    if (s == Status::Installed) {
        c.line(cx - r * 0.45f, cy + r * 0.02f, cx - r * 0.1f, cy + r * 0.38f, th, ink);
        c.line(cx - r * 0.1f, cy + r * 0.38f, cx + r * 0.5f, cy - r * 0.35f, th, ink);
    } else if (s == Status::UpdateAvailable) {
        c.line(cx, cy + r * 0.45f, cx, cy - r * 0.35f, th, ink);
        c.line(cx - r * 0.35f, cy, cx, cy - r * 0.38f, th, ink);
        c.line(cx + r * 0.35f, cy, cx, cy - r * 0.38f, th, ink);
    } else if (s == Status::Downloaded) {
        c.line(cx, cy - r * 0.5f, cx, cy + r * 0.3f, th, ink);
        c.line(cx - r * 0.35f, cy, cx, cy + r * 0.35f, th, ink);
        c.line(cx + r * 0.35f, cy, cx, cy + r * 0.35f, th, ink);
    } else if (s == Status::Ready) {
        c.line(cx - r * 0.22f, cy - r * 0.42f, cx + r * 0.45f, cy, th, ink);
        c.line(cx + r * 0.45f, cy, cx - r * 0.22f, cy + r * 0.42f, th, ink);
        c.line(cx - r * 0.22f, cy + r * 0.42f, cx - r * 0.22f, cy - r * 0.42f, th, ink);
    } else if (s == Status::Paused) {
        c.fill({cx - (int)(r * 0.32f), cy - (int)(r * 0.4f), std::max(2, (int)(r * 0.22f)), (int)(r * 0.8f)}, ink);
        c.fill({cx + (int)(r * 0.1f), cy - (int)(r * 0.4f), std::max(2, (int)(r * 0.22f)), (int)(r * 0.8f)}, ink);
    } else {
        for (int i = -1; i <= 1; ++i) c.fill_circle(cx + (int)(i * r * 0.42f), cy, std::max(2, r / 6), ink);
    }
}

void draw_disc_badge(Canvas& c, int cx, int cy, int r) {
    const Color ink = gfx::rgb(0x0A0F1C);
    c.fill_circle(cx, cy, r + 3, ink);
    c.fill_circle(cx, cy, r, gfx::rgb(0xD9DEE7));
    c.stroke_circle(cx, cy, std::max(3, r * 7 / 10), std::max(1, r / 10), gfx::rgb(0xA9B2C2));
    c.fill_circle(cx, cy, std::max(3, r * 2 / 5), gfx::rgb(0x8B95A8));
    c.fill_circle(cx, cy, std::max(2, r / 5), ink);
    c.line(cx + r * 0.35f, cy - r * 0.62f, cx + r * 0.62f, cy - r * 0.35f, std::max(1.5f, r / 7.f), gfx::rgb(0xFFFFFF));
}

void draw_badges(Canvas& c, int cx, int cy, int r, Status s, bool disc_image) {
    draw_badge(c, cx, cy, r, s);
    if (disc_image) draw_disc_badge(c, badge_shown(s) ? cx - 2 * r - 10 : cx, cy, r);
}

std::string score_short(const Item& it) {
    const store::Score& sc = it.score;
    if (!has_scores(it.category)) return "";
    if (sc.critic) return "Metacritic " + std::to_string(sc.critic);
    if (sc.user) return Tf("Users {1}", {std::to_string(sc.user)});
    return "";
}
gfx::Color score_short_color(const Item& it) {
    const store::Score& sc = it.score;
    const int v = sc.critic ? sc.critic : sc.user;
    return has_scores(it.category) && v ? score_color(v) : 0;
}

}
}
