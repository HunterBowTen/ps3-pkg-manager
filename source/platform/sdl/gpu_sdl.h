#pragma once
#include <stdint.h>

#include <string>

struct SDL_Renderer;
struct SDL_Texture;

namespace gfx {
class GpuLink;
}

namespace platform::sdl::gpu {

bool supported(SDL_Renderer* renderer, std::string& why);

gfx::GpuLink* start(SDL_Renderer* renderer);

void render(SDL_Texture* target);

bool catch_up(SDL_Texture* target);

void render_again(SDL_Texture* target);

void device_reset();

bool read_target(SDL_Texture* target, int w, int h, uint32_t* out);

}
