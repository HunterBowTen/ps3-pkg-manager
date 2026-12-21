#include "platform/sdl/sdl.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/redraw.h"
#include "core/text.h"
#include "core/worker.h"
#include "pal/input.h"
#include "pal/services.h"

namespace platform {

namespace {

using namespace pal::buttons;

uint64_t now_ms() { return SDL_GetTicks64(); }

uint32_t key_bits(SDL_Keycode key) {
    switch (key) {
    case SDLK_UP: return kUp;
    case SDLK_DOWN: return kDown;
    case SDLK_LEFT: return kLeft;
    case SDLK_RIGHT: return kRight;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return kCross;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE: return kCircle;
    case SDLK_DELETE:
    case SDLK_s: return kSquare;
    case SDLK_SPACE: return kTriangle;
    case SDLK_PAGEUP:
    case SDLK_q: return kL1;
    case SDLK_PAGEDOWN:
    case SDLK_e: return kR1;
    case SDLK_HOME:
    case SDLK_z: return kL2;
    case SDLK_END:
    case SDLK_c: return kR2;
    case SDLK_TAB:
    case SDLK_F1: return kStart;
    case SDLK_F2: return kSelect;
    default: return 0;
    }
}

const struct {
    SDL_GameControllerButton button;
    uint32_t bits;
} kPadButtons[] = {
    {SDL_CONTROLLER_BUTTON_A, kCross},          {SDL_CONTROLLER_BUTTON_B, kCircle},
    {SDL_CONTROLLER_BUTTON_X, kSquare},         {SDL_CONTROLLER_BUTTON_Y, kTriangle},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, kL1},  {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, kR1},
    {SDL_CONTROLLER_BUTTON_LEFTSTICK, kL3},     {SDL_CONTROLLER_BUTTON_RIGHTSTICK, kR3},
    {SDL_CONTROLLER_BUTTON_START, kStart},    {SDL_CONTROLLER_BUTTON_BACK, kSelect},
    {SDL_CONTROLLER_BUTTON_DPAD_UP, kUp},       {SDL_CONTROLLER_BUTTON_DPAD_DOWN, kDown},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT, kLeft},   {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, kRight},
};

std::vector<SDL_GameController*> g_pads;
uint32_t g_keys_held = 0, g_keys_tapped = 0;
std::atomic<bool> g_quit{false};
int g_shots_taken = 0;

int stick(Sint16 v) { return std::max(-128, std::min(127, v / 256)); }

uint64_t g_keyboard_polled = 0;
std::string g_typed, g_key_stream;
bool g_have_typed = false;

bool keyboard_open() { return g_keyboard_polled && now_ms() - g_keyboard_polled < 250; }

void add_typed(const char* text) {
    for (const char* c = text; *c; ++c)
        if ((unsigned char)*c >= 32 && *c != 127) g_key_stream += *c;
}

std::deque<pal::PointerEvent> g_pointer;
float g_wheel_rest = 0;
bool g_touch_seen = false;
SDL_FingerID g_first_finger = 0;
int g_fingers = 0;
bool g_two_fingers = false;
int g_finger_x = 0, g_finger_y = 0;

void push_pointer(pal::PointerEvent::Kind kind, int x, int y, bool secondary = false, bool touch = false,
                  int wheel = 0) {
    pal::PointerEvent e;
    e.kind = kind;
    e.x = x;
    e.y = y;
    e.secondary = secondary;
    e.touch = touch;
    e.wheel = wheel;
    g_pointer.push_back(e);
    while (g_pointer.size() > 256) g_pointer.pop_front();
}

int g_mouse_x = 0, g_mouse_y = 0;

void on_mouse(const SDL_Event& e) {
    using Kind = pal::PointerEvent::Kind;
    int x = 0, y = 0;
    switch (e.type) {
    case SDL_MOUSEMOTION:
        if (e.motion.which == SDL_TOUCH_MOUSEID) return;
        if (!sdl::window_to_logical((float)e.motion.x, (float)e.motion.y, x, y)) return;
        g_mouse_x = x;
        g_mouse_y = y;
        if (!g_pointer.empty() && g_pointer.back().kind == Kind::Move && !g_pointer.back().touch) {
            g_pointer.back().x = x;
            g_pointer.back().y = y;
            return;
        }
        push_pointer(Kind::Move, x, y);
        return;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        if (e.button.which == SDL_TOUCH_MOUSEID) return;
        if (e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) return;
        if (!sdl::window_to_logical((float)e.button.x, (float)e.button.y, x, y)) return;
        g_mouse_x = x;
        g_mouse_y = y;
        push_pointer(e.type == SDL_MOUSEBUTTONDOWN ? Kind::Down : Kind::Up, x, y, e.button.button == SDL_BUTTON_RIGHT);
        return;
    case SDL_MOUSEWHEEL: {
        if (e.wheel.which == SDL_TOUCH_MOUSEID) return;
        g_wheel_rest += e.wheel.preciseY;
        const int notches = (int)g_wheel_rest;
        if (!notches) return;
        g_wheel_rest -= (float)notches;
        push_pointer(Kind::Wheel, g_mouse_x, g_mouse_y, false, false, -notches);
        return;
    }
    default: return;
    }
}

void on_finger(const SDL_TouchFingerEvent& f, Uint32 type) {
    using Kind = pal::PointerEvent::Kind;
    if (SDL_GetTouchDeviceType(f.touchId) != SDL_TOUCH_DEVICE_DIRECT) return;
    if (!g_touch_seen) {
        g_touch_seen = true;
        LOG("input: a touch screen");
    }
    int ww = 0, wh = 0;
    SDL_Window* window = SDL_GetWindowFromID(f.windowID);
    if (!window) window = SDL_GetMouseFocus();
    if (window) SDL_GetWindowSize(window, &ww, &wh);
    int x = 0, y = 0;
    if (!sdl::window_to_logical(f.x * (float)ww, f.y * (float)wh, x, y)) return;
    if (type == SDL_FINGERDOWN) {
        if (++g_fingers == 1) {
            g_first_finger = f.fingerId;
            g_two_fingers = false;
            g_finger_x = x;
            g_finger_y = y;
            push_pointer(Kind::Down, x, y, false, true);
        } else if (!g_two_fingers) {
            g_two_fingers = true;
            push_pointer(Kind::Cancel, g_finger_x, g_finger_y, false, true);
        }
        return;
    }
    if (type == SDL_FINGERMOTION) {
        if (f.fingerId != g_first_finger || g_two_fingers || g_fingers <= 0) return;
        g_finger_x = x;
        g_finger_y = y;
        push_pointer(Kind::Move, x, y, false, true);
        return;
    }
    if (g_fingers <= 0) return;
    if (--g_fingers > 0) return;
    if (g_two_fingers) {
        push_pointer(Kind::Down, g_finger_x, g_finger_y, true, true);
        push_pointer(Kind::Up, g_finger_x, g_finger_y, true, true);
        g_two_fingers = false;
    } else {
        push_pointer(Kind::Up, f.fingerId == g_first_finger ? x : g_finger_x, f.fingerId == g_first_finger ? y : g_finger_y,
                     false, true);
    }
}

bool script_pointer(const std::string& step) {
    using Kind = pal::PointerEvent::Kind;
    const size_t colon = step.find(':');
    if (colon == std::string::npos) return false;
    const std::string verb = step.substr(0, colon);
    int v[4] = {0, 0, 0, 0};
    const int n = sscanf(step.c_str() + colon + 1, "%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3]);
    if (verb == "move" && n == 2) {
        push_pointer(Kind::Move, v[0], v[1]);
        g_mouse_x = v[0];
        g_mouse_y = v[1];
    } else if ((verb == "click" || verb == "rclick") && n == 2) {
        push_pointer(Kind::Move, v[0], v[1]);
        push_pointer(Kind::Down, v[0], v[1], verb == "rclick");
        push_pointer(Kind::Up, v[0], v[1], verb == "rclick");
    } else if (verb == "wheel" && n == 1) {
        push_pointer(Kind::Wheel, g_mouse_x, g_mouse_y, false, false, v[0]);
    } else if (verb == "tap" && n == 2) {
        push_pointer(Kind::Down, v[0], v[1], false, true);
        push_pointer(Kind::Up, v[0], v[1], false, true);
    } else if (verb == "drag" && n == 4) {
        push_pointer(Kind::Down, v[0], v[1], false, true);
        for (int i = 1; i <= 8; ++i)
            push_pointer(Kind::Move, v[0] + (v[2] - v[0]) * i / 8, v[1] + (v[3] - v[1]) * i / 8, false, true);
        push_pointer(Kind::Up, v[2], v[3], false, true);
    } else if ((verb == "wmove" || verb == "wclick") && n == 2) {
        SDL_Event e{};
        e.type = SDL_MOUSEMOTION;
        e.motion.x = v[0];
        e.motion.y = v[1];
        SDL_PushEvent(&e);
        if (verb == "wclick") {
            for (const Uint32 type : {(Uint32)SDL_MOUSEBUTTONDOWN, (Uint32)SDL_MOUSEBUTTONUP}) {
                SDL_Event b{};
                b.type = type;
                b.button.button = SDL_BUTTON_LEFT;
                b.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
                b.button.clicks = 1;
                b.button.x = v[0];
                b.button.y = v[1];
                SDL_PushEvent(&b);
            }
        }
    } else {
        return false;
    }
    return true;
}

std::deque<std::string> g_script;
std::string g_shot_dir = ".";
uint32_t g_script_held = 0;
pal::Pad g_script_sticks;
uint64_t g_step_until = 0;
SDL_Keycode g_key_up = SDLK_UNKNOWN;
uint64_t g_key_up_at = 0;

const std::map<std::string, uint32_t> kScriptButtons = {
    {"up", kUp},       {"down", kDown},         {"left", kLeft},         {"right", kRight},
    {"x", kCross},     {"o", kCircle},          {"square", kSquare},     {"triangle", kTriangle},
    {"l1", kL1},       {"r1", kR1},             {"l2", kL2},             {"r2", kR2},
    {"l3", kL3},       {"r3", kR3},             {"start", kStart},   {"select", kSelect},
};

void push_key(SDL_Keycode key, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.keysym.sym = key;
    ev.key.keysym.scancode = SDL_GetScancodeFromKey(key);
    SDL_PushEvent(&ev);
}

void on_text(const char* text) {
    if (keyboard_open()) add_typed(text);
}

pal::Pad script_pad() {
    pal::Pad pad;
    const uint64_t now = now_ms();
    if (g_key_up != SDLK_UNKNOWN && now >= g_key_up_at) {
        push_key(g_key_up, false);
        g_key_up = SDLK_UNKNOWN;
    }
    if (now < g_step_until) {
        pad = g_script_sticks;
        pad.buttons = g_script_held;
        return pad;
    }
    g_script_held = 0;
    g_script_sticks = pal::Pad{};
    if (sdl::shot_pending()) return pad;
    while (!g_script.empty()) {
        const std::string step = g_script.front();
        if (step == "idle") {
            static int quiet = 0;
            if (lib::jobs_in_flight() > 0) {
                quiet = 0;
                return pad;
            }
            if (++quiet < 6) return pad;
            quiet = 0;
            g_script.pop_front();
            continue;
        }
        g_script.pop_front();
        if (step == "quit") {
            g_quit = true;
            break;
        }
        if (lib::starts_with(step, "wait:")) {
            g_step_until = now + atoi(step.c_str() + 5);
            return pad;
        }
        if (lib::starts_with(step, "shot:") || lib::starts_with(step, "wshot:")) {
            const bool window = step[0] == 'w';
            sdl::request_shot(lib::join_path(g_shot_dir, step.substr(window ? 6 : 5) + ".png"), window);
            lib::request_redraw();
            g_step_until = now + 50;
            return pad;
        }
        if (lib::starts_with(step, "text:")) {
            g_typed = lib::replace_all(step.substr(5), "_", " ");
            g_have_typed = true;
            continue;
        }
        if (lib::starts_with(step, "type:")) {
            on_text(lib::replace_all(step.substr(5), "_", " ").c_str());
            g_step_until = now + 50;
            return pad;
        }
        if (lib::starts_with(step, "key:")) {
            const std::string name = lib::replace_all(step.substr(4), "_", " ");
            const SDL_Keycode key = SDL_GetKeyFromName(name.c_str());
            if (key == SDLK_UNKNOWN) {
                fprintf(stderr, "unknown key in script: %s\n", name.c_str());
                continue;
            }
            push_key(key, true);
            g_key_up = key;
            g_key_up_at = now + 50;
            g_step_until = now + 100;
            return pad;
        }
        if (lib::starts_with(step, "resize:")) {
            int w = 0, h = 0;
            if (sscanf(step.c_str() + 7, "%dx%d", &w, &h) == 2) sdl::resize_window(w, h);
            g_step_until = now + 300;
            return pad;
        }
        if (script_pointer(step)) {
            g_step_until = now + 120;
            return pad;
        }
        if (step == "reset:targets" || step == "reset:device") {
            SDL_Event e{};
            e.type = step == "reset:device" ? SDL_RENDER_DEVICE_RESET : SDL_RENDER_TARGETS_RESET;
            SDL_PushEvent(&e);
            g_step_until = now + 100;
            return pad;
        }
        if (lib::starts_with(step, "stick:")) {
            const auto parts = lib::split(step, ':');
            if (parts.size() == 5) {
                const int x = std::max(-128, std::min(127, atoi(parts[2].c_str())));
                const int y = std::max(-128, std::min(127, atoi(parts[3].c_str())));
                if (parts[1] == "r") {
                    g_script_sticks.rx = x;
                    g_script_sticks.ry = y;
                } else {
                    g_script_sticks.lx = x;
                    g_script_sticks.ly = y;
                }
                g_step_until = now + std::max(1, atoi(parts[4].c_str()));
                return g_script_sticks;
            }
        }
        if (lib::starts_with(step, "hold:")) {
            const auto parts = lib::split(step, ':');
            auto found = parts.size() == 3 ? kScriptButtons.find(parts[1]) : kScriptButtons.end();
            if (found != kScriptButtons.end()) {
                g_script_held = found->second;
                g_step_until = now + atoi(parts[2].c_str());
                pad.buttons = g_script_held;
                return pad;
            }
        }
        auto found = kScriptButtons.find(step);
        if (found != kScriptButtons.end()) {
            g_script_held = found->second;
            g_step_until = now + 34;
            pad.buttons = g_script_held;
            g_script.push_front("wait:34");
            return pad;
        }
        fprintf(stderr, "unknown script step: %s\n", step.c_str());
    }
    if (g_script.empty() && getenv("PKGM_EXIT_AT_END")) g_quit = true;
    return pad;
}

void on_key_down(const SDL_KeyboardEvent& e) {
    const SDL_Keycode key = e.keysym.sym;
    const bool command = (e.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    if (key == SDLK_F11 || (key == SDLK_RETURN && (e.keysym.mod & KMOD_ALT))) {
        if (!e.repeat) sdl::toggle_fullscreen();
        return;
    }
    if (key == SDLK_F12) {
        if (e.repeat) return;
        const std::string dir = lib::join_path(pal::storage().data_root(), "shots");
        lib::make_dirs(dir);
        sdl::request_shot(lib::join_path(dir, "shot-" + std::to_string(++g_shots_taken) + ".png"), false);
        lib::request_redraw();
        return;
    }
    if (keyboard_open()) {
        if (command && key == SDLK_v) {
            if (char* clip = SDL_GetClipboardText()) {
                add_typed(clip);
                SDL_free(clip);
            }
            return;
        }
        if (key == SDLK_BACKSPACE) {
            g_key_stream += '\b';
            return;
        }
        if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            if (!e.repeat) g_key_stream += '\r';
            return;
        }
        if (key >= 32 && key < 127 && !command) return;
    }
    if (e.repeat) return;
    const uint32_t bits = key_bits(key);
    g_keys_held |= bits;
    g_keys_tapped |= bits;
}

void open_pad(int index) {
    if (!SDL_IsGameController(index)) return;
    if (SDL_GameController* pad = SDL_GameControllerOpen(index)) {
        g_pads.push_back(pad);
        const char* name = SDL_GameControllerName(pad);
        LOG("input: controller %s", name ? name : "(unnamed)");
    }
}

void close_pad(SDL_JoystickID id) {
    for (auto it = g_pads.begin(); it != g_pads.end(); ++it)
        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(*it)) == id) {
            SDL_GameControllerClose(*it);
            g_pads.erase(it);
            LOG("input: controller removed");
            return;
        }
}

class Input final : public pal::Input {
public:
    pal::Pad read() override {
        sdl::pump_events();
        pal::Pad pad = script_pad();
        pad.buttons |= g_keys_held | g_keys_tapped;
        g_keys_tapped = 0;
        for (SDL_GameController* c : g_pads) {
            for (const auto& b : kPadButtons)
                if (SDL_GameControllerGetButton(c, b.button)) pad.buttons |= b.bits;
            if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000) pad.buttons |= kL2;
            if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000) pad.buttons |= kR2;
            auto stronger = [](int& into, int v) {
                if (std::abs(v) > std::abs(into)) into = v;
            };
            stronger(pad.lx, stick(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX)));
            stronger(pad.ly, stick(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY)));
            stronger(pad.rx, stick(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX)));
            stronger(pad.ry, stick(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY)));
        }
        if (!keyboard_open()) g_key_stream.clear();
        pad.connected = true;
        return pad;
    }
    const pal::ButtonLabels& labels() override { return g_pads.empty() ? keys_ : pad_; }
    bool next_pointer(pal::PointerEvent& out) override {
        if (g_pointer.empty()) return false;
        out = g_pointer.front();
        g_pointer.pop_front();
        return true;
    }

private:
    pal::ButtonLabels keys_{"TAB", "F2", "ENTER", "ESC", "S", "SPACE", "Q", "E", "Z", "C"};
    pal::ButtonLabels pad_{"START", "BACK"};
};

Input g_input;

}

pal::Input& sdl_input() { return g_input; }

namespace sdl {

void pump_events() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: g_quit = true; break;
        case SDL_KEYDOWN: on_key_down(e.key); break;
        case SDL_KEYUP: g_keys_held &= ~key_bits(e.key.keysym.sym); break;
        case SDL_TEXTINPUT: on_text(e.text.text); break;
        case SDL_MOUSEMOTION:
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEWHEEL: on_mouse(e); break;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP: on_finger(e.tfinger, e.type); break;
        case SDL_CONTROLLERDEVICEADDED: open_pad(e.cdevice.which); break;
        case SDL_CONTROLLERDEVICEREMOVED: close_pad(e.cdevice.which); break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) window_resized();
            if (e.window.event == SDL_WINDOWEVENT_EXPOSED || e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                show_again();
            else if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                g_keys_held = 0;
            break;
        case SDL_RENDER_TARGETS_RESET: renderer_reset(false); break;
        case SDL_RENDER_DEVICE_RESET: renderer_reset(true); break;
        default: break;
        }
    }
}

void set_script(const std::string& script, const std::string& shot_dir) {
    for (const auto& step : lib::split(script, ' '))
        if (!step.empty()) g_script.push_back(step);
    if (!shot_dir.empty()) g_shot_dir = shot_dir;
    if (!g_script.empty()) lib::make_dirs(g_shot_dir);
}

bool quit_requested() { return g_quit; }
bool touch_seen() { return g_touch_seen; }

bool take_typed_keys(std::string& out) {
    g_keyboard_polled = now_ms();
    if (g_key_stream.empty()) return false;
    out.swap(g_key_stream);
    g_key_stream.clear();
    return true;
}

bool take_typed_text(std::string& out) {
    g_keyboard_polled = now_ms();
    if (!g_have_typed) return false;
    g_have_typed = false;
    out = g_typed;
    return true;
}

}

}
