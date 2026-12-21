#include "platform/curl_transfer.h"

#include <stdlib.h>

#include <algorithm>
#include <new>

#include "core/text.h"
#include "net/client.h"
#include "net/http_plain.h"

namespace lib {

namespace {

struct Call {
    HttpRawResult* result;
    const BodySink* sink;
    const HeadHook* head;
    const std::atomic<bool>* closing;
    bool head_done = false;
    bool stopped = false;
    bool out_of_memory = false;
    bool threw = false;
};

template <class Work>
size_t without_exceptions(Call* c, Work work) {
    try {
        return work();
    } catch (const std::bad_alloc&) {
        c->out_of_memory = true;
    } catch (...) {
        c->threw = true;
    }
    c->stopped = true;
    return 0;
}

size_t header_line(Call* c, char* data, size_t length) {
    std::string line(data, length);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    HttpRawResult& r = *c->result;
    if (starts_with(line, "HTTP/")) {
        r = HttpRawResult();
        const size_t space = line.find(' ');
        if (space != std::string::npos) r.status = atoi(line.c_str() + space + 1);
        return length;
    }
    const size_t colon = line.find(':');
    if (colon == std::string::npos) return length;
    const std::string key = lower(trim(line.substr(0, colon))), value = trim(line.substr(colon + 1));
    if (!http_header_field(r, key, value) && key == "content-length")
        r.content_length = strtoull(value.c_str(), nullptr, 10);
    return length;
}

bool run_head(Call* c) {
    c->head_done = true;
    HttpRawResult& r = *c->result;
    const bool redirect = r.status >= 300 && r.status < 400 && !r.location.empty();
    if (redirect || r.status == 204 || r.status == 304) return false;
    return !*c->head || (*c->head)(r);
}

size_t body_chunk(Call* c, char* data, size_t length) {
    if (!c->head_done && !run_head(c)) {
        c->stopped = true;
        return 0;
    }
    if (*c->sink && !(*c->sink)(data, length)) {
        c->stopped = true;
        return 0;
    }
    return length;
}

size_t on_header(char* data, size_t size, size_t count, void* user) {
    Call* c = static_cast<Call*>(user);
    return without_exceptions(c, [&] { return header_line(c, data, size * count); });
}

size_t on_body(char* data, size_t size, size_t count, void* user) {
    Call* c = static_cast<Call*>(user);
    return without_exceptions(c, [&] { return body_chunk(c, data, size * count); });
}

int on_progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const Call* c = static_cast<const Call*>(user);
    return (c->closing && *c->closing) || http_stop_requested() ? 1 : 0;
}

}

HttpRawResult curl_transfer(CURL* curl, const std::string& method, const std::string& url, const std::string& body,
                            const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                            const BodySink& sink, const HeadHook& head, const CurlSettings& settings, CurlOutcome& outcome) {
    HttpRawResult result;
    Call call{&result, &sink, &head, settings.closing};
    curl_slist* list = nullptr;
    bool has_agent = false;
    for (const auto& [name, value] : headers) {
        list = curl_slist_append(list, (name + ": " + value).c_str());
        has_agent = has_agent || iequals(name, "User-Agent");
    }
    if (!has_agent) curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent());
    list = curl_slist_append(list, "Expect:");
    const bool verify = !http_skip_verification();
    const long timeout = timeout_seconds > 0 ? timeout_seconds : 30;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, outcome.detail);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, std::min(timeout, settings.connect_timeout_s));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, timeout);
    if (settings.ca_file) curl_easy_setopt(curl, CURLOPT_CAINFO, settings.ca_file);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &call);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &call);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &call);
    if (method == "HEAD") {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    } else if (method != "GET" || !body.empty()) {
        if (!body.empty() || method == "POST") {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body.size());
        }
        if (method != "POST") curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
    }
    outcome.code = curl_easy_perform(curl);
    if (!call.head_done && outcome.code == CURLE_OK && method != "HEAD")
        without_exceptions(&call, [&] { return (size_t)run_head(&call); });
    // A stop asked for by a callback is not a failure, whatever code curl gives it: over HTTP/1.1 it is
    // CURLE_WRITE_ERROR, over HTTP/2 often CURLE_RECV_ERROR (the stream is reset).
    outcome.failed = outcome.code != CURLE_OK && !call.stopped;
    if (outcome.failed) result.status = -1;
    if (call.out_of_memory || call.threw) {
        outcome.failed = false;
        result.status = -1;
        result.error = call.out_of_memory ? "not enough memory" : "The download ended early.";
    }
    curl_slist_free_all(list);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, nullptr);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, nullptr);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, nullptr);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr);
    return result;
}

}
