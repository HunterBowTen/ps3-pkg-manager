#pragma once

#include <sys/types.h>

#include <string>
#include <utility>
#include <vector>

#include "net/http.h"
#include "net/url.h"

namespace lib {

struct PlainSocketIo {
    ssize_t (*recv)(int fd, void* buffer, size_t size);
    ssize_t (*send)(int fd, const void* data, size_t size);
    bool (*wait_readable)(int fd, int timeout_ms);
    void (*close)(int fd);
    pal::Clock& (*clock)();
};

bool http_header_field(HttpRawResult& result, const std::string& lower_key, const std::string& value);

HttpRawResult http_plain_perform(const PlainSocketIo& io, int fd, const Url& url, const std::string& method,
                                 const std::string& body, const std::vector<std::pair<std::string, std::string>>& headers,
                                 int timeout_seconds, const BodySink& sink, const HeadHook& head, std::string error = "");

}
