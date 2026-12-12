#include "core/usb_ext.h"

namespace lib::usb_ext {

void start() {}
void shutdown() {}
std::vector<Volume> volumes() { return {}; }
bool handles(const std::string&) { return false; }
std::string describe(const std::string&) { return ""; }
bool list(const std::string&, std::vector<DirEntry>&) { return false; }
bool is_dir(const std::string&) { return false; }
uint64_t size(const std::string&, bool* found) {
    if (found) *found = false;
    return 0;
}
bool read_all(const std::string&, std::string&, uint64_t) { return false; }
bool write_all(const std::string&, const std::string&) { return false; }
bool make_dir(const std::string&) { return false; }
bool remove_file(const std::string&) { return false; }
bool remove_dir(const std::string&) { return false; }
bool rename(const std::string&, const std::string&) { return false; }
FILE* open_read(const std::string&) { return nullptr; }
FILE* open_write(const std::string&, bool) { return nullptr; }
bool seek(FILE*, uint64_t, bool& handled) {
    handled = false;
    return false;
}
bool free_space(const std::string&, uint64_t&) { return false; }

}
