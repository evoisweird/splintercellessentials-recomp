#pragma once
// The handful of Windows waveOut calls base/audio_output.cpp uses, on top of an SDL audio callback.
#include <SDL.h>
#include "settings.hpp"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
using WORD = std::uint16_t; using DWORD = std::uint32_t; using LPSTR = char *; using MMRESULT = unsigned;
constexpr MMRESULT MMSYSERR_NOERROR = 0u;
constexpr DWORD WHDR_DONE = 1u, WHDR_PREPARED = 2u, WAVE_MAPPER = ~0u, CALLBACK_NULL = 0u;
constexpr WORD WAVE_FORMAT_PCM = 1u;
struct WAVEHDR { LPSTR lpData{}; DWORD dwBufferLength{}; std::uint32_t dwFlags{}; };
struct WAVEFORMATEX { WORD wFormatTag{}, nChannels{}; DWORD nSamplesPerSec{}, nAvgBytesPerSec{}; WORD nBlockAlign{}, wBitsPerSample{}, cbSize{}; };
struct SdlWaveOut { SDL_AudioDeviceID id{}; std::mutex lock; std::deque<WAVEHDR *> queue; std::size_t offset{}; };
using HWAVEOUT = SdlWaveOut *;
inline void sdl_waveout_done(WAVEHDR *h) { std::atomic_ref<std::uint32_t>(h->dwFlags).fetch_or(WHDR_DONE); }
inline void sdl_waveout_fill(void *user, Uint8 *out, int length) {
    auto &d = *static_cast<SdlWaveOut *>(user); std::lock_guard guard(d.lock); std::size_t want = static_cast<std::size_t>(length);
    while (want != 0u && !d.queue.empty()) {
        WAVEHDR *h = d.queue.front(); const std::size_t n = std::min<std::size_t>(want, h->dwBufferLength - d.offset);
        std::memcpy(out, h->lpData + d.offset, n); out += n; want -= n; d.offset += n;
        if (d.offset == h->dwBufferLength) { d.queue.pop_front(); d.offset = 0u; sdl_waveout_done(h); }
    }
    std::memset(out, 0, want); vcs::apply_volume(out + want - length, static_cast<std::size_t>(length));
}
inline MMRESULT waveOutOpen(HWAVEOUT *device, DWORD, const WAVEFORMATEX *f, int, int, DWORD) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return 1u;
    auto *d = new SdlWaveOut; SDL_AudioSpec want{}, got{};
    want.freq = static_cast<int>(f->nSamplesPerSec); want.format = AUDIO_S16SYS; want.channels = static_cast<Uint8>(f->nChannels);
    want.samples = 512; want.callback = &sdl_waveout_fill; want.userdata = d;
    d->id = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
    if (d->id == 0) { delete d; return 1u; }
    *device = d; return MMSYSERR_NOERROR;
}
inline MMRESULT waveOutPause(HWAVEOUT d) { SDL_PauseAudioDevice(d->id, 1); return 0u; }
inline MMRESULT waveOutRestart(HWAVEOUT d) { SDL_PauseAudioDevice(d->id, 0); return 0u; }
inline MMRESULT waveOutPrepareHeader(HWAVEOUT, WAVEHDR *h, std::size_t) { h->dwFlags = WHDR_PREPARED; return 0u; }
inline MMRESULT waveOutUnprepareHeader(HWAVEOUT, WAVEHDR *h, std::size_t) { h->dwFlags &= ~WHDR_PREPARED; return 0u; }
inline MMRESULT waveOutWrite(HWAVEOUT d, WAVEHDR *h, std::size_t) { std::lock_guard guard(d->lock); d->queue.push_back(h); return 0u; }
inline MMRESULT waveOutReset(HWAVEOUT d) {
    std::lock_guard guard(d->lock); for (auto *h : d->queue) sdl_waveout_done(h); d->queue.clear(); d->offset = 0u; return 0u;
}
inline MMRESULT waveOutClose(HWAVEOUT d) { SDL_CloseAudioDevice(d->id); delete d; return 0u; }
