#include "ui/screens/common.h"
#include "ui/sound.h"

#include <algorithm>

#include "core/i18n.h"
#include "store/disc_image.h"

namespace ui {
using namespace detail;

namespace {

struct Row {
    Item item;
    bool from_job = false;
    bool waiting_xmb = false;
    store::Job job;
    store::Downloads::FileState file = store::Downloads::FileState::None;
    std::string path;
    uint64_t size = 0;
};

class DownloadsScreen : public Screen {
public:
    DownloadsScreen(const Context& context, int tab) : Screen(context), tab_(tab) { scan(); }

    int tab() const override { return tab_; }
    bool animating() const override { return ctx.store.downloads().active() > 0; }
    void resumed() override { sizes_.clear(); scan(); }

    std::vector<Hint> hints() const override {
        if (rows_.empty()) return {{kCircle, N_("Back")}};
        std::vector<Hint> h = {{kCircle, N_("Back")}, {kSelect, N_("Top")}, {kTriangle, N_("Clear finished")}};
        if (ready_ > 1) h.push_back({kStart, N_("Install all")});
        const Row r = rows_[nav_.index];
        if (r.waiting_xmb) {
            h.push_back({kCross, N_("How to install")});
            return h;
        }
        const bool running = r.from_job &&
                             (r.job.state == store::JobState::Queued || r.job.state == store::JobState::Downloading);
        const bool paused = r.from_job && r.job.state == store::JobState::Paused;
        if (running || paused) h.push_back({kCross, paused ? N_("Resume") : N_("Pause")});
        const std::string package = r.from_job ? r.job.path : r.path;
        const bool installing = store::installation_uses_file(package);
        const auto install = store::installation_progress(package);
        if (running || paused) h.push_back({kSquare, N_("Stop")});
        else if (!r.path.empty() && r.item.disc_image()) h.push_back({kSquare, N_("Delete files")});
        else if (!r.path.empty() && !installing) h.push_back({kSquare, N_("Delete file")});
        if (r.from_job && (r.job.state == store::JobState::Queued || paused)) {
            h.push_back({kR2, N_("Move down")});
            h.push_back({kL2, N_("Move up")});
        }
        if (installing && install.attention != store::InstallAttention::None) h.push_back({kCross, N_("Resolve")});
        if (running || paused || installing) return h;
        const bool installed = install.state == store::InstallTaskState::Complete ||
                               (r.from_job && r.job.install_state == store::DownloadInstallState::Installed);
        if (r.file == store::Downloads::FileState::Complete && r.item.disc_image())
            h.push_back({kCross, N_("Play")});
        else if (r.file == store::Downloads::FileState::Complete)
            h.push_back({kCross, !installed && ctx.content.on_fat32_drive(package) ? N_("How to install") : install_label(ctx, installed)});
        else if (r.file == store::Downloads::FileState::Partial && !r.item.url.empty()) h.push_back({kCross, N_("Continue")});
        else if (r.from_job && (r.job.state == store::JobState::Failed || r.job.state == store::JobState::Cancelled) &&
                 !r.item.url.empty()) h.push_back({kCross, N_("Retry")});
        return h;
    }

    bool point_at(int id) override {
        if (id < 0 || id >= (int)rows_.size()) return false;
        nav_.index = id;
        nav_.clamp((int)rows_.size(), ctx.metrics.download_rows);
        return true;
    }

    void update(const Input& in) override {
        if (in.press(kCircle)) {
            ctx.app.switch_tab(0);
            return;
        }
        if (in.press(kTriangle)) {
            std::vector<std::string> files;
            for (const auto& row : rows_)
                if (!row.from_job && !row.waiting_xmb && !row.path.empty()) files.push_back(row.path);
            ctx.store.downloads().clear_finished(files);
            scan();
            return;
        }
        if (ctx.clock().now_ms() - scanned_at_ > 1500 || scanned_revision_ != ctx.store.downloads().revision()) scan();
        if (in.press(kSelect)) { nav_.index = nav_.top = 0; return; }
        if (rows_.empty()) return;
        if (in.press(kStart) && ready_ > 1) {
            install_all();
            return;
        }
        nav_.update(in, (int)rows_.size(), ctx.metrics.download_rows, false);
        const Row r = rows_[nav_.index];
        if (r.waiting_xmb) {
            if (in.press(kCross)) show_install_help(ctx, r.item);
            return;
        }
        const bool running = r.from_job &&
                             (r.job.state == store::JobState::Queued || r.job.state == store::JobState::Downloading);
        const bool paused = r.from_job && r.job.state == store::JobState::Paused;
        if (r.from_job && (r.job.state == store::JobState::Queued || paused) && (in.repeat(kL2) || in.repeat(kR2))) {
            if (ctx.store.downloads().move(r.item.url, in.repeat(kL2) ? -1 : 1)) {
                sound(Sfx::Move);
                scan();
            }
            return;
        }
        if (in.press(kSquare)) {
            if (running || paused) {
                ctx.store.downloads().cancel(r.item.url);
            } else if (!r.path.empty()) {
                const std::string path = r.path;
                confirm(ctx, r.item.disc_image() ? N_("Delete this disc image?") : N_("Delete this file?"),
                        r.item.disc_image() ? Tf("{1}\nIts parts, key and cover are deleted with it.", {path}) : path,
                        N_("Delete"), [this, path, &ctx = ctx] {
                    std::string problem;
                    if (!store::delete_downloaded_package(path, problem)) { ctx.app.toast(problem); return; }
                    sizes_.clear();
                    forget_file_states();
                    ctx.app.toast(N_("Download files deleted."));
                    scan();
                });
            }
        }
        if (in.press(kCross)) {
            const std::string package = r.from_job ? r.job.path : r.path;
            std::string problem;
            if (paused || running) {
                if (!paused) ctx.store.downloads().pause(r.item.url);
                else if (!ctx.store.downloads().resume(r.item.url, &problem)) ctx.app.toast(problem);
                scan();
            } else if (store::installation_uses_file(package)) {
                open_install_recovery(ctx, package, r.item.name);
            } else if (r.file == store::Downloads::FileState::Complete && r.item.disc_image()) {
                play_disc_image(ctx, r.item);
            } else if (r.file == store::Downloads::FileState::Complete) {
                run_install(ctx, r.path, r.item);
            } else if (!r.item.url.empty() && (r.file == store::Downloads::FileState::Partial ||
                       (r.from_job && (r.job.state == store::JobState::Failed || r.job.state == store::JobState::Cancelled)))) {
                if (r.from_job && r.job.state != store::JobState::Done) {
                    if (!ctx.store.downloads().resume(r.item.url, &problem)) ctx.app.toast(problem);
                } else if (!ctx.store.downloads().add(r.item)) {
                    ctx.app.toast(Tf("Could not queue {1}. Check its download destination.", {r.item.name}));
                }
                scan();
            }
        }
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Metrics& m = ctx.metrics;
        const int visible = m.download_rows, row_h = m.download_row_h;
        const int tw = gfx::draw_text(c, Face::SansBold, 40, m.margin_x, m.content_top, T("Downloads"), t.text);
        const std::string place = !ctx.content.caps().usb_destination ? store::console_download_path()
                                  : T(ctx.store.catalog()->config().download_to_usb ? N_("USB drive") : "Console");
        const std::string where = Tf("Saving to: {1}", {place}) +
                                  (space_text_.empty() ? "" : "  \xC2\xB7  " + space_text_);
        gfx::draw_text(c, Face::Sans, m.small_px, m.margin_x + tw + 24, m.content_top + 14,
                       gfx::ellipsize(Face::Sans, m.small_px, where, m.content_w - tw - 40), t.faint);
        if (rows_.empty()) {
            const int top = m.content_top + 90;
            draw_message(c, m, {0, top, c.width(), m.footer_top - 56 - top}, N_("Nothing downloaded yet"),
                         N_("Open a title and choose Download. Downloads can be paused, resumed and stopped, and they "
                         "continue where they stopped."));
            return;
        }
        const auto jobs = ctx.store.downloads().snapshot();
        std::map<uint64_t, int> queue_pos;
        int waiting = 0;
        for (const auto& j : jobs)
            if (j.state == store::JobState::Queued && !j.retry_at_ms) queue_pos[j.id] = ++waiting;
        int y = m.downloads_top;
        for (int i = nav_.top; i < std::min((int)rows_.size(), nav_.top + visible); ++i) {
            Row r = rows_[i];
            if (r.from_job)
                for (const auto& j : jobs)
                    if (j.id == r.job.id) r.job = j;
            const bool on = i == nav_.index;
            const Rect row{m.margin_x, y, m.content_w - 30, row_h - 16};
            ctx.app.add_target(row, i);
            const bool classic = style().classic;
            int bh = row.h - 20, bw = bh * 1000 / 1255;
            if (classic) {
                c.fill_rounded(row, 16, on ? t.surface_hi : gfx::with_alpha(t.surface, 200));
                if (on) c.stroke_rounded({row.x - 4, row.y - 4, row.w + 8, row.h + 8}, 19, 3, t.focus);
                draw_game_box(c, {row.x + 24, row.y + 10, bw, bh}, store::cover_source(r.item), r.item.name,
                              box_style(ctx, r.item), false, box_tag(r.item));
            } else {
                c.fill_rounded(row, 12, on ? t.surface_hi : gfx::with_alpha(t.surface, 200));
                if (on) draw_focus_ring(c, row, 12);
                bw = bh;
                draw_cover(c, {row.x + 20, row.y + 10, bw, bh}, store::cover_source(r.item), r.item.name, 0, 0, true, nullptr,
                           r.item.category == Category::Homebrew ? &r.item.details().homebrew_category : nullptr);
            }
            const int tx = row.x + 24 + bw + 32, tw = row.w - (tx - row.x) - 40;
            const int idw = gfx::text_width(Face::Sans, m.small_px, r.item.title_id);
            draw_ticker(c, Face::SansBold, 30, tx, row.y + 20, tw - idw - 30, r.item.name, t.text, on);
            gfx::draw_text(c, Face::Sans, m.small_px, tx + tw - idw, row.y + 28, r.item.title_id, t.faint);
            std::string state;
            Color state_color = t.muted;
            float progress = -1;
            if (r.waiting_xmb) {
                const char* emulator_waiting = ctx.content.strings().emulator_waiting;
                state = ctx.system().emulated() && emulator_waiting
                            ? T(emulator_waiting)
                            : T("Waiting in XMB - Package Manager > PlayStation Network Content");
                state_color = t.warning;
            } else if (r.from_job) {
                const auto& j = r.job;
                switch (j.state) {
                    case store::JobState::Queued: {
                        if (j.retry_at_ms) {
                            const uint64_t now = ctx.clock().now_ms();
                            const double left = j.retry_at_ms > now ? (double)(j.retry_at_ms - now + 999) / 1000 : 1;
                            progress = j.total ? (float)((double)j.done / j.total) : 0.f;
                            state = Tf("Retry {1} of {2} in {3}",
                                       {std::to_string(j.retries), std::to_string(store::kMaxRetries), duration_text(left)});
                            if (!j.message.empty()) state += "  \xC2\xB7  " + store::job_message(j);
                            state_color = t.warning;
                            break;
                        }
                        auto p = queue_pos.find(j.id);
                        state = p != queue_pos.end() && p->second > 1 ? Tf("Waiting \xC2\xB7 #{1}", {std::to_string(p->second)})
                                                                      : std::string(T("Waiting \xC2\xB7 next"));
                        break;
                    }
                    case store::JobState::Downloading:
                        progress = j.total ? (float)((double)j.done / j.total) : 0.f;
                        if (j.unpacking) {
                            state = Tf("Unpacking {1}%", {std::to_string((int)(progress * 100))});
                            state_color = t.accent;
                            break;
                        }
                        state = (j.total ? std::to_string((int)(progress * 100)) + "%  \xC2\xB7  " : std::string()) +
                                Tf("{1} of {2}", {lib::format_bytes(j.done), lib::format_bytes(j.total)});
                        if (j.speed > 0)
                            state += "  \xC2\xB7  " + lib::format_bytes((uint64_t)j.speed) + "/s  \xC2\xB7  " +
                                     time_left_text((double)(j.total - j.done) / j.speed);
                        state_color = t.accent;
                        break;
                    case store::JobState::Paused:
                        progress = j.total ? (float)((double)j.done / j.total) : 0.f;
                        state = std::string(T("Paused")) + "  \xC2\xB7  " +
                                (j.total ? Tf("{1} of {2}", {lib::format_bytes(j.done), lib::format_bytes(j.total)})
                                         : lib::format_bytes(j.done));
                        state_color = t.muted;
                        if (!j.message.empty() && j.message != "Paused.") {
                            state += "  \xC2\xB7  " + store::job_message(j);
                            state_color = t.warning;
                        }
                        break;
                    case store::JobState::Done: {
                        const auto install = store::installation_progress(j.path);
                        const bool held = store::installation_uses_file(j.path);
                        state_color = t.success;
                        if (held && install.attention != store::InstallAttention::None) {
                            state = install_progress_text(install);
                            state_color = t.warning;
                        } else if (held && install.state != store::InstallTaskState::Failed) {
                            state = install_progress_text(install);
                            state_color = t.accent;
                            progress = std::max(0, install.percent) / 100.f;
                        } else if (j.install_state == store::DownloadInstallState::Failed || held) {
                            state = T("Downloaded - installation failed; PKG kept");
                            state_color = t.warning;
                        } else if (j.install_state == store::DownloadInstallState::Unverified) {
                            state = T("Downloaded - installation not verified; PKG kept");
                            state_color = t.warning;
                        } else if (j.install_state == store::DownloadInstallState::Installed) {
                            state = T("Installed");
                        } else if (j.install_state == store::DownloadInstallState::Installing) {
                            state = T("Installing");
                            state_color = t.accent;
                        } else if (j.item.disc_image()) {
                            const uint64_t size = store::image_size(j.path);
                            state = std::string(T("Ready to play")) +
                                    (size ? "  \xC2\xB7  " + lib::format_bytes(size) : std::string());
                            if (!j.message.empty()) {
                                state += "  \xC2\xB7  " + store::job_message(j);
                                state_color = t.warning;
                            }
                        } else {
                            const uint64_t size = j.total ? j.total : r.size;
                            state = std::string(T(ctx.content.caps().installs ? N_("Ready to install") : N_("Downloaded"))) +
                                    (size ? "  \xC2\xB7  " + lib::format_bytes(size) : std::string());
                            state_color = ctx.content.caps().installs ? t.warning : t.success;
                        }
                        break;
                    }
                    case store::JobState::Failed: state = Tf("Download failed: {1}", {store::job_message(j)}); state_color = t.error; break;
                    case store::JobState::Cancelled: state = store::job_message(j); break;
                }
            } else if (r.file == store::Downloads::FileState::Complete && r.item.disc_image()) {
                state = std::string(T("Ready to play")) + "  \xC2\xB7  " + lib::format_bytes(r.size);
                state_color = t.success;
            } else if (r.file == store::Downloads::FileState::Complete) {
                state = std::string(T(ctx.content.caps().installs ? N_("Ready to install") : N_("Downloaded"))) +
                        "  \xC2\xB7  " +
                        lib::format_bytes(r.size);
                state_color = ctx.content.caps().installs ? t.warning : t.success;
                const auto install = store::installation_progress(r.path);
                const bool held = store::installation_uses_file(r.path);
                if (held && install.attention != store::InstallAttention::None) state = install_progress_text(install);
                else if (install.state == store::InstallTaskState::Failed) state = T("Downloaded - installation failed; PKG kept");
                else if (install.state == store::InstallTaskState::Complete || held) {
                    state = install_progress_text(install);
                    if (held) progress = std::max(0, install.percent) / 100.f;
                    state_color = held ? t.accent : t.success;
                } else if (!install.message.empty()) {
                    state = T("Downloaded - installation not verified; PKG kept");
                }
            } else {
                state = std::string(T("Partly downloaded")) + "  \xC2\xB7  " + lib::format_bytes(r.size);
                if (r.item.url.empty()) state += std::string(" ") + T("(not in your content lists, cannot continue)");
                state_color = gfx::rgb(0xE59A5C);
            }
            if (ctx.content.caps().licenses && ctx.content.license_missing(r.item.rap)) {
                state += std::string(" - ") + T("licence missing from list");
                state_color = t.warning;
            }
            if (ctx.content.caps().usb_destination)
                state = download_location_name(r.from_job ? r.job.path : r.path) + "  \xC2\xB7  " + state;
            gfx::draw_text(c, Face::SansSemiBold, m.small_px, tx, row.y + 68, gfx::ellipsize(Face::SansSemiBold, m.small_px, state, tw),
                           state_color);
            if (progress >= 0) draw_progress(c, {tx, row.bottom() - 24, tw, 10}, progress);
            y += row_h;
        }
        draw_scrollbar(c, {m.right + 6, m.downloads_top, 6, visible * row_h - 16}, nav_.top, visible, (int)rows_.size());
    }

private:
    bool ready(const Row& r) const {
        if (!ctx.content.caps().installs || r.waiting_xmb || r.path.empty() || r.item.disc_image()) return false;
        if (r.file != store::Downloads::FileState::Complete) return false;
        if (r.from_job && (r.job.state != store::JobState::Done ||
                           r.job.install_state == store::DownloadInstallState::Installed))
            return false;
        if (store::installation_uses_file(r.path)) return false;
        if (store::installation_progress(r.path).state == store::InstallTaskState::Complete) return false;
        if (ctx.content.caps().copy_from_ext_drives && lib::usb_ext::handles(r.path)) return false;
        if (ctx.content.on_fat32_drive(r.path)) return false;
        return !store::is_installed(r.item) || store::update_available(r.item);
    }

    void install_all() {
        int sent = 0;
        std::string failed;
        Item last;
        for (const Row& r : rows_) {
            if (!ready(r)) continue;
            const auto result = store::install_local(r.path, r.item);
            if (result.ok) {
                ++sent;
                last = r.item;
            } else if (failed.empty()) {
                failed = result.message;
            }
        }
        forget_file_states();
        scan();
        if (!sent) {
            ctx.app.toast(failed);
            return;
        }
        std::string told = Tf("Packages sent to the installer: {1}", {std::to_string(sent)});
        if (!failed.empty()) told += "\n" + failed;
        if (sent > 1) last.name = titles_text(sent);
        if (ctx.content.caps().pending_tasks) show_install_help(ctx, last, told);
        else ctx.app.toast(told);
    }

    static std::string row_key(const Row& row) {
        std::string path = row.from_job ? row.job.path : row.path;
        if (lib::ends_with(path, ".part")) path.resize(path.size() - strlen(".part"));
        return path;
    }

    struct JobFiles {
        bool exists = false, part = false;
        store::Downloads::FileState state = store::Downloads::FileState::None;
    };
    struct FolderFile {
        std::string dir, name;
        uint64_t size = 0;
        bool is_package = false;
        bool finished_exists = false;
        bool image = false;
    };
    struct ScanData {
        uint64_t revision = 0;
        std::vector<store::Job> jobs;
        std::vector<JobFiles> job_files;
        std::string dir, space_text;
        std::vector<FolderFile> files;
        std::map<std::string, uint64_t> sizes;
        std::vector<content::PendingInstall> pending;
    };

    static ScanData read_disk(const Context& ctx, ScanData d, const std::string& console) {
        for (const auto& j : d.jobs) {
            JobFiles f;
            const bool done = j.state == store::JobState::Done;
            const bool stopped = j.state == store::JobState::Cancelled || j.state == store::JobState::Failed ||
                                 j.state == store::JobState::Paused;
            if ((done || stopped) && j.item.disc_image()) {
                f.exists = store::image_exists(j.path);
                if (f.exists) f.state = store::Downloads::FileState::Complete;
                else if (stopped)
                    f.part = store::image_partial(j.path);
            } else if (done || stopped) {
                f.exists = lib::file_exists(j.path);
                if (f.exists) f.state = store::Downloads::file_state(j.item, j.path);
                else if (stopped)
                    f.part = lib::file_exists(j.path + ".part");
            }
            d.job_files.push_back(f);
        }
        uint64_t free_bytes = 0;
        const bool missing = !d.dir.empty() && !store::destination_available(d.dir);
        d.space_text = d.dir.empty() ? ""
                       : missing     ? Tf("{1} is not connected", {store::destination_label(d.dir)})
                       : lib::free_space(d.dir, free_bytes) ? Tf("{1} free", {lib::format_bytes(free_bytes)})
                                                            : std::string(T("free space not reported"));
        if (!d.dir.empty() && d.dir != console && lib::free_space(console, free_bytes))
            d.space_text += "  \xC2\xB7  " + Tf("console {1} free", {lib::format_bytes(free_bytes)});
        std::vector<std::string> dirs;
        auto add_dir = [&](std::string dir) {
            if (dir.empty()) return;
            if (!lib::ends_with(dir, "/")) dir += "/";
            if (std::find(dirs.begin(), dirs.end(), dir) == dirs.end()) dirs.push_back(dir);
        };
        if (!missing) add_dir(d.dir);
        add_dir(console);
        for (const auto& slot : ctx.storage().removable_roots())
            if (store::destination_available(slot + "/")) add_dir(slot);
        for (const std::string& dir : dirs) {
        std::vector<lib::DirEntry> entries;
        lib::list_dir(dir, entries, false);
        std::sort(entries.begin(), entries.end(), [](const lib::DirEntry& a, const lib::DirEntry& b) {
            return lib::natural_less(lib::lower(a.name), lib::lower(b.name));
        });
        for (const auto& e : entries) {
            if (e.is_dir) continue;
            const bool finished = lib::ends_with(e.name, ".pkg");
            const bool partial = lib::ends_with(e.name, ".pkg.part");
            if (!finished && !partial) continue;
            if (!store::own_package_file_name(e.name)) continue;
            FolderFile f;
            f.dir = dir;
            f.name = e.name;
            const std::string path = lib::join_path(dir, e.name);
            auto known = d.sizes.find(path);
            if (known == d.sizes.end()) known = d.sizes.emplace(path, lib::file_size(path)).first;
            f.size = known->second;
            if (finished) f.is_package = store::is_package_file(path);
            else f.finished_exists = lib::file_exists(path.substr(0, path.rfind(".pkg") + 4));
            d.files.push_back(std::move(f));
        }
        }
        std::vector<std::string> image_dirs;
        for (const std::string& dir : dirs) {
            const std::string images =
                lib::join_path(store::image_root(dir), store::image_folder(Category::Games)) + "/";
            if (std::find(image_dirs.begin(), image_dirs.end(), images) != image_dirs.end()) continue;
            image_dirs.push_back(images);
            std::vector<lib::DirEntry> entries;
            if (!lib::list_dir(images, entries, false)) continue;
            for (const auto& e : entries) {
                const std::string lower = lib::lower(e.name);
                if (e.is_dir || !(lib::ends_with(lower, ".iso") || lib::ends_with(lower, ".iso.0"))) continue;
                FolderFile f;
                f.dir = images;
                f.name = lib::ends_with(lower, ".0") ? e.name.substr(0, e.name.size() - 2) : e.name;
                f.image = true;
                f.size = store::image_size(lib::join_path(images, f.name));
                d.files.push_back(std::move(f));
            }
        }
        d.pending = ctx.content.pending_installs();
        return d;
    }

    void scan() {
        if (scanning_) {
            rescan_ = true;
            return;
        }
        scanning_ = true;
        scanned_at_ = ctx.clock().now_ms();
        ScanData d;
        d.revision = ctx.store.downloads().revision();
        d.jobs = ctx.store.downloads().snapshot();
        d.dir = ctx.store.catalog()->config().download_path;
        d.sizes = sizes_;
        const std::string console = store::console_download_path();
        lib::async<ScanData>(
            token_, [d = std::move(d), console, &ctx = ctx]() mutable { return read_disk(ctx, std::move(d), console); },
            [this](ScanData& data) {
                scanning_ = false;
                apply(data);
                lib::request_redraw();
                if (rescan_) {
                    rescan_ = false;
                    scan();
                }
            });
    }

    void index_catalog() {
        const auto cat = ctx.store.catalog();
        const std::string folder = cat ? cat->config().download_path : std::string();
        if (cat && cat == indexed_.lock() && folder == indexed_folder_) return;
        indexed_ = cat;
        indexed_folder_ = folder;
        by_path_.clear();
        by_content_.clear();
        by_image_name_.clear();
        for (int c = 0; c < (int)Category::Count; ++c)
            for (const auto& it : cat->items((Category)c)) {
                by_path_[store::package_path(it)] = &it;
                if (it.disc_image()) by_image_name_[lib::file_name(store::package_path(it))] = &it;
                if (!it.content_id.empty()) by_content_[it.content_id] = &it;
            }
    }

    void apply(ScanData& d) {
        forget_file_states();
        index_catalog();
        sizes_ = std::move(d.sizes);
        space_text_ = d.space_text;
        const int old_index = nav_.index, old_top = nav_.top;
        const std::string keep = rows_.empty() ? "" : row_key(rows_[std::clamp(nav_.index, 0, (int)rows_.size() - 1)]);
        rows_.clear();
        std::set<std::string> paths;
        for (size_t i = 0; i < d.jobs.size(); ++i) {
            const store::Job& j = d.jobs[i];
            const JobFiles& f = d.job_files[i];
            Row r;
            r.item = j.item;
            r.from_job = true;
            r.job = j;
            if (j.state == store::JobState::Done) {
                if (!f.exists) continue;
                r.file = f.state;
                r.path = j.path;
            } else if (j.state == store::JobState::Cancelled || j.state == store::JobState::Failed || j.state == store::JobState::Paused) {
                if (f.exists) {
                    r.file = f.state; r.path = j.path;
                } else if (f.part) {
                    r.file = store::Downloads::FileState::Partial;
                    r.path = j.item.disc_image() ? j.path : j.path + ".part";
                }
            }
            paths.insert(j.path);
            rows_.push_back(std::move(r));
        }
        std::stable_partition(rows_.begin(), rows_.end(), [](const Row& row) {
            return row.job.state == store::JobState::Downloading || row.job.state == store::JobState::Queued ||
                   row.job.state == store::JobState::Paused;
        });
        for (const auto& f : d.files) {
            if (f.image) {
                const std::string path = lib::join_path(f.dir, f.name);
                const auto found = by_image_name_.find(f.name);
                if (paths.count(path) || found == by_image_name_.end()) continue;
                paths.insert(path);
                Row r;
                r.file = store::Downloads::FileState::Complete;
                r.path = path;
                r.size = f.size;
                r.item = *found->second;
                if (ctx.store.downloads().file_cleared(r.path, r.size)) continue;
                rows_.push_back(std::move(r));
                continue;
            }
            std::string pkg = lib::join_path(f.dir, f.name);
            store::Downloads::FileState state = store::Downloads::FileState::Complete;
            if (!lib::ends_with(f.name, ".pkg")) {
                state = store::Downloads::FileState::Partial;
                pkg = pkg.substr(0, pkg.rfind(".pkg") + 4);
            }
            if (paths.count(pkg)) continue;
            if (state == store::Downloads::FileState::Partial && f.finished_exists) continue;
            paths.insert(pkg);
            Row r;
            r.file = state;
            r.path = lib::join_path(f.dir, f.name);
            r.size = f.size;
            if (ctx.store.downloads().file_cleared(r.path, r.size)) continue;
            auto found = by_path_.find(pkg);
            if (found == by_path_.end() && !indexed_folder_.empty())
                found = by_path_.find(lib::join_path(indexed_folder_, pkg.substr(pkg.rfind('/') + 1)));
            if (found != by_path_.end()) {
                r.item = *found->second;
                if (state == store::Downloads::FileState::Complete && (!f.is_package || (r.item.size && r.item.size_exact && f.size != r.item.size)))
                    r.file = store::Downloads::FileState::Partial;
            } else {
                std::string name = f.name.substr(0, f.name.find(".pkg"));
                if (name.size() > 12 && name[0] == '[' && name.find(']') != std::string::npos) {
                    r.item.title_id = name.substr(1, name.find(']') - 1);
                    name = lib::trim(name.substr(name.find(']') + 1));
                }
                r.item.name = name;
            }
            rows_.push_back(std::move(r));
        }
        for (const auto& pending : d.pending) {
            if (!paths.insert(pending.path).second) continue;
            Row r;
            r.waiting_xmb = true;
            r.path = pending.path;
            const std::string title = pending.content_id.size() >= 16 ? pending.content_id.substr(7, 9) : std::string();
            const store::Job* sent = nullptr;
            for (const auto& j : d.jobs)
                if (!title.empty() && j.item.title_id == title) sent = &j;
            auto found = by_content_.find(pending.content_id);
            if (sent) r.item = sent->item;
            else if (found != by_content_.end()) r.item = *found->second;
            else {
                r.item.content_id = pending.content_id;
                r.item.title_id = title;
                r.item.name = title == ctx.content.self_title_id() ? std::string("PKG Manager") : pending.content_id;
            }
            rows_.push_back(std::move(r));
        }
        nav_.index = old_index;
        for (int i = 0; i < (int)rows_.size(); ++i)
            if (!keep.empty() && row_key(rows_[i]) == keep) { nav_.index = i; break; }
        nav_.top = std::max(0, old_top + nav_.index - old_index);
        nav_.clamp((int)rows_.size(), ctx.metrics.download_rows);
        scanned_revision_ = d.revision;
        ready_ = 0;
        for (const Row& r : rows_) ready_ += ready(r) ? 1 : 0;
    }

    int tab_;
    std::vector<Row> rows_;
    ListNav nav_;
    uint64_t scanned_at_ = 0;
    uint64_t scanned_revision_ = 0;
    int ready_ = 0;
    std::map<std::string, uint64_t> sizes_;
    std::string space_text_;
    bool scanning_ = false, rescan_ = false;
    static inline std::weak_ptr<store::Catalog> indexed_;
    static inline std::string indexed_folder_;
    static inline std::map<std::string, const Item*> by_path_, by_content_, by_image_name_;
};

}

namespace detail {
std::unique_ptr<Screen> make_downloads_screen(const Context& ctx, int tab) {
    return std::make_unique<DownloadsScreen>(ctx, tab);
}
}

}
