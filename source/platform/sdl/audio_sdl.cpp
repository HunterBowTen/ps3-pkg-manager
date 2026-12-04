#include <SDL.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "pal/services.h"

namespace platform {

namespace {

class SdlAudio : public pal::AudioOut {
public:
    bool start(Render render) override {
        const char* env = getenv("PKGM_AUDIO");
        if (env && strcmp(env, "0") == 0) return false;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            LOG("audio: SDL_InitSubSystem: %s", SDL_GetError());
            return false;
        }
        render_ = render;
        SDL_AudioSpec want{}, have{};
        want.freq = 48000;
        want.format = AUDIO_F32SYS;
        want.channels = 2;
        want.samples = 512;
        want.callback = [](void* user, Uint8* stream, int bytes) {
            static_cast<SdlAudio*>(user)->render_((float*)stream, bytes / (int)(2 * sizeof(float)));
        };
        want.userdata = this;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (!device_) {
            LOG("audio: SDL_OpenAudioDevice: %s", SDL_GetError());
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            return false;
        }
        SDL_PauseAudioDevice(device_, 0);
        return true;
    }

    void stop() override {
        if (!device_) return;
        SDL_CloseAudioDevice(device_);
        device_ = 0;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

private:
    Render render_ = nullptr;
    SDL_AudioDeviceID device_ = 0;
};

SdlAudio g_audio;

}

pal::AudioOut& sdl_audio() { return g_audio; }

}
