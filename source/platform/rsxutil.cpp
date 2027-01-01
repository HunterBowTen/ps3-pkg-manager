#include "platform/rsxutil.h"

#include <string.h>
#include <unistd.h>

#include <sysutil/sysutil.h>
#include <sysutil/video.h>

#include "core/log.h"
#include "platform/rsx_check.h"

namespace ps3video {

u32 display_width = 0, display_height = 0;
u32 vblank_ms = 16;
u32* color_buffer[2] = {nullptr, nullptr};
u32 color_pitch = 0;
u32 current = 0;
u32* frame_buffer = nullptr;
u32 frame_width = 0, frame_height = 0, frame_pitch = 0;

namespace {
u32 g_frame_offset = 0;
}

namespace {

gcmContextData* g_gcm = nullptr;
bool g_flip_pending = false;

constexpr u32 kSyncLabel = 255;
u32 g_sync_value = 1;

bool sync_rsx() {
    rsxSetWriteBackendLabel(g_gcm, kSyncLabel, g_sync_value);
    rsxFlushBuffer(g_gcm);
    volatile u32* label = (volatile u32*)gcmGetLabelAddress(kSyncLabel);
    for (int polls = 0; *label != g_sync_value && polls < 3334; ++polls) usleep(30);
    const bool reached = *label == g_sync_value;
    ++g_sync_value;
    return reached;
}

u32 g_color_offset[2] = {0, 0};
u32* g_depth_buffer = nullptr;
u32 g_depth_offset = 0, g_depth_pitch = 0;

void set_render_target(u32 index) {
    gcmSurface sf;
    memset(&sf, 0, sizeof sf);
    sf.colorFormat = GCM_SURFACE_A8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX;
    sf.colorOffset[0] = g_color_offset[index];
    sf.colorPitch[0] = color_pitch;
    for (int i = 1; i < 4; ++i) {
        sf.colorLocation[i] = GCM_LOCATION_RSX;
        sf.colorOffset[i] = 0;
        sf.colorPitch[i] = 64;
    }
    sf.depthFormat = GCM_SURFACE_ZETA_Z16;
    sf.depthLocation = GCM_LOCATION_RSX;
    sf.depthOffset = g_depth_offset;
    sf.depthPitch = g_depth_pitch;
    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.width = display_width;
    sf.height = display_height;
    sf.x = 0;
    sf.y = 0;
    rsxSetSurface(g_gcm, &sf);
    float scale[4] = {display_width * 0.5f, -(float)display_height * 0.5f, 0.5f, 0.0f};
    float offset[4] = {display_width * 0.5f, display_height * 0.5f, 0.5f, 0.0f};
    rsxSetViewport(g_gcm, 0, 0, (u16)display_width, (u16)display_height, 0.0f, 1.0f, scale, offset);
}

}

bool make_frame_buffer(u32 max_frame_height) {
    frame_width = display_width;
    frame_height = display_height;
    if (max_frame_height && display_height > max_frame_height) {
        frame_height = max_frame_height;
        frame_width = display_width * max_frame_height / display_height;
    }
    frame_pitch = frame_width * 4;
    frame_buffer = (u32*)rsxMemalign(64, frame_pitch * frame_height);
    if (!frame_buffer || rsxAddressToOffset(frame_buffer, &g_frame_offset) != 0) {
        LOG("video: no RSX memory for the frame buffer");
        return false;
    }
    memset(frame_buffer, 0, frame_pitch * frame_height);
    LOG("video: CPU frame buffer %ux%u%s", frame_width, frame_height,
        frame_height != display_height ? ", scaled up by the RSX" : "");
    return true;
}

bool init(void* host_memory, u32 size, u32 max_frame_height, bool with_frame_buffer) {
    if (rsxInit(&g_gcm, kCommandBufferSize, size, host_memory) != 0 || !g_gcm) {
        LOG("video: rsxInit failed");
        return false;
    }
    videoState state;
    videoResolution mode;
    if (videoGetState(0, 0, &state) != 0 || videoGetResolution(state.displayMode.resolution, &mode) != 0) {
        LOG("video: the current mode could not be read");
        return false;
    }
    videoConfiguration config;
    memset(&config, 0, sizeof config);
    config.resolution = state.displayMode.resolution;
    config.format = VIDEO_BUFFER_FORMAT_XRGB;
    config.pitch = mode.width * 4;
    sync_rsx();
    if (videoConfigure(0, &config, nullptr, 0) != 0) {
        LOG("video: videoConfigure failed");
        return false;
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);

    display_width = mode.width;
    display_height = mode.height;
    const u16 rates = state.displayMode.refreshRates;
    vblank_ms = (rates & (VIDEO_REFRESH_60HZ | VIDEO_REFRESH_59_94HZ)) ? 16
                : (rates & VIDEO_REFRESH_50HZ)                           ? 20
                : (rates & VIDEO_REFRESH_30HZ)                           ? 33
                                                                         : 16;
    color_pitch = display_width * 4;
    for (u32 i = 0; i < 2; ++i) {
        color_buffer[i] = (u32*)rsxMemalign(64, color_pitch * display_height);
        u32 offset = 0;
        if (!color_buffer[i] || rsxAddressToOffset(color_buffer[i], &offset) != 0) {
            LOG("video: no RSX memory for a %ux%u buffer", display_width, display_height);
            return false;
        }
        memset(color_buffer[i], 0, color_pitch * display_height);
        g_color_offset[i] = offset;
        gcmSetDisplayBuffer(i, offset, color_pitch, display_width, display_height);
    }
    frame_width = display_width;
    frame_height = display_height;
    if (with_frame_buffer && !make_frame_buffer(max_frame_height)) return false;
    g_depth_pitch = rsx_check::surface_pitch(display_width, 2);
    g_depth_buffer = (u32*)rsxMemalign(64, g_depth_pitch * display_height);
    if (!g_depth_buffer || rsxAddressToOffset(g_depth_buffer, &g_depth_offset) != 0) {
        LOG("video: no RSX memory for the depth surface");
        return false;
    }
    current = 0;
    set_render_target(current);
    gcmResetFlipStatus();
    LOG("video: %ux%u (resolution id %u, refresh 0x%02x: a vblank is %u ms), drawn at %ux%u%s", display_width, display_height,
        (unsigned)state.displayMode.resolution, (unsigned)rates, (unsigned)vblank_ms, frame_width, frame_height,
        frame_height != display_height ? " and scaled up by the RSX" : "");
    return true;
}

void copy_frame_to(u32 index) {
    if (frame_width == display_width && frame_height == display_height) {
        rsxSetTransferImage(g_gcm, GCM_TRANSFER_LOCAL_TO_LOCAL, g_color_offset[index], color_pitch, 0, 0, g_frame_offset,
                            color_pitch, 0, 0, display_width, display_height, 4);
        return;
    }
    gcmTransferScale scale;
    memset(&scale, 0, sizeof scale);
    scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
    scale.format = GCM_TRANSFER_SCALE_FORMAT_X8R8G8B8;
    scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
    scale.clipX = 0;
    scale.clipY = 0;
    scale.clipW = (u16)display_width;
    scale.clipH = (u16)display_height;
    scale.outX = 0;
    scale.outY = 0;
    scale.outW = (u16)display_width;
    scale.outH = (u16)display_height;
    scale.ratioX = rsxGetFixedSint32((float)frame_width / (float)display_width);
    scale.ratioY = rsxGetFixedSint32((float)frame_height / (float)display_height);
    scale.inX = 0;
    scale.inY = 0;
    scale.inW = (u16)frame_width;
    scale.inH = (u16)frame_height;
    scale.pitch = (u16)frame_pitch;
    scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
    scale.interp = GCM_TRANSFER_INTERPOLATOR_LINEAR;
    scale.offset = g_frame_offset;
    gcmTransferSurface surface;
    memset(&surface, 0, sizeof surface);
    surface.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
    surface.pitch = (u16)color_pitch;
    surface.offset = g_color_offset[index];
    rsxSetTransferScaleMode(g_gcm, GCM_TRANSFER_LOCAL_TO_LOCAL, GCM_TRANSFER_SURFACE);
    rsxSetTransferScaleSurface(g_gcm, &scale, &surface);
}

namespace {
s32 g_flip_error = 0;
u64 g_flip_vblank = 0;
s64 g_flip_time = 0;
FlipFault g_flip_fault = kFlipFaultNone;
}

bool flip() {
    const FlipFault fault = g_flip_fault;
    g_flip_fault = kFlipFaultNone;
    const s32 rc = fault == kFlipFaultFail ? (s32)0x80410001 : fault == kFlipFaultDrop ? 0 : gcmSetFlip(g_gcm, current);
    rsxFlushBuffer(g_gcm);
    if (rc != 0) {
        g_flip_error = rc;
        return false;
    }
    gcmSetWaitFlip(g_gcm);
    g_flip_vblank = gcmGetVBlankCount();
    g_flip_time = gcmGetLastFlipTime();
    g_flip_pending = true;
    current ^= 1;
    set_render_target(current);
    return true;
}

s32 last_flip_error() { return g_flip_error; }

HeldFlip held_flip() {
    HeldFlip h;
    h.status = gcmGetFlipStatus();
    const u64 vblanks = gcmGetVBlankCount();
    h.vblanks = vblanks >= g_flip_vblank ? vblanks - g_flip_vblank : 0;
    h.flipped_since = gcmGetLastFlipTime() != g_flip_time;
    videoState state;
    if (videoGetState(0, 0, &state) == 0) h.video_state = state.state;
    return h;
}

void inject_flip_fault(FlipFault fault) { g_flip_fault = fault; }

bool flip_done() {
    if (!g_flip_pending) return true;
    if (gcmGetFlipStatus() != 0) return false;
    gcmResetFlipStatus();
    g_flip_pending = false;
    return true;
}

void wait_flip() {
    for (int waited = 0; !flip_done() && waited < 100000; waited += 200) usleep(200);
}

gcmContextData* context() { return g_gcm; }
u32 color_offset(u32 index) { return g_color_offset[index & 1]; }

void shutdown() {
    if (!g_gcm) return;
    wait_flip();
    gcmSetWaitFlip(g_gcm);
    if (sync_rsx()) rsxFinish(g_gcm, 1);
    else LOG("video: the RSX did not catch up; not waited for");
    g_gcm = nullptr;
}

}
