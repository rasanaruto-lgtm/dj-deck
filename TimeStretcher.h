#pragma once

#include <SoundTouch.h>

namespace dj {

// Keylock using SoundTouch: Mixxx's low-power keylock engine (QuickSeek on).
// Much cheaper than Rubber Band on the RG35XX H, so the audio callback can
// keep up when tempo is raised. Loops/slips bypass this and read directly.
class TimeStretcher {
public:
    void configure(int sampleRate);
    void reset(double sourceFrame);
    void process(const float* src, long long srcFrames, double tempo,
                 float* out, int frames);
    double positionFrames() const { return nominal_; }
    bool ended() const { return ended_; }

private:
    soundtouch::SoundTouch st_;
    long long inputPos_ = 0;
    double nominal_ = 0.0;
    double tempo_ = 1.0;
    bool ended_ = false;
    bool flushed_ = false;
};

} // namespace dj
