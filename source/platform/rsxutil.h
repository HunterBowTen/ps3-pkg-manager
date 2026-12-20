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
// False when no flip was queued (gcmSetFlip failed): the frame stays in the back buffer to be flipped again.
bool flip();
s32 last_flip_error();
bool flip_done();

// What the system says about a flip that has not completed.
struct HeldFlip {
    u32 status = 0;
    u64 vblanks = 0;
    bool flipped_since = false;
    u32 video_state = 0xFF;
};
HeldFlip held_flip();

// Debug only: 1 = queue no flip but wait for it (the freeze), 2 = report one gcmSetFlip failure.
enum FlipFault { kFlipFaultNone = 0, kFlipFaultDrop = 1, kFlipFaultFail = 2 };
void inject_flip_fault(FlipFault fault);
void wait_flip();
void shutdown();

gcmContextData* context();
u32 color_offset(u32 index);

}
