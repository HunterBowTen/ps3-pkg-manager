#pragma once
#include <stdint.h>

#include <string>

#include "core/i18n.h"
#include "store/catalog.h"
#include "store/installer.h"

namespace store::ps3 {

constexpr const char* kXmbInstallPlace =
    N_("Game > \xE2\x98\x85 Package Manager > \xE2\x98\x85 PlayStation\xE2\x84\xA2Network Content");

InstallResult platform_install_local(const std::string& file, const Item& item);
InstallTaskProgress query_install_task(int32_t task_id);
bool release_install_task(int32_t task_id, bool stop, std::string& problem);

bool waiting_for_xmb(const Item& item);
bool remove_waiting_for_xmb(const Item& item, std::string& message);

std::string background_download_problem(const Item& item);
InstallResult download_in_background(const Item& item);
bool in_xmb_downloads(const Item& item);
bool remove_from_xmb_downloads(const Item& item, std::string& message);

std::string launch_path(const Item& item);
InstallResult launch_title(const Item& item);
InstallResult delete_app(const Item& item);

}
