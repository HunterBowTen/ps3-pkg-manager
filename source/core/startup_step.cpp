#include "core/startup_step.h"

#include <stdio.h>
#include <string.h>

namespace lib {
namespace startup_step {

namespace {

const char* const kNames[] = {"System start", "Fonts", "Network", "USB drives",  "Video",
                               "Sound",        "Store", "Catalog", "First screen"};
static_assert(sizeof kNames / sizeof kNames[0] == (size_t)Step::kCount, "one name per step");

std::string g_path;

}

const char* name(Step step) { return step < Step::kCount ? kNames[(int)step] : ""; }

Step begin(const std::string& path) {
    g_path = path;
    Step stopped = Step::kCount;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char line[64] = {0};
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            for (int i = 0; i < (int)Step::kCount; ++i)
                if (strcmp(line, kNames[i]) == 0) stopped = (Step)i;
        }
        fclose(f);
    }
    return stopped;
}

void enter(Step step) {
    if (g_path.empty() || step >= Step::kCount) return;
    FILE* f = fopen(g_path.c_str(), "wb");
    if (!f) return;
    fputs(kNames[(int)step], f);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

std::vector<std::string> log_tail(const std::string& path, int count) {
    std::vector<std::string> lines;
    FILE* f = count > 0 ? fopen(path.c_str(), "rb") : nullptr;
    if (!f) return lines;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!*line || strstr(line, "://")) continue;
        lines.push_back(line);
        if ((int)lines.size() > count) lines.erase(lines.begin());
    }
    fclose(f);
    return lines;
}

void finish() {
    if (g_path.empty()) return;
    remove(g_path.c_str());
    g_path.clear();
}

}
}
