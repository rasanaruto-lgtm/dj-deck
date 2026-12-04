#include "DubSiren.h"

#include <algorithm>
#include <cmath>

namespace dj {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

void DubSiren::configure(double sampleRate) {
    sr_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double scale = sr_ / 44100.0;

    // Freeverb-ish tunings (scaled to the project sample rate).
    static const int combTune[4] = {1116, 1188, 1277, 1356};
    static const int apTune[2] = {556, 441};
    const int spread = static_cast<int>(23 * scale);
    for (int i = 0; i < 4; ++i) {
        combL_[i].setSize(static_cast<int>(combTune[i] * scale));
        combR_[i].setSize(static_cast<int>(combTune[i] * scale) + spread);
    }
    for (int i = 0; i < 2; ++i) {
        apL_[i].setSize(static_cast<int>(apTune[i] * scale));
        apR_[i].setSize(static_cast<int>(apTune[i] * scale) + spread);
    }

    // 250 ms tape echo.
    echo_.assign(static_cast<size_t>(std::max(1, static_cast<int>(0.25 * sr_))), 0.0f);
    reset();
}

void DubSiren::reset() {
    phase_ = subPhase_ = lfoPhase_ = 0.0;
    pitchParam_ = 0.45;
    rateParam_ = 0.35;
    depth_ = 0.5;
    env_ = 0.0;
    freq_ = 220.0;
    lfoRate_ = 3.0;
    lp1_ = lp2_ = 0.0;
    revHpX_ = revHpY_ = 0.0f;
    revOutHpXl_ = revOutHpYl_ = 0.0f;
    revOutHpXr_ = revOutHpYr_ = 0.0f;
    echoLp_ = 0.0;
    echoHpX_ = echoHpY_ = 0.0f;
    echoWrite_ = 0;
    std::fill(echo_.begin(), echo_.end(), 0.0f);

    for (auto& c : combL_) c.setSize(static_cast<int>(c.buf.size()));
    for (auto& c : combR_) c.setSize(static_cast<int>(c.buf.size()));
    for (auto& a : apL_) a.setSize(static_cast<int>(a.buf.size()));
    for (auto& a : apR_) a.setSize(static_cast<int>(a.buf.size()));

    prevGate_ = false;
    sounding_.store(false, std::memory_order_relaxed);
    liveDir_.store(-1, std::memory_order_relaxed);
}

void DubSiren::processReverb(float in, float& outL, float& outR) {
    const float x = in * 0.25f;
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < 4; ++i) {
        l += combL_[i].process(x);
        r += combR_[i].process(x);
    }
    for (int i = 0; i < 2; ++i) {
        l = apL_[i].process(l);
        r = apR_[i].process(r);
    }
    outL = l * 0.22f;
    outR = r * 0.22f;
}

void DubSiren::process(float* out, int frames, float gain) {
    if (frames <= 0 || out == nullptr) return;

    const bool gate = gate_.load(std::memory_order_relaxed);
    const int dir = dir_.load(std::memory_order_relaxed);
    const float inten = intensity_.load(std::memory_order_relaxed);

    // A new press restarts the siren from its mid pitch/rate, so a short flick
    // is repeatable; holding then sweeps from there.
    if (gate && !prevGate_) {
        pitchParam_ = 0.45;
        rateParam_ = 0.35;
    }
    prevGate_ = gate;
    liveDir_.store(gate ? dir : -1, std::memory_order_relaxed);

    // Update the held parameter once per block.
    const double blockDt = static_cast<double>(frames) / sr_;
    const double pitchSpeed = 0.55 + 0.75 * inten;
    const double rateSpeed = 0.9 + 1.1 * inten;
    if (gate) {
        switch (dir) {
            case 0: pitchParam_ = std::min(1.0, pitchParam_ + pitchSpeed * blockDt); break;
            case 1: pitchParam_ = std::max(0.0, pitchParam_ - pitchSpeed * blockDt); break;
            case 2: rateParam_ = std::max(0.0, rateParam_ - rateSpeed * blockDt); break;
            default: rateParam_ = std::min(1.0, rateParam_ + rateSpeed * blockDt); break;
        }
    }

    const double targetFreq = 55.0 * std::pow(2000.0 / 55.0, pitchParam_);
    const double targetRate = 0.1 * std::pow(20.0 / 0.1, rateParam_);
    freq_ += (targetFreq - freq_) * (1.0 - std::exp(-blockDt / 0.030));
    lfoRate_ += (targetRate - lfoRate_) * (1.0 - std::exp(-blockDt / 0.080));
    depth_ = 0.25 + 0.65 * inten;

    const double atk = 1.0 - std::exp(-1.0 / (0.006 * sr_));
    const double rel = std::exp(-1.0 / (0.120 * sr_));
    const double lpC = 1.0 - std::exp(-2.0 * kPi * 1800.0 / sr_);
    const float revHpA = static_cast<float>(std::exp(-2.0 * kPi * 250.0 / sr_));
    const float revOutHpA = static_cast<float>(std::exp(-2.0 * kPi * 300.0 / sr_));
    const float echoHpA = static_cast<float>(std::exp(-2.0 * kPi * 220.0 / sr_));
    const double inc = 1.0 / sr_;

    for (int i = 0; i < frames; ++i) {
        if (gate) {
            env_ += (1.0 - env_) * atk;
            if (env_ > 1.0) env_ = 1.0;
        } else {
            env_ *= rel;
            if (env_ < 1.0e-5) env_ = 0.0;
        }

        lfoPhase_ += lfoRate_ * inc;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= 1.0;
        const double lfo = std::sin(2.0 * kPi * lfoPhase_);

        double f = freq_ * (1.0 + depth_ * lfo);
        if (f < 20.0) f = 20.0;
        if (f > 6000.0) f = 6000.0;

        phase_ += f * inc;
        if (phase_ >= 1.0) phase_ -= 1.0;
        subPhase_ += 0.5 * f * inc;
        if (subPhase_ >= 1.0) subPhase_ -= 1.0;

        // Saw + sub saw, then two-pole low-pass for the warm dub tone.
        double s = 0.72 * (2.0 * phase_ - 1.0) + 0.28 * (2.0 * subPhase_ - 1.0);
        s *= env_;
        lp1_ += lpC * (s - lp1_);
        lp2_ += lpC * (lp1_ - lp2_);
        float sig = static_cast<float>(lp2_);

        // Tape echo. The echo send is high-passed so the repeats do not keep
        // piling low end under the reverb tail.
        const float echoIn = echoHpA * (echoHpY_ + sig - echoHpX_);
        echoHpX_ = sig;
        echoHpY_ = echoIn;

        const float ed = echo_[echoWrite_];
        float write = echoIn + ed * 0.38f;
        if (write > 1.5f) write = 1.5f;
        if (write < -1.5f) write = -1.5f;
        echo_[echoWrite_] = write;
        if (++echoWrite_ >= echo_.size()) echoWrite_ = 0;

        const float pre = sig + ed * 0.22f;

        // High-pass the reverb send so the tail does not build up low-end mud.
        const float hp = revHpA * (revHpY_ + pre - revHpX_);
        revHpX_ = pre;
        revHpY_ = hp;

        float rl = 0.0f, rr = 0.0f;
        processReverb(hp, rl, rr);

        // Second high-pass on the wet output: keeps the reverb wash from
        // building low-end mud under the siren.
        const float wl = revOutHpA * (revOutHpYl_ + rl - revOutHpXl_);
        revOutHpXl_ = rl;
        revOutHpYl_ = wl;
        rl = wl;
        const float wr = revOutHpA * (revOutHpYr_ + rr - revOutHpXr_);
        revOutHpXr_ = rr;
        revOutHpYr_ = wr;
        rr = wr;

        const float l = (pre * 1.00f + rl * 0.33f) * 0.32f * gain;
        const float r = (pre * 1.00f + rr * 0.33f) * 0.32f * gain;
        out[i * 2]     += l;
        out[i * 2 + 1] += r;
    }

    sounding_.store(gate || env_ > 0.02, std::memory_order_relaxed);
}

} // namespace dj
