#pragma once

#include <memory>
#include <SoundTouch.h>
#include <rubberband/RubberBandStretcher.h>

namespace dj {

// Dual keylock engine:
//  - Rubber Band (default; Mixxx's preferred engine, OptionEngineFaster)
//  - SoundTouch (fallback; select with keylock.txt containing "soundtouch")
// Loops/slips map the source position through the engine so pitch is kept.
class TimeStretcher {
public:
    ~TimeStretcher();
    void configure(int sampleRate);
    void reset(double sourceFrame);
    void process(const float* src, long long srcFrames, double tempo,
                 float* out, int frames);
    double positionFrames() const { return nominal_; }
    bool ended() const { return ended_; }
    bool isRubberBand() const { return useRubber_; }

    void setLoop(double start, double end, bool on) {
        loopStart_ = start; loopEnd_ = end; loopOn_ = on;
    }
    void setSlip(double start, double end, bool on) {
        slipStart_ = start; slipEnd_ = end; slipOn_ = on;
    }

private:
    double mapPos(double p) const;
    void buildFeed(const float* src, long long srcFrames, int n);

    bool useRubber_ = true;
    soundtouch::SoundTouch st_;
    std::unique_ptr<RubberBand::RubberBandStretcher> rb_;
    long long inputPos_ = 0;
    double nominal_ = 0.0;
    double tempo_ = 1.0;
    bool ended_ = false;
    bool flushed_ = false;
    bool final_ = false;
    double loopStart_ = 0.0, loopEnd_ = 0.0;
    double slipStart_ = 0.0, slipEnd_ = 0.0;
    bool loopOn_ = false, slipOn_ = false;
    float feed_[8192] = {0};
    float rbiL_[4096] = {0}, rbiR_[4096] = {0};
    float rboL_[4096] = {0}, rboR_[4096] = {0};
};

} // namespace dj
