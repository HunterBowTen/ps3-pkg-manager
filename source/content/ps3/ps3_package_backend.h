#pragma once

#include <string>

#include "content/api/backend.h"
#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_psn_art.h"
#include "content/ps3/rules_ps3.h"

namespace content {

class Ps3PackageBackend : public Backend {
public:
    const char* package_magic() const override { return "\x7F" "PKG"; }
    bool parse_package_header(const std::string& head, store::PackageHeader& out) const override {
        return ps3::parse_package_header(head, out);
    }
    bool read_package_sfo(const std::string& path, std::string& bytes) const override {
        return store::ps3pkg::read_sfo(path, bytes);
    }
    bool package_icon(const ByteReader& read, uint64_t size, std::string* png, std::string& problem) const override {
        return store::psnart::icon_png(read, size, png, problem);
    }
    bool package_background(const ByteReader& read, uint64_t size, std::string* png, std::string& problem) const override {
        return store::psnart::background_png(read, size, png, problem);
    }
    bool package_art(const ByteReader& read, uint64_t size, const std::string& rap, std::string& out,
                     std::string& problem) const override {
        return store::psnart::from_package(read, size, rap, out, problem);
    }
    std::string package_art_problem() const override {
        return store::psnart::art_keys() ? std::string() : std::string(store::psnart::kArtNeedsKeys);
    }
    bool license_absent(const std::string& rap) const override { return store::license::rap_absent(rap); }
};

}
