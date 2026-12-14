#pragma once
#include <string>

namespace store::endpoints {

constexpr const char* kPsStoreApi = "https://store.playstation.com/store/api/chihiro/00_09_000/";
constexpr const char* kPsStoreProductPage = "https://store.playstation.com/product/";

inline std::string gametdb_cover(const std::string& lang, const std::string& title_id, bool medium) {
    return std::string("http://art.gametdb.com/ps3/") + (medium ? "coverM/" : "cover/") + lang + "/" + title_id + ".jpg";
}

inline std::string gametdb_titles() { return "http://www.gametdb.com/ps3tdb.txt?LANG=EN"; }

constexpr const char* kLibretroOwner = "libretro-thumbnails";
inline std::string libretro_tree_api(const std::string& repo) {
    return std::string("https://api.github.com/repos/") + kLibretroOwner + "/" + repo + "/git/trees/";
}
inline std::string libretro_file(const std::string& repo, const std::string& folder, const std::string& encoded_name) {
    return std::string("https://raw.githubusercontent.com/") + kLibretroOwner + "/" + repo + "/master/" + folder + "/" +
           encoded_name;
}
inline std::string libretro_repo_page(const std::string& repo) {
    return std::string("https://github.com/") + kLibretroOwner + "/" + repo;
}

constexpr const char* kGithubSite = "https://github.com/";
constexpr const char* kHomebrewCatalog =
    "https://raw.githubusercontent.com/HunterBowTen/ps3-homebrew-catalog/main/catalog/HOMEBREW.json";
inline std::string github_latest_release(const std::string& repo) {
    return "https://api.github.com/repos/" + repo + "/releases/latest";
}

}
