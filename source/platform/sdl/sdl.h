#pragma once
#include <stdint.h>

#include <string>

namespace platform::sdl {

void set_script(const std::string& script, const std::string& shot_dir);

std::string downloads_folder();
bool show_in_folder(const std::string& path, std::string& problem);

void pump_events();
int frame_width();
int frame_height();
void show_again();
void window_resized();
void renderer_reset(bool device);
void request_shot(const std::string& path, bool window);
bool shot_pending();
bool window_to_logical(float x, float y, int& lx, int& ly);
bool touch_seen();
void set_title_suffix(const std::string& suffix);
void toggle_fullscreen();
void resize_window(int w, int h);
bool quit_requested();
bool take_typed_text(std::string& out);
bool take_typed_keys(std::string& out);

}
