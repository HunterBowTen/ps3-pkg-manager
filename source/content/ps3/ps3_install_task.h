#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace store::ps3task {

constexpr const char* kInstallRoot = "/dev_hdd0/vsh/game_pkg";
constexpr uint32_t kFirstTaskId = 80000002;

std::string install_pdb(const std::string& title, const std::string& file_name, const std::string& folder,
                        uint64_t size, bool d1);

std::string content_id_of(const std::string& pkg);

std::string create(const std::string& pkg, const std::string& title, const std::string& icon, std::string& problem,
                   const std::string& root = kInstallRoot);

std::vector<std::string> tasks_for(const std::string& id, const std::string& root = kInstallRoot);

struct PendingInstall {
    std::string content_id;
    std::string path;
};
std::vector<PendingInstall> pending_installs(const std::string& root = kInstallRoot);

bool remove(const std::string& folder);

constexpr const char* kDownloadRoot = "/dev_hdd0/vsh/task";
constexpr uint32_t kFirstDownloadId = 10000002;

std::string download_pdb(const std::string& title, const std::string& url, const std::string& content_id,
                         const std::string& folder, uint64_t size);

std::string queue_download(const std::string& url, const std::string& title, const std::string& content_id,
                           uint64_t size, const std::string& icon, std::string& problem,
                           const std::string& root = kDownloadRoot);

std::vector<std::string> downloads_for(const std::string& id, const std::string& root = kDownloadRoot);

}
