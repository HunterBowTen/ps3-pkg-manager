#include "content/ps3/discs_ps3.h"

#include <stdio.h>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "store/disc_image.h"
#include "store/sfo.h"

namespace store::ps3::discs {

using lib::T;
using lib::Tf;

namespace {

constexpr uint64_t kEjectStart = 4, kEjectEnd = 8, kInsertStart = 7, kInsertEnd = 3;
constexpr int kDiscWaitMs = 3000, kEjectWaitMs = 1000, kStepMs = 100;

bool wait_for(Cobra& cobra, const std::string& path, bool present, int most_ms) {
    for (int waited = 0;; waited += kStepMs) {
        if (lib::file_exists(path) == present) return true;
        if (waited >= most_ms) return false;
        cobra.sleep_ms(kStepMs);
    }
}

void eject(Cobra& cobra, const Places& places, unsigned& real) {
    const DiscTypes types = cobra.disc_types();
    real = types.real;
    if (types.effective != 0) {
        cobra.fake_event(kEjectStart, 0);
        cobra.fake_event(kEjectEnd, 0);
        wait_for(cobra, places.bdvd, false, kEjectWaitMs);
    }
    if (types.iso != 0) cobra.umount();
    cobra.unmap(places.bdvd);
    cobra.unmap("/" + places.bdvd);
}

void insert(Cobra& cobra, unsigned real) {
    cobra.fake_event(kInsertStart, 0);
    cobra.fake_event(kInsertEnd, (uint64_t)real << 32);
}

std::string plain_id(const std::string& id) {
    std::string out;
    for (char c : id)
        if (c != '-' && c != '_') out += c;
    return out;
}

InstallResult check_disc(Cobra& cobra, const Item& item, const Places& places) {
    InstallResult r;
    const std::string sfo = lib::join_path(places.bdvd, "PS3_GAME/PARAM.SFO");
    if (!wait_for(cobra, sfo, true, kDiscWaitMs)) {
        r.message = T("The disc did not appear in the XMB. Check that the image is complete, then try again.");
        return r;
    }
    std::string bytes;
    const bool read = lib::read_file(sfo, bytes, 1 << 20);
    const std::string disc = read ? sfo_string(bytes, "TITLE_ID") : "";
    if (!disc.empty() && !item.title_id.empty() && plain_id(disc) != plain_id(item.title_id)) {
        r.message = Tf("The mounted disc is {1}, not {2}.", {disc, item.title_id});
        return r;
    }
    std::string title = read ? sfo_string(bytes, "TITLE") : "";
    for (char& c : title)
        if (c == '\n' || c == '\r') c = ' ';
    if (title.empty()) title = item.name;
    r.ok = true;
    r.message = Tf("{1} is mounted. To play it, quit PKG Manager and start it from the XMB: Game > {1}, the disc at "
                   "the top of the column.",
                   {title});
    return r;
}

InstallResult play_through_webman(Cobra& cobra, WebMan& webman, const std::string& path, const Item& item,
                                  const Places& places) {
    InstallResult r;
    if (!webman.get("/cpursx.ps3", 3)) {
        r.message = T("This image is on an NTFS or exFAT drive. Move it to the internal HDD or a FAT32 drive, or "
                      "install webMAN MOD to play it from here.");
        return r;
    }
    webman.get("/refresh.ps3?prepntfs(0)", 120);
    const std::string base = lib::file_name(image_base(path));
    std::string found;
    for (const auto& name : webman.map_files())
        if ((name == base + ".ntfs[PS3ISO]" || name == base + ".iso.ntfs[PS3ISO]") && (found.empty() || name.size() < found.size()))
            found = name;
    if (found.empty()) {
        r.message = T("webMAN MOD did not find this image. Its full edition is needed for NTFS and exFAT drives.");
        return r;
    }
    LOG("discs: %s through webMAN MOD (%s)", item.title_id.c_str(), found.c_str());
    if (!webman.get("/mount_ps3" + lib::url_encode(lib::join_path(places.map_folder, found), true), 30)) {
        r.message = T("webMAN MOD did not answer. Try again, or mount the game from webMAN MOD's menu.");
        return r;
    }
    return check_disc(cobra, item, places);
}

}

content::DiscState state(Cobra& cobra) {
    content::DiscState s;
    s.cobra = cobra.present();
    if (!s.cobra) return s;
    s.hen = cobra.hen();
    s.mounted = cobra.emulated_file();
    return s;
}

InstallResult play(Cobra& cobra, WebMan& webman, const std::string& path, const Item& item, bool external_drive,
                   const Places& places) {
    InstallResult r;
    if (!cobra.present()) {
        r.message = T("Playing disc images needs Cobra. Turn it on in your CFW's settings, or start PS3HEN.");
        return r;
    }
    if (external_drive) return play_through_webman(cobra, webman, path, item, places);
    const std::vector<std::string> parts = image_parts(path);
    if (parts.empty()) {
        r.message = T("The disc image is missing.");
        return r;
    }
    if (cobra.hen() && lib::file_exists(image_key_path(path))) {
        r.message = T("This image is encrypted: it plays on Evilnat CFW 4.90.2 or later, not on PS3HEN.");
        return r;
    }
    unsigned real = 0;
    eject(cobra, places, real);
    const int mounted = cobra.mount_ps3(parts);
    LOG("discs: mount %s (%zu part(s)): 0x%x", path.c_str(), parts.size(), (unsigned)mounted);
    if (mounted != 0) {
        char code[16];
        snprintf(code, sizeof code, "%x", (unsigned)mounted);
        r.message = Tf("Cobra could not mount the image (error 0x{1}).", {code});
        return r;
    }
    cobra.sleep_ms(3);
    insert(cobra, real);
    r = check_disc(cobra, item, places);
    if (!r.ok) {
        unsigned ignored = 0;
        eject(cobra, places, ignored);
    }
    return r;
}

InstallResult unmount(Cobra& cobra, const Places& places) {
    InstallResult r;
    if (!cobra.present()) {
        r.message = T("Playing disc images needs Cobra. Turn it on in your CFW's settings, or start PS3HEN.");
        return r;
    }
    unsigned real = 0;
    eject(cobra, places, real);
    if (real != 0) insert(cobra, real);
    LOG("discs: unmounted");
    r.ok = true;
    r.message = T("The disc image was unmounted.");
    return r;
}

void refresh(Cobra& cobra, WebMan& webman) {
    if (cobra.present() && webman.get("/refresh.ps3", 60)) LOG("discs: webMAN MOD refreshed its game list");
}

}
