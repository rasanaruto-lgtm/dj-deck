#include "TimeStretcher.h"

#include <algorithm>
#include <cmath>

namespace dj {

void TimeStretcher::configure(int sampleRate) {
    st_.setSampleRate(sampleRate > 0 ? sampleRate : 48000);
    st_.setChannels(2);
    st_.setPitch(1.0);
    st_.setRate(1.0);
    st_.setSetting(SETTING_USE_QUICKSEEK, 1);
    st_.setTempo(0.1);   // preallocate (as Mixxx does)
    st_.setTempo(1.0);
    tempo_ = 1.0;
    reset(0.0);
}

void TimeStretcher::reset(double sourceFrame) {
    st_.clear();
    inputPos_ = static_cast<long long>(std::max(0.0, sourceFrame));
    nominal_ = static_cast<double>(inputPos_);
    tempo_ = 1.0;
    ended_ = false;
    flushed_ = false;
}

void TimeStretcher::process(const float* src, long long srcFrames, double tempo,
                            float* out, int frames) {
    if (frames <= 0) return;
    tempo = std::clamp(tempo, 0.5, 2.0);
    if (std::fabs(tempo - tempo_) > 1e-6) {
        st_.setTempo(tempo);
        tempo_ = tempo;
    }

    int produced = 0;
    int guard = 0;
    while (produced < frames && guard++ < 4096) {
        const uint got = st_.receiveSamples(out + produced * 2,
                                            static_cast<uint>(frames - produced));
        produced += static_cast<int>(got);
        if (produced >= frames) break;

        if (inputPos_ < srcFrames) {
            const long long remain = srcFrames - inputPos_;
            const uint feed = static_cast<uint>(std::min<long long>(remain, 2048));
            auto at = [&](double p, int ch) -> float {
                if (p < 0.0) p = 0.0;
                if (p >= static_cast<double>(srcFrames - 1))
                    return src[(srcFrames - 1) * 2 + ch];
                const long long i = static_cast<long long>(p);
                const double f = p - static_cast<double>(i);
                return static_cast<float>(src[i * 2 + ch] * (1.0 - f) +
                                          src[(i + 1) * 2 + ch] * f);
            };
            for (uint i = 0; i < feed; ++i) {
                double p = static_cast<double>(inputPos_ + i);
                if (slipOn_ && slipEnd_ > slipStart_ + 1.0) {
                    double d = p - slipStart_;
                    if (d < 0.0) d = 0.0;
                    p = slipStart_ + std::fmod(d, slipEnd_ - slipStart_);
                } else if (loopOn_ && loopEnd_ > loopStart_ + 1.0) {
                    double d = p - loopStart_;
                    if (d < 0.0) d = 0.0;
                    p = loopStart_ + std::fmod(d, loopEnd_ - loopStart_);
                }
                feed_[i * 2]     = at(p, 0);
                feed_[i * 2 + 1] = at(p, 1);
            }
            st_.putSamples(feed_, feed);
            inputPos_ += feed;
        } else {
            if (!flushed_) { st_.flush(); flushed_ = true; }
            if (st_.numSamples() == 0) { ended_ = true; break; }
        }
    }

    for (int i = produced; i < frames; ++i) {
        out[i * 2] = 0.0f;
        out[i * 2 + 1] = 0.0f;
    }
    double pos = static_cast<double>(inputPos_);
    if (loopOn_ && loopEnd_ > loopStart_ + 1.0) {
        double d = pos - loopStart_;
        if (d < 0.0) d = 0.0;
        pos = loopStart_ + std::fmod(d, loopEnd_ - loopStart_);
    }
    nominal_ = pos;
}

} // namespace dj
