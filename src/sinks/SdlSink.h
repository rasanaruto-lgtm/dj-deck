#pragma once

#include <atomic>

#include "core/IAudioSink.h"

namespace dj {

// PC dev backend: a single SDL2 audio device. The R36S build will add an
// AlsaSink that can target individual cards for the dual-output setup.
class SdlSink : public IAudioSink {
public:
    ~SdlSink() override;

    bool open(const AudioFormat& fmt, AudioCallback cb) override;
    void close() override;
    const char* name() const override { return "SDL2"; }

    // Diagnostics: how many times the device pulled, and the peak sample seen.
    unsigned long calls() const { return calls_.load(); }
    float peak() const { return peak_.load(); }
    float level() const { return level_.load(); }
    int bufferSamples() const { return bufferSamples_; }

private:
    static void callback(void* userdata, unsigned char* stream, int len);

    unsigned int device_ = 0;
    int bufferSamples_ = 0;
    AudioCallback cb_;
    std::atomic<unsigned long> calls_{0};
    std::atomic<float> peak_{0.0f};
    std::atomic<float> level_{0.0f};
};

} // namespace dj
