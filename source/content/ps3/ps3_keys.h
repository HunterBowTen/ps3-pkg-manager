#pragma once
#include <stddef.h>
#include <stdint.h>

#include <initializer_list>
#include <string>

namespace store::ps3keys {

enum class Id {
    PkgPs3,
    PkgPsp,
    RapInit,
    RapPbox,
    RapE1,
    RapE2,
    NpdrmConst,
    RifKey,
    RifSignPrivate,
    EdatOmacTitle,
    EdatOmacHeader,
    EdatFreeLicence,
    EdatSdatKey,
    EdatDataKey0,
    EdatDataKey1,
    Count
};

const char* name(Id id);
size_t size(Id id);
const uint8_t* get(Id id);
bool have(Id id);
bool have_all(std::initializer_list<Id> ids);

bool packages();
bool licences();
bool npdrm_files();
// Whether this build has keys built in (a release build does; a build without a keys file does not).
bool built_in();

struct Status {
    bool found = false;
    std::string path;
    int loaded = 0;
    int rejected = 0;
    int unknown = 0;
};

Status load(const std::string& path);
Status load_text(const std::string& text, const std::string& path = "");
void clear(bool builtins = true);
const Status& status();
std::string about_text();

}
