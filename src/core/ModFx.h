#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dj {

// Per-deck dub effects: a tempo-synced delay and a Freeverb-style reverb.
// Amounts are 0..1 and smoothed; both are additive sends so the dry stays full.
class ModFx {
public:
    void configure(double sampleRate) {
        sr_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        const int dn = std::max(1024, static_cast<int>(sr_ * 0.90));
        dlL_.assign(dn, 0.0f);
        dlR_.assign(dn, 0.0f);
        setTempo(120.0);
        configureReverb();
        reset();
    }

    void reset() {
        std::fill(dlL_.begin(), dlL_.end(), 0.0f);
        std::fill(dlR_.begin(), dlR_.end(), 0.0f);
        dw_ = 0;
        dlpL_ = dlpR_ = 0.0f;
        resetReverb();
        dCur_ = rCur_ = 0.0f;
    }

    // Delay is tempo-synced: left = dotted eighth (3/16), right = quarter note.
    // Re-call whenever the deck BPM changes (sync/manual).
    void setTempo(double bpm) {
        if (!(bpm >= 40.0 && bpm <= 300.0)) return;
        const double beat = 60.0 / bpm;
        const int maxD = static_cast<int>(dlL_.size()) - 2;
        if (maxD < 2) return;
        auto len = [&](double beats) {
            int n = static_cast<int>(beat * beats * sr_);
            return std::clamp(n, 1, maxD);
        };
        dlLenL_ = len(0.75); // dotted eighth
        dlLenR_ = len(1.00); // quarter
    }

    void setAmounts(float delay, float reverb) {
        delay = std::clamp(delay, 0.0f, 1.0f);
        reverb = std::clamp(reverb, 0.0f, 1.0f);
        if (delay > 0.001f && dAmt_ <= 0.001f) {
            std::fill(dlL_.begin(), dlL_.end(), 0.0f);
            std::fill(dlR_.begin(), dlR_.end(), 0.0f);
            dlpL_ = dlpR_ = 0.0f;
        }
        if (reverb > 0.001f && rAmt_ <= 0.001f) resetReverb();
        dAmt_ = delay;
        rAmt_ = reverb;
    }

    bool active() const {
        return dAmt_ > 0.001f || rAmt_ > 0.001f ||
               dCur_ > 0.001f || rCur_ > 0.001f;
    }

    void process(float& l, float& r) {
        dCur_ += (dAmt_ - dCur_) * 0.001f;
        rCur_ += (rAmt_ - rCur_) * 0.001f;
        if (dCur_ < 1e-4f && rCur_ < 1e-4f) return;

        // Dub delay: damped stereo feedback, left/right different notes.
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
            l += rdL * wet;
            r += rdR * wet;
        } else {
            dw_ = (dw_ + 1) % static_cast<int>(dlL_.size());
        }

        // Reverb after the delay, additive send.
        if (rCur_ > 1e-4f) {
            float in = (l + r) * 0.5f * 0.14f;
            float outL = 0.0f, outR = 0.0f;
            for (int i = 0; i < 4; ++i) {
                float y = cbL_[i][cbiL_[i]];
                cbsL_[i] = y * 0.70f + cbsL_[i] * 0.30f;
                cbL_[i][cbiL_[i]] = in + cbsL_[i] * 0.80f;
                if (++cbiL_[i] >= static_cast<int>(cbL_[i].size())) cbiL_[i] = 0;
                outL += y;

                y = cbR_[i][cbiR_[i]];
                cbsR_[i] = y * 0.70f + cbsR_[i] * 0.30f;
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
            const float wet = 0.85f * rCur_;
            l += outL * wet;
            r += outR * wet;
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
    std::vector<float> dlL_, dlR_;
    int dw_ = 0, dlLenL_ = 0, dlLenR_ = 0;
    float dlpL_ = 0.0f, dlpR_ = 0.0f;

    std::vector<float> cbL_[4], cbR_[4];
    int cbiL_[4] = {0}, cbiR_[4] = {0};
    float cbsL_[4] = {0}, cbsR_[4] = {0};
    std::vector<float> revApL_[2], revApR_[2];
    int rapiL_[2] = {0}, rapiR_[2] = {0};

    float dAmt_ = 0.0f, rAmt_ = 0.0f;
    float dCur_ = 0.0f, rCur_ = 0.0f;
};

} // namespace dj
