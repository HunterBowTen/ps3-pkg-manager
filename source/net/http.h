#pragma once
#include <stdint.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace pal {
class Clock;
}

namespace lib {

using RequestHeaders = std::vector<std::pair<std::string, std::string>>;

struct ScopedHeader {
    std::string host;
    std::string name, value;
};

struct RetryPolicy {
    int attempts = 1;
    int base_ms = 500;
    int cap_ms = 8000;
    int max_retry_after_s = 30;
};

struct HttpRequest {
    std::string url;
    std::string method = "GET";
    std::string body;
    RequestHeaders headers;
    std::vector<ScopedHeader> scoped_headers;
    std::string scope_url;
    uint64_t max_bytes = 48ull * 1024 * 1024;
    int timeout_seconds = 20;
    int max_redirects = 8;
    bool follow_redirects = true;
    bool verify_certificate = true;
    RetryPolicy retry;
    std::function<bool()> stop;
};

struct HttpResponse {
    int status = -1;
    std::string body;
    std::string final_url;
    std::string content_type;
    std::string content_range;
    std::string error;
    uint64_t content_length = 0;
    std::string etag, last_modified;
    std::string retry_after;
    int attempts = 1;
    bool remote_changed = false;
    bool insufficient_space = false;
    bool storage_failed = false;

    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};

using BodySink = std::function<bool(const char* data, size_t size)>;
using Progress = std::function<bool(uint64_t done, uint64_t total)>;
using SpaceCheck = std::function<bool(uint64_t remaining, uint64_t total, std::string& error)>;

struct RemoteValidators {
    std::string etag, last_modified;
    bool any() const { return !etag.empty() || !last_modified.empty(); }
    std::string if_range() const;
};
enum class RemoteMatch { Same, Changed, Unverifiable };
RemoteMatch compare_validators(const RemoteValidators& saved, const RemoteValidators& current);

bool http_init();
void http_shutdown();
void http_abort_all();
bool http_aborting();

HttpResponse http_request(const HttpRequest& request);
HttpResponse http_download(const HttpRequest& request, const std::string& path, const Progress& progress,
                           bool resume = false, const SpaceCheck& space = nullptr);
HttpResponse http_download_parallel(const HttpRequest& request, const std::string& path, const Progress& progress,
                                    int connections, bool sequential_only = false, const SpaceCheck& space = nullptr,
                                    uint64_t split_bytes = 0);
std::string http_split_part(const std::string& path, size_t index);
void http_set_parallel_chunk(uint64_t bytes);
uint64_t http_partial_bytes(const std::string& path);
std::vector<std::string> http_partial_files(const std::string& path);
RequestHeaders headers_for_url(const std::vector<ScopedHeader>& headers, const std::string& url);
RequestHeaders headers_for_hop(const std::vector<ScopedHeader>& headers, const std::string& first_url,
                               const std::string& url);
bool credential_header(const std::string& name);

std::string translate_http_error(const std::string& error);
std::string describe_failure(const HttpResponse& response);

struct HttpRawResult {
    int status = -1;
    std::string location, content_type, error, content_range;
    std::string etag, last_modified;
    std::string retry_after;
    uint64_t content_length = 0;
};
using HeadHook = std::function<bool(const HttpRawResult& head)>;
HttpRawResult http_perform(const std::string& method, const std::string& url, const std::string& body,
                           const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                           const BodySink& sink, const HeadHook& head = nullptr);

void http_transport_abort_all();

bool http_skip_verification();
const std::function<bool()>& http_stop_check();
bool http_stop_requested();
extern const char* const kHttpStopped;
bool http_wait_in_slices(pal::Clock& clock, const std::function<bool(int slice_ms)>& ready, int timeout_ms);

using LocalRequestHandler =
    std::function<void(const std::string& url, const RequestHeaders& headers, HttpRawResult& head, std::string& body)>;
void http_register_local_request(const std::string& origin, LocalRequestHandler handler);

}
