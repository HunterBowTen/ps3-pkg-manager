#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

#define N_(text) text
#define Nn_(one, other) one, other

namespace lib {

struct Language {
    const char* code;
    const char* name;
};
const Language* languages(size_t& count);
std::string supported_language(const std::string& system);

void set_language_directory(const std::string& directory);
void set_language(const std::string& code);
const std::string& language();

bool load_language(const std::string& code, std::string_view po, std::string* problem = nullptr);

const char* T(const char* en);
std::string T(const std::string& en);

std::string Tf(const char* en, std::initializer_list<std::string> args);
std::string Tf(const std::string& en, std::initializer_list<std::string> args);

std::string Tn(uint64_t n, const char* one, const char* other, std::initializer_list<std::string> args = {});

std::string fill(std::string text, std::initializer_list<std::string> args);

int plural_form(const std::string& plural_forms, uint64_t n);

}
