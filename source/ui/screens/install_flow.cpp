#include "ui/screens/common.h"

#include "core/fs.h"
#include "core/i18n.h"

namespace ui {
namespace detail {

std::string install_label(const Context& ctx, bool installed, bool update) {
    if (const char* label = ctx.content.strings().install_label) return label;
    return update ? N_("Install update") : installed ? N_("Reinstall") : N_("Install");
}

std::string install_steps(const Context& ctx, const Item& item) {
    const char* after = item.category == Category::Themes
        ? N_("After installing, select the theme in Settings > Theme Settings.")
        : N_("Finish installing it there before trying to use it.");
    const content::Strings& strings = ctx.content.strings();
    const std::string place = T(strings.pending_place);
    const std::string after_text = T(after);
    return ctx.system().emulated() && strings.emulator_install_steps
               ? std::string(T(strings.emulator_install_steps)) + " " + after_text + "\n\n" + Tf("On a PS3, it is under {1}.", {place})
               : Tf("On the XMB go to {1}, select the package and press X.", {place}) + " " + after_text;
}

void show_install_help(const Context& ctx, const Item& item, const std::string& detail) {
    open_menu(ctx, Tf("How to install {1}", {item.name}), {{N_("OK"), nullptr, [] {}, nullptr}},
              install_steps(ctx, item) + (detail.empty() ? "" : "\n\n" + T(detail)));
}

namespace {

std::set<std::string> g_copying;

void install_file(const Context& ctx, const std::string& path, const Item& item, const std::string& usb_copy) {
    const auto result = store::install_local(path, item);
    forget_file_states();
    if (!usb_copy.empty() && (result.ok || ctx.content.on_fat32_drive(path))) store::remember_usb_copy(usb_copy, item);
    if (result.ok && ctx.content.caps().pending_tasks) {
        show_install_help(ctx, item, result.note);
        return;
    }
    if (result.by_hand) {
        open_menu(ctx, Tf("How to install {1}", {item.name}), {{N_("OK"), nullptr, [] {}, nullptr}}, result.message);
        return;
    }
    ctx.app.toast(result.message);
}

void copy_then_install(const Context& ctx, const std::string& path, const Item& item, bool track_usb_copy) {
    if (g_copying.count(path)) {
        ctx.app.toast(Tf("{1} is already being copied to the console.", {item.name}));
        return;
    }
    const std::string dest = lib::join_path(store::console_download_path(), lib::file_name(path));
    const uint64_t size = lib::file_size(path);
    if (size == 0) { ctx.app.toast(Tf("Could not read {1}.", {lib::file_name(path)})); return; }
    if (lib::file_exists(dest) && lib::file_size(dest) == size) {
        install_file(ctx, dest, item, track_usb_copy ? path : "");
        return;
    }
    uint64_t free_bytes = 0;
    if (lib::free_space(store::console_download_path(), free_bytes) && free_bytes < size + store::kStorageReserve) {
        ctx.app.toast(Tf("Not enough free space on the console to copy {1}: it needs {2}, {3} is free.",
                       {item.name, lib::format_bytes(size), lib::format_bytes(free_bytes)}));
        return;
    }
    g_copying.insert(path);
    ctx.app.toast(Tf("Copying {1} ({2}) to the console for the XMB...", {item.name, lib::format_bytes(size)}));
    lib::start_thread([path, dest, size, item, track_usb_copy, &ctx = ctx] {
        ctx.threads().set_background_priority();
        std::string problem;
        const std::string temp = dest + ".copy";
        lib::make_dirs(store::console_download_path());
        lib::remove_file(temp);
        FILE* in = lib::open_file(path, "rb");
        FILE* out = in ? fopen(temp.c_str(), "wb") : nullptr;
        if (!in) problem = N_("the PKG on the USB drive could not be opened");
        else if (!out) problem = N_("the console's packages folder could not be written");
        uint64_t done = 0, told_at = ctx.clock().now_ms();
        if (in && out) {
            setvbuf(in, nullptr, _IOFBF, 1 << 20);
            setvbuf(out, nullptr, _IOFBF, 1 << 20);
            constexpr size_t kChunk = 1 << 20;
            std::unique_ptr<char[]> buffer(new char[kChunk]);
            size_t n;
            while ((n = fread(buffer.get(), 1, kChunk, in)) > 0) {
                if (fwrite(buffer.get(), 1, n, out) != n) { problem = N_("writing to the console failed"); break; }
                done += n;
                if (ctx.clock().now_ms() - told_at >= 15000) {
                    told_at = ctx.clock().now_ms();
                    const int percent = (int)(done * 100 / size);
                    const std::string name = item.name;
                    lib::post([name, percent, &ctx = ctx] {
                        ctx.app.toast(Tf("Copying {1} to the console: {2}%", {name, std::to_string(percent)}));
                    });
                }
            }
            if (problem.empty() && (ferror(in) || done != size)) problem = N_("reading the USB drive failed");
        }
        if (in) fclose(in);
        if (out && fclose(out) != 0 && problem.empty()) problem = N_("writing to the console failed");
        if (problem.empty() && !lib::rename_file(temp, dest)) problem = N_("the copy could not be renamed");
        if (!problem.empty()) lib::remove_file(temp);
        LOG("usb: copy %s -> %s: %s", path.c_str(), dest.c_str(), problem.empty() ? "done" : problem.c_str());
        lib::post([path, dest, item, problem, track_usb_copy, &ctx = ctx] {
            g_copying.erase(path);
            forget_file_states();
            if (!problem.empty()) {
                ctx.app.toast(Tf("Could not copy {1} to the console: {2}.", {item.name, T(problem)}));
                return;
            }
            install_file(ctx, dest, item, track_usb_copy ? path : "");
        });
    });
}

}

void run_install(const Context& ctx, const std::string& path, const Item& item) {
    const content::Capabilities& caps = ctx.content.caps();
    if (!caps.installs) {
        std::string problem;
        if (ctx.content.show_in_folder(path, problem)) ctx.app.toast(Tf("Showing {1} in its folder.", {lib::file_name(path)}));
        else ctx.app.toast(T(problem));
        return;
    }
    const bool track_usb_copy = caps.usb_destination && !lib::starts_with(path, store::console_download_path()) &&
                                store::install_detectable(item.category) && !store::is_installed(item);
    if (caps.copy_from_ext_drives && lib::usb_ext::handles(path)) {
        if (const std::string self = store::self_install_problem(path, item); !self.empty()) {
            ctx.app.toast(self);
            return;
        }
        copy_then_install(ctx, path, item, track_usb_copy);
        return;
    }
    install_file(ctx, path, item, track_usb_copy ? path : "");
}

void install_from_usb(const Context& ctx, const std::string& path, const Item& item) {
    if (!ctx.content.caps().installs) return;
    if (const std::string self = store::self_install_problem(path, item); !self.empty()) {
        ctx.app.toast(self);
        return;
    }
    // Always through the console's packages folder: the XMB cannot read exFAT or NTFS, and from there a FAT32
    // package installs the same way as a download, with its licence.
    const bool track_usb_copy = store::install_detectable(item.category) && !store::is_installed(item);
    copy_then_install(ctx, path, item, track_usb_copy);
}

void open_install_recovery(const Context& ctx, const std::string& path, const std::string& name) {
    const auto progress = store::installation_progress(path);
    if (!store::installation_uses_file(path) || progress.attention == store::InstallAttention::None) return;
    const auto report = [&ctx = ctx](const std::string& message) {
        forget_file_states();
        ctx.app.toast(message);
    };
    std::vector<MenuItem> items;
    items.push_back({progress.attention == store::InstallAttention::FailedTaskHeld ? N_("Try releasing the task again") : N_("Check again"),
                     nullptr, [path, report] {
                         std::string message;
                         store::recheck_installation(path, message);
                         report(message);
                     }, nullptr});
    if (progress.attention == store::InstallAttention::VerificationStalled)
        items.push_back({N_("Stop waiting"), nullptr, [path, name, report, &ctx = ctx] {
            confirm(ctx, Tf("Stop waiting for {1}?", {name}),
                    N_("PKG Manager asks the console to release this install task. The title is not marked as installed and the "
                    "PKG is kept, so Install can be tried again."),
                    N_("Stop waiting"), [path, report] {
                        std::string message;
                        store::abandon_installation(path, false, message);
                        report(message);
                    });
        }, nullptr});
    MenuItem forget{N_("Forget install task"), nullptr, [path, name, report, &ctx = ctx] {
        confirm(ctx, Tf("Forget the install task for {1}?", {name}),
                N_("Only after its entry is gone from Notifications > Downloads on the console (removed, or finished there). "
                "PKG Manager stops tracking the task and protecting the PKG. The PKG itself is kept."),
                N_("Forget task"), [path, report] {
                    std::string message;
                    store::abandon_installation(path, true, message);
                    report(message);
                });
    }, nullptr};
    forget.destructive = true;
    items.push_back(forget);
    open_menu(ctx, N_("Resolve installation"), std::move(items), progress.message);
}

}

void send_finished_downloads(const Context& ctx) {
    static uint64_t revision = ~0ull;
    static std::set<uint64_t> finished;
    static bool known = false;
    const content::Capabilities& caps = ctx.content.caps();
    const auto cat = ctx.store.catalog();
    if (!caps.installs || !caps.pending_tasks || !cat || !cat->loaded()) return;
    store::Downloads& downloads = ctx.store.downloads();
    if (downloads.revision() == revision) return;
    revision = downloads.revision();
    for (const store::Job& job : downloads.snapshot()) {
        if (job.state != store::JobState::Done || !finished.insert(job.id).second || !known) continue;
        if (!cat->config().send_to_xmb_when_downloaded || job.install_state != store::DownloadInstallState::None) continue;
        if (!lib::starts_with(job.path, store::console_download_path()) || ctx.content.on_fat32_drive(job.path) ||
            lib::usb_ext::handles(job.path) || !store::install_problem(job.path, job.item).empty())
            continue;
        const auto result = store::install_local(job.path, job.item);
        detail::forget_file_states();
        LOG("installer: %s sent to the XMB when its download finished: %s", job.item.title_id.c_str(),
            result.ok ? "queued" : result.message.c_str());
        ctx.app.toast(result.message);
    }
    known = true;
}

void offer_usb_cleanup(const Context& ctx) {
    std::vector<store::UsbCopy> copies;
    for (auto& copy : store::take_installed_usb_copies()) {
        if (lib::file_exists(copy.path)) copies.push_back(std::move(copy));
        else LOG("usb: %s is gone, not asking to delete it", copy.path.c_str());
    }
    if (copies.empty()) return;
    std::string names;
    for (const auto& copy : copies) names += (names.empty() ? "" : ", ") + (copy.name.empty() ? lib::file_name(copy.path) : copy.name);
    confirm(ctx, N_("Delete USB copy?"),
            Tf("Installed: {1}. The downloaded PKG is still on the USB drive and is no longer needed.", {names}), N_("Delete"),
            [copies, &ctx = ctx] {
                std::string problem, failed;
                for (const auto& copy : copies)
                    if (!store::delete_downloaded_package(copy.path, problem)) failed = problem;
                detail::forget_file_states();
                ctx.app.toast(failed.empty() ? std::string(N_("Download files deleted.")) : failed);
            });
}

}
