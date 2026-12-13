#include <stdio.h>

#include <string>

#include "core/fs.h"
#include "core/log.h"
#include "platform/services.h"
#include "test.h"

namespace {

std::string read_all(const std::string& path) {
    std::string text;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        fclose(f);
    }
    return text;
}

struct RestoreLog {
    ~RestoreLog() {
        lib::log_close();
        lib::log_configure(platform::log_policy());
        lib::log_set_immediate(true);
    }
};

void check_started_over(const std::string& text, size_t cap) {
    CHECK(text.find("started over") != std::string::npos);
    CHECK(text.find("entry-40") != std::string::npos);
    CHECK(text.find("entry-01") == std::string::npos);
    CHECK(text.size() <= cap + 200);
}

}

TEST(log_starts_over_past_its_size_limit_keeping_the_newest_lines) {
    RestoreLog restore;
    lib::LogPolicy policy;
    policy.max_bytes = 600;
    lib::log_configure(policy);
    const std::string path = lib::join_path(test::temp_dir(), "cap-direct.log");
    lib::log_open(path);
    for (int i = 1; i <= 40; ++i) LOG("entry-%02d of the size limit test", i);
    lib::log_close();
    check_started_over(read_all(path), policy.max_bytes);
}

TEST(log_buffered_writes_each_line_right_away_and_keeps_its_size_limit) {
    RestoreLog restore;
    lib::LogPolicy policy;
    policy.buffered_writer = true;
    policy.max_bytes = 600;
    lib::log_configure(policy);
    lib::log_set_immediate(true);
    const std::string path = lib::join_path(test::temp_dir(), "cap-buffered.log");
    lib::log_open(path);
    LOG("entry-00 written before any flush");
    CHECK(read_all(path).find("entry-00") != std::string::npos);
    for (int i = 1; i <= 40; ++i) LOG("entry-%02d of the size limit test", i);
    lib::log_close();
    check_started_over(read_all(path), policy.max_bytes);
}
