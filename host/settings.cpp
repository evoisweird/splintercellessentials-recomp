#include "settings.hpp"
#include "gl_renderer.hpp"
#include "psprecomp/guest_memory.hpp"
#include <algorithm>
#include <utility>
#include <tuple>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <unistd.h>
namespace vcs {
namespace {
const char *const kFile = "host/settings.ini";
constexpr int kRates[5]{30, 60, 120, 144, 0};
enum Row { MouseSpeed, InvertMouse, TrackpadSpeed, Gyro, GyroSpeed, FullScreen, AspectRatio, Resolution, FrameRate, FpsCounter, FpsSize, FpsColour, Volume, Friend, Back, Rows };
// True once per 50 ms at most: the menu's own pace, for what counts pictures.
struct Beat { std::chrono::steady_clock::time_point last{}; bool operator()() { const auto now = std::chrono::steady_clock::now(); if (now - last < std::chrono::milliseconds(45)) return false; last = now; return true; } };
std::string address_only(const std::string &text) {
    std::string r; for (const char c : text) if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == ':') r += c;
    return r.substr(0, 80);
}
void read(Settings &s) {
    std::ifstream in(kFile); std::string line;
    while (std::getline(in, line)) {
        const auto at = line.find('='); if (at == std::string::npos) continue;
        const std::string key = line.substr(0, at); const int v = std::atoi(line.c_str() + at + 1);
        if (key == "MouseSensitivity") s.mouse = std::clamp(v, 1, 20);
        else if (key == "TrackpadSpeed") s.trackpad = std::clamp(v, 1, 20);
        else if (key == "Gyro") s.gyro = std::clamp(v, 0, 2);
        else if (key == "GyroSpeed") s.gyro_speed = std::clamp(v, 1, 20);
        else if (key == "InvertMouse") s.invert = v != 0;
        else if (key == "FullScreen") s.full_screen = v != 0;
        else if (key == "Resolution") s.scale = std::clamp(v, 0, 8);
        else if (key == "AspectRatio") s.aspect = std::clamp(v, 0, 3);
        else if (key == "FrameRate") s.frame_rate = std::find(std::begin(kRates), std::end(kRates), v) != std::end(kRates) ? v : 30;
        else if (key == "FpsCounter") s.fps = v != 0;
        else if (key == "FpsSize") s.fps_size = std::clamp(v, 0, 2);
        else if (key == "FpsColour") s.fps_colour = std::clamp(v, 0, 3);
        else if (key == "Volume") s.volume = std::clamp(v, 0, 100);
        else if (key == "FriendAddress") s.friend_address = address_only(line.substr(at + 1));
    }
}
// A small TrueType reader: enough for the menu font on the disc (simple and composite outlines, no hinting).
struct Font {
    struct Point { float x, y; bool on; };
    std::vector<std::uint8_t> d; std::uint32_t glyf{}, loca{}, cmap{}, hmtx{}; int units = 1000, long_loca = 0, metrics = 0, glyphs = 0;
    unsigned u8(std::size_t a) const { return a < d.size() ? d[a] : 0u; }
    unsigned u16(std::size_t a) const { return u8(a) << 8 | u8(a + 1); }
    int s16(std::size_t a) const { return static_cast<std::int16_t>(u16(a)); }
    std::uint32_t u32(std::size_t a) const { return u16(a) << 16 | u16(a + 2); }
    bool open(const std::filesystem::path &file) {
        std::ifstream in(file, std::ios::binary); d.assign(std::istreambuf_iterator<char>(in), {});
        std::uint32_t head = 0, hhea = 0, maxp = 0;
        for (unsigned i = 0, n = u16(4); i < n; ++i) {
            const std::size_t t = 12u + i * 16u; if (t + 16u > d.size()) break;
            const std::string tag(reinterpret_cast<const char *>(&d[t]), 4); const auto at = u32(t + 8);
            if (tag == "glyf") glyf = at; else if (tag == "loca") loca = at; else if (tag == "cmap") cmap = at; else if (tag == "hmtx") hmtx = at;
            else if (tag == "head") head = at; else if (tag == "hhea") hhea = at; else if (tag == "maxp") maxp = at;
        }
        if (!glyf || !loca || !cmap || !hmtx || !head || !hhea || !maxp) return false;
        units = std::max(1u, u16(head + 18)); long_loca = s16(head + 50); metrics = std::max(1u, u16(hhea + 34)); glyphs = static_cast<int>(u16(maxp + 4)); return true;
    }
    int glyph(unsigned c) const {
        for (unsigned i = 0, n = u16(cmap + 2); i < n; ++i) {
            const std::uint32_t t = cmap + u32(cmap + 8 + i * 8);
            if (u16(t) == 0u && c < 256u && u8(t + 6 + c)) return static_cast<int>(u8(t + 6 + c));
            if (u16(t) != 4u) continue;
            const unsigned segments = u16(t + 6) / 2;
            for (const unsigned code : {c, 0xF000u + c}) for (unsigned s = 0; s < segments; ++s) {
                if (code > u16(t + 14 + s * 2)) continue;
                const unsigned from = u16(t + 16 + (segments + s) * 2), delta = u16(t + 16 + (segments * 2 + s) * 2);
                const std::size_t r = t + 16 + (segments * 3 + s) * 2;
                if (code >= from) { const unsigned g = u16(r) == 0u ? code + delta : u16(r + u16(r) + (code - from) * 2); if (g & 0xFFFFu) return static_cast<int>((u16(r) ? g + delta : g) & 0xFFFFu); }
                break;
            }
        }
        return 0;
    }
    float advance(int g) const { return static_cast<float>(u16(hmtx + std::min(g, metrics - 1) * 4)) / static_cast<float>(units); }
    void outline(int g, std::vector<std::vector<Point>> &out, float dx = 0, float dy = 0, int depth = 0) const {
        if (g < 0 || g >= glyphs || depth > 4) return;
        const auto where = [&](int i) { return long_loca ? u32(loca + i * 4) : u16(loca + i * 2) * 2u; };
        if (where(g) == where(g + 1)) return;
        std::size_t p = glyf + where(g); const int contours = s16(p); p += 10;
        if (contours < 0) {
            for (unsigned flags = 0x20; flags & 0x20u;) {
                flags = u16(p); const int part = static_cast<int>(u16(p + 2)); p += 4; float x, y;
                if (flags & 1u) { x = static_cast<float>(s16(p)); y = static_cast<float>(s16(p + 2)); p += 4; }
                else { x = static_cast<std::int8_t>(u8(p)); y = static_cast<std::int8_t>(u8(p + 1)); p += 2; }
                p += flags & 8u ? 2 : flags & 0x40u ? 4 : flags & 0x80u ? 8 : 0;
                outline(part, out, dx + x, dy + y, depth + 1);
            }
            return;
        }
        std::vector<unsigned> ends; for (int i = 0; i < contours; ++i, p += 2) ends.push_back(u16(p));
        const std::size_t count = ends.empty() ? 0u : ends.back() + 1u; p += 2u + u16(p);
        std::vector<std::uint8_t> flags; while (flags.size() < count && p < d.size()) { const auto f = d[p++]; flags.push_back(f); if (f & 8u) for (unsigned r = u8(p++); r-- > 0u && flags.size() < count;) flags.push_back(f); }
        if (flags.size() < count) return;
        std::vector<Point> points(count); int v = 0;
        for (std::size_t i = 0; i < count; ++i) { if (flags[i] & 2u) { v += flags[i] & 16u ? static_cast<int>(u8(p)) : -static_cast<int>(u8(p)); ++p; } else if (!(flags[i] & 16u)) { v += s16(p); p += 2; } points[i].x = static_cast<float>(v) + dx; points[i].on = flags[i] & 1u; }
        v = 0;
        for (std::size_t i = 0; i < count; ++i) { if (flags[i] & 4u) { v += flags[i] & 32u ? static_cast<int>(u8(p)) : -static_cast<int>(u8(p)); ++p; } else if (!(flags[i] & 32u)) { v += s16(p); p += 2; } points[i].y = static_cast<float>(v) + dy; }
        std::size_t first = 0; for (const unsigned e : ends) { out.emplace_back(points.begin() + static_cast<std::ptrdiff_t>(first), points.begin() + e + 1); first = e + 1u; }
    }
};
struct Color { int r, g, b; };
struct Canvas {
    int w = 0, h = 0; float s = 1, ox = 0; std::vector<std::uint8_t> px;   // ox: pixels left of PSP column 0
    void blend(int x, int y, Color c, float a) { if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return; auto *p = &px[(static_cast<std::size_t>(y) * w + x) * 4u]; a = std::min(a, 1.0f);
        const int v[3]{c.r, c.g, c.b}; for (int i = 0; i < 3; ++i) p[i] = static_cast<std::uint8_t>(std::lround(p[i] + (v[i] - p[i]) * a)); }
    // Positions are PSP pixels (480x272) everywhere below.
    void box(float x, float y, float bw, float bh, Color c, float a = 1) {
        const float x0 = x * s + ox, y0 = y * s, x1 = (x + bw) * s + ox, y1 = (y + bh) * s;
        for (int j = static_cast<int>(y0); j < y1; ++j) for (int i = static_cast<int>(x0); i < x1; ++i)
            blend(i, j, c, a * (std::min<float>(x1, i + 1) - std::max<float>(x0, i)) * (std::min<float>(y1, j + 1) - std::max<float>(y0, j)));
    }
    void frame(float x, float y, float bw, float bh, Color c, float a = 1) { box(x, y, bw, 1, c, a); box(x, y + bh - 1, bw, 1, c, a); box(x, y + 1, 1, bh - 2, c, a); box(x + bw - 1, y + 1, 1, bh - 2, c, a); }
    // Fills closed outlines given in PSP pixels, non-zero winding, 5 lines per pixel with exact sideways coverage.
    using Line = std::array<float, 4>;
    void fill(const std::vector<Line> &lines, Color c, float a = 1) {
        if (lines.empty()) return;
        float lo = 1e9f, hi = -1e9f, left = 1e9f, right = -1e9f; for (const auto &l : lines) { lo = std::min({lo, l[1], l[3]}); hi = std::max({hi, l[1], l[3]}); left = std::min({left, l[0], l[2]}); right = std::max({right, l[0], l[2]}); }
        const int x0 = std::max(0, static_cast<int>(left * s + ox)), x1 = std::min(w, static_cast<int>(right * s + ox) + 2); if (x1 <= x0) return;
        std::vector<float> cover(static_cast<std::size_t>(x1 - x0)); std::vector<std::pair<float, int>> hits; constexpr int kSub = 5;
        for (int y = std::max(0, static_cast<int>(lo * s)); y < h && y <= hi * s; ++y) {
            std::fill(cover.begin(), cover.end(), 0.0f);
            for (int k = 0; k < kSub; ++k) {
                const float at = (static_cast<float>(y) + (static_cast<float>(k) + 0.5f) / kSub) / s; hits.clear();
                for (const auto &l : lines) if ((l[1] <= at) != (l[3] <= at)) hits.emplace_back((l[0] + (l[2] - l[0]) * (at - l[1]) / (l[3] - l[1])) * s + ox, l[3] > l[1] ? 1 : -1);
                std::sort(hits.begin(), hits.end()); int wind = 0;
                for (std::size_t i = 0; i + 1 < hits.size(); ++i) { wind += hits[i].second; if (wind == 0) continue;
                    const float f = std::max(hits[i].first, static_cast<float>(x0)), t = std::min(hits[i + 1].first, static_cast<float>(x1));
                    for (int x = static_cast<int>(f); x < t; ++x) cover[static_cast<std::size_t>(x - x0)] += (std::min<float>(t, x + 1) - std::max<float>(f, x)) / kSub; }
            }
            for (int x = x0; x < x1; ++x) blend(x, y, c, cover[static_cast<std::size_t>(x - x0)] * a);
        }
    }
    float text(const Font &f, const std::string &t, float x, float y, float size, Color c, float a = 1, bool measure = false) {   // y: baseline
        std::vector<Line> lines; const float k = size / static_cast<float>(f.units);
        for (const char ch : t) {
            const int g = f.glyph(static_cast<unsigned char>(ch)); std::vector<std::vector<Font::Point>> parts; if (!measure) f.outline(g, parts);
            for (const auto &p : parts) {
                const std::size_t n = p.size(); if (n < 2u) continue;
                const auto mid = [](Font::Point u, Font::Point v) { return Font::Point{(u.x + v.x) / 2, (u.y + v.y) / 2, true}; };
                Font::Point from = p[0].on ? p[0] : p[n - 1].on ? p[n - 1] : mid(p[0], p[n - 1]);
                const auto line = [&](Font::Point to) { lines.push_back({x + from.x * k, y - from.y * k, x + to.x * k, y - to.y * k}); from = to; };
                const Font::Point begin = from;
                for (std::size_t i = p[0].on ? 1u : 0u; i < n; ++i) {
                    if (p[i].on) { line(p[i]); continue; }
                    const Font::Point next = i + 1u < n ? p[i + 1u] : begin, end = next.on ? next : mid(p[i], next), start = from;
                    for (int q = 1; q <= 6; ++q) { const float u = static_cast<float>(q) / 6; line({(1 - u) * (1 - u) * start.x + 2 * u * (1 - u) * p[i].x + u * u * end.x, (1 - u) * (1 - u) * start.y + 2 * u * (1 - u) * p[i].y + u * u * end.y, true}); }
                }
                line(begin);
            }
            x += f.advance(g) * size;
        }
        if (!measure) fill(lines, c, a);
        return x;
    }
};
Font font; bool have_font, enabled, dirty = true; int row; std::uint32_t controller; unsigned pictures;
enum { Closed, Open, Leaving } state = Closed; int leaving; SettingsKeys last{true, true, true, true, true, true}; int held; bool typing; std::string typed;
constexpr std::uint32_t kGuiController = 0xA577636Du, kCreditsPage = 0xA0BE4289u;   // hashed class names
}
Settings &settings() { static Settings s; static const bool once = (read(s), true); (void)once; return s; }
void save_settings() {
    const Settings &s = settings(); std::ofstream o(kFile, std::ios::trunc);
    o << "[Settings]\nMouseSensitivity=" << s.mouse << "\nInvertMouse=" << s.invert << "\nTrackpadSpeed=" << s.trackpad << "\nGyro=" << s.gyro << "\nGyroSpeed=" << s.gyro_speed << "\nFullScreen=" << s.full_screen << "\nResolution=" << s.scale << "\nAspectRatio=" << s.aspect << "\nFrameRate=" << s.frame_rate << "\nFpsCounter=" << s.fps << "\nFpsSize=" << s.fps_size << "\nFpsColour=" << s.fps_colour << "\nVolume=" << s.volume << "\nFriendAddress=" << s.friend_address << "\n";
    if (!o) std::cerr << "[settings] cannot write " << kFile << "\n";
}
void apply_volume(void *samples, std::size_t bytes) {
    const int v = settings().volume; if (v >= 100) return;
    const int gain = v * v * 65536 / 10000; auto *p = static_cast<std::int16_t *>(samples);
    for (std::size_t i = 0; i < bytes / 2u; ++i) p[i] = static_cast<std::int16_t>(p[i] * gain / 65536);
}
void settings_enable(std::filesystem::path file, bool menu) { have_font = font.open(file); enabled = have_font && menu; if (!have_font) std::cerr << "[settings] no menu font at " << file.string() << "\n"; }
bool settings_visible() { return state != Closed; }
void settings_watch(const psprecomp::GuestMemory &m) {
    static Beat beat; if (!enabled || !beat()) return;
    const auto word = [&](std::uint32_t a) { return (a & 3u) == 0u && a >= 0x08800000u && a < 0x0A000000u ? m.load32(a) : 0u; };
    const auto class_name = [&](std::uint32_t object) { return word(word(object + 0x24u) + 0x20u); };
    ++pictures;
    if (controller == 0u || class_name(controller) != kGuiController) {
        controller = 0u; if (pictures % 30u != 0u) return;
        for (std::uint32_t a = 0x08B00000u; a < 0x09800000u; a += 4u) if (class_name(a) == kGuiController && word(a) == 0x08B4CE08u) { controller = a; break; }
        if (controller == 0u) return;
    }
    const bool credits = class_name(word(controller + 0x64u)) == kCreditsPage;   // +0x64: the page on top
    if (state == Closed && credits) { state = Open; row = 0; dirty = true; last = {true, true, true, true, true, true}; }
    if (state == Leaving) leaving = credits ? std::max(1, leaving + 1) : std::min(0, leaving - 1);
}
bool settings_typing() { return typing; }
void settings_type(const std::string &text) { if (typing) { typed = address_only(typed + text); dirty = true; } }
void settings_type(TypingKey key) {
    if (!typing) return;
    dirty = true;
    if (key == TypingKey::Erase) { if (!typed.empty()) typed.pop_back(); return; }
    if (key == TypingKey::Done) { settings().friend_address = typed; save_settings(); }
    typing = false; last = {true, true, true, true, true, true};      // the key that ended it does nothing else
}
std::uint32_t settings_guest_buttons() { return state == Leaving && leaving > 0 && leaving % 30 < 6 ? 0x2000u : 0u; }   // Circle: back
namespace { bool hit_any(const SettingsKeys &k) { return (k.select && !last.select) || (k.back && !last.back); } }
SettingsChange settings_input(const SettingsKeys &k, bool can_scale) {
    SettingsChange change{}; Settings &s = settings(); const bool any = k.up || k.down || k.left || k.right || k.select || k.back;
    if (state == Leaving && leaving < -8 && !any) state = Closed;
    if (typing) { if (hit_any(k)) settings_type(k.back ? TypingKey::Cancel : TypingKey::Done); else last = k; return change; }   // a gamepad
    static Beat beat; const bool counted = beat();
    held = k.left || k.right ? held + counted : 0;
    const bool repeat = counted && held > 8 && held % 2 == 0 && (row == MouseSpeed || row == TrackpadSpeed || row == GyroSpeed || row == Volume);
    const auto hit = [&](bool SettingsKeys::*b) { return k.*b && !(last.*b); };
    if (state == Open) {
        const int step = (hit(&SettingsKeys::right) || (repeat && k.right)) - (hit(&SettingsKeys::left) || (repeat && k.left)); const bool select = hit(&SettingsKeys::select);
        for (const int d : {hit(&SettingsKeys::down) ? 1 : 0, hit(&SettingsKeys::up) ? Rows - 1 : 0}) if (d) { row = (row + d) % Rows; while ((row == AspectRatio || row == Resolution) && !can_scale) row = (row + d) % Rows; dirty = true; }
        if (step || select) {
            dirty = true; const int turn = step ? step : 1;
            if (row == MouseSpeed) s.mouse = std::clamp(s.mouse + step, 1, 20);
            else if (row == InvertMouse) s.invert = !s.invert;
            else if (row == TrackpadSpeed) s.trackpad = std::clamp(s.trackpad + step, 1, 20);
            else if (row == Gyro) s.gyro = (s.gyro + turn + 3) % 3;
            else if (row == GyroSpeed) s.gyro_speed = std::clamp(s.gyro_speed + step, 1, 20);
            else if (row == FullScreen) { s.full_screen = !s.full_screen; change.full_screen = true; }
            else if (row == AspectRatio) { s.aspect = (s.aspect + turn + 4) % 4; change.size = change.aspect = true; }
            else if (row == Resolution) { s.scale = (s.scale + turn + 9) % 9; change.size = true; }
            else if (row == FrameRate) s.frame_rate = kRates[(std::find(std::begin(kRates), std::end(kRates), s.frame_rate) - std::begin(kRates) + turn + 5) % 5];
            else if (row == FpsCounter) s.fps = !s.fps;
            else if (row == FpsSize) s.fps_size = (s.fps_size + turn + 3) % 3;
            else if (row == FpsColour) s.fps_colour = (s.fps_colour + turn + 4) % 4;
            else if (row == Volume) s.volume = std::clamp(s.volume + step * 5, 0, 100);
            else if (row == Friend && select) { typing = true; typed = s.friend_address; }
        }
        if (hit(&SettingsKeys::back) || (row == Back && select)) { state = Leaving; leaving = 0; save_settings(); }
    }
    last = k; return change;
}
namespace { Input input = [] { const char *t = std::getenv("SCE_INPUT"); return t && *t >= '0' && *t <= '5' ? static_cast<Input>(*t - '0') : Input::Keyboard; }(); }
Input input_in_use() { return input; }
bool input_known() { return std::getenv("SCE_INPUT") != nullptr; }
void input_in_use(Input now) {        // kept when the program restarts itself for a mission or a match
    if (now != input) dirty = true;
    const char text[2]{static_cast<char>('0' + static_cast<int>(now)), 0}; if (now != input || !input_known()) setenv("SCE_INPUT", text, 1);
    input = now;
}
const char *button_label(Button button) {
    static constexpr const char *labels[6][9]{      // Cross, Circle, Square, Triangle, L, R, Start, Select, Stick
        {"SPACE", "C", "E", "R", "Q", "F", "ENTER", "TAB", "WASD"},
        {"A", "B", "X", "Y", "LB", "RB", nullptr, "BACK", nullptr}, {"A", "B", "X", "Y", "LB", "RB", "MENU", "VIEW", nullptr},
        {nullptr, nullptr, nullptr, nullptr, "L1", "R1", nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr, nullptr, "L1", "R1", "OPTIONS", "SHARE", nullptr},
        {nullptr, nullptr, nullptr, nullptr, "L1", "R1", "OPTIONS", "CREATE", nullptr}};
    return labels[static_cast<int>(input)][static_cast<int>(button)];
}
const std::vector<std::uint8_t> &settings_picture(int w, int h, bool can_scale) {
    static Canvas c; const Settings &s = settings();
    const auto upper = [](std::string t) { for (char &l : t) l = static_cast<char>(std::toupper(static_cast<unsigned char>(l))); return t; };
    if (!dirty && c.w == w && c.h == h) return c.px;
    dirty = false; c.w = w; c.h = h; c.s = static_cast<float>(h) / 272.0f; c.ox = (static_cast<float>(w) - 480.0f * c.s) / 2; c.px.assign(static_cast<std::size_t>(w) * h * 4u, 255u);
    constexpr Color bright{206, 232, 200}, dim{52, 82, 62}, line{112, 160, 118}, edge{44, 84, 58};
    for (int y = 0; y < h; ++y) {   // the menu's bars and striped background
        const float at = static_cast<float>(y) / c.s; Color b{8, 20, 13};
        if (at < 48) { const float t = at / 48; b = {static_cast<int>(20 + 66 * std::exp(-t * 6)), static_cast<int>(44 + 92 * std::exp(-t * 6)), static_cast<int>(30 + 70 * std::exp(-t * 6))}; if (at > 45) b = {70, 84, 74}; }
        else if (at >= 232) { const float t = (at - 232) / 40; b = {static_cast<int>(6 + 18 * (1 - t)), static_cast<int>(18 + 34 * (1 - t)), static_cast<int>(11 + 22 * (1 - t))}; if (at < 233.2f) b = {52, 92, 62}; }
        else if (static_cast<int>(at) % 3 == 0) b = {11, 27, 17};
        for (int x = 0; x < w; ++x) { auto *p = &c.px[(static_cast<std::size_t>(y) * w + x) * 4u]; p[0] = static_cast<std::uint8_t>(b.r); p[1] = static_cast<std::uint8_t>(b.g); p[2] = static_cast<std::uint8_t>(b.b); }
    }
    const float side = c.ox / c.s;      // what a wide window has left and right of the PSP's 480 columns
    c.fill({{-side, 0, 172, 0}, {172, 0, 140, 45}, {140, 45, -side, 45}, {-side, 45, -side, 0}}, {9, 16, 12});
    c.box(-side, 49, 12 + side, 183, {0, 0, 0}); c.box(470, 49, 10 + side, 183, {0, 0, 0});
    c.text(font, "SETTINGS", 11, 32, 15, {196, 206, 196}); c.box(11, 37, c.text(font, "SETTINGS", 11, 32, 15, bright, 1, true) - 11, 1.4f, line);
    c.box(40, 53, 400, 175, {0, 0, 0}, 0.86f); c.frame(40, 53, 400, 175, edge); c.box(40, 53, 400, 1, line);
    const auto on = [](bool b) { return std::string(b ? "ON" : "OFF"); };
    const auto size = [&] { const float wide = static_cast<float>(w) / static_cast<float>(h) * 272.0f / 480.0f;     // as set_size() in gl_renderer.cpp
        return std::to_string(60 * static_cast<int>(std::lround(static_cast<float>(s.scale) * 8.0f * wide))) + " X " + std::to_string(272 * s.scale); };
    static constexpr const char *shapes[4]{"MATCH WINDOW", "16:9", "21:9", "32:9"};
    static constexpr const char *sizes[3]{"SMALL", "MEDIUM", "LARGE"}, *colours[4]{"RED", "BLUE", "YELLOW", "GREEN"}, *gyros[3]{"OFF", "ON TOUCH", "ALWAYS"};
    const std::string values[Rows]{std::to_string(s.mouse), on(s.invert), std::to_string(s.trackpad), gyros[s.gyro], std::to_string(s.gyro_speed), on(s.full_screen), can_scale ? shapes[s.aspect] : "16:9", !can_scale ? "480 X 272" : s.scale ? size() : "MATCH WINDOW",
        s.frame_rate ? std::to_string(s.frame_rate) : "UNLIMITED", on(s.fps != 0), sizes[s.fps_size], colours[s.fps_colour], std::to_string(static_cast<int>(s.volume)), typing ? upper(typed) + "_" : s.friend_address.empty() ? "NONE" : upper(s.friend_address), ""};
    const char *names[Rows]{"MOUSE SPEED", "INVERT MOUSE", "TRACKPAD SPEED", "GYRO", "GYRO SPEED", "FULL SCREEN", "ASPECT RATIO", "RESOLUTION", "FRAME RATE", "FPS COUNTER", "FPS SIZE", "FPS COLOUR", "VOLUME", "FRIEND'S ADDRESS", "BACK"};
    constexpr float step = 11.5f, letters = 9.2f;
    for (int i = 0; i < Rows; ++i) {
        const float y = 63.6f + static_cast<float>(i) * step; const bool here = i == row; const Color ink = here ? bright : dim;
        if (here) { c.box(52, y - 9, 376, step, {20, 44, 28}); c.frame(52, y - 9, 376, step, line, 0.7f); }
        c.text(font, names[i], 62, y, letters, ink);
        if (i == Back) continue;
        const float width = c.text(font, values[i], 0, y, letters, ink, 1, true);
        if (i == Friend) { const float fit = std::min(1.0f, 220 / width); c.text(font, values[i], 418 - width * fit, y, letters * fit, ink); }
        else if (i == MouseSpeed || i == TrackpadSpeed || i == GyroSpeed || i == Volume) {
            const float part = i == Volume ? static_cast<float>(s.volume) / 100 : static_cast<float>(i == MouseSpeed ? s.mouse : i == GyroSpeed ? s.gyro_speed : s.trackpad) / 20;
            c.frame(262, y - 7, 110, 7, ink, 0.8f); c.box(264, y - 5, 106 * part, 3, ink); c.text(font, values[i], 418 - width, y, letters, ink);
        } else {
            c.text(font, values[i], 340 - width / 2, y, letters, ink);
            if (here && ((i != AspectRatio && i != Resolution) || can_scale)) for (const float d : {-1.0f, 1.0f}) { const float x = 340 + d * 78; c.fill({{x + d * 5, y - 3.5f, x, y - 7}, {x, y - 7, x, y}, {x, y, x + d * 5, y - 3.5f}}, bright); }
        }
    }
    const auto button = [&](float x, bool cross, const char *label) {
        if (const char *name = button_label(cross ? Button::Cross : Button::Circle)) {
            const bool wide = input == Input::Keyboard && cross; const float kw = wide ? 34 : 24; const auto key = key_picture(name, kw, 24, c.s, KeyStyle::Cap); const int n = static_cast<int>(std::lround(kw * c.s));
            const int left = static_cast<int>((x - kw / 2 - (wide ? 5 : 0)) * c.s + c.ox), top = static_cast<int>(240 * c.s);
            for (std::size_t i = 0; i < key.size() / 4u; ++i) c.blend(left + static_cast<int>(i) % n, top + static_cast<int>(i) / n, {key[i * 4], key[i * 4 + 1], key[i * 4 + 2]}, static_cast<float>(key[i * 4 + 3]) / 255);
            c.text(font, label, x + 21, 256, 10.5f, bright); return;
        }
        std::vector<Canvas::Line> ring; for (const float r : {8.0f, 6.8f}) for (int i = 0; i < 40; ++i) { float a = static_cast<float>(i) * 0.15708f, b = a + 0.15708f; if (r < 7) std::swap(a, b); ring.push_back({x + r * std::cos(a), 252 + r * std::sin(a), x + r * std::cos(b), 252 + r * std::sin(b)}); }
        c.fill(ring, line);
        if (cross) for (const float d : {-1.0f, 1.0f}) c.fill({{x - 4, 252 - d * 3, x - 3, 252 - d * 4}, {x - 3, 252 - d * 4, x + 4, 252 + d * 3}, {x + 4, 252 + d * 3, x + 3, 252 + d * 4}, {x + 3, 252 + d * 4, x - 4, 252 - d * 3}}, bright);
        else { std::vector<Canvas::Line> o; for (const float r : {4.2f, 3.0f}) for (int i = 0; i < 24; ++i) { float a = static_cast<float>(i) * 0.2618f, b = a + 0.2618f; if (r < 4) std::swap(a, b); o.push_back({x + r * std::cos(a), 252 + r * std::sin(a), x + r * std::cos(b), 252 + r * std::sin(b)}); } c.fill(o, bright); }
        c.text(font, label, x + 21, 256, 10.5f, bright);
    };
    if (typing) { c.text(font, "ESC: CANCEL", 22, 256, 10.5f, bright); c.text(font, "ENTER: SAVE", 458 - c.text(font, "ENTER: SAVE", 0, 256, 10.5f, bright, 1, true), 256, 10.5f, bright); }
    else { button(31, false, "BACK"); button(374, true, "SELECT"); }
    return c.px;
}
namespace {
using Wording = std::pair<const char *, const char *>;
// Buttons the texts mention by name. No entry gets longer: the file must keep its size on the disc.
constexpr Wording kKeyNames[]{
    {"Hold down \xA4 and use the analog stick to rotate the camera", "Move the mouse to rotate the camera"},
    {"slowly rotate the analog stick to around the outer edge of its range", "slowly go around with the WASD keys, one after the other,"},
    {"Slowly rotate the analog stick around the outer edge of its range", "Slowly go around with the WASD keys, one after the other,"},
    {"move the analog stick very gently", "tap the WASD keys very gently"},
    {"the left analog stick or the directional button", "the WASD keys or the arrow keys"},
    {"left analog stick", "WASD keys"}, {"the analog stick", "the WASD keys"}, {"the left button", "the left arrow"}, {"the right button", "the right arrow"}, {"the up button", "the up arrow"},
    {"the down button", "the down arrow"}, {"up and down buttons", "up and down arrows"}, {"the R button", "the F key"}, {"the L button", "the Q key"},
    {"Press start button", "Press Enter"}, {"Press START button", "Press ENTER"}, {"\xA4 buttons to rotate", "\xA4 keys to rotate"}};
constexpr Wording kPadNames[]{
    {"Hold down \xA4 and use the analog stick to rotate the camera", "Use the right stick to rotate the camera"},
    {"left analog stick or the directional button", "left stick or the D-pad"}, {"left analog stick", "left stick"}, {"analog stick", "left stick"},
    {"the up and down buttons", "up and down on the D-pad"}, {"the left button", "D-pad left"}, {"the right button", "D-pad right"}, {"the up button", "D-pad up"}, {"the down button", "D-pad down"}};
}
std::vector<std::uint8_t> key_picture(const char *label, float w, float h, float scale, KeyStyle style) {
    Canvas c, shape; for (Canvas *k : {&c, &shape}) { k->s = scale; k->w = static_cast<int>(std::lround(w * scale)); k->h = static_cast<int>(std::lround(h * scale)); k->px.assign(static_cast<std::size_t>(k->w) * k->h * 4u, 0u); }
    const auto cap = [&](float in, float bottom) {      // a rectangle with round corners
        std::vector<Canvas::Line> lines; const float r = h * 0.2f - in * 0.5f; float px = 0, py = 0; bool first = true;
        const float cx[4]{w - in - r, in + r, in + r, w - in - r}, cy[4]{h - bottom - r, h - bottom - r, in + r, in + r};
        for (int i = 0; i <= 36; ++i) { const int q = i / 9 % 4, k = i % 9; const float t = (static_cast<float>(q) + static_cast<float>(k) / 8) * 1.570796f, x = cx[q] + r * std::cos(t), y = cy[q] + r * std::sin(t);
            if (!first) lines.push_back({px, py, x, y}); first = false; px = x; py = y; }
        return lines;
    };
    if (style <= KeyStyle::GreenCap && label[1] == 0 && input != Input::Keyboard) {     // A, B, X, Y
        const auto disc = [&](float r) { std::vector<Canvas::Line> l; for (int i = 0; i < 48; ++i) { const float a = static_cast<float>(i) * 0.1308997f, b = a + 0.1308997f; l.push_back({w / 2 + r * std::cos(a), h / 2 + r * std::sin(a), w / 2 + r * std::cos(b), h / 2 + r * std::sin(b)}); } return l; };
        const Color ink = *label == 'A' ? Color{128, 214, 84} : *label == 'B' ? Color{246, 88, 76} : *label == 'X' ? Color{92, 164, 250} : Color{250, 204, 62};
        const float r = std::min(w, h) / 2, size = h * 0.74f, width = have_font ? c.text(font, label, 0, 0, size, ink, 1, true) : 0;
        c.box(0, 0, w, h, style == KeyStyle::GreenCap ? Color{96, 190, 108} : Color{150, 158, 150}); shape.fill(disc(r), {255, 255, 255}); c.fill(disc(r - std::max(1 / scale, h * 0.06f)), {14, 17, 15});
        if (have_font) c.text(font, label, (w - width) / 2, h / 2 + size * 0.36f, size, ink);
        for (std::size_t i = 0; i < c.px.size(); i += 4u) c.px[i + 3u] = shape.px[i];
        return c.px;
    }
    const bool is_cap = style == KeyStyle::Cap || style == KeyStyle::GreenCap; const float t = std::max(1 / scale, h * 0.06f);
    const Color ink = style == KeyStyle::Letter ? Color{120, 124, 120} : Color{226, 232, 226}, back = style == KeyStyle::Letter ? Color{225, 228, 225} : is_cap ? Color{20, 24, 21} : Color{0, 0, 0};
    c.box(0, 0, w, h, is_cap ? (style == KeyStyle::GreenCap ? Color{96, 190, 108} : Color{168, 176, 168}) : back);
    if (is_cap) { shape.fill(cap(0, 0), {255, 255, 255}); c.fill(cap(t, t * 2), back); } else shape.box(0, 0, w, h, {255, 255, 255});
    const float middle = is_cap ? (h - t) / 2 : h / 2, room = w - (is_cap ? t * 2 + h * 0.09f : 1), wanted = is_cap ? h * 0.72f : h * 0.95f;
    if (std::strcmp(label, "SPACE") == 0 && w * scale < 40) {      // too small to read: the space bar's sign
        const float x0 = w * 0.24f, x1 = w * 0.76f, y = middle + h * 0.16f, b = std::max(1 / scale, h * 0.09f);
        c.box(x0, y - b, x1 - x0, b, ink); c.box(x0, y - h * 0.24f, b, h * 0.24f, ink); c.box(x1 - b, y - h * 0.24f, b, h * 0.24f, ink);
    } else if (std::strcmp(label, "WASD") == 0 && have_font) {      // as the keys lie
        const float size = h * 0.46f, a = c.text(font, "ASD", 0, 0, size, ink, 1, true), b = c.text(font, "W", 0, 0, size, ink, 1, true);
        c.text(font, "W", (w - b) / 2, middle - h * 0.04f, size, ink); c.text(font, "ASD", (w - a) / 2, middle + h * 0.36f, size, ink);
    } else if (have_font) {
        const float width = c.text(font, label, 0, 0, wanted, ink, 1, true), size = wanted * std::min(1.0f, room / width);
        c.text(font, label, (w - width * size / wanted) / 2, middle + size * 0.36f, size, ink);
    }
    for (std::size_t i = 0; i < c.px.size(); i += 4u) c.px[i + 3u] = shape.px[i];
    return c.px;
}
std::filesystem::path settings_text_file(const std::filesystem::path &file, bool &temporary) {
    const std::string name = file.filename().string(); const bool hud = name == "HUD.INT";
    temporary = false; if (!have_font || !(hud || (name.starts_with("P_") && name.ends_with(".INT"))) || file.parent_path().filename() != "ENGLISH") return file;
    std::ifstream in(file, std::ios::binary); std::string t(std::istreambuf_iterator<char>(in), {}); const std::string before = t;
    // One letter longer, so a line end two lines further down gives up its spare byte: the size on the disc must stay.
    const std::string from = "\r\nCREDIT=CREDITS\r\n";
    if (const auto at = hud && enabled ? t.find(from) : std::string::npos; at != std::string::npos)
        if (const auto spare = t.find("\r\n\r\n\r\n", at + from.size()); spare != std::string::npos && spare <= at + 200u) { t.erase(spare + 4u, 1u); t.replace(at, from.size(), "\r\nCREDIT=SETTINGS\r\n"); }
    const auto reword = [&](const std::string &button, const std::string &key) { for (std::size_t at = 0; (at = t.find(button, at)) != std::string::npos; at += key.size()) t.replace(at, button.size(), key); };
    if (gl_active() && input == Input::Keyboard) for (const auto &[button, key] : kKeyNames) reword(button, key);
    else if (gl_active()) {
        for (const auto &[button, key] : kPadNames) reword(button, key);
        reword("the R button", button_label(Button::R)); reword("the L button", button_label(Button::L));
        const std::string start = button_label(Button::Start) ? button_label(Button::Start) : "START"; reword("Press start button", "Press " + start); reword("Press START button", "Press " + start);
    }
    while (t.size() + 2u <= before.size()) t += "\r\n";
    if (t.size() < before.size()) t += '\n';
    if (t == before || t.size() != before.size()) return file;
    const auto copy = std::filesystem::temp_directory_path() / ("splintercell-" + std::to_string(getpid()) + ".txt");
    std::ofstream out(copy, std::ios::binary | std::ios::trunc); out << t; out.close(); if (!out) return file;
    temporary = true; return copy;
}
void draw_fps_counter(int window_height, std::uint64_t frames, const std::function<void(int, int, int, int, std::uint32_t)> &fill) {
    // 5x7 dots, the leftmost in bit 4: the digits, F, P, S
    static constexpr std::uint8_t dots[13][7]{{14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14}, {14, 17, 1, 2, 4, 8, 31}, {31, 2, 4, 2, 1, 17, 14}, {2, 6, 10, 18, 31, 2, 2},
        {31, 16, 30, 1, 1, 17, 14}, {6, 8, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8}, {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
        {31, 16, 16, 30, 16, 16, 16}, {30, 17, 17, 30, 16, 16, 16}, {15, 16, 16, 14, 1, 1, 30}};
    static constexpr std::uint32_t colours[4]{0xFF3030u, 0x4090FFu, 0xFFDC00u, 0x30E050u};
    static constexpr int quarters[3]{4, 7, 11};      // dots at 480 lines, x4
    static std::chrono::steady_clock::time_point since; static std::uint64_t before; static long fps;
    const auto now = std::chrono::steady_clock::now(); const double passed = std::chrono::duration<double>(now - since).count();
    if (passed >= 0.5) { if (since.time_since_epoch().count() != 0) fps = std::lround(static_cast<double>(frames - before) / passed); since = now; before = frames; }
    const Settings &s = settings(); if (!s.fps) return;
    std::vector<int> glyphs; for (const char c : std::to_string(fps)) glyphs.push_back(c - '0');
    glyphs.insert(glyphs.end(), {-1, 10, 11, 12});
    const int dot = std::max(1, (window_height * quarters[s.fps_size] + 960) / 1920), edge = (dot + 1) / 2;
    for (const bool ink : {false, true}) for (std::size_t i = 0; i < glyphs.size(); ++i) for (int y = 0; y < 7 && glyphs[i] >= 0; ++y) for (int x = 0; x < 5;) {
        const int bits = dots[glyphs[i]][y], grow = ink ? 0 : edge; int run = 0;
        while (x + run < 5 && (bits >> (4 - x - run) & 1)) ++run;
        if (run) fill((3 + static_cast<int>(i) * 6 + x) * dot - grow, (3 + y) * dot - grow, run * dot + 2 * grow, dot + 2 * grow, ink ? colours[s.fps_colour] : 0u);
        x += std::max(1, run);
    }
}
namespace { double mouse_x, mouse_y, turn_right, turn_up; int camera_seen; std::chrono::steady_clock::time_point camera_time; }
void mouse_moved(int dx, int dy) { mouse_x += dx; mouse_y += dy; }
void camera_turned(double right, double up) { turn_right += right; turn_up += up; }
bool mouse_camera_in_use() {
    if (camera_seen > 1) --camera_seen;
    else if (camera_seen == 1 && std::chrono::steady_clock::now() - camera_time > std::chrono::milliseconds(250)) camera_seen = 0;
    return camera_seen > 0;
}
// The game's camera object: +11056 mode (settings of 192 bytes each), +11060 player controller, +11068 the
// character. Rotations are at +448 (pitch, yaw), 65536 to the full circle. The game then adds the stick,
// applies its limits and moves the camera.
namespace {
struct Owed { int yaw = 0, pitch = 0; std::uint32_t since = 0; };
std::array<MouseTurn, 64> own_turns, other_turns; std::map<std::uint32_t, Owed> owed; std::uint32_t match_frame = 0; bool in_match = false;
// What the mouse has moved since the last time, in the game's angles.
std::pair<int, int> take_mouse(psprecomp::GuestMemory &m, std::uint32_t controller) {
    // 10: 0.05 degrees per count. Slower through a scope: +888 of the controller is the viewing angle, normally 75.
    const float view = std::bit_cast<float>(m.load32(controller + 888u));
    const double zoom = view > 1 && view < 75 ? std::tan(view * 0.0087266) / std::tan(75 * 0.0087266) : 1.0;
    const Settings &s = settings(); const double turn = s.mouse * 0.005 * 65536.0 / 360.0 * zoom;
    const double degree = 65536.0 / 360.0 * zoom; static double rest_yaw = 0, rest_pitch = 0;      // rest: less than one of the game's steps
    rest_yaw += mouse_x * turn + turn_right * degree; rest_pitch += (s.invert ? mouse_y : -mouse_y) * turn + turn_up * degree;
    mouse_x = mouse_y = turn_right = turn_up = 0;
    const int yaw = static_cast<int>(rest_yaw), pitch = static_cast<int>(rest_pitch); rest_yaw -= yaw; rest_pitch -= pitch;
    return {yaw, pitch};
}
void owe(std::uint32_t controller, const std::array<MouseTurn, 64> &turns, std::uint32_t frame) {
    if (frame < 2u) { if (!in_match || frame < match_frame) owed.clear(); }
    in_match = true; match_frame = frame; auto &o = owed[controller]; const MouseTurn &t = turns[(frame - 2u) % 64u];
    if (o.yaw == 0 && o.pitch == 0) o.since = frame; else if (frame - o.since > 5u) o = Owed{0, 0, frame};   // not the kind of camera that turns
    if (frame >= 2u && t.frame == frame - 2u) { o.yaw += t.yaw; o.pitch += t.pitch; }
}
}
void match_own_turn(psprecomp::GuestMemory &m, std::uint32_t frame, std::uint32_t controller) {
    const auto [yaw, pitch] = take_mouse(m, controller); own_turns[frame % 64u] = {frame, yaw, pitch}; owe(controller, own_turns, frame);
}
void match_other_turn(std::uint32_t frame, std::uint32_t controller) { owe(controller, other_turns, frame); }
MouseTurns match_turns() {
    MouseTurns out; for (std::uint32_t i = 0; i < out.size(); ++i) if (in_match && match_frame >= i) out[i] = own_turns[(match_frame - i) % 64u];
    return out;
}
void match_received(const MouseTurns &turns) { for (const MouseTurn &t : turns) if (t.frame != 0xFFFFFFFFu) other_turns[t.frame % 64u] = t; }
bool match_running() { return in_match; }
void match_over() { in_match = false; owed.clear(); own_turns = {}; other_turns = {}; }
void mouse_turn_camera(psprecomp::GuestMemory &m, std::uint32_t camera, bool sam) {
    camera_seen = 8; camera_time = std::chrono::steady_clock::now();
    const std::uint32_t controller = m.load32(camera + 11060u); int yaw = 0, pitch = 0;
    if (in_match) { if (const auto o = owed.find(controller); o != owed.end()) { yaw = o->second.yaw; pitch = o->second.pitch; o->second.yaw = o->second.pitch = 0; } }
    else std::tie(yaw, pitch) = take_mouse(m, controller);
    if (yaw == 0 && pitch == 0) return;
    if (static const bool log = std::getenv("SCE_CAMERA_LOG") != nullptr; log) {     // tests: turned so far
        static double right = 0, up = 0; right += yaw * 360.0 / 65536; up += pitch * 360.0 / 65536; std::cerr << "[camera] right " << right << " up " << up << "\n"; }
    const std::uint32_t rotation = m.load32(camera + 11060u) + 448u, pawn = m.load32(camera + 11068u) + 448u;
    const auto word = [&](std::uint32_t a) { return static_cast<std::int32_t>(m.load32(a)); };
    const auto wrap = [](int v) { return static_cast<int>(static_cast<std::int16_t>(v)); };
    // Beyond a limit the game eases back; stop at the limit instead so the view doesn't bounce.
    const auto move = [&](std::uint32_t at, int by, int base, int low, int high) {
        const int old = wrap(word(at) - base), now = old + by;
        m.store32(at, static_cast<std::uint32_t>(base + (by > 0 ? std::min(now, std::max(old, high)) : std::max(now, std::min(old, low)))));
    };
    const unsigned mode = m.load8(camera + 11056u); const std::uint32_t limits = camera + mode * 192u;
    if (sam && word(limits + 1020u) != 0) {
        const int behind = mode >= 0x2Cu && mode <= 0x2Eu ? 0x8000 : 0;
        move(rotation, pitch, word(pawn), word(limits + 972u), word(limits + 976u));
        const int low = word(limits + 964u), high = word(limits + 968u);
        if (mode == 0x30u || low <= -32767 || high >= 32767) m.store32(rotation + 4u, static_cast<std::uint32_t>(word(rotation + 4u) + yaw));
        else move(rotation + 4u, yaw, word(pawn + 4u) + behind, low, high);
    } else {
        move(rotation, pitch, 0, word(camera + 11324u), word(camera + 11320u));
        m.store32(rotation + 4u, static_cast<std::uint32_t>(word(rotation + 4u) + yaw));
    }
}
}
