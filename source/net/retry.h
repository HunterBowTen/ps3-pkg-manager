#pragma once
#include <stdint.h>

#include <string>

#include "net/http.h"

namespace lib {

bool retryable_status(int status);

int backoff_ms(const RetryPolicy& policy, int next, uint64_t random);

int64_t retry_after_seconds(const std::string& value, int64_t now_unix);

int64_t retry_wait_ms(const RetryPolicy& policy, const std::string& method, const HttpResponse& response, int next,
                      int64_t now_unix, uint64_t random);

uint64_t jitter_random();

}
