#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <mutex>
#include <vector>

#include <http/http.h>
#include <http/https.h>
#include <http/util.h>
#include <net/net.h>
#include <net/netctl.h>
#include <net/poll.h>
#include <net/socket.h>
#include <netinet/in.h>
#include <ssl/ssl.h>
#include <sysmodule/sysmodule.h>

#include "core/fs.h"
#include "pal/services.h"
#include <atomic>
#include <set>

#include "core/log.h"
#include "net/http_plain.h"
#include "platform/curl_transfer.h"
#include "platform/live_log.h"
#include "core/text.h"
#include "net/client.h"
#include "net/http.h"
#include "net/url.h"

extern "C" {
s32 httpResponseGetAllHeaders(httpTransId tid, httpHeader** headers, u32* items, void* pool, u32 poolSize,
                              u32* required);
}

namespace lib {

namespace {

constexpr u32 kHttpPool = 0x40000;
constexpr u32 kSslPool = 0x40000;

bool g_ready = false;
std::atomic<bool> g_closing{false};
std::mutex g_open_lock;
std::set<int> g_open_sockets;
void* g_http_pool = nullptr;
void* g_ssl_pool = nullptr;
std::string g_ca;

std::mutex g_clients_lock;
std::vector<httpClientId> g_idle_clients;

int ssl_callback(s32 verErr, sslCert const certs[], int certNum, const char* host, httpSslId id, void* arg) {
    (void)certs;
    (void)certNum;
    (void)id;
    (void)arg;
    if (verErr == 0) return 0;
    if (http_skip_verification()) return 0;
    LOG("TLS: certificate for %s not verified (0x%08x): refused", host ? host : "?", (unsigned)verErr);
    return -1;
}

httpClientId take_client(int timeout_seconds) {
    httpClientId client = 0;
    {
        std::lock_guard<std::mutex> l(g_clients_lock);
        if (!g_idle_clients.empty()) {
            client = g_idle_clients.back();
            g_idle_clients.pop_back();
        }
    }
    if (!client) {
        if (httpCreateClient(&client) < 0) return 0;
        httpClientSetUserAgent(client, lib::user_agent());
        httpClientSetAutoRedirect(client, 0);
        httpClientSetVersion(client, 1, 1);
        httpClientSetSslCallback(client, ssl_callback, nullptr);
    }
    httpClientSetConnTimeout(client, 10 * 1000000LL);
    httpClientSetSendTimeout(client, 30 * 1000000LL);
    httpClientSetRecvTimeout(client, (s64)timeout_seconds * 1000000LL);
    return client;
}

void give_back(httpClientId client, bool healthy) {
    if (!client) return;
    if (!healthy) {
        httpDestroyClient(client);
        return;
    }
    std::lock_guard<std::mutex> l(g_clients_lock);
    g_idle_clients.push_back(client);
}

std::string code_text(const char* what, s32 rc) {
    char b[96];
    snprintf(b, sizeof b, "%s (0x%08x).", what, (unsigned)rc);
    return b;
}

struct Watch {
    uint64_t last = 0, limit = 0;
    bool aborted = false;
    std::function<bool()> stop;
};
std::mutex g_watch_lock;
std::map<httpTransId, Watch> g_watched;
bool g_watchdog_started = false;

void* watchdog_main(void*) {
    for (;;) {
        usleep(250 * 1000);
        std::lock_guard<std::mutex> l(g_watch_lock);
        const uint64_t now = pal::clock().now_ms();
        for (auto& [trans, w] : g_watched) {
            if (w.aborted) continue;
            const bool stalled = now - w.last > w.limit;
            if (!stalled && !(w.stop && w.stop())) continue;
            w.aborted = true;
            if (stalled) LOG("http: no progress for %llu s: request aborted", (unsigned long long)(w.limit / 1000));
            httpTransactionAbortConnection(trans);
        }
    }
    return nullptr;
}

void watch_begin(httpTransId trans, uint64_t limit_ms) {
    std::lock_guard<std::mutex> l(g_watch_lock);
    if (!g_watchdog_started) {
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 32 * 1024);
        if (pthread_create(&thread, &attr, watchdog_main, nullptr) == 0) {
            pthread_detach(thread);
            g_watchdog_started = true;
        }
        pthread_attr_destroy(&attr);
    }
    Watch w;
    w.last = pal::clock().now_ms();
    w.limit = limit_ms;
    w.stop = http_stop_check();
    g_watched[trans] = w;
}

void watch_progress(httpTransId trans) {
    std::lock_guard<std::mutex> l(g_watch_lock);
    auto found = g_watched.find(trans);
    if (found != g_watched.end()) found->second.last = pal::clock().now_ms();
}

bool watch_end(httpTransId trans) {
    std::lock_guard<std::mutex> l(g_watch_lock);
    auto found = g_watched.find(trans);
    const bool aborted = found != g_watched.end() && found->second.aborted;
    if (found != g_watched.end()) g_watched.erase(found);
    return aborted;
}

bool g_curl_ready = false;

bool curl_tls_failure(CURLcode rc) {
    return rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE ||
           rc == CURLE_SSL_CERTPROBLEM || rc == CURLE_SSL_CIPHER || rc == CURLE_USE_SSL_FAILED;
}


HttpRawResult perform_curl(const std::string& method, const std::string& url, const std::string& body,
                           const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                           const BodySink& sink, const HeadHook& head, CURLcode& code) {
    HttpRawResult result;
    code = CURLE_FAILED_INIT;
    CURL* curl = curl_easy_init();
    if (!curl) {
        result.error = "Could not start a secure connection.";
        return result;
    }
    const std::string ca = pal::storage().assets_root() + "/cacert.pem";
    CurlSettings settings;
    settings.ca_file = ca.c_str();
    settings.connect_timeout_s = 10;
    settings.closing = &g_closing;
    CurlOutcome outcome;
    result = curl_transfer(curl, method, url, body, headers, timeout_seconds, sink, head, settings, outcome);
    code = outcome.code;
    if (outcome.failed) {
        Url u;
        const std::string where = parse_url(url, u) ? u.origin() : url;
        result.error = (code == CURLE_OPERATION_TIMEDOUT ? "No answer from " + where + ": "
                                                         : "A secure connection to " + where + " failed: ") +
                       curl_easy_strerror(code) + ".";
    }
    curl_easy_cleanup(curl);
    return result;
}

}

bool http_init() {
    if (g_ready) return true;
    s32 rc;
    if ((rc = sysModuleLoad(SYSMODULE_NET)) < 0 || (rc = netInitialize()) < 0) {
        LOG("net: start failed 0x%08x", (unsigned)rc);
        return false;
    }
    if (sysModuleLoad(SYSMODULE_NETCTL) == 0 && netCtlInit() == 0) {
        union net_ctl_info info;
        if (netCtlGetInfo(NET_CTL_INFO_IP_ADDRESS, &info) == 0) LOG("network: console IP %s", info.ip_address);
    }
    platform::start_live_log(pal::storage().data_root());
    {
        const CURLcode rc_curl = curl_global_init(CURL_GLOBAL_ALL);
        g_curl_ready = rc_curl == CURLE_OK;
        const curl_version_info_data* v = curl_version_info(CURLVERSION_NOW);
        LOG("network: libcurl %s (%s) %s", v ? v->version : "?", v && v->ssl_version ? v->ssl_version : "no TLS",
            g_curl_ready ? "ready" : "failed");
    }
    for (sysModuleId m : {SYSMODULE_HTTP, SYSMODULE_HTTP_UTIL, SYSMODULE_HTTPS, SYSMODULE_SSL})
        if ((rc = sysModuleLoad(m)) < 0) {
            LOG("net: module 0x%04x failed 0x%08x", (unsigned)m, (unsigned)rc);
            return false;
        }
    g_http_pool = malloc(kHttpPool);
    g_ssl_pool = malloc(kSslPool);
    if (!g_http_pool || !g_ssl_pool) return false;
    if ((rc = httpInit(g_http_pool, kHttpPool)) < 0 || (rc = sslInit(g_ssl_pool, kSslPool)) < 0) {
        LOG("net: http/ssl init failed 0x%08x", (unsigned)rc);
        return false;
    }
    u32 size = 0;
    rc = sslCertificateLoader(SSL_LOAD_CERT_ALL, nullptr, 0, &size);
    if (rc < 0 || size == 0) {
        LOG("TLS: the firmware's certificates could not be read (0x%08x); HTTPS is unavailable", (unsigned)rc);
        g_ready = true;
        return true;
    }
    g_ca.assign(size, '\0');
    rc = sslCertificateLoader(SSL_LOAD_CERT_ALL, &g_ca[0], size, nullptr);
    if (rc >= 0) {
        httpsData ca;
        ca.ptr = &g_ca[0];
        ca.size = size;
        rc = httpsInit(1, &ca);
    }
    LOG("TLS: %u bytes of firmware certificates, HTTPS init 0x%08x", (unsigned)size, (unsigned)rc);
    g_ready = true;
    return true;
}

void http_shutdown() {
    if (!g_ready) return;
    {
        std::lock_guard<std::mutex> l(g_clients_lock);
        for (httpClientId c : g_idle_clients) httpDestroyClient(c);
        g_idle_clients.clear();
    }
    httpsEnd();
    sslEnd();
    httpEnd();
    netDeinitialize();
    free(g_ssl_pool);
    free(g_http_pool);
    g_ssl_pool = g_http_pool = nullptr;
    g_ready = false;
}


void http_transport_abort_all() {
    g_closing = true;
    int sockets = 0, transactions = 0;
    {
        std::lock_guard<std::mutex> l(g_open_lock);
        for (int fd : g_open_sockets) netShutdown(fd, 2);
        sockets = (int)g_open_sockets.size();
    }
    {
        std::lock_guard<std::mutex> l(g_watch_lock);
        for (auto& [trans, w] : g_watched) {
            if (w.aborted) continue;
            w.aborted = true;
            httpTransactionAbortConnection(trans);
            ++transactions;
        }
    }
    LOG("http: closing: %d connections and %d requests cut off", sockets, transactions);
}

namespace {

std::mutex g_resolve_lock;

void open_socket(int fd) {
    std::lock_guard<std::mutex> l(g_open_lock);
    g_open_sockets.insert(fd);
    if (g_closing) netShutdown(fd, 2);
}
void close_socket(int fd) {
    {
        std::lock_guard<std::mutex> l(g_open_lock);
        g_open_sockets.erase(fd);
    }
    netClose(fd);
}

ssize_t ps3_recv(int fd, void* buffer, size_t size) { return netRecv(fd, buffer, size, 0); }
ssize_t ps3_send(int fd, const void* data, size_t size) { return netSend(fd, data, size, 0); }
bool ps3_readable(int fd, int timeout_ms) {
    pollfd p;
    p.fd = fd;
    p.events = POLLIN;
    p.revents = 0;
    return netPoll(&p, 1, timeout_ms) > 0;
}
const PlainSocketIo kPs3Io{ps3_recv, ps3_send, ps3_readable, close_socket, pal::clock};

u32 resolve(const std::string& host) {
    unsigned a, b, c, d;
    char tail;
    if (sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) == 4 && a < 256 && b < 256 && c < 256 && d < 256)
        return htonl((a << 24) | (b << 16) | (c << 8) | d);
    net_hostent* found = netGetHostByName(host.c_str());
    if (!found || !found->h_addr_list) return 0;
    const u32* list = (const u32*)(uintptr_t)found->h_addr_list;
    if (!list[0]) return 0;
    return *(const u32*)(uintptr_t)list[0];
}

int connect_to(const Url& url, int timeout_seconds, std::string& error) {
    u32 ip;
    {
        std::lock_guard<std::mutex> l(g_resolve_lock);
        ip = resolve(url.host);
    }
    if (!ip) {
        error = "Could not find the server " + url.host + ".";
        return -1;
    }
    const int fd = netSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        error = "Could not open a connection.";
        return -1;
    }
    open_socket(fd);
    sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((u16)url.port);
    address.sin_addr.s_addr = ip;
    int on = 1;
    netSetSockOpt(fd, SOL_SOCKET, SO_NBIO, &on, sizeof on);
    if (netConnect(fd, (sockaddr*)&address, sizeof address) < 0) {
        pollfd p;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        int failure = 0;
        socklen_t size = sizeof failure;
        const bool connected = http_wait_in_slices(pal::clock(), [&p, fd](int slice_ms) {
            p.fd = fd;
            p.events = POLLOUT;
            p.revents = 0;
            return netPoll(&p, 1, slice_ms) > 0;
        }, 10000);
        if (!connected || !(p.revents & POLLOUT) ||
            netGetSockOpt(fd, SOL_SOCKET, SO_ERROR, &failure, &size) < 0 || failure != 0) {
            close_socket(fd);
            error = "Could not connect to " + url.host + ":" + std::to_string(url.port) + ".";
            return -1;
        }
    }
    int off = 0;
    netSetSockOpt(fd, SOL_SOCKET, SO_NBIO, &off, sizeof off);
    timeval tv;
    tv.tv_sec = timeout_seconds > 0 ? timeout_seconds : 30;
    tv.tv_usec = 0;
    netSetSockOpt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    netSetSockOpt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

HttpRawResult perform_plain(const std::string& method, const std::string& url_text, const std::string& body,
                            const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                            const BodySink& sink, const HeadHook& head) {
    HttpRawResult result;
    if (g_closing) {
        result.error = "PKG Manager is closing.";
        return result;
    }
    Url url;
    if (!parse_url(url_text, url)) {
        result.error = "Invalid address.";
        return result;
    }
    std::string error;
    const int fd = connect_to(url, timeout_seconds, error);
    return http_plain_perform(kPs3Io, fd, url, method, body, headers, timeout_seconds, sink, head, error);
}

}

HttpRawResult http_perform(const std::string& method, const std::string& url, const std::string& body,
                           const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                           const BodySink& sink, const HeadHook& head) {
    HttpRawResult result;
    if (!g_ready) {
        result.error = "The network is not available.";
        return result;
    }
    if (g_closing) {
        result.error = "PKG Manager is closing.";
        return result;
    }
    const std::string target = url.substr(0, url.find('#'));
    if (starts_with(target, "http://")) return perform_plain(method, target, body, headers, timeout_seconds, sink, head);
    if (g_curl_ready) {
        CURLcode code = CURLE_OK;
        HttpRawResult viaCurl = perform_curl(method, target, body, headers, timeout_seconds, sink, head, code);
        if (!curl_tls_failure(code)) return viaCurl;
        LOG("http: libcurl TLS failed for %s (%s); trying the firmware's TLS", target.c_str(), curl_easy_strerror(code));
    }

    httpUri uri;
    u32 need = 0;
    if (httpUtilParseUri(&uri, target.c_str(), nullptr, 0, &need) < 0 || !need) {
        result.error = "Invalid address.";
        return result;
    }
    std::vector<char> uri_pool(need);
    if (httpUtilParseUri(&uri, target.c_str(), uri_pool.data(), need, nullptr) < 0) {
        result.error = "Invalid address.";
        return result;
    }
    const httpClientId client = take_client(timeout_seconds);
    if (!client) {
        result.error = "Could not start a connection.";
        return result;
    }
    httpTransId trans = 0;
    s32 rc = httpCreateTransaction(&trans, client, method.c_str(), &uri);
    if (rc < 0) {
        give_back(client, false);
        result.error = code_text("Could not create the request", rc);
        return result;
    }
    bool healthy = true;
    watch_begin(trans, (uint64_t)(timeout_seconds > 0 ? timeout_seconds : 30) * 1000 + 10000);
    Url where_url;
    const std::string where = parse_url(target, where_url) ? where_url.origin() : target;
    for (const auto& [name, value] : headers) {
        httpHeader h;
        h.name = name.c_str();
        h.value = value.c_str();
        httpRequestAddHeader(trans, &h);
    }
    if (!body.empty()) httpRequestSetContentLength(trans, body.size());
    rc = httpSendRequest(trans, body.empty() ? nullptr : body.data(), (u32)body.size(), nullptr);
    if (rc < 0) {
        result.error = watch_end(trans)
            ? "No answer from " + where + " (the secure connection stalled; this console's TLS may not "
              "support the server)."
            : lib::starts_with(target, "https://") ? "A secure connection to " + where + code_text(" could not be made", rc)
                                                   : "No answer from " + where + code_text("", rc);
        httpDestroyTransaction(trans);
        give_back(client, false);
        return result;
    }
    watch_progress(trans);
    s32 status = 0;
    httpResponseGetStatusCode(trans, &status);
    result.status = status;
    u64 length = 0;
    if (httpResponseGetContentLength(trans, &length) == 0) result.content_length = length;

    u32 items = 0, required = 0;
    httpHeader* list = nullptr;
    if (httpResponseGetAllHeaders(trans, &list, &items, nullptr, 0, &required) == 0 && required) {
        std::vector<char> pool(required);
        if (httpResponseGetAllHeaders(trans, &list, &items, pool.data(), required, nullptr) == 0) {
            for (u32 i = 0; i < items; ++i) {
                if (!list[i].name || !list[i].value) continue;
                http_header_field(result, lower(list[i].name), trim(list[i].value));
            }
        }
    }

    const bool redirect = status >= 300 && status < 400 && !result.location.empty();
    const bool no_body = method == "HEAD" || redirect || status == 204 || status == 304;
    if (!no_body && (!head || head(result))) {
        std::vector<char> buffer(64 * 1024);
        for (;;) {
            u32 got = 0;
            rc = httpRecvResponse(trans, buffer.data(), (u32)buffer.size(), &got);
            if (rc < 0) {
                result.error = code_text("The connection closed early", rc);
                result.status = -1;
                healthy = false;
                break;
            }
            if (got == 0) break;
            watch_progress(trans);
            if (!sink(buffer.data(), got)) {
                httpTransactionAbortConnection(trans);
                healthy = false;
                break;
            }
        }
    } else if (!no_body) {
        httpTransactionAbortConnection(trans);
        healthy = false;
    }
    if (watch_end(trans)) {
        result.error = "The connection to " + where + " stalled and was closed.";
        result.status = -1;
        healthy = false;
    }
    httpDestroyTransaction(trans);
    give_back(client, healthy);
    return result;
}

}
