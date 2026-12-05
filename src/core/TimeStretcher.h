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

    // Map the source read position through a loop or slip segment so the
    // keylocked output loops instead of falling back to pitched-up PCM.
    void setLoop(double start, double end, bool on) {
        loopStart_ = start; loopEnd_ = end; loopOn_ = on;
    }
    void setSlip(double start, double end, bool on) {
        slipStart_ = start; slipEnd_ = end; slipOn_ = on;
    }

private:
    soundtouch::SoundTouch st_;
    long long inputPos_ = 0;
    double nominal_ = 0.0;
    double tempo_ = 1.0;
    bool ended_ = false;
    bool flushed_ = false;
    double loopStart_ = 0.0, loopEnd_ = 0.0;
    double slipStart_ = 0.0, slipEnd_ = 0.0;
    bool loopOn_ = false, slipOn_ = false;
    float feed_[8192] = {0};
};

} // namespace dj
