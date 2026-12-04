#pragma once

#ifndef CURL_STATICLIB
#define CURL_STATICLIB
#endif
#include <curl/curl.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

#include "net/http.h"

namespace lib {

struct CurlSettings {
    const char* ca_file = nullptr;
    long connect_timeout_s = 20;
    const std::atomic<bool>* closing = nullptr;
};

struct CurlOutcome {
    CURLcode code = CURLE_FAILED_INIT;
    char detail[CURL_ERROR_SIZE] = "";
    bool failed = false;
};

HttpRawResult curl_transfer(CURL* curl, const std::string& method, const std::string& url, const std::string& body,
                            const std::vector<std::pair<std::string, std::string>>& headers, int timeout_seconds,
                            const BodySink& sink, const HeadHook& head, const CurlSettings& settings, CurlOutcome& outcome);

}
