#pragma once

#include <algorithm>
#include <cmath>

namespace dj {

// Zero-latency three-band master limiter.
//
// The bands are split with two cascaded one-pole low-passes per channel:
//   low  = LP180(x)
//   mid  = LP2k(x) - LP180(x)
//   high = x - LP2k(x)
// so low + mid + high reconstructs the input exactly. Each band has its own
// linked-stereo peak limiter (instant attack, band-specific release) and the
// recombined signal goes through one final peak limiter. No look-ahead and no
// added delay; the only cost is a handful of multiplies per sample.
class MasterLimiter {
public:
    void configure(int sampleRate) {
        const float sr = sampleRate > 0 ? static_cast<float>(sampleRate) : 48000.0f;
        constexpr float pi = 3.14159265358979323846f;
        aLow_ = 1.0f - std::exp(-2.0f * pi * 180.0f / sr);
        aMid_ = 1.0f - std::exp(-2.0f * pi * 2200.0f / sr);
        reset();
    }

    void reset() {
        lpLowL_ = lpLowR_ = 0.0f;
        lpMidL_ = lpMidR_ = 0.0f;
        gLow_ = gMid_ = gHigh_ = gFinal_ = 1.0f;
    }

    // In-place stereo processing. `minGainOut` is the strongest reduction seen
    // during the block (1.0 = none), used by the UI meter.
    void process(float* buf, int frames, float& minGainOut) {
        float lpLowL = lpLowL_, lpLowR = lpLowR_;
        float lpMidL = lpMidL_, lpMidR = lpMidR_;
        float gLow = gLow_, gMid = gMid_, gHigh = gHigh_, gFinal = gFinal_;
        float finalMin = 1.0f;

        for (int i = 0; i < frames; ++i) {
            const float l = buf[i * 2];
            const float r = buf[i * 2 + 1];

            lpLowL += aLow_ * (l - lpLowL);
            lpLowR += aLow_ * (r - lpLowR);
            lpMidL += aMid_ * (l - lpMidL);
            lpMidR += aMid_ * (r - lpMidR);

            const float lowL = lpLowL, lowR = lpLowR;
            const float midL = lpMidL - lpLowL, midR = lpMidR - lpLowR;
            const float highL = l - lpMidL, highR = r - lpMidR;

            const float peakLow = std::max(std::fabs(lowL), std::fabs(lowR));
            const float peakMid = std::max(std::fabs(midL), std::fabs(midR));
            const float peakHigh = std::max(std::fabs(highL), std::fabs(highR));

            gainStep(gLow, peakLow, kLowCeiling, kLowRelease);
            gainStep(gMid, peakMid, kMidCeiling, kMidRelease);
            gainStep(gHigh, peakHigh, kHighCeiling, kHighRelease);

            float outL = lowL * gLow + midL * gMid + highL * gHigh;
            float outR = lowR * gLow + midR * gMid + highR * gHigh;

            const float peak = std::max(std::fabs(outL), std::fabs(outR));
            const float target = peak > 1.0f ? 1.0f / peak : 1.0f;
            if (target < gFinal) gFinal = target;
            else gFinal += (target - gFinal) * kFinalRelease;

            buf[i * 2]     = outL * gFinal;
            buf[i * 2 + 1] = outR * gFinal;

            finalMin = std::min(finalMin, gFinal);
        }

        lpLowL_ = flush(lpLowL);
        lpLowR_ = flush(lpLowR);
        lpMidL_ = flush(lpMidL);
        lpMidR_ = flush(lpMidR);
        gLow_ = flush(gLow);
        gMid_ = flush(gMid);
        gHigh_ = flush(gHigh);
        gFinal_ = flush(gFinal);
        minGainOut = finalMin;
    }

private:
    static float flush(float v) {
        return std::fabs(v) < 1.0e-12f ? 0.0f : v;
    }

    static void gainStep(float& g, float peak, float ceiling, float release) {
        const float target = peak > ceiling ? ceiling / peak : 1.0f;
        if (target < g) g = target;                 // instant attack
        else g += (target - g) * release;           // smooth release
    }

    // Low band is allowed a little less level, which tames bass pumping.
    static constexpr float kLowCeiling   = 0.90f;
    static constexpr float kMidCeiling   = 0.95f;
    static constexpr float kHighCeiling  = 0.98f;
    static constexpr float kLowRelease   = 0.00015f;
    static constexpr float kMidRelease   = 0.00030f;
    static constexpr float kHighRelease  = 0.00050f;
    static constexpr float kFinalRelease = 0.00040f;

    float aLow_ = 0.0f, aMid_ = 0.0f;
    float lpLowL_ = 0.0f, lpLowR_ = 0.0f;
    float lpMidL_ = 0.0f, lpMidR_ = 0.0f;
    float gLow_ = 1.0f, gMid_ = 1.0f, gHigh_ = 1.0f, gFinal_ = 1.0f;
};

} // namespace dj
