// PC settings, and the settings screen that takes the place of Credits in the game's main menu.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
namespace psprecomp { class GuestMemory; class Runtime; }
namespace vcs {
struct Settings { int mouse = 10, trackpad = 10, gyro = 1, gyro_speed = 10; bool invert = false, full_screen = false; int scale = 0, aspect = 0, frame_rate = 30, fps = 0, fps_size = 1, fps_colour = 3; std::atomic<int> volume{100}; std::string friend_address; };
// friend_address: who to play over the internet, "name or number[:port]"; empty for the home network only
// gyro: 0 off, 1 while a thumb is on the right trackpad or stick, 2 always
// scale: 0 matches the window. aspect: 0 matches the window, 1 16:9, 2 21:9, 3 32:9
// frame_rate: 30 is the game's own pace; 60, 120, 144; 0 unlimited. fps: the counter. fps_size: small, medium, large. fps_colour: red, blue, yellow, green
Settings &settings();                 // read from host/settings.ini on first use
void save_settings();
void apply_volume(void *samples, std::size_t bytes);   // 16-bit sound

// The screen. The game opens its credits page; this covers it and leaves it again with Circle.
void settings_watch(const psprecomp::GuestMemory &memory);   // once per picture, menu program only
void settings_enable(std::filesystem::path font, bool menu);  // menu: with the settings screen; otherwise only the font
bool settings_visible();
struct SettingsKeys { bool up, down, left, right, select, back; };
struct SettingsChange { bool full_screen, size, aspect; };
SettingsChange settings_input(const SettingsKeys &keys, bool can_scale);
bool settings_typing();                                      // the friend's address is being typed: keys are text now
void settings_type(const std::string &text);                 // typed or pasted
enum class TypingKey { Erase, Done, Cancel };
void settings_type(TypingKey key);
std::uint32_t settings_guest_buttons();                      // what the game gets while the screen is open
const std::vector<std::uint8_t> &settings_picture(int w, int h, bool can_scale);   // w: wider than 480:272 is fine
// The game's English text with CREDITS renamed; other files come back unchanged. Remove the file after opening it if `temporary`.
std::filesystem::path settings_text_file(const std::filesystem::path &file, bool &temporary);

// What was used last. The game's button symbols follow it.
enum class Input { Keyboard, Xbox360, Xbox, Ps3, Ps4, Ps5 };
Input input_in_use(); void input_in_use(Input now); bool input_known();     // known: kept from before the program restarted itself
enum class Button { Cross, Circle, Square, Triangle, L, R, Start, Select, Stick };
const char *button_label(Button button);                     // on what is in use; null: the PSP's own symbol is right
enum class KeyStyle { Cap, GreenCap, Letter, Label };        // caps with A, B, X or Y on an Xbox controller are round. Letter: grey on white; Label: text on black, for START and SELECT
std::vector<std::uint8_t> key_picture(const char *label, float w, float h, float scale, KeyStyle style);   // RGBA; w and h in PSP pixels

// Mouse camera (main.cpp hooks the game's camera functions)
void mouse_moved(int dx, int dy);
void camera_turned(double right, double up);                 // degrees, from a trackpad or gyro
void mouse_turn_camera(psprecomp::GuestMemory &memory, std::uint32_t camera, bool sam);
// The frame rate counter: calls fill(x, y, w, h, rgb) in window pixels, y from the top. `frames`: shown by the game so far
void draw_fps_counter(int window_height, std::uint64_t frames, const std::function<void(int, int, int, int, std::uint32_t)> &fill);

// Matches between two copies: both go through the same frames with the same input, which the game applies two
// frames late. The mouse has to do the same, so its turns travel with the buttons.
struct MouseTurn { std::uint32_t frame = 0xFFFFFFFFu; std::int32_t yaw = 0, pitch = 0; };
using MouseTurns = std::array<MouseTurn, 8>;
void match_own_turn(psprecomp::GuestMemory &memory, std::uint32_t frame, std::uint32_t controller);   // when the game sends its buttons
void match_other_turn(std::uint32_t frame, std::uint32_t controller);                                  // when it reads the other's
MouseTurns match_turns();                                                                              // the last own ones, to send
void match_received(const MouseTurns &turns);
void match_over();
bool match_running();
bool mouse_camera_in_use();                                  // call once per picture: the game turned its camera just now
}
