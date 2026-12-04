#include "net/retry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "core/text.h"

namespace lib {

namespace {

int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

}

bool retryable_status(int status) {
    return status < 0 || status == 408 || status == 425 || status == 429 || status == 500 || status == 502 ||
           status == 503 || status == 504;
}

int backoff_ms(const RetryPolicy& policy, int next, uint64_t random) {
    int64_t ceiling = std::max(0, policy.base_ms);
    for (int i = 2; i < next && ceiling < policy.cap_ms; ++i) ceiling *= 2;
    ceiling = std::min<int64_t>(ceiling, std::max(0, policy.cap_ms));
    return (int)(random % (uint64_t)(ceiling + 1));
}

int64_t retry_after_seconds(const std::string& value, int64_t now_unix) {
    const std::string v = trim(value);
    if (v.empty()) return -1;
    if (v.find_first_not_of("0123456789") == std::string::npos)
        return v.size() > 9 ? -1 : (int64_t)strtoll(v.c_str(), nullptr, 10);
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    char month[4] = {};
    if (sscanf(v.c_str(), "%*3s, %d %3s %d %d:%d:%d", &day, month, &year, &hour, &minute, &second) != 6) return -1;
    static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int m = 0;
    for (int i = 0; i < 12; ++i)
        if (strcmp(month, kMonths[i]) == 0) m = i + 1;
    if (!m || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) return -1;
    const int64_t at = days_from_civil(year, m, day) * 86400 + hour * 3600 + minute * 60 + second;
    return at > now_unix ? at - now_unix : 0;
}

int64_t retry_wait_ms(const RetryPolicy& policy, const std::string& method, const HttpResponse& response, int next,
                      int64_t now_unix, uint64_t random) {
    if (next > policy.attempts) return -1;
    if (method != "GET" && method != "HEAD") return -1;
    if (response.ok() || !retryable_status(response.status)) return -1;
    if (response.status == 429 || response.status == 503) {
        const int64_t asked = retry_after_seconds(response.retry_after, now_unix);
        if (asked > policy.max_retry_after_s) return -1;
        if (asked >= 0) return asked * 1000;
    }
    return backoff_ms(policy, next, random);
}

}
