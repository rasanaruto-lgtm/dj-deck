#include "SdlSink.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace dj {

SdlSink::~SdlSink() { close(); }

bool SdlSink::open(const AudioFormat& fmt, AudioCallback cb) {
    cb_ = std::move(cb);
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;

    SDL_AudioSpec want{}, have{};
    want.freq     = fmt.sampleRate;
    want.format   = AUDIO_F32SYS;
    want.channels = static_cast<Uint8>(fmt.channels);
    // 256 frames (~5.3 ms at 48 kHz) halves the old 512-frame latency. The
    // DSP now has plenty of headroom; DJ_AUDIO_BUFFER can raise/lower it.
    want.samples  = 256;
    if (const char* env = std::getenv("DJ_AUDIO_BUFFER")) {
        const int v = std::atoi(env);
        if (v >= 64 && v <= 2048) want.samples = v;
    }
    want.callback = &SdlSink::callback;
    want.userdata = this;

    // Prefer a matching output device (default "focusrite", override with the
    // DJ_AUDIO_DEVICE env var). Falls back to the system default.
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const char* envPref = std::getenv("DJ_AUDIO_DEVICE");
    const std::string wantL = lower(envPref ? envPref : "focusrite");

    std::string chosen;
    const int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; ++i) {
        const char* nm = SDL_GetAudioDeviceName(i, 0);
        std::fprintf(stderr, "audio dev[%d] = %s\n", i, nm ? nm : "(null)");
        if (!nm) continue;
        if (!wantL.empty() && lower(nm).find(wantL) != std::string::npos) {
            chosen = nm;
            break;
        }
    }

    device_ = SDL_OpenAudioDevice(chosen.empty() ? nullptr : chosen.c_str(), 0, &want, &have, 0);
    if (device_ == 0 && !chosen.empty()) {
        device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (device_ != 0) chosen.clear();
    }
    if (device_ == 0) return false;
    bufferSamples_ = have.samples > 0 ? have.samples : want.samples;
    std::fprintf(stderr, "audio: buffer=%d samples (%.1f ms)\n", bufferSamples_,
                 1000.0 * bufferSamples_ / static_cast<double>(fmt.sampleRate));

    if (chosen.empty()) {
        std::fprintf(stderr, "audio: using system default device\n");
    } else {
        std::fprintf(stderr, "audio: using device '%s'\n", chosen.c_str());
    }

    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void SdlSink::close() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
}

void SdlSink::callback(void* userdata, unsigned char* stream, int len) {
    auto* self = static_cast<SdlSink*>(userdata);
    const int frames = len / static_cast<int>(sizeof(float) * 2);
    if (self->cb_) {
        self->cb_(reinterpret_cast<float*>(stream), frames);
    } else {
        SDL_memset(stream, 0, len);
    }

    self->calls_.fetch_add(1, std::memory_order_relaxed);
    const float* s = reinterpret_cast<const float*>(stream);
    float pk = 0.0f;
    for (int i = 0; i < frames * 2; ++i) pk = std::max(pk, std::fabs(s[i]));
    self->level_.store(pk);
    float prev = self->peak_.load();
    while (pk > prev && !self->peak_.compare_exchange_weak(prev, pk)) {
    }
}

} // namespace dj
