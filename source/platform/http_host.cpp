#include <ctype.h>
#include <netdb.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "core/text.h"
#include "pal/services.h"
#include "net/http.h"
#include "net/http_plain.h"
#include "net/url.h"

namespace lib {

bool http_init() { return true; }
void http_shutdown() {}
void http_transport_abort_all() {}

namespace {

ssize_t host_recv(int fd, void* buffer, size_t size) { return recv(fd, buffer, size, 0); }
ssize_t host_send(int fd, const void* data, size_t size) { return send(fd, data, size, 0); }
bool host_readable(int fd, int timeout_ms) {
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, timeout_ms) > 0;
}
void host_close(int fd) { close(fd); }
const PlainSocketIo kHostIo{host_recv, host_send, host_readable, host_close, pal::clock};

int connect_to(const Url& url, int timeout_seconds, std::string& error) {
    addrinfo hints{}, *found = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(url.host.c_str(), std::to_string(url.port).c_str(), &hints, &found) != 0 || !found) {
        error = "Could not find the server " + url.host + ".";
        return -1;
    }
    int fd = -1;
    for (addrinfo* a = found; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        timeval tv{timeout_seconds, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(found);
    if (fd < 0) error = "Could not connect to " + url.host + ":" + std::to_string(url.port) + ".";
    return fd;
}

}

HttpRawResult http_perform(const std::string& method, const std::string& url_text, const std::string& body,
                           const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                           const BodySink& sink, const HeadHook& head) {
    HttpRawResult result;
    Url url;
    if (!parse_url(url_text, url)) {
        result.error = "Invalid address.";
        return result;
    }
    if (url.scheme == "https") {
        result.error = "HTTPS is not available in the host build.";
        return result;
    }
    std::string error;
    const int fd = connect_to(url, timeout_seconds, error);
    return http_plain_perform(kHostIo, fd, url, method, body, headers, timeout_seconds, sink, head, error);
}

}
