#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include <vector>

#include "core/audio.h"
#include "core/worker.h"

namespace lib {
void log_line(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    fputc('\n', stderr);
    va_end(a);
}
bool start_thread(std::function<void()>, pthread_t*) { return false; }
}

int main(int argc, char** argv) {
    if (argc != 4) {
        fprintf(stderr, "usage: render-track <name> <seconds> <out.f32>\n");
        return 2;
    }
    const lib::audio::Track track = lib::audio::track_from_name(argv[1]);
    if (lib::audio::track_name(track) != std::string(argv[1])) {
        fprintf(stderr, "render-track: no piece called %s\n", argv[1]);
        return 2;
    }
    lib::audio::start(nullptr);
    lib::audio::set_music_volume(100);
    lib::audio::set_track(track);
    std::vector<float> block(2 * 256);
    lib::audio::render(block.data(), 256);
    FILE* f = fopen(argv[3], "wb");
    if (!f) return 1;
    const long frames = (long)(atof(argv[2]) * lib::audio::kRate);
    for (long done = 0; done < frames; done += 256) {
        lib::audio::render(block.data(), 256);
        fwrite(block.data(), sizeof(float), block.size(), f);
    }
    return fclose(f) == 0 ? 0 : 1;
}
