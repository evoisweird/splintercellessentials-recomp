// PC settings, and the settings screen that takes the place of Credits in the game's main menu.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <vector>
namespace psprecomp { class GuestMemory; class Runtime; }
namespace vcs {
struct Settings { int mouse = 10; bool invert = false, full_screen = false; int scale = 0, aspect = 0; std::atomic<int> volume{100}; };
// scale: 0 matches the window. aspect: 0 matches the window, 1 16:9, 2 21:9, 3 32:9
Settings &settings();                 // read from host/settings.ini on first use
void save_settings();
void apply_volume(void *samples, std::size_t bytes);   // 16-bit sound

// The screen. The game opens its credits page; this covers it and leaves it again with Circle.
void settings_watch(const psprecomp::GuestMemory &memory);   // once per picture, menu program only
void settings_enable(std::filesystem::path font);
bool settings_visible();
struct SettingsKeys { bool up, down, left, right, select, back; };
struct SettingsChange { bool full_screen, size, aspect; };
SettingsChange settings_input(const SettingsKeys &keys, bool can_scale);
std::uint32_t settings_guest_buttons();                      // what the game gets while the screen is open
const std::vector<std::uint8_t> &settings_picture(int w, int h, bool can_scale);   // w: wider than 480:272 is fine
// The game's English text with CREDITS renamed; other files come back unchanged. Remove the file after opening it if `temporary`.
std::filesystem::path settings_text_file(const std::filesystem::path &file, bool &temporary);

// Mouse camera (main.cpp hooks the game's camera functions)
void mouse_moved(int dx, int dy);
void mouse_turn_camera(psprecomp::GuestMemory &memory, std::uint32_t camera, bool sam);
bool mouse_camera_in_use();                                  // call once per picture: the game turned its camera just now
}
