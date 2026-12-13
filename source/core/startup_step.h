#pragma once

#include <string>
#include <vector>

namespace lib {

// Startup writes each step to a small file before running it and deletes the file once the
// first frame is on screen. A launch that never got that far leaves the file behind, so the next
// launch can say which step it stopped at, even after a freeze that took the whole console down.
namespace startup_step {

// The steps, in order. Their English names are the keys of their translations.
enum class Step { System, Fonts, Network, UsbDrives, Video, Sound, Store, Catalog, FirstScreen, kCount };

// English name of a step.
const char* name(Step step);

// Starts the record in `path`. Returns the step a previous launch stopped at, if its file is still
// there and names a known step; Step::kCount otherwise. It runs before the log is open, so the
// caller logs the answer.
Step begin(const std::string& path);

// Records that `step` is starting. Does nothing before begin() or after finish().
void enter(Step step);

// Startup is over: deletes the file.
void finish();

// The last `count` lines of the log at `path`, oldest first, for the report a user can photograph.
// Lines with an address in them ("://") are left out: a photo of the report may be posted in public.
std::vector<std::string> log_tail(const std::string& path, int count);

}

}
