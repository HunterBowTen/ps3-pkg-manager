#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <string>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/http.h"
#include "net/url.h"
#include "pal/services.h"
#include "platform/curl_transfer.h"

namespace lib {

namespace {

std::atomic<bool> g_closing{false};
bool g_ready = false;

struct Handle {
    CURL* curl = nullptr;
    ~Handle() {
        if (curl) curl_easy_cleanup(curl);
    }
};
thread_local Handle t_handle;

std::string failure(CURLcode code, const std::string& url, const char* detail) {
    Url u;
    const std::string where = parse_url(url, u) ? u.host : url;
    switch (code) {
    case CURLE_COULDNT_RESOLVE_HOST: return "Could not find the server " + where + ".";
    case CURLE_COULDNT_CONNECT: return "Could not connect to " + where + ".";
    case CURLE_OPERATION_TIMEDOUT: return "No answer from " + where + ".";
    case CURLE_ABORTED_BY_CALLBACK: return "Cancelled.";
    case CURLE_PARTIAL_FILE:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING: return "The connection closed early.";
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
        return "A secure connection to " + where + " failed: " + (*detail ? detail : curl_easy_strerror(code)) + ".";
    default: return std::string("The request to ") + where + " failed: " + (*detail ? detail : curl_easy_strerror(code)) + ".";
    }
}

}

bool http_init() {
    if (g_ready) return true;
    g_ready = curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK;
    const curl_version_info_data* v = curl_version_info(CURLVERSION_NOW);
    LOG("network: libcurl %s (%s) %s", v ? v->version : "?", v && v->ssl_version ? v->ssl_version : "no TLS",
        g_ready ? "ready" : "failed");
    return g_ready;
}

void http_shutdown() {}

void http_transport_abort_all() { g_closing = true; }


HttpRawResult http_perform(const std::string& method, const std::string& url, const std::string& body,
                           const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                           const BodySink& sink, const HeadHook& head) {
    HttpRawResult result;
    if (g_closing) {
        result.error = "Cancelled.";
        return result;
    }
    if (!g_ready && !http_init()) {
        result.error = "The network library could not start.";
        return result;
    }
    if (!t_handle.curl) t_handle.curl = curl_easy_init();
    CURL* curl = t_handle.curl;
    if (!curl) {
        result.error = "Could not start a connection.";
        return result;
    }
    curl_easy_reset(curl);
    CurlSettings settings;
    settings.closing = &g_closing;
#ifdef _WIN32
    static const std::string ca = lib::join_path(pal::storage().assets_root(), "cacert.pem");
    if (lib::file_exists(ca)) settings.ca_file = ca.c_str();
#endif
    CurlOutcome outcome;
    result = curl_transfer(curl, method, url, body, headers, timeout_seconds, sink, head, settings, outcome);
    if (outcome.failed) result.error = failure(outcome.code, url, outcome.detail);
    return result;
}

}
