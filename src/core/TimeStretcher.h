#pragma once

#include <vector>

namespace dj {

// Pitch-preserving time stretcher (WSOLA, 75% overlap).
//
// Fixed synthesis hop Hs with a 4*Hs Hann window; before each grain the source
// start is chosen near the nominal analysis position by waveform similarity to
// the previous grain's natural continuation. The overlap-add is normalised so
// the level stays constant. Larger overlap and a real similarity search remove
// the comb/phase artefacts of the old 50%-overlap version.
class TimeStretcher {
public:
    void configure(int sampleRate);
    void reset(double sourceFrame);
    void process(const float* src, long long srcFrames, double tempo,
                 float* out, int frames);
    double positionFrames() const { return nominal_; }
    bool ended() const { return ended_; }

private:
    long long chooseStart(const float* src, long long srcFrames) const;
    void addGrain(const float* src, long long a);

    int sr_ = 48000;
    int N_ = 1024;   // window (21.3 ms)
    int Hs_ = 256;   // synthesis hop (5.3 ms) -> 75% overlap
    std::vector<float> win_;
    std::vector<float> acc_;   // interleaved OLA accumulator
    int avail_ = 0;            // valid output samples at the head
    int writePos_ = 0;         // next grain start, relative to the head
    double nominal_ = 0.0;     // ideal source analysis position
    long long prevStart_ = -1;
    bool started_ = false;
    bool ended_ = false;
    double curTempo_ = 1.0;
};

} // namespace dj
