#include "TimeStretcher.h"

#include <algorithm>
#include <cmath>

namespace dj {

TimeStretcher::~TimeStretcher() = default;

void TimeStretcher::configure(int sampleRate) {
    sr_ = sampleRate > 0 ? sampleRate : 48000;
    st_ = std::make_unique<RubberBand::RubberBandStretcher>(
        sr_, 2,
        RubberBand::RubberBandStretcher::OptionProcessRealTime |
        RubberBand::RubberBandStretcher::OptionEngineFaster);
    st_->setTimeRatio(1.0);
    st_->setPitchScale(1.0);
    st_->setMaxProcessSize(4096);
    reset(0.0);
}

void TimeStretcher::reset(double sourceFrame) {
    if (st_) st_->reset();
    inputPos_ = static_cast<long long>(std::max(0.0, sourceFrame));
    nominal_ = static_cast<double>(inputPos_);
    tempo_ = 1.0;
    final_ = false;
    ended_ = false;
}

void TimeStretcher::process(const float* src, long long srcFrames, double tempo,
                            float* out, int frames) {
    if (!st_ || frames <= 0) return;
    tempo = std::clamp(tempo, 0.5, 2.0);
    if (std::fabs(tempo - tempo_) > 1e-6) {
        st_->setTimeRatio(1.0 / tempo);  // time ratio: >1 = slower
        tempo_ = tempo;
    }

    int produced = 0;
    int guard = 0;
    while (produced < frames && guard++ < 4096) {
        const int avail = static_cast<int>(st_->available());
        if (avail > 0) {
            const int n = std::min(avail, frames - produced);
            float* outp[2] = {outL_, outR_};
            st_->retrieve(outp, static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                out[(produced + i) * 2]     = outL_[i];
                out[(produced + i) * 2 + 1] = outR_[i];
            }
            produced += n;
            continue;
        }

        if (inputPos_ < srcFrames) {
            const int n = static_cast<int>(std::min<long long>(srcFrames - inputPos_, 4096));
            for (int i = 0; i < n; ++i) {
                inL_[i] = src[(inputPos_ + i) * 2];
                inR_[i] = src[(inputPos_ + i) * 2 + 1];
            }
            const float* inp[2] = {inL_, inR_};
            st_->process(inp, static_cast<size_t>(n), false);
            inputPos_ += n;
        } else {
            if (!final_) {
                const float* inp[2] = {inL_, inR_};
                st_->process(inp, 0, true);
                final_ = true;
            } else {
                if (st_->available() == 0) {
                    ended_ = true;
                    break;
                }
            }
        }
    }

    for (int i = produced; i < frames; ++i) {
        out[i * 2] = 0.0f;
        out[i * 2 + 1] = 0.0f;
    }
    nominal_ = static_cast<double>(inputPos_);
}

} // namespace dj
