#pragma once
#include <array>
#include <functional>
#include <string>
#include "store/catalog.h"

namespace store::license {
using Key = std::array<uint8_t, 16>;
bool valid_content_id(const std::string& id);
bool rap_absent(const std::string& text);
bool rap_missing(const std::string& text);
bool rap_not_required(const std::string& text);
bool decode_rap(const std::string& text, Key& rap);
bool rap_to_key(const Key& rap, Key& key);
struct Recovery {
    bool found = false;
    Key rap{};
    std::string source;
    std::string problem;
    bool payload_checked = false;
};
Recovery recover_at(const Item& item, const std::vector<std::string>& rap_folders, const std::string& home);
bool make_rif(const Key& rap, const std::string& content_id, const std::string& act,
              const Key& idps, std::string& rif, std::string& problem);
struct Result {
    bool ok = true;
    std::string message;
};
Result prepare_at(const Item& item, const std::string& rap_folder, const std::string& home,
                  const std::function<bool(Key&)>& read_idps,
                  const std::vector<std::string>& recovery_folders = {});
Result prepare(const Item& item);
void use_console_paths(bool on);
}
