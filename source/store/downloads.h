#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "net/http.h"
#include "store/catalog.h"

namespace store {

enum class JobState { Queued, Downloading, Paused, Done, Failed, Cancelled };
enum class DownloadInstallState { None, Installing, Installed, Failed, Unverified };

struct Job {
    uint64_t id = 0;
    Item item;
    std::string path;
    JobState state = JobState::Queued;
    uint64_t done = 0, total = 0;
    double speed = 0;
    std::string message;
    bool installed = false;
    DownloadInstallState install_state = DownloadInstallState::None;
    std::string install_message;
    bool licence_ready = false;
    std::string licence_message;
    int retries = 0;
    uint64_t retry_at_ms = 0;
    bool unpacking = false;
};

extern const lib::RetryPolicy kDownloadRetry;
constexpr int kMaxRetries = 4;
bool retryable_download_failure(const lib::HttpResponse& r);
int64_t retry_delay_ms(int retry, const lib::HttpResponse& r, int64_t now_unix, uint64_t random);

bool move_job(std::vector<Job>& jobs, const std::string& url, int direction, bool* overtook = nullptr);
uint64_t next_queued(const std::vector<Job>& jobs);
bool give_way(const std::vector<Job>& jobs, uint64_t overtaker);
constexpr uint64_t kGiveWayDelayMs = 1000;

std::string usb_drive_of(const std::string& path);
std::string destination_name(const std::string& path);
std::string destination_label(const std::string& path);
bool destination_available(const std::string& path);
extern const char* const kDriveMissing;
std::string job_message(const Job& job);

enum class StorageVerdict { Enough, Insufficient, Unknown };
struct StorageCheck {
    StorageVerdict verdict = StorageVerdict::Unknown;
    uint64_t needed = 0;
    uint64_t available = 0;
    uint64_t shortfall = 0;
};
constexpr uint64_t kStorageReserve = 16ull * 1024 * 1024;
StorageCheck check_storage(uint64_t remaining, bool free_known, uint64_t free_bytes);
StorageCheck destination_storage(const std::string& path, uint64_t remaining);
std::string storage_problem(const StorageCheck& check, const std::string& path);

class Downloads {
public:
    void start();
    void request_stop();
    void stop();
    void hold(bool held);
    void restore();
    bool add(const Item& item);
    void pause(const std::string& url);
    bool resume(const std::string& url, std::string* problem = nullptr);
    bool move(const std::string& url, int direction);
    void cancel(const std::string& url);
    void clear_finished(const std::vector<std::string>& files = {});
    bool delete_files(const std::string& path, std::string& problem);
    uint64_t revision() const;
    void set_install_status(const std::string& path, DownloadInstallState state, const std::string& message);
    bool file_cleared(const std::string& path, uint64_t size) const;
    bool contains(const std::string& url) const;
    std::vector<Job> snapshot() const;
    int active() const;
    enum class FileState { None, Partial, Complete };
    static FileState file_state(const Item& item, const std::string& path = "");
    std::vector<std::string> tick();
};

Downloads& downloads();

}
