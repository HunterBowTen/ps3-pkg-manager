#include <stdio.h>

#include "core/fs.h"
#include "core/startup_step.h"
#include "test.h"

namespace {
using lib::startup_step::Step;
namespace startup = lib::startup_step;

std::string path() { return lib::join_path(test::temp_dir(), "startup-step.txt"); }
}

TEST(startup_step_a_finished_launch_leaves_nothing) {
    remove(path().c_str());
    CHECK(startup::begin(path()) == Step::kCount);
    startup::enter(Step::System);
    startup::enter(Step::FirstScreen);
    startup::finish();
    CHECK(!lib::file_exists(path()));
    CHECK(startup::begin(path()) == Step::kCount);
    startup::finish();
}

TEST(startup_step_names_the_step_a_launch_stopped_at) {
    remove(path().c_str());
    startup::begin(path());
    startup::enter(Step::Network);
    startup::enter(Step::UsbDrives);
    CHECK(startup::begin(path()) == Step::UsbDrives);
    CHECK(std::string(startup::name(Step::UsbDrives)) == "USB drives");
    startup::finish();
}

TEST(startup_step_ignores_a_file_it_does_not_understand) {
    FILE* f = fopen(path().c_str(), "wb");
    CHECK(f != nullptr);
    fputs("\x01garbage", f);
    fclose(f);
    CHECK(startup::begin(path()) == Step::kCount);
    startup::finish();
    CHECK(!lib::file_exists(path()));
}

TEST(startup_step_does_nothing_before_begin_or_after_finish) {
    remove(path().c_str());
    startup::finish();
    startup::enter(Step::Video);
    CHECK(!lib::file_exists(path()));
}

TEST(startup_step_log_tail_keeps_the_last_lines_without_addresses) {
    const std::string log = lib::join_path(test::temp_dir(), "tail.log");
    FILE* f = fopen(log.c_str(), "wb");
    CHECK(f != nullptr);
    for (int i = 1; i <= 30; ++i) fprintf(f, "[ %d.000] line %d\n", i, i);
    fputs("[ 31.000] HTTP GET http://example.test/list.json\n", f);
    fputs("\n", f);
    fclose(f);
    const std::vector<std::string> tail = startup::log_tail(log, 20);
    CHECK(tail.size() == 20);
    CHECK(tail.front() == "[ 11.000] line 11");
    CHECK(tail.back() == "[ 30.000] line 30");
    CHECK(startup::log_tail(lib::join_path(test::temp_dir(), "missing.log"), 20).empty());
}
