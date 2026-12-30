// Window, keyboard and gamepad for Linux (SDL2). Everything runs on the game thread, once per frame.
#include <thread>
#include "base/display_window.hpp"
#include "gl_renderer.hpp"
#include "settings.hpp"
#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>
namespace vcs {
std::uint64_t frames_shown;
std::uint32_t (*scripted_buttons)();   // SCE_KEYS, set by vcs_profile.cpp
namespace {
SDL_Window *window; SDL_Renderer *renderer; SDL_Texture *texture; SDL_GameController *pad; std::vector<SDL_GameController *> pads;   // pad: the one used last
std::uint32_t texture_w, texture_h; bool closed; HostInputState input;
enum : std::uint32_t { Select = 1, Start = 8, Up = 0x10, Right = 0x20, Down = 0x40, Left = 0x80, L = 0x100, R = 0x200,
                       Triangle = 0x1000, Circle = 0x2000, Cross = 0x4000, Square = 0x8000 };
std::uint32_t test_buttons() { return scripted_buttons ? scripted_buttons() : 0u; }
std::uint8_t axis(float v) { return static_cast<std::uint8_t>(std::clamp(std::lround(128.0f + v * 127.0f), 0l, 255l)); }
void full_screen(bool on) { SDL_SetWindowFullscreen(window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }
// A window (not full screen) takes the shape of the chosen aspect ratio, as large as fits on the screen.
void window_shape(int aspect) {
    constexpr double shapes[4]{0, 480.0 / 272.0, 43.0 / 18.0, 32.0 / 9.0}; if (aspect <= 0 || aspect > 3 || !gl_active() || (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) != 0u) return;
    int w = 0, h = 0; SDL_GetWindowSize(window, &w, &h); w = static_cast<int>(std::lround(h * shapes[aspect]));
    SDL_Rect room; if (SDL_GetDisplayUsableBounds(std::max(0, SDL_GetWindowDisplayIndex(window)), &room) == 0 && w > room.w) { w = room.w; h = static_cast<int>(std::lround(w / shapes[aspect])); }
    SDL_SetWindowSize(window, w, h);
}
// The pointer belongs to the camera while the game turns it: not in menus, videos or when paused.
void hold_mouse(bool wanted) {
    static bool held = false; wanted = wanted && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0u;
    if (wanted == held) return;
    held = wanted; SDL_SetRelativeMouseMode(held ? SDL_TRUE : SDL_FALSE); SDL_FlushEvent(SDL_MOUSEMOTION);
}
// SCE_MOUSE=FIRST-LAST:DX,DY;... moves the mouse that much per picture between those pictures (tests)
bool test_mouse() {
    static const char *const moves = std::getenv("SCE_MOUSE"); static int picture = 0; if (!moves) return false;
    ++picture;
    for (const char *p = moves; p; p = std::strchr(p, ';'), p = p ? p + 1 : p) { int a, b, x, y; if (std::sscanf(p, "%d-%d:%d,%d", &a, &b, &x, &y) == 4 && picture >= a && picture <= b) {
        SDL_Event e{}; e.type = SDL_MOUSEMOTION; e.motion.xrel = x; e.motion.yrel = y; SDL_PushEvent(&e); } }
    return true;
}
Input kind_of(SDL_GameController *c) {
    if (SDL_GameControllerGetVendor(c) == 0x28DE) return Input::Xbox;    // Valve: Steam Controllers have A, B, X and Y
    switch (SDL_GameControllerGetType(c)) {
    case SDL_CONTROLLER_TYPE_PS3: return Input::Ps3; case SDL_CONTROLLER_TYPE_PS4: return Input::Ps4; case SDL_CONTROLLER_TYPE_PS5: return Input::Ps5;
    case SDL_CONTROLLER_TYPE_XBOX360: return Input::Xbox360; default: break; }
    if (SDL_GameControllerGetVendor(c) == 0x054C) switch (SDL_GameControllerGetProduct(c)) {     // Sony, but SDL gives no kind
        case 0x0268: return Input::Ps3; case 0x05C4: case 0x09CC: case 0x0BA0: return Input::Ps4; default: return Input::Ps5; }
    return Input::Xbox;     // most others have A, B, X and Y as well
}
// SCE_FAKE_PADS=ps5:300,xbox:500,key:700: made-up controllers, each touched at that picture (tests)
void fake_pads() {
    static const char *const list = std::getenv("SCE_FAKE_PADS"); static int picture = 0; if (!list) return;
    struct Kind { const char *name; unsigned vendor, product; int index = -1; }; static Kind kinds[]{{"ps3", 0x054C, 0x0268}, {"ps4", 0x054C, 0x09CC}, {"ps5", 0x054C, 0x0CE6}, {"x360", 0x045E, 0x028E}, {"xbox", 0x045E, 0x02EA}, {"steam", 0x28DE, 0x1304}};
    ++picture;
    for (const char *p = list; p; p = std::strchr(p, ','), p = p ? p + 1 : p) {
        char name[8] = ""; int at = 0; if (std::sscanf(p, "%7[^:]:%d", name, &at) != 2) continue;
        if (std::strcmp(name, "key") == 0) { if (picture == at) { SDL_Event e{}; e.type = SDL_KEYDOWN; e.key.keysym.scancode = SDL_SCANCODE_F12; SDL_PushEvent(&e); } continue; }
        for (Kind &k : kinds) if (std::strcmp(name, k.name) == 0) {
            if (k.index < 0) {
                SDL_VirtualJoystickDesc d{}; d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION; d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER; d.naxes = SDL_CONTROLLER_AXIS_MAX; d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
                d.vendor_id = static_cast<Uint16>(k.vendor); d.product_id = static_cast<Uint16>(k.product); d.name = k.name; k.index = SDL_JoystickAttachVirtualEx(&d); std::cerr << "[pad] fake " << k.name << (k.index < 0 ? " failed\n" : "\n"); if (k.index < 0) k.index = 0;
            }
            if (picture == at || picture == at + 3) for (SDL_GameController *c : pads) if (SDL_GameControllerGetVendor(c) == k.vendor && SDL_GameControllerGetProduct(c) == k.product)
                SDL_JoystickSetVirtualButton(SDL_GameControllerGetJoystick(c), SDL_CONTROLLER_BUTTON_LEFTSTICK, picture == at);
        }
    }
}
// The right trackpad (a PlayStation controller's only one) and the gyro turn the camera.
SDL_JoystickID id_of(SDL_GameController *c) { return c ? SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c)) : -1; }
constexpr double kStickTurn = 140, kStickTilt = 0.7;     // degrees per second with the stick all the way
bool thumb_down; float thumb_x, thumb_y; double up_y = 1, up_z = 0;       // up_: which way is up for the held controller, without its sideways part
void gyro_on(SDL_GameController *c, bool on) {
    for (const SDL_SensorType t : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL}) if (SDL_GameControllerHasSensor(c, t)) SDL_GameControllerSetSensorEnabled(c, t, on ? SDL_TRUE : SDL_FALSE);
}
void touched(const SDL_ControllerTouchpadEvent &e, bool camera) {
    SDL_GameController *const c = SDL_GameControllerFromInstanceID(e.which); if (!c || e.finger != 0 || e.touchpad != std::max(0, SDL_GameControllerGetNumTouchpads(c) - 1)) return;
    if (e.type == SDL_CONTROLLERTOUCHPADUP) { if (c == pad) thumb_down = false; return; }
    if (e.type == SDL_CONTROLLERTOUCHPADDOWN || c != pad || !thumb_down) { pad = c; input_in_use(kind_of(c)); }
    else if (camera) {
        // 10: 160 degrees from edge to edge. PlayStation trackpads are half as high as wide.
        const Settings &s = settings(); const double turn = s.trackpad * 16.0, high = SDL_GameControllerGetVendor(c) == 0x054C ? 0.5 : 1.0;
        camera_turned((e.x - thumb_x) * turn, (e.y - thumb_y) * turn * high * (s.invert ? 1 : -1));
    }
    thumb_down = true; thumb_x = e.x; thumb_y = e.y;
}
// The 2026 Steam Controller feels a thumb on its right stick: button 18 of 22 in SDL's driver.
bool stick_touched() {
    SDL_Joystick *const j = SDL_GameControllerGetJoystick(pad);
    return SDL_GameControllerGetVendor(pad) == 0x28DE && SDL_JoystickNumButtons(j) == 22 && SDL_JoystickGetButton(j, 18) != 0;
}
void sensed(const SDL_ControllerSensorEvent &e, bool camera) {
    static Uint64 before = 0; if (!pad || e.which != id_of(pad)) return;
    if (e.sensor == SDL_SENSOR_ACCEL) {
        const double size = std::sqrt(static_cast<double>(e.data[0]) * e.data[0] + static_cast<double>(e.data[1]) * e.data[1] + static_cast<double>(e.data[2]) * e.data[2]);
        if (size > 1) { up_y += (e.data[1] / size - up_y) * 0.02; up_z += (e.data[2] / size - up_z) * 0.02; }
        return;
    }
    if (e.sensor != SDL_SENSOR_GYRO) return;
    const double passed = before && e.timestamp_us > before ? std::min(0.05, static_cast<double>(e.timestamp_us - before) / 1e6) : 0.004; before = e.timestamp_us;
    const Settings &s = settings(); if (!camera || s.gyro == 0 || (s.gyro == 1 && !thumb_down && !stick_touched())) return;
    // Turning left counts the same however far back the controller is tilted.
    const double level = e.data[1] * up_y + e.data[2] * up_z, left = std::copysign(std::min(std::fabs(level) * 1.41, static_cast<double>(std::hypot(e.data[1], e.data[2]))), level), up = e.data[0];
    const double speed = std::hypot(left, up), steady = std::min(1.0, speed / 0.03);        // a hand that holds still
    const double turn = s.gyro_speed * 0.2 * passed * 57.29578 * steady; camera_turned(-left * turn, up * turn);     // 10: twice as far as the hand
}
// SCE_TOUCH and SCE_GYRO=FIRST-LAST:X,Y;...: thousandths of the trackpad per picture; degrees per second right and up, 60 pictures a second (tests, with SCE_FAKE_PADS)
void fake_look() {
    static const char *const swipes = std::getenv("SCE_TOUCH"), *const turns = std::getenv("SCE_GYRO"); static int picture = 0; if ((!swipes && !turns) || !pad) return;
    ++picture; static float x = 0.5f, y = 0.5f; static bool down = false; int dx = 0, dy = 0;
    const auto now = [&](const char *list) { for (const char *p = list; p; p = std::strchr(p, ';'), p = p ? p + 1 : p) { int a, b; if (std::sscanf(p, "%d-%d:%d,%d", &a, &b, &dx, &dy) == 4 && picture >= a && picture <= b) return true; } return false; };
    if (const bool on = now(swipes); on || down) {
        SDL_Event e{}; e.type = !on ? SDL_CONTROLLERTOUCHPADUP : down ? SDL_CONTROLLERTOUCHPADMOTION : SDL_CONTROLLERTOUCHPADDOWN; if (on && down) { x += static_cast<float>(dx) / 1000; y += static_cast<float>(dy) / 1000; } else x = y = 0.5f;
        e.ctouchpad.which = id_of(pad); e.ctouchpad.touchpad = std::max(0, SDL_GameControllerGetNumTouchpads(pad) - 1); e.ctouchpad.x = x; e.ctouchpad.y = y; down = on; touched(e.ctouchpad, mouse_camera_in_use());
    }
    if (now(turns)) { SDL_Event e{}; e.type = SDL_CONTROLLERSENSORUPDATE; e.csensor.which = id_of(pad); e.csensor.sensor = SDL_SENSOR_GYRO; e.csensor.data[0] = static_cast<float>(dy) / 57.29578f; e.csensor.data[1] = static_cast<float>(-dx) / 57.29578f;
        e.csensor.timestamp_us = static_cast<Uint64>(picture) * 16667u; sensed(e.csensor, mouse_camera_in_use()); }
}
void poll() {
    fake_pads(); fake_look();
    static int gyro = 0; if (const int wanted = settings().gyro; (wanted != 0) != (gyro != 0)) { gyro = wanted; for (SDL_GameController *c : pads) gyro_on(c, gyro != 0); }
    static const bool testing = std::getenv("SCE_MOUSE") != nullptr; const bool camera = mouse_camera_in_use();
    if (!testing) hold_mouse(camera); else { static bool was = false; if (camera != was) std::cerr << "[mouse] " << ((was = camera) ? "turns the camera" : "free") << "\n"; test_mouse(); }
    // SCE_RESIZE=CALLS: tests a window size change after that many pictures
    static int resize = [] { const char *t = std::getenv("SCE_RESIZE"); return t ? std::atoi(t) : 0; }();
    if (resize > 0 && --resize == 0) SDL_SetWindowSize(window, 2560, 1440);
    if (settings_typing() != (SDL_IsTextInputActive() == SDL_TRUE)) {
        if (!settings_typing()) SDL_StopTextInput(); else { SDL_StartTextInput(); }
    }
    if (static const char *const t = std::getenv("SCE_TYPE"); t && settings_typing()) {     // tests: typed, and Enter a little later
        static int calls = 0; if (++calls == 1) settings_type(std::string(t)); if (calls == 60) settings_type(TypingKey::Done); }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_KEYDOWN) input_in_use(Input::Keyboard);
        else if (e.type == SDL_CONTROLLERBUTTONDOWN || (e.type == SDL_CONTROLLERAXISMOTION && std::abs(static_cast<int>(e.caxis.value)) > 12000)) {
            if (SDL_GameController *c = SDL_GameControllerFromInstanceID(e.type == SDL_CONTROLLERBUTTONDOWN ? e.cbutton.which : e.caxis.which)) { pad = c; input_in_use(kind_of(c)); }
        }
        if (e.type == SDL_QUIT) closed = true;
        else if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_F11)
            { settings().full_screen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP); full_screen(settings().full_screen); save_settings(); }
        else if (e.type == SDL_TEXTINPUT) settings_type(std::string(e.text.text));
        else if (e.type == SDL_KEYDOWN && settings_typing()) {
            const auto c = e.key.keysym.scancode;
            if (c == SDL_SCANCODE_BACKSPACE) settings_type(TypingKey::Erase);
            else if (c == SDL_SCANCODE_RETURN || c == SDL_SCANCODE_KP_ENTER) settings_type(TypingKey::Done);
            else if (c == SDL_SCANCODE_ESCAPE) settings_type(TypingKey::Cancel);
            else if (e.key.keysym.sym == SDLK_v && (e.key.keysym.mod & KMOD_CTRL)) if (char *t = SDL_GetClipboardText()) { settings_type(std::string(t)); SDL_free(t); }
        }
        else if (e.type == SDL_CONTROLLERTOUCHPADDOWN || e.type == SDL_CONTROLLERTOUCHPADMOTION || e.type == SDL_CONTROLLERTOUCHPADUP) touched(e.ctouchpad, camera);
        else if (e.type == SDL_CONTROLLERSENSORUPDATE) sensed(e.csensor, camera);
        else if (e.type == SDL_MOUSEMOTION && camera && !thumb_down && (testing || SDL_GetRelativeMouseMode())) mouse_moved(e.motion.xrel, e.motion.yrel);
        else if (e.type == SDL_CONTROLLERDEVICEADDED) {
            SDL_GameController *c = SDL_GameControllerOpen(e.cdevice.which); if (!c) continue;
            if (std::find(pads.begin(), pads.end(), c) != pads.end()) { SDL_GameControllerClose(c); continue; }       // told twice
            pads.push_back(c); std::cerr << "[pad] " << (SDL_GameControllerName(c) ? SDL_GameControllerName(c) : "controller") << ", kind " << static_cast<int>(kind_of(c)) << "\n"; if (!pad) pad = c;
            if (gyro) gyro_on(c, true);
            if (!input_known() && !std::getenv("SCE_PAD")) input_in_use(kind_of(c));
        }
        else if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
            if (const auto gone = std::find(pads.begin(), pads.end(), SDL_GameControllerFromInstanceID(e.cdevice.which)); gone != pads.end()) {
                SDL_GameController *const c = *gone; pads.erase(gone); SDL_GameControllerClose(c); if (pad == c) { pad = pads.empty() ? nullptr : pads.back(); thumb_down = false; } }
        }
    }
    // After a restart or when one is unplugged: symbols for a controller that is there.
    static const bool steered = std::getenv("SCE_PAD") && !std::getenv("SCE_FAKE_PADS");
    if (input_in_use() != Input::Keyboard && !steered && !(pad && kind_of(pad) == input_in_use())) {
        for (SDL_GameController *c : pads) if (kind_of(c) == input_in_use()) pad = c;
        input_in_use(pad ? kind_of(pad) : Input::Keyboard);
    }
    HostInputState s{}; float x = 0, y = 0, cx = 0, cy = 0;
    static const Uint8 none[SDL_NUM_SCANCODES]{}; const Uint8 *k = settings_typing() ? none : SDL_GetKeyboardState(nullptr);
    const auto key = [&](SDL_Scancode c, std::uint32_t b) { if (k[c]) s.buttons |= b; };
    key(SDL_SCANCODE_UP, Up); key(SDL_SCANCODE_DOWN, Down); key(SDL_SCANCODE_LEFT, Left); key(SDL_SCANCODE_RIGHT, Right);
    key(SDL_SCANCODE_SPACE, Cross); key(SDL_SCANCODE_E, Square); key(SDL_SCANCODE_R, Triangle); key(SDL_SCANCODE_C, Circle);
    key(SDL_SCANCODE_Q, L); key(SDL_SCANCODE_F, R); key(SDL_SCANCODE_RETURN, Start); key(SDL_SCANCODE_ESCAPE, Start);
    key(SDL_SCANCODE_TAB, Select); key(SDL_SCANCODE_BACKSPACE, Select);
    x += k[SDL_SCANCODE_D] - k[SDL_SCANCODE_A]; y += k[SDL_SCANCODE_S] - k[SDL_SCANCODE_W];
    cx += k[SDL_SCANCODE_L] - k[SDL_SCANCODE_J]; cy += k[SDL_SCANCODE_K] - k[SDL_SCANCODE_I];
    if (pad) {
        const auto button = [&](SDL_GameControllerButton c, std::uint32_t b) { if (SDL_GameControllerGetButton(pad, c)) s.buttons |= b; };
        button(SDL_CONTROLLER_BUTTON_A, Cross); button(SDL_CONTROLLER_BUTTON_B, Circle); button(SDL_CONTROLLER_BUTTON_X, Square);
        button(SDL_CONTROLLER_BUTTON_Y, Triangle); button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, L); button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, R);
        button(SDL_CONTROLLER_BUTTON_START, Start); button(SDL_CONTROLLER_BUTTON_BACK, Select);
        button(SDL_CONTROLLER_BUTTON_DPAD_UP, Up); button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, Down);
        button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, Left); button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, Right);
        if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 12000) s.buttons |= L;
        if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 12000) s.buttons |= R;
        const auto stick = [&](SDL_GameControllerAxis a) { const float v = SDL_GameControllerGetAxis(pad, a) / 32767.0f; return std::fabs(v) < 0.18f ? 0.0f : v; };
        x += stick(SDL_CONTROLLER_AXIS_LEFTX); y += stick(SDL_CONTROLLER_AXIS_LEFTY);
        cx += stick(SDL_CONTROLLER_AXIS_RIGHTX); cy += stick(SDL_CONTROLLER_AXIS_RIGHTY);
    }
    // SCE_PAD=FILE: test runs steer by writing "BUTTONS(hex) X Y [X Y]" (left and right stick, -1 to 1) to this file.
    static const char *pad_file = std::getenv("SCE_PAD");
    if (pad_file) if (std::FILE *f = std::fopen(pad_file, "r")) {
        unsigned b = 0; float px = 0, py = 0, qx = 0, qy = 0; if (std::fscanf(f, "%x %f %f %f %f", &b, &px, &py, &qx, &qy) >= 1) { s.buttons |= b; x += px; y += py; cx += qx; cy += qy; }
        std::fclose(f);
    }
    if (settings_visible()) {
        const std::uint32_t b = s.buttons | test_buttons();
        const SettingsChange change = settings_input({(b & Up) != 0u || y < -0.5f, (b & Down) != 0u || y > 0.5f, (b & Left) != 0u || x < -0.5f, (b & Right) != 0u || x > 0.5f,
                                                      (b & Cross) != 0u, (b & (Circle | Start)) != 0u}, gl_active());
        if (change.full_screen) full_screen(settings().full_screen);
        if (change.size) gl_set_size(settings().scale, settings().aspect);
        if (change.aspect) window_shape(settings().aspect);
        input = {}; input.buttons = settings_guest_buttons(); return;
    }
    // The right stick and IJKL turn the camera the way the mouse does, so that the left stick can go on walking.
    static auto before = std::chrono::steady_clock::now(); const auto now = std::chrono::steady_clock::now();
    const double passed = std::min(0.1, std::chrono::duration<double>(now - before).count()); before = now;
    if (const double push = std::min(1.0, std::hypot(static_cast<double>(cx), static_cast<double>(cy))); push > 0 && mouse_camera_in_use()) {
        const double turn = kStickTurn * std::pow(push, 2.0) / std::hypot(static_cast<double>(cx), static_cast<double>(cy)) * passed;     // finer near the middle
        camera_turned(cx * turn, -cy * turn * kStickTilt); cx = cy = 0;
    }
    // Elsewhere they do what the game has for it: hold Circle + stick.
    if (cx != 0.0f || cy != 0.0f) { s.buttons |= Circle; x = cx; y = cy; }
    s.analog_x = axis(x); s.analog_y = axis(y); input = s;
}
}
bool display_window_enabled() {
    static const bool enabled = [] { const char *t = std::getenv("PSPRECOMP_WINDOW"); return t && std::string(t) != "0"; }();
    return enabled;
}
bool restart = false;
bool display_window_needs_restart() { return restart; }
void display_window_start() {
    if (!display_window_enabled() || window) return;
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) { std::cerr << "[window] " << SDL_GetError() << "\n"; closed = true; return; }
    const char *t = std::getenv("PSPRECOMP_WINDOW_SCALE"); const int scale = std::clamp(t ? std::atoi(t) : 3, 1, 8);
    int w = 480 * scale, h = 272 * scale; if (const char *size = std::getenv("SCE_WINDOW")) std::sscanf(size, "%dx%d", &w, &h);   // tests
    if (gl_wanted()) { SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE); SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0); }
    window = SDL_CreateWindow("Splinter Cell Essentials", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_RESIZABLE | (gl_wanted() ? SDL_WINDOW_OPENGL : 0));
    if (window && gl_wanted() && gl_start(window)) { if (std::getenv("SCE_WINDOW")) return; if (settings().full_screen) full_screen(true); else window_shape(settings().aspect); return; }
    if (gl_wanted() && !std::getenv("SCE_SOFTWARE_GL")) {
        // No OpenGL 4.5 here, as in many virtual machines. Mesa can do it on the processor, several times faster than
        // our CPU renderer; it only looks at these when it is loaded, so the program has to start again.
        std::cerr << "[window] no OpenGL 4.5 on this graphics card, trying Mesa's software OpenGL\n";
        setenv("SCE_SOFTWARE_GL", "1", 1); setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1); setenv("GALLIUM_DRIVER", "llvmpipe", 1);
        if (window) SDL_DestroyWindow(window);
        window = nullptr; SDL_Quit(); restart = true; return;
    }
    if (gl_wanted()) {      // not even that: a plain window and the CPU renderer, with two thirds of the processor's threads
        setenv("PSPRECOMP_RASTER_THREADS", std::to_string(std::max(1u, std::thread::hardware_concurrency() * 2u / 3u)).c_str(), 1);
        std::cerr << "[window] OpenGL is not available, using the CPU renderer\n";
        if (window) SDL_DestroyWindow(window);
        window = SDL_CreateWindow("Splinter Cell Essentials", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 480 * scale, 272 * scale, SDL_WINDOW_RESIZABLE);
    }
    if (window) renderer = SDL_CreateRenderer(window, -1, 0);
    if (!renderer) { std::cerr << "[window] " << SDL_GetError() << "\n"; closed = true; return; }
    SDL_RenderSetLogicalSize(renderer, 480, 272); if (settings().full_screen) full_screen(true);
}
void display_window_set_status(const char *) {}
void display_window_set_aspect_lock(bool) noexcept {}
// The settings screen, drawn at the window's own size.
void present_rgba(std::span<const std::byte> rgba, std::uint32_t w, std::uint32_t h);
bool present_settings() {
    if (!settings_visible()) return false;
    int w = 480, h = 272; if (gl_active()) SDL_GL_GetDrawableSize(window, &w, &h); else if (renderer) SDL_GetRendererOutputSize(renderer, &w, &h); else return false;
    const double shape = 480.0 / 272.0 * gl_wide(); int dw = w, dh = static_cast<int>(w / shape + 0.01); if (dh > h) { dh = h; dw = static_cast<int>(h * shape + 0.01); }
    if (w - dw <= 2) dw = w;
    if (h - dh <= 2) dh = h;
    const auto &picture = settings_picture(std::max(dw, 480), std::max(dh, 272), gl_active());
    present_rgba(std::as_bytes(std::span(picture)), static_cast<std::uint32_t>(std::max(dw, 480)), static_cast<std::uint32_t>(std::max(dh, 272))); return true;
}
void display_window_present(const psprecomp::GuestMemory &memory, const FramebufferDescription &d) {
    static std::uint32_t before = 0; if (d.address != before) ++frames_shown;     // the game swaps two buffers
    before = d.address;
    settings_watch(memory); if (present_settings()) return;
    if (gl_active() && gl_present_surface(d.address)) { poll(); return; }
    if (!renderer && !gl_active()) return;
    if (d.address != 0u && d.stride != 0u) present_rgba(decode_framebuffer_rgba(memory, d), d.width, d.height); else poll();
}
void display_window_present_rgba(std::span<const std::byte> rgba, std::uint32_t w, std::uint32_t h) { ++frames_shown; present_rgba(rgba, w, h); }   // videos
void present_rgba(std::span<const std::byte> rgba, std::uint32_t w, std::uint32_t h) {
    if (gl_active()) { gl_present_rgba(rgba, w, h); poll(); return; }
    if (!renderer) return;
    if (!texture || w != texture_w || h != texture_h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, static_cast<int>(w), static_cast<int>(h));
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE); SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear); texture_w = w; texture_h = h;
    }
    SDL_UpdateTexture(texture, nullptr, rgba.data(), static_cast<int>(w * 4u));
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255); SDL_RenderClear(renderer); SDL_RenderCopy(renderer, texture, nullptr, nullptr);
    int ow = 0, oh = 0; SDL_GetRendererOutputSize(renderer, &ow, &oh); SDL_RenderSetLogicalSize(renderer, 0, 0);
    draw_fps_counter(oh, frames_shown, [](int x, int y, int fw, int fh, std::uint32_t c) {
        const SDL_Rect r{x, y, fw, fh}; SDL_SetRenderDrawColor(renderer, c >> 16 & 255u, c >> 8 & 255u, c & 255u, 255); SDL_RenderFillRect(renderer, &r); });
    SDL_RenderSetLogicalSize(renderer, 480, 272); SDL_RenderPresent(renderer);
    poll();
}
DisplayWindowSurface display_window_surface() { return {}; }
std::uint32_t display_window_buttons() { return input.buttons; }
void display_window_analog(std::uint8_t &x, std::uint8_t &y) { x = input.analog_x; y = input.analog_y; }
HostInputState display_window_input() { return input; }
bool display_window_close_requested() { return closed; }
void display_window_shutdown() { gl_stop(); if (window) SDL_Quit(); window = nullptr; renderer = nullptr; texture = nullptr; pad = nullptr; pads.clear(); }
}
