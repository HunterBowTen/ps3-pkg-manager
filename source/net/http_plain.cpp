#include "net/http_plain.h"

#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "core/text.h"
#include "net/client.h"
#include "pal/services.h"

namespace lib {

namespace {

class Socket {
public:
    Socket(const PlainSocketIo& io, int fd, int timeout_seconds)
        : io_(io), fd_(fd), timeout_ms_((timeout_seconds > 0 ? timeout_seconds : 30) * 1000) {}
    ~Socket() {
        if (fd_ >= 0) io_.close(fd_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    int get() {
        if (pos_ == len_) {
            if (!readable()) return -1;
            const ssize_t n = io_.recv(fd_, buffer_, sizeof buffer_);
            if (n <= 0) return -1;
            pos_ = 0;
            len_ = (size_t)n;
        }
        return (unsigned char)buffer_[pos_++];
    }
    bool line(std::string& out) {
        out.clear();
        for (int c; (c = get()) >= 0;) {
            if (c == '\n') {
                if (!out.empty() && out.back() == '\r') out.pop_back();
                return true;
            }
            out += (char)c;
            if (out.size() > 16384) return false;
        }
        return false;
    }
    ssize_t read(char* dst, size_t max) {
        if (pos_ < len_) {
            const size_t n = std::min(max, len_ - pos_);
            memcpy(dst, buffer_ + pos_, n);
            pos_ += n;
            return (ssize_t)n;
        }
        if (!readable()) return -1;
        return io_.recv(fd_, dst, max);
    }
    bool send_all(const std::string& data) {
        for (size_t sent = 0; sent < data.size();) {
            const ssize_t n = io_.send(fd_, data.data() + sent, data.size() - sent);
            if (n <= 0) return false;
            sent += (size_t)n;
        }
        return true;
    }

private:
    bool readable() {
        return http_wait_in_slices(io_.clock(), [this](int slice_ms) { return io_.wait_readable(fd_, slice_ms); },
                                   timeout_ms_);
    }

    const PlainSocketIo& io_;
    int fd_;
    int timeout_ms_;
    char buffer_[16384];
    size_t pos_ = 0, len_ = 0;
};

}

bool http_header_field(HttpRawResult& result, const std::string& lower_key, const std::string& value) {
    if (lower_key == "location") result.location = value;
    else if (lower_key == "content-type") result.content_type = value;
    else if (lower_key == "content-range") result.content_range = value;
    else if (lower_key == "etag") result.etag = value;
    else if (lower_key == "retry-after") result.retry_after = value;
    else if (lower_key == "last-modified") result.last_modified = value;
    else return false;
    return true;
}

HttpRawResult http_plain_perform(const PlainSocketIo& io, int fd, const Url& url, const std::string& method,
                                 const std::string& body, const std::vector<std::pair<std::string, std::string>>& headers,
                                 int timeout_seconds, const BodySink& sink, const HeadHook& head, std::string error) {
    HttpRawResult result;
    result.error = std::move(error);
    Socket socket(io, fd, timeout_seconds);
    if (fd < 0) return result;

    std::string request = method + " " + url.path + " HTTP/1.1\r\nHost: " + url.host +
                          (url.port != 80 ? ":" + std::to_string(url.port) : "") +
                          "\r\nConnection: close\r\n";
    bool has_agent = false;
    for (const auto& [k, v] : headers) {
        request += k + ": " + v + "\r\n";
        has_agent = has_agent || iequals(k, "User-Agent");
    }
    if (!has_agent) request += "User-Agent: " + std::string(user_agent()) + "\r\n";
    if (!body.empty()) request += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    request += "\r\n" + body;
    if (!socket.send_all(request)) {
        result.error = "Could not send the request to " + url.host + ".";
        return result;
    }

    std::string line;
    if (!socket.line(line) || !starts_with(line, "HTTP/")) {
        result.error = "No answer from " + url.host + ".";
        return result;
    }
    const size_t space = line.find(' ');
    result.status = space == std::string::npos ? -1 : atoi(line.c_str() + space + 1);
    bool chunked = false;
    int64_t length = -1;
    while (socket.line(line) && !line.empty()) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = lower(trim(line.substr(0, colon)));
        const std::string value = trim(line.substr(colon + 1));
        if (http_header_field(result, key, value)) continue;
        if (key == "content-length") length = atoll(value.c_str());
        else if (key == "transfer-encoding") chunked = icontains(value, "chunked");
    }
    if (length > 0) result.content_length = (uint64_t)length;
    const bool redirect = result.status >= 300 && result.status < 400 && !result.location.empty();
    if (method == "HEAD" || redirect || result.status == 204 || result.status == 304) return result;
    if (head && !head(result)) return result;

    std::vector<char> buffer(64 * 1024);
    const auto cut_off = [&] {
        result.error = "The connection closed early.";
        result.status = -1;
    };
    auto deliver = [&](uint64_t count) -> bool {
        while (count > 0) {
            const ssize_t n = socket.read(buffer.data(), (size_t)std::min<uint64_t>(count, buffer.size()));
            if (n <= 0) {
                cut_off();
                return false;
            }
            if (!sink(buffer.data(), (size_t)n)) return false;
            count -= (uint64_t)n;
        }
        return true;
    };
    if (chunked) {
        for (;;) {
            if (!socket.line(line)) {
                cut_off();
                break;
            }
            const uint64_t size = strtoull(line.c_str(), nullptr, 16);
            if (size == 0) break;
            if (!deliver(size)) return result;
            socket.line(line);
        }
    } else if (length >= 0) {
        deliver((uint64_t)length);
    } else {
        ssize_t n;
        while ((n = socket.read(buffer.data(), buffer.size())) > 0)
            if (!sink(buffer.data(), (size_t)n)) return result;
        if (n < 0) cut_off();
    }
    return result;
}

}
