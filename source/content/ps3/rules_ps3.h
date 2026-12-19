#pragma once
#include <functional>
#include <string>
#include <vector>

#include "content/api/backend.h"

namespace content::ps3 {

const std::vector<store::Category>& tab_order();
store::Category classify_game(const store::Item& item);
Box box(const store::Item& item);
bool parse_package_header(const std::string& head, store::PackageHeader& out);
const char* license_label(const std::string& rap);

Installed scan_installed(const std::string& system_root);
std::string installed_sfo(const std::string& system_root, const store::Item& item);
const char* start_place(const store::Item& item, const std::string& sfo);
std::string installed_content_id(const std::string& system_root, const store::Item& item);
std::string delete_problem(const std::string& system_root, const store::Item& item, const char* self_title_id);

void import_pkgi_lists(store::Config& config, const std::function<void()>& save_config,
                       const std::string& pkgi = "/dev_hdd0/game/NP00PKGI3/USRDIR");

}
