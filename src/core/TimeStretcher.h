#pragma once

#include <memory>
#include <rubberband/RubberBandStretcher.h>

namespace dj {

// Keylock via Rubber Band Library (the same default engine Mixxx uses,
// OptionEngineFaster / R2). Tempo changes preserve pitch; loops/slips bypass it.
class TimeStretcher {
public:
    ~TimeStretcher();
    void configure(int sampleRate);
    void reset(double sourceFrame);
    void process(const float* src, long long srcFrames, double tempo,
                 float* out, int frames);
    double positionFrames() const { return nominal_; }
    bool ended() const { return ended_; }

private:
    std::unique_ptr<RubberBand::RubberBandStretcher> st_;
    int sr_ = 48000;
    long long inputPos_ = 0;
    double nominal_ = 0.0;
    double tempo_ = 1.0;
    bool final_ = false;
    bool ended_ = false;
    float inL_[8192] = {0}, inR_[8192] = {0};
    float outL_[8192] = {0}, outR_[8192] = {0};
};

} // namespace dj
