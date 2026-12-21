#pragma once
#include <stdint.h>

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "content/ps3/ps3_pkg.h"

// Installing a PS3 package without the console's installer: its files are unpacked from the package (on any drive
// PKG Manager can read, NTFS and exFAT included) into a staging folder, then moved into the game's folder. The
// layout follows the console's installer as RPCS3 reproduces it: game/<install folder>/<entry name>, folders
// created, a file already there replaced only when the entry says so. A journal in the staging folder lets an
// interrupted install be removed or finished at the next start.
namespace store::ps3pkg::direct {

// Content types that install into the game folder (games, updates and DLC, PS1, PC Engine and NEOGEO classics, minis,
// PSP remasters). Themes, avatars, licences, VSH modules and the rest go elsewhere: they keep the console's installer.
bool supported_type(uint32_t content_type);

struct Plan {
    std::string folder;     // the game folder's name: the package's install folder, else its title ID
    uint64_t bytes = 0;     // the files' total size
    size_t files = 0;
};

// Whether this package can install directly; on false, problem says why (untranslated English).
bool plan(const Info& info, Plan& out, std::string& problem);

struct Progress {
    std::function<void(uint64_t done, uint64_t total)> step;  // after each piece
    const std::atomic<bool>* cancel = nullptr;                // checked before each piece
};

// Unpacks into staging_root/<content ID>/ and moves the result into game_root/<folder>/. On failure or cancel the game
// folder is untouched (a failure while moving leaves a journal that recover() finishes).
bool install(const Reader& read, const Info& info, const std::string& staging_root, const std::string& game_root,
             const Progress& progress, std::string& problem);

// The XMB lists only titles its own database knows, and only the console's installer adds them there: files
// unpacked by install() stay hidden until a package for the same title is installed through it. A registration
// package carries only the game folder's PARAM.SFO and ICON0.PNG (as they are after the install), so the
// console's installer finishes in a second and leaves the unpacked files alone.
bool needs_registration(const Info& info);
bool registration_package(const Info& info, const std::string& game_folder, std::string& out, std::string& problem);

struct PackageFile {
    std::string name;  // relative path, '/' separated
    std::string data;
};
// A debug (keyless) package in the layout of PSL1GHT's pkg tool, which the console's installer accepts on CFW and
// HEN. Files only (folders are added for their paths), each with the overwrite flag.
std::string write_package(const std::string& content_id, uint32_t content_type, const std::vector<PackageFile>& files);

// What interrupted installs left in staging_root: unpacking ones are removed, moving ones finished. Returns how many
// it handled.
int recover(const std::string& staging_root, const std::string& game_root);

}
