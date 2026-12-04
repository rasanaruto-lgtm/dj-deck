#pragma once

#include <functional>

#include "AudioFormat.h"

namespace dj {

// A sink pulls interleaved float frames from the engine. On the PC this is one
// SDL audio device; on the R36S each deck/cue can target its own ALSA card.
// The callback fills `frames` stereo frames (2 * frames floats) into `out`.
using AudioCallback = std::function<void(float* out, int frames)>;

class IAudioSink {
public:
    virtual ~IAudioSink() = default;

    virtual bool open(const AudioFormat& fmt, AudioCallback cb) = 0;
    virtual void close() = 0;
    virtual const char* name() const = 0;
};

} // namespace dj
