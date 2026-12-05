#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dj {

// Per-deck multi-effect: chorus, phaser, dub delay and reverb.
// Four amounts (0..1), each smoothed so moving the stick does not click.
// The chain is chorus -> phaser -> delay -> reverb; amounts combine.
class ModFx {
public:
    void configure(double sampleRate) {
        sr_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        const int n = std::max(1024, static_cast<int>(sr_ * 0.085));
        bufL_.assign(n, 0.0f);
        bufR_.assign(n, 0.0f);

        const int dn = std::max(1024, static_cast<int>(sr_ * 0.52));
        dlL_.assign(dn, 0.0f);
        dlR_.assign(dn, 0.0f);
        dlLenL_ = static_cast<int>(sr_ * 0.300);
        dlLenR_ = static_cast<int>(sr_ * 0.420);

        configureReverb();
        reset();
    }

    void reset() {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f);
        std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        std::fill(dlL_.begin(), dlL_.end(), 0.0f);
        std::fill(dlR_.begin(), dlR_.end(), 0.0f);
        cw_ = 0;
        dw_ = 0;
        dlpL_ = dlpR_ = 0.0f;
        cphase_ = 0.0;
        pphase_ = 0.0;
        pUpdate_ = 0;
        a_ = 0.0f;
        for (int i = 0; i < 4; ++i) apL_[i] = apR_[i] = 0.0f;
        lastPL_ = lastPR_ = 0.0f;
        resetReverb();
        cCur_ = pCur_ = dCur_ = rCur_ = 0.0f;
    }

    void setAmounts(float chorus, float phaser, float reverb, float delay) {
        chorus = std::clamp(chorus, 0.0f, 1.0f);
        phaser = std::clamp(phaser, 0.0f, 1.0f);
        reverb = std::clamp(reverb, 0.0f, 1.0f);
        delay = std::clamp(delay, 0.0f, 1.0f);
        if (chorus > 0.001f && cAmt_ <= 0.001f) {
            std::fill(bufL_.begin(), bufL_.end(), 0.0f);
            std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        }
        if (phaser > 0.001f && pAmt_ <= 0.001f) {
            for (int i = 0; i < 4; ++i) apL_[i] = apR_[i] = 0.0f;
            lastPL_ = lastPR_ = 0.0f;
        }
        if (reverb > 0.001f && rAmt_ <= 0.001f) resetReverb();
        if (delay > 0.001f && dAmt_ <= 0.001f) {
            std::fill(dlL_.begin(), dlL_.end(), 0.0f);
            std::fill(dlR_.begin(), dlR_.end(), 0.0f);
            dlpL_ = dlpR_ = 0.0f;
        }
        cAmt_ = chorus;
        pAmt_ = phaser;
        rAmt_ = reverb;
        dAmt_ = delay;
    }

    bool active() const {
        return cAmt_ > 0.001f || pAmt_ > 0.001f ||
               rAmt_ > 0.001f || dAmt_ > 0.001f ||
               cCur_ > 0.001f || pCur_ > 0.001f ||
               rCur_ > 0.001f || dCur_ > 0.001f;
    }

    void process(float& l, float& r) {
        const float sm = 0.001f;
        cCur_ += (cAmt_ - cCur_) * sm;
        pCur_ += (pAmt_ - pCur_) * sm;
        dCur_ += (dAmt_ - dCur_) * sm;
        rCur_ += (rAmt_ - rCur_) * sm;
        if (cCur_ < 1e-4f && pCur_ < 1e-4f && dCur_ < 1e-4f && rCur_ < 1e-4f)
            return;

        const int n = static_cast<int>(bufL_.size());

        // Chorus: keep the delay line fresh even if only another FX is on.
        bufL_[cw_] = l;
        bufR_[cw_] = r;
        cphase_ += 0.6 / sr_;
        if (cphase_ >= 1.0) cphase_ -= 1.0;

        if (cCur_ > 1e-4f) {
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

        // Phaser: 4-stage all-pass with feedback.
        if (pCur_ > 1e-4f) {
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

        // Dub delay: damped feedback, left/right different times for width.
        if (dCur_ > 1e-4f) {
            const int dn = static_cast<int>(dlL_.size());
            int riL = dw_ - dlLenL_;
            while (riL < 0) riL += dn;
            int riR = dw_ - dlLenR_;
            while (riR < 0) riR += dn;
            const float rdL = dlL_[riL];
            const float rdR = dlR_[riR];
            dlpL_ += 0.25f * (rdL - dlpL_);
            dlpR_ += 0.25f * (rdR - dlpR_);
            const float fb = 0.36f * dCur_;
            dlL_[dw_] = l + dlpL_ * fb;
            dlR_[dw_] = r + dlpR_ * fb;
            dw_ = (dw_ + 1) % dn;
            const float wet = 0.45f * dCur_;
            l = l * (1.0f - wet) + rdL * wet;
            r = r * (1.0f - wet) + rdR * wet;
        } else {
            dw_ = (dw_ + 1) % static_cast<int>(dlL_.size());
        }

        // Reverb: small Freeverb-style room after the delay.
        if (rCur_ > 1e-4f) {
            float in = (l + r) * 0.5f * 0.08f;
            float outL = 0.0f, outR = 0.0f;
            for (int i = 0; i < 4; ++i) {
                float y = cbL_[i][cbiL_[i]];
                cbsL_[i] = y * (1.0f - 0.30f) + cbsL_[i] * 0.30f;
                cbL_[i][cbiL_[i]] = in + cbsL_[i] * 0.80f;
                if (++cbiL_[i] >= static_cast<int>(cbL_[i].size())) cbiL_[i] = 0;
                outL += y;

                y = cbR_[i][cbiR_[i]];
                cbsR_[i] = y * (1.0f - 0.30f) + cbsR_[i] * 0.30f;
                cbR_[i][cbiR_[i]] = in + cbsR_[i] * 0.80f;
                if (++cbiR_[i] >= static_cast<int>(cbR_[i].size())) cbiR_[i] = 0;
                outR += y;
            }
            for (int i = 0; i < 2; ++i) {
                float b = revApL_[i][rapiL_[i]];
                float y = -outL + b;
                revApL_[i][rapiL_[i]] = outL + b * 0.5f;
                if (++rapiL_[i] >= static_cast<int>(revApL_[i].size())) rapiL_[i] = 0;
                outL = y;

                b = revApR_[i][rapiR_[i]];
                y = -outR + b;
                revApR_[i][rapiR_[i]] = outR + b * 0.5f;
                if (++rapiR_[i] >= static_cast<int>(revApR_[i].size())) rapiR_[i] = 0;
                outR = y;
            }
            const float wet = 0.50f * rCur_;
            l = l * (1.0f - wet) + outL * 0.22f * wet;
            r = r * (1.0f - wet) + outR * 0.22f * wet;
        }
    }

private:
    void configureReverb() {
        static const int tune[4] = {1116, 1188, 1277, 1356};
        static const int apTune[2] = {556, 441};
        const double scale = sr_ / 44100.0;
        const int spread = static_cast<int>(23 * scale);
        for (int i = 0; i < 4; ++i) {
            cbL_[i].assign(std::max(128, static_cast<int>(tune[i] * scale)), 0.0f);
            cbR_[i].assign(std::max(128, static_cast<int>(tune[i] * scale) + spread), 0.0f);
        }
        for (int i = 0; i < 2; ++i) {
            revApL_[i].assign(std::max(128, static_cast<int>(apTune[i] * scale)), 0.0f);
            revApR_[i].assign(std::max(128, static_cast<int>(apTune[i] * scale) + spread), 0.0f);
        }
    }

    void resetReverb() {
        for (int i = 0; i < 4; ++i) {
            std::fill(cbL_[i].begin(), cbL_[i].end(), 0.0f);
            std::fill(cbR_[i].begin(), cbR_[i].end(), 0.0f);
            cbiL_[i] = cbiR_[i] = 0;
            cbsL_[i] = cbsR_[i] = 0.0f;
        }
        for (int i = 0; i < 2; ++i) {
            std::fill(revApL_[i].begin(), revApL_[i].end(), 0.0f);
            std::fill(revApR_[i].begin(), revApR_[i].end(), 0.0f);
            rapiL_[i] = rapiR_[i] = 0;
        }
    }

    double sr_ = 48000.0;
    std::vector<float> bufL_, bufR_;
    int cw_ = 0;
    double cphase_ = 0.0, pphase_ = 0.0;
    int pUpdate_ = 0;
    float a_ = 0.0f;
    float apL_[4] = {0}, apR_[4] = {0};
    float lastPL_ = 0.0f, lastPR_ = 0.0f;

    std::vector<float> dlL_, dlR_;
    int dw_ = 0, dlLenL_ = 0, dlLenR_ = 0;
    float dlpL_ = 0.0f, dlpR_ = 0.0f;

    std::vector<float> cbL_[4], cbR_[4];
    int cbiL_[4] = {0}, cbiR_[4] = {0};
    float cbsL_[4] = {0}, cbsR_[4] = {0};
    std::vector<float> revApL_[2], revApR_[2];
    int rapiL_[2] = {0}, rapiR_[2] = {0};

    float cAmt_ = 0.0f, pAmt_ = 0.0f, rAmt_ = 0.0f, dAmt_ = 0.0f;
    float cCur_ = 0.0f, pCur_ = 0.0f, rCur_ = 0.0f, dCur_ = 0.0f;
};

} // namespace dj
