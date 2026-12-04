#pragma once
#include <string>

namespace test {
using Fn = void (*)();
struct Register {
    Register(const char* name, Fn fn);
};
void fail(const char* file, int line, const char* expression);
const std::string& temp_dir();
bool keys_loaded();
}

#define TEST(name)                                         \
    static void test_##name();                             \
    static test::Register register_##name(#name, test_##name); \
    static void test_##name()

#define NEED_KEYS()                      \
    do {                                 \
        if (!test::keys_loaded()) return; \
    } while (0)

#define CHECK(condition) \
    do {                 \
        if (!(condition)) test::fail(__FILE__, __LINE__, #condition); \
    } while (0)
