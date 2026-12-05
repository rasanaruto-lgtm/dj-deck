#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dj {

// Per-deck modulation effects: a stereo chorus and a 4-stage phaser.
// Amounts are 0..1; centre (0) is dry. Amounts are smoothed so moving the
// stick does not click.
class ModFx {
public:
    void configure(double sampleRate) {
        sr_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        const int n = std::max(1024, static_cast<int>(sr_ * 0.085));
        bufL_.assign(n, 0.0f);
        bufR_.assign(n, 0.0f);
        reset();
    }

    void reset() {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f);
        std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        cw_ = 0;
        cphase_ = 0.0;
        pphase_ = 0.0;
        pUpdate_ = 0;
        a_ = 0.0f;
        for (int i = 0; i < 4; ++i) apL_[i] = apR_[i] = 0.0f;
        lastPL_ = lastPR_ = 0.0f;
        cCur_ = pCur_ = 0.0f;
    }

    void setAmounts(float chorus, float phaser) {
        chorus = std::clamp(chorus, 0.0f, 1.0f);
        phaser = std::clamp(phaser, 0.0f, 1.0f);
        if (chorus > 0.001f && cAmt_ <= 0.001f) {
            std::fill(bufL_.begin(), bufL_.end(), 0.0f);
            std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        }
        if (phaser > 0.001f && pAmt_ <= 0.001f) {
            for (int i = 0; i < 4; ++i) apL_[i] = apR_[i] = 0.0f;
            lastPL_ = lastPR_ = 0.0f;
        }
        cAmt_ = chorus;
        pAmt_ = phaser;
    }

    bool active() const {
        return cAmt_ > 0.001f || pAmt_ > 0.001f ||
               cCur_ > 0.001f || pCur_ > 0.001f;
    }

    void process(float& l, float& r) {
        cCur_ += (cAmt_ - cCur_) * 0.001f;
        pCur_ += (pAmt_ - pCur_) * 0.001f;
        if (cCur_ < 1.0e-4f && pCur_ < 1.0e-4f) return;

        const int n = static_cast<int>(bufL_.size());

        // Chorus: keep the delay line fresh even when only the phaser is on.
        bufL_[cw_] = l;
        bufR_[cw_] = r;
        cphase_ += 0.6 / sr_;
        if (cphase_ >= 1.0) cphase_ -= 1.0;

        if (cCur_ > 1.0e-4f) {
            const double base = 0.014 * sr_;
            const double depth = 0.004 * cCur_ * sr_;
            const double lfoL = std::sin(6.283185307179586 * cphase_);
            const double lfoR =
                std::sin(6.283185307179586 * cphase_ + 1.5707963267948966);
            auto read = [&](const std::vector<float>& b, double d) {
                double rd = cw_ - d;
                while (rd < 0.0) rd += n;
                int i0 = static_cast<int>(rd);
                if (i0 >= n) i0 -= n;
                const double fr = rd - i0;
                const int i1 = (i0 + 1) % n;
                return static_cast<float>(b[i0] * (1.0 - fr) + b[i1] * fr);
            };
            const float wet = 0.55f * cCur_;
            const float dl = read(bufL_, base + depth * lfoL);
            const float dr = read(bufR_, base + depth * lfoR);
            l = l * (1.0f - wet) + dl * wet;
            r = r * (1.0f - wet) + dr * wet;
        }
        cw_ = (cw_ + 1) % n;

        if (pCur_ > 1.0e-4f) {
            if ((pUpdate_++ & 31) == 0) {
                pphase_ += (0.3 / sr_) * 32.0;
                if (pphase_ >= 1.0) pphase_ -= 1.0;
                const double lfo = 0.5 + 0.5 * std::sin(6.283185307179586 * pphase_);
                const double f = 250.0 + 1400.0 * lfo;
                const double g = std::tan(3.141592653589793 * f / sr_);
                a_ = static_cast<float>((g - 1.0) / (g + 1.0));
            }
            auto allpass = [&](float x, float& z) {
                const float y = -a_ * x + z;
                z = x + a_ * y;
                return y;
            };
            const float fbk = 0.35f;
            float pl = l + fbk * lastPL_;
            for (int i = 0; i < 4; ++i) pl = allpass(pl, apL_[i]);
            float pr = r + fbk * lastPR_;
            for (int i = 0; i < 4; ++i) pr = allpass(pr, apR_[i]);
            lastPL_ = pl;
            lastPR_ = pr;
            const float wet = 0.55f * pCur_;
            l = l * (1.0f - wet) + pl * wet;
            r = r * (1.0f - wet) + pr * wet;
        }
    }

private:
    double sr_ = 48000.0;
    std::vector<float> bufL_, bufR_;
    int cw_ = 0;
    double cphase_ = 0.0;
    double pphase_ = 0.0;
    int pUpdate_ = 0;
    float a_ = 0.0f;
    float apL_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float apR_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float lastPL_ = 0.0f, lastPR_ = 0.0f;
    float cAmt_ = 0.0f, pAmt_ = 0.0f;
    float cCur_ = 0.0f, pCur_ = 0.0f;
};

} // namespace dj
