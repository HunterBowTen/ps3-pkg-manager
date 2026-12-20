#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_keys_builtin.h"

#include <string.h>

#include <algorithm>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/sha256.h"
#include "core/text.h"

namespace store::ps3keys {
namespace {

struct Known {
    const char* name;
    size_t size;
    const char* sha256;
};

const Known kKnown[(int)Id::Count] = {
    {"pkg_key_ps3", 16, "9f59799419060804ae46982ba023f56c897206b951daeb507b8dcb384e597b5f"},
    {"pkg_key_psp", 16, "3071f966c90bf91e16a81e14b4dc7ac24267dcd95d9311fc0be97acd910d1e5f"},
    {"rap_init_key", 16, "ae5fcb75a631aa3e1e7a514c1eb42cb90e7f0ff83743f8769e6de7be64ff94db"},
    {"rap_pbox", 16, "55fc59e4f6e0108b3571c5116c48693c9aad30d0ba3b6588ffe4ffdda647ca0d"},
    {"rap_e1", 16, "1a3957f45ab695cc253fc6a36c523d3f1d407a80c4c4447b7761fb981cedb6f8"},
    {"rap_e2", 16, "68eea3a6be8762b43f4cb52d4c4e5efa8e19d0791d3ddde1d2a4f97ae10678e9"},
    {"npdrm_const", 16, "5b22595523089d80177fa4aa5069533b0c94e4551ef081bc502318bfe8119410"},
    {"rif_key", 16, "4a10d14a4b1f3e80f4b544d3484ce864bf131c2bb9d20e800feecc519acc7332"},
    {"rif_sign_private", 20, "cc6ba92d99fd5652eaab141a40d819c998dd195122a813d173de591582a3fe38"},
    {"edat_omac_title", 16, "842193d954d2476741563151d674deec1549d11a03000be97d2e8c93b6100d04"},
    {"edat_omac_header", 16, "7eddc78a29cd6ecaecf46d101ab2143d018861bebecf3608f84909ed825fdc63"},
    {"edat_free_licence", 16, "54978dc85d27e051d571cbd3cdf330ff444ee31a909f75d46f9ea6139d86968b"},
    {"edat_sdat_key", 16, "e72fbe08bd7e9970564baaa97f84a6962865b3843f893637470df6df47727c56"},
    {"edat_data_key_0", 16, "cfa5223b91a38855b43bc5a7e7ccaf15ae6a68331b53419acfc767e22d6a6330"},
    {"edat_data_key_1", 16, "aeba3d895e250ea2bc55ed9513a67cf9d27150b96381944c016b60b92dde7053"},
};

uint8_t g_value[(int)Id::Count][20];
bool g_have[(int)Id::Count];
Status g_status;

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}

const char* name(Id id) { return kKnown[(int)id].name; }
size_t size(Id id) { return kKnown[(int)id].size; }
const uint8_t* get(Id id) { return g_have[(int)id] ? g_value[(int)id] : nullptr; }
bool have(Id id) { return g_have[(int)id]; }
bool have_all(std::initializer_list<Id> ids) {
    for (Id id : ids)
        if (!have(id)) return false;
    return true;
}

bool packages() { return have_all({Id::PkgPs3, Id::PkgPsp}); }
bool licences() {
    return have_all({Id::RapInit, Id::RapPbox, Id::RapE1, Id::RapE2, Id::NpdrmConst, Id::RifKey, Id::RifSignPrivate});
}
bool built_in() { return kBuiltinCount > 0; }
bool npdrm_files() {
    return have_all({Id::RapInit, Id::RapPbox, Id::RapE1, Id::RapE2, Id::EdatOmacTitle, Id::EdatOmacHeader,
                     Id::EdatFreeLicence, Id::EdatSdatKey, Id::EdatDataKey0, Id::EdatDataKey1});
}

void clear(bool builtins) {
    memset(g_value, 0, sizeof g_value);
    memset(g_have, 0, sizeof g_have);
    g_status = Status();
    if (!builtins) return;
    for (size_t i = 0; i < kBuiltinCount; ++i) {
        const int index = (int)kBuiltin[i].id;
        memcpy(g_value[index], kBuiltin[i].value, kKnown[index].size);
        g_have[index] = true;
    }
}

Status load_text(const std::string& text, const std::string& path) {
    clear();
    g_status.found = true;
    g_status.path = path;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        line = lib::trim(line);
        if (line.empty()) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            ++g_status.rejected;
            LOG("keys: a line without \"name = hex\" was ignored");
            continue;
        }
        const std::string key_name = lib::lower(lib::trim(line.substr(0, eq)));
        const std::string hex = lib::trim(line.substr(eq + 1));
        int index = -1;
        for (int i = 0; i < (int)Id::Count; ++i)
            if (key_name == kKnown[i].name) index = i;
        if (index < 0) {
            ++g_status.unknown;
            LOG("keys: %s is not a key PKG Manager uses; ignored", key_name.substr(0, 40).c_str());
            continue;
        }
        const Known& known = kKnown[index];
        uint8_t bytes[20] = {};
        bool ok = hex.size() == known.size * 2;
        for (size_t i = 0; ok && i < known.size; ++i) {
            const int hi = hex_digit(hex[2 * i]), lo = hex_digit(hex[2 * i + 1]);
            if (hi < 0 || lo < 0) ok = false;
            else bytes[i] = (uint8_t)(hi << 4 | lo);
        }
        if (ok) {
            lib::Sha256 digest;
            digest.update(bytes, known.size);
            ok = digest.hex() == known.sha256;
        }
        if (!ok) {
            ++g_status.rejected;
            LOG("keys: %s does not match its checksum; ignored", known.name);
            memset(bytes, 0, sizeof bytes);
            continue;
        }
        if (!g_have[index]) ++g_status.loaded;
        memcpy(g_value[index], bytes, known.size);
        g_have[index] = true;
        memset(bytes, 0, sizeof bytes);
    }
    LOG("keys: %d of %d keys loaded from %s (%d rejected, %d unknown)", g_status.loaded, (int)Id::Count,
        path.empty() ? "text" : path.c_str(), g_status.rejected, g_status.unknown);
    return g_status;
}

Status load(const std::string& path) {
    std::string text;
    if (!lib::file_exists(path) || !lib::read_file(path, text, 64 * 1024)) {
        clear();
        g_status.path = path;
        LOG("keys: no keys file at %s; features that need keys are off", path.c_str());
        return g_status;
    }
    const Status status = load_text(text, path);
    std::fill(text.begin(), text.end(), '\0');
    return status;
}

const Status& status() { return g_status; }

std::string about_text() {
    if (!g_status.found && built_in())
        return lib::T("Keys file: not found. Licences and package icons and backgrounds use PKG Manager's built-in "
                      "keys. Avatar and theme pictures need the keys file. See the README, Keys file.");
    if (!g_status.found)
        return lib::T("Keys file: not found. This build has no built-in keys, so licences, avatar and theme "
                      "pictures, and package icons and backgrounds are off. See the README, Keys file.");
    std::string text = lib::Tf("Keys file: found, {1} of {2} keys loaded.",
                               {std::to_string(g_status.loaded), std::to_string((int)Id::Count)});
    if (g_status.loaded < (int)Id::Count)
        text += std::string(" ") + lib::T("Some keys are missing or wrong, so the features that need them are off; the log names them.");
    return text;
}

}
