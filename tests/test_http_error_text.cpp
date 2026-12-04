#include <string>

#include "core/i18n.h"
#include "net/http.h"
#include "test.h"
#include "ui/i18n.h"

namespace {
struct InLanguage {
    explicit InLanguage(const char* code) {
        lib::set_language_directory("assets/i18n");
        ui::set_language(code);
    }
    ~InLanguage() { ui::set_language("en"); }
};

const char* const kSamples[] = {
    "Could not connect to 127.0.0.1:9.",
    "Could not find the server example.com.",
    "No answer from https://a.example.com: Timeout was reached.",
    "No answer from https://a.example.com (0x80710092).",
    "No answer from b.example.com.",
    "No answer from https://c.example (the secure connection stalled; this console's TLS may not support the server).",
    "A secure connection to https://d.example failed: SSL connect error.",
    "A secure connection to https://d.example could not be made (0x80710a06).",
    "The request to https://e.example failed: Failure when receiving data from the peer.",
    "Could not send the request to f.example.",
    "The connection to https://g.example stalled and was closed.",
    "Could not create the request (0x80710001).",
    "The connection closed early.",
    "Invalid address.",
    "PKG Manager is closing.",
};
}

TEST(http_errors_keep_their_text_in_english) {
    InLanguage en("en");
    for (const char* s : kSamples) {
        const std::string out = lib::translate_http_error(s);
        if (out != s) printf("    \"%s\" -> \"%s\"\n", s, out.c_str());
        CHECK(out == s);
    }
    CHECK(lib::translate_http_error("Something nobody wrote.") == "Something nobody wrote.");
}

TEST(http_errors_are_translated_with_their_server) {
    InLanguage uk("uk");
    for (const char* s : kSamples) {
        const std::string out = lib::translate_http_error(s);
        if (out == s) printf("    not translated: \"%s\"\n", s);
        CHECK(out != s);
    }
    const std::string c = lib::translate_http_error("Could not connect to 127.0.0.1:9.");
    CHECK(c.find("127.0.0.1:9") != std::string::npos);
    const std::string d = lib::translate_http_error("A secure connection to https://d.example failed: SSL connect error.");
    CHECK(d.find("https://d.example") != std::string::npos && d.find("SSL connect error") != std::string::npos);
}
