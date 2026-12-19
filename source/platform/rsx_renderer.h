#pragma once
#include <ppu-types.h>

namespace gfx {
class GpuLink;
}

namespace rsx_renderer {

bool init(void* host_region, u32 region_size, bool shape_program);

gfx::GpuLink* link();

void draw();

void tick_second(u32 flips);

void poll();
bool list_waiting();

void shutdown();

}
