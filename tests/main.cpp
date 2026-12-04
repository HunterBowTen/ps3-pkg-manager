#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <vector>

#include "content/api/backend.h"
#include "content/ps3/ps3_keys.h"
#include "core/fs.h"
#include "platform/services.h"
#include "store/store.h"
#include "test.h"

namespace test {
namespace {
struct Case {
    const char* name;
    Fn fn;
};
std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
int g_failures = 0;
std::string g_temp;
}

Register::Register(const char* name, Fn fn) { cases().push_back({name, fn}); }

void fail(const char* file, int line, const char* expression) {
    printf("    FAIL %s:%d: %s\n", file, line, expression);
    ++g_failures;
}

const std::string& temp_dir() { return g_temp; }

bool keys_loaded() {
    if (store::ps3keys::status().loaded == (int)store::ps3keys::Id::Count) return true;
    printf("    skip: needs the PS3 keys (PKGM_KEYS_FILE)\n");
    return false;
}
}

int main(int argc, char** argv) {
    setenv("TZ", "EST5", 1);
    tzset();
    const pal::Services services = platform::services();
    pal::install(services);
    content::install(content::platform_backend());
    store::Store store(services, content::platform_backend());
    lib::log_configure(platform::log_policy());
    lib::fs_configure(platform::fs_policy());
    const char* tmp = getenv("TMPDIR");
    const std::string base = std::string(tmp && *tmp ? tmp : "/tmp") + "/pkg-manager-tests-XXXXXX";
    std::vector<char> buf(base.begin(), base.end());
    buf.push_back('\0');
    const char* dir = mkdtemp(buf.data());
    if (!dir) { perror("mkdtemp"); return 2; }
    test::g_temp = dir;
    if (const char* keys = getenv("PKGM_KEYS_FILE"); keys && *keys) store::ps3keys::load(keys);
    else printf("PKGM_KEYS_FILE is not set: tests that need the PS3 keys are skipped.\n");
    int run = 0;
    for (const auto& c : test::cases()) {
        if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) continue;
        const int before = test::g_failures;
        c.fn();
        ++run;
        printf("%s %s\n", test::g_failures == before ? "ok  " : "FAIL", c.name);
    }
    lib::remove_tree(test::g_temp);
    printf("%d tests, %d failed checks\n", run, test::g_failures);
    fflush(stdout);
    fflush(stderr);
    _exit(test::g_failures ? 1 : 0);
}
