// The videos the disc plays through PSPMOVIEPLAYER.PRX: H.264 picture, one ATRAC3+ track per
// language, and SubRip subtitles in NAME.SB0 ... SB4.
#include "movies.hpp"
#include "settings.hpp"
#include "base/display_window.hpp"
#include "base/vcs_media_decoder.hpp"
#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>
extern "C" {
#include <libswscale/swscale.h>
}
namespace vcs {
namespace {
#include "subtitle_font.inc"
constexpr int kW = 480, kH = 272, kOutW = 960, kOutH = 544;   // shown at twice the size so subtitles are sharp
struct Line { double from, to; std::vector<std::u16string> rows; };
const Glyph &glyph(char16_t c) {
    const auto *g = std::lower_bound(std::begin(kGlyphs), std::end(kGlyphs), c, [](const Glyph &a, char16_t b) { return a.code < b; });
    return g != std::end(kGlyphs) && g->code == c ? *g : kGlyphs[0];
}
int width(const std::u16string &s) { int w = 0; for (char16_t c : s) w += glyph(c).advance; return w; }
std::vector<Line> read_subtitles(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary); const std::string raw((std::istreambuf_iterator<char>(in)), {});
    std::vector<std::u16string> text(1);
    for (std::size_t i = 0; i + 1 < raw.size(); i += 2) {
        const auto c = static_cast<char16_t>(static_cast<unsigned char>(raw[i]) | static_cast<unsigned char>(raw[i + 1]) << 8);
        if (c == u'\n') text.emplace_back(); else if (c != u'\r' && c != 0xFEFF) text.back() += c;
    }
    std::vector<Line> out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const std::string t(text[i].begin(), text[i].end()); int a[8];
        if (std::sscanf(t.c_str(), "%d:%d:%d,%d --> %d:%d:%d,%d", a, a + 1, a + 2, a + 3, a + 4, a + 5, a + 6, a + 7) != 8) continue;
        Line l{a[0] * 3600 + a[1] * 60 + a[2] + a[3] / 1000.0, a[4] * 3600 + a[5] * 60 + a[6] + a[7] / 1000.0, {}};
        for (++i; i < text.size() && text[i].find_first_not_of(u' ') != std::u16string::npos; ++i) {
            std::u16string row, word;      // wrap rows that are wider than the picture
            for (char16_t c : text[i] + u' ') {
                if (c != u' ') { word += c; continue; }
                if (!row.empty() && width(row + u' ' + word) > kOutW - 80) { l.rows.push_back(row); row.clear(); }
                if (!word.empty()) row += (row.empty() ? u"" : u" ") + word;
                word.clear();
            }
            if (!row.empty()) l.rows.push_back(row);
        }
        out.push_back(std::move(l));
    }
    return out;
}
void draw(std::vector<std::uint8_t> &rgba, const std::u16string &row, int top) {
    int x = (kOutW - width(row)) / 2;
    for (char16_t c : row) {
        const Glyph &g = glyph(c);
        for (int j = 0; j < kFontHeight; ++j) for (int i = 0; i < g.width; ++i) {
            const int px = x - kFontPad + i, py = top + j;
            if (px < 0 || px >= kOutW || py < 0 || py >= kOutH) continue;
            const unsigned v = kFontData[g.at + static_cast<unsigned>(j * g.width + i)], letter = v >> 4, shape = v & 15u;
            std::uint8_t *p = &rgba[static_cast<std::size_t>(py * kOutW + px) * 4u];
            for (int k = 0; k < 3; ++k) { const unsigned dark = p[k] * (15u - shape) / 15u; p[k] = static_cast<std::uint8_t>(dark + (255u - dark) * letter / 15u); }
        }
        x += g.advance;
    }
}
}
bool play_movie(const std::filesystem::path &root, const std::string &name, unsigned language, std::uint32_t skip) {
    if (!display_window_enabled() || std::getenv("SCE_NO_MOVIES")) return true;
    if (display_window_close_requested()) return false;
    std::string file = name; for (char &c : file) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    const auto base = root / "PSP_GAME/USRDIR/DATAPSP/MOVIES" / file;
    VideoStreamDecoder video;
    if (!video.open(base.string() + ".PMF")) { std::cerr << "[movie] cannot play " << file << "\n"; return true; }
    const auto subtitles = read_subtitles(base.string() + ".SB" + std::to_string(language));
    // Sound: this language's track, or the only one. Its first time stamp is 4931/90000 s before the picture's.
    std::vector<std::uint8_t> sound; PmfAudioDecoder audio;
    if (audio.open(base.string() + ".PMF", static_cast<int>(language)) || audio.open(base.string() + ".PMF", 0)) {
        std::uint8_t block[8192]; for (std::size_t n; (n = audio.read(block)) != 0;) sound.insert(sound.end(), block, block + n);
        sound.erase(sound.begin(), sound.begin() + std::min<std::ptrdiff_t>(2416 * 4, static_cast<std::ptrdiff_t>(sound.size())));
    }
    SDL_AudioDeviceID device = 0; const bool has_sdl_audio = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    if (has_sdl_audio && !sound.empty()) {
        SDL_AudioSpec want{}; want.freq = 44100; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
        device = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
        apply_volume(sound.data(), sound.size());
        if (device) SDL_QueueAudio(device, sound.data(), static_cast<Uint32>(sound.size()));
    }
    SwsContext *scale = sws_getContext(kW, kH, AV_PIX_FMT_RGBA, kOutW, kOutH, AV_PIX_FMT_RGBA, SWS_BICUBIC, nullptr, nullptr, nullptr);
    std::vector<std::uint8_t> frame(kW * kH * 4), out(kOutW * kOutH * 4);
    const char *shots = std::getenv("SCE_MOVIE_SHOTS"), *press = std::getenv("SCE_MOVIE_PRESS");   // test runs: save a picture every 2 s; press Cross at this second
    using clock = std::chrono::steady_clock; clock::time_point start{};
    int shown = 0, late = 0, index = 0; bool open = true, skipped = false, armed = false; double worst = 0;
    for (; video.read(frame) == frame.size(); ++index) {
        const double at = index * 1001.0 / 30000.0;
        if (index == 0) { start = clock::now(); if (device) SDL_PauseAudioDevice(device, 0); }
        const auto due = start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(at));
        const double behind = std::chrono::duration<double>(clock::now() - due).count(); worst = std::max(worst, behind);
        if (behind > 1.0 / 30) { ++late; continue; }          // too late to be worth drawing
        std::uint8_t *to = out.data(); const std::uint8_t *from = frame.data(); const int a = kW * 4, b = kOutW * 4;
        sws_scale(scale, &from, &a, 0, kH, &to, &b);
        for (const Line &l : subtitles) if (at >= l.from && at < l.to)
            for (std::size_t r = 0; r < l.rows.size(); ++r) draw(out, l.rows[r], kOutH - 24 - static_cast<int>(l.rows.size() - r) * 34);
        std::this_thread::sleep_until(due);
        display_window_present_rgba(std::as_bytes(std::span(out)), kOutW, kOutH); ++shown;
        if (shots && index % 60 == 45) {
            std::ofstream o(std::string(shots) + "/" + file + "_" + std::to_string(1000 + index) + ".ppm", std::ios::binary); o << "P6\n960 544\n255\n";
            for (std::size_t i = 0; i < out.size(); i += 4) o.write(reinterpret_cast<const char *>(&out[i]), 3);
        }
        if (display_window_close_requested()) { open = false; break; }
        // A button counts once it was up during the video. The camera stick also reports Circle; that's not a press.
        const HostInputState in = display_window_input(); std::uint32_t buttons = in.buttons;
        if (in.analog_x != 128u || in.analog_y != 128u) buttons &= ~0x2000u;
        if (press && at >= std::atof(press) && at < std::atof(press) + 0.2) buttons |= 0x4000u;
        if ((buttons & skip) == 0u) armed = true; else if (armed) { skipped = true; break; }
    }
    const double left = device ? SDL_GetQueuedAudioSize(device) / 176400.0 : 0.0;
    std::cerr << "[movie] " << file << " frames=" << index << " shown=" << shown << " late=" << late << " worst_ms=" << static_cast<int>(worst * 1000)
              << " seconds=" << std::chrono::duration<double>(clock::now() - start).count() << " sound_s=" << sound.size() / 176400.0 << " sound_left_s=" << left
              << " subtitles=" << subtitles.size() << (skipped ? " skipped" : "") << (open ? "" : " window closed") << "\n";
    if (device) SDL_CloseAudioDevice(device);
    if (has_sdl_audio) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    sws_freeContext(scale);
    if (open) { std::fill(out.begin(), out.end(), 0); display_window_present_rgba(std::as_bytes(std::span(out)), kOutW, kOutH); }   // black while the game loads
    return open;
}
}
