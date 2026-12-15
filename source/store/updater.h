#pragma once
#include <stdint.h>

#include <string>

#include "store/catalog.h"

namespace store::updater {

enum class State { Idle, Checking, Current, Available, Downloading, Downloaded, Failed };

void check(int delay_ms = 0);
void download();
void cancel();
std::string queue_for_xmb();
bool queued();
Item self_item();
State state();
std::string available_version();
// The new release's list of changes from its GitHub notes, one change a line, each starting with "- ". In
// English as published: release notes are not translated.
std::string changelog();
std::string error();
void progress(uint64_t& done, uint64_t& total);
std::string current_version();
void shutdown();

bool newer(const std::string& release, const std::string& running);
bool parse_release(const std::string& json, std::string& tag, std::string& url, uint64_t& size, std::string& sha256);
std::string release_changes(const std::string& notes);

}
