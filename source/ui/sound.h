#pragma once
#include "core/audio.h"

namespace store {
struct Config;
}

namespace ui {

using lib::audio::Sfx;

void sound(Sfx s);
bool take_sound_played();

void apply_sound(const store::Config& cfg);

}
