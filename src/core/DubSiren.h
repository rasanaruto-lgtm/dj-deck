#pragma once

#include <atomic>
#include <vector>

namespace dj {

// A small classic dub siren: saw + sub oscillator, sine LFO pitch wobble,
// low-pass warmth, tape echo and a stereo Schroeder reverb.
//
// The UI posts gate/direction/intensity from the stick; the audio thread
// renders. Direction controls what holding the stick does:
//   0 up    = base pitch up      (longer hold = higher)
//   1 down  = base pitch down    (longer hold = lower)
//   2 left  = LFO slower         (longer hold = slower wobble)
//   3 right = LFO faster         (longer hold = faster wobble)
// Intensity (stick deflection / flick strength) sets the wobble depth and how
// fast the held parameter moves.
class DubSiren {
public:
    void configure(double sampleRate);
    void reset();

    // UI thread (lock-free).
    void setGate(bool on) { gate_.store(on, std::memory_order_relaxed); }
    void setDirection(int d) {
        dir_.store(d < 0 ? 0 : (d > 3 ? 3 : d), std::memory_order_relaxed);
    }
    void setIntensity(float v) {
        intensity_.store(v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v),
                         std::memory_order_relaxed);
    }

    // Audio thread: add the siren into interleaved stereo `out`.
    void process(float* out, int frames, float gain);

    bool sounding() const { return sounding_.load(std::memory_order_relaxed); }
    int  liveDir() const { return liveDir_.load(std::memory_order_relaxed); }

private:
    struct Comb {
        std::vector<float> buf;
        size_t idx = 0;
        float store = 0.0f;
        float feedback = 0.82f;
        float damp = 0.18f;
        void setSize(int n) {
            buf.assign(n > 0 ? n : 1, 0.0f);
            idx = 0;
            store = 0.0f;
        }
        float process(float x) {
            const float y = buf[idx];
            store = y * (1.0f - damp) + store * damp;
            buf[idx] = x + store * feedback;
            if (++idx >= buf.size()) idx = 0;
            return y;
        }
    };

    struct Allpass {
        std::vector<float> buf;
        size_t idx = 0;
        float feedback = 0.5f;
        void setSize(int n) {
            buf.assign(n > 0 ? n : 1, 0.0f);
            idx = 0;
        }
        float process(float x) {
            const float b = buf[idx];
            const float y = -x + b;
            buf[idx] = x + b * feedback;
            if (++idx >= buf.size()) idx = 0;
            return y;
        }
    };

    void processReverb(float in, float& outL, float& outR);

    double sr_ = 48000.0;

    std::atomic<bool>  gate_{false};
    std::atomic<int>   dir_{0};
    std::atomic<float> intensity_{0.5f};
    std::atomic<bool>  sounding_{false};
    std::atomic<int>   liveDir_{-1};

    bool   prevGate_ = false;
    double phase_ = 0.0;    // main saw
    double subPhase_ = 0.0; // sub octave
    double lfoPhase_ = 0.0;
    double pitchParam_ = 0.45; // 0..1 -> 55..2000 Hz
    double rateParam_ = 0.35;  // 0..1 -> 0.1..20 Hz
    double depth_ = 0.5;       // LFO pitch depth
    double env_ = 0.0;
    double freq_ = 220.0;      // glided base frequency
    double lfoRate_ = 3.0;     // glided LFO rate
    double lp1_ = 0.0, lp2_ = 0.0;
    float revHpX_ = 0.0f, revHpY_ = 0.0f; // high-pass on the reverb send
    float revOutHpXl_ = 0.0f, revOutHpYl_ = 0.0f; // high-pass on the wet output
    float revOutHpXr_ = 0.0f, revOutHpYr_ = 0.0f;

    // tape echo
    std::vector<float> echo_;
    size_t echoWrite_ = 0;
    double echoLp_ = 0.0;
    float echoHpX_ = 0.0f, echoHpY_ = 0.0f; // high-pass on the echo send

    // reverb
    Comb combL_[4], combR_[4];
    Allpass apL_[2], apR_[2];
};

} // namespace dj
