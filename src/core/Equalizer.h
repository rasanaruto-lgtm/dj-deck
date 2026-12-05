#pragma once

#include <algorithm>
#include <cmath>

namespace dj {

constexpr double kPi = 3.14159265358979323846;

// Transposed direct-form II biquad with independent state per channel.
// Coefficients are designed in double precision, then run in float: on the
// aarch64 handheld this roughly halves the per-sample EQ cost.
struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1[2] = {0.0f, 0.0f};
    float z2[2] = {0.0f, 0.0f};

    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0.0f; }

    void normalize(double B0, double B1, double B2, double A0, double A1, double A2) {
        const double inv = 1.0 / A0;
        b0 = static_cast<float>(B0 * inv);
        b1 = static_cast<float>(B1 * inv);
        b2 = static_cast<float>(B2 * inv);
        a1 = static_cast<float>(A1 * inv);
        a2 = static_cast<float>(A2 * inv);
    }

    // RBJ cookbook shelf filters (S = 1).
    void lowShelf(double sr, double f, double gainDb) {
        const double A  = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * std::clamp(f, 20.0, sr * 0.45) / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / 2.0 * std::sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
        normalize(
            A * ((A + 1) - (A - 1) * cw + twoSqrtAAlpha),
            2 * A * ((A - 1) - (A + 1) * cw),
            A * ((A + 1) - (A - 1) * cw - twoSqrtAAlpha),
            (A + 1) + (A - 1) * cw + twoSqrtAAlpha,
            -2 * ((A - 1) + (A + 1) * cw),
            (A + 1) + (A - 1) * cw - twoSqrtAAlpha);
    }

    void highShelf(double sr, double f, double gainDb) {
        const double A  = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * std::clamp(f, 20.0, sr * 0.45) / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / 2.0 * std::sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
        normalize(
            A * ((A + 1) + (A - 1) * cw + twoSqrtAAlpha),
            -2 * A * ((A - 1) + (A + 1) * cw),
            A * ((A + 1) + (A - 1) * cw - twoSqrtAAlpha),
            (A + 1) - (A - 1) * cw + twoSqrtAAlpha,
            2 * ((A - 1) - (A + 1) * cw),
            (A + 1) - (A - 1) * cw - twoSqrtAAlpha);
    }

    void peak(double sr, double f, double q, double gainDb) {
        const double A  = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * std::clamp(f, 20.0, sr * 0.45) / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        normalize(
            1 + alpha * A, -2 * cw, 1 - alpha * A,
            1 + alpha / A, -2 * cw, 1 - alpha / A);
    }

    void lowpass(double sr, double f, double q) {
        const double w0 = 2.0 * kPi * std::clamp(f, 20.0, sr * 0.45) / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double c  = (1.0 - cw) / 2.0;
        normalize(c, 1.0 - cw, c, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }

    void highpass(double sr, double f, double q) {
        const double w0 = 2.0 * kPi * std::clamp(f, 20.0, sr * 0.45) / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double c  = (1.0 + cw) / 2.0;
        normalize(c, -(1.0 + cw), c, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }

    inline float process(float x, int ch) {
        const float y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
};

// Three fixed bands (low shelf / mid bell / high shelf) plus a bipolar
// sweepable filter: negative = low-pass, 0 = open, positive = high-pass.
struct Equalizer {
    Biquad low, mid, high, lpf, hpf;
    double sr = 48000.0;
    float curLow = 0.0f, curMid = 0.0f, curHigh = 0.0f, curFilter = 0.0f;
    bool initialized = false;
    bool filterBypass = true;

    void configure(double sampleRate) { sr = sampleRate; }

    void update(float lowDb, float midDb, float highDb, float filter) {
        if (!initialized || lowDb != curLow) {
            low.lowShelf(sr, 200.0, lowDb);
            curLow = lowDb;
        }
        if (!initialized || midDb != curMid) {
            mid.peak(sr, 1000.0, 0.9, midDb);
            curMid = midDb;
        }
        if (!initialized || highDb != curHigh) {
            high.highShelf(sr, 4000.0, highDb);
            curHigh = highDb;
        }
        filter = std::clamp(filter, -1.0f, 1.0f);
        if (!initialized || filter != curFilter) {
            const bool wasBypass = filterBypass;
            const bool wasLP = curFilter < 0.0f;
            curFilter = filter;
            filterBypass = std::fabs(filter) < 0.01f;
            if (!filterBypass) {
                if (filter < 0.0f) {
                    if (wasBypass || !wasLP) lpf.reset();
                    const double t = std::clamp(static_cast<double>(-filter), 0.0, 1.0);
                    // Keep the fully-closed low-pass audible; a little Q adds
                    // presence around the cutoff instead of going silent.
                    const double fc = 20000.0 * std::pow(380.0 / 20000.0, t);
                    lpf.lowpass(sr, fc, 0.707 + 0.45 * t);
                } else {
                    if (wasBypass || wasLP) hpf.reset();
                    const double t = std::clamp(static_cast<double>(filter), 0.0, 1.0);
                    // 20 Hz open -> 4.5 kHz fully closed, with mild resonance.
                    const double fc = 20.0 * std::pow(4500.0 / 20.0, t);
                    hpf.highpass(sr, fc, 0.707 + 0.35 * t);
                }
            }
        }
        initialized = true;
    }

    float process(float x, int ch) {
        x = low.process(x, ch);
        x = mid.process(x, ch);
        x = high.process(x, ch);
        if (!filterBypass)
            x = (curFilter < 0.0f) ? lpf.process(x, ch) : hpf.process(x, ch);
        return x;
    }

    // True when the whole EQ chain is a no-op (all bands flat, filter open).
    bool neutral() const {
        return initialized && curLow == 0.0f && curMid == 0.0f &&
               curHigh == 0.0f && filterBypass;
    }

    void reset() {
        low.reset(); mid.reset(); high.reset(); lpf.reset(); hpf.reset();
        initialized = false;
        filterBypass = true;
        curFilter = 0.0f;
    }
};

} // namespace dj
