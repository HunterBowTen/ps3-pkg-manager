#pragma once
#include <ppu-types.h>
#include <rsx/rsx.h>

namespace ps3video {

constexpr u32 kCommandBufferSize = 0x100000;
constexpr u32 kHostSize = 32 * 1024 * 1024;

extern u32 display_width, display_height;
extern u32 vblank_ms;
extern u32* color_buffer[2];
extern u32 color_pitch;
extern u32 current;
extern u32* frame_buffer;
extern u32 frame_width, frame_height, frame_pitch;

void copy_frame_to(u32 index);

bool init(void* host_memory, u32 size, u32 max_frame_height = 0, bool frame_buffer = true);
bool make_frame_buffer(u32 max_frame_height);
void flip();
bool flip_done();
void wait_flip();
void shutdown();

gcmContextData* context();
u32 color_offset(u32 index);

}
