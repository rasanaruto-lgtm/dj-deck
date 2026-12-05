#include "TimeStretcher.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>

namespace dj {

TimeStretcher::~TimeStretcher() = default;

double TimeStretcher::mapPos(double p) const {
    if (slipOn_ && slipEnd_ > slipStart_ + 1.0) {
        double d = p - slipStart_;
        if (d < 0.0) d = 0.0;
        return slipStart_ + std::fmod(d, slipEnd_ - slipStart_);
    }
    if (loopOn_ && loopEnd_ > loopStart_ + 1.0) {
        double d = p - loopStart_;
        if (d < 0.0) d = 0.0;
        return loopStart_ + std::fmod(d, loopEnd_ - loopStart_);
    }
    return p;
}

void TimeStretcher::buildFeed(const float* src, long long srcFrames, int n) {
    auto at = [&](double p, int ch) -> float {
        if (p < 0.0) p = 0.0;
        if (p >= static_cast<double>(srcFrames - 1))
            return src[(srcFrames - 1) * 2 + ch];
        const long long i = static_cast<long long>(p);
        const double f = p - static_cast<double>(i);
        return static_cast<float>(src[i * 2 + ch] * (1.0 - f) +
                                  src[(i + 1) * 2 + ch] * f);
    };
    for (int i = 0; i < n; ++i) {
        const double p = mapPos(static_cast<double>(inputPos_ + i));
        feed_[i * 2]     = at(p, 0);
        feed_[i * 2 + 1] = at(p, 1);
    }
}

void TimeStretcher::configure(int sampleRate) {
    const int sr = sampleRate > 0 ? sampleRate : 48000;

    std::string mode;
    if (const char* e = std::getenv("DJ_KEYLOCK")) mode = e;
    if (mode.empty()) {
        std::ifstream f("/mnt/mmc/ports/djdeck/keylock.txt");
        if (f) std::getline(f, mode);
    }
    useRubber_ = mode.find("sound") == std::string::npos;

    if (useRubber_) {
        rb_ = std::make_unique<RubberBand::RubberBandStretcher>(
            sr, 2,
            RubberBand::RubberBandStretcher::OptionProcessRealTime |
            RubberBand::RubberBandStretcher::OptionEngineFaster);
        rb_->setTimeRatio(1.0);
        rb_->setPitchScale(1.0);
        rb_->setMaxProcessSize(2048);
    } else {
        st_.setSampleRate(sr);
        st_.setChannels(2);
        st_.setPitch(1.0);
        st_.setRate(1.0);
        st_.setSetting(SETTING_USE_QUICKSEEK, 1);
        st_.setTempo(0.1);
        st_.setTempo(1.0);
    }
    std::fprintf(stderr, "keylock: %s\n", useRubber_ ? "rubberband" : "soundtouch");
    tempo_ = 1.0;
    reset(0.0);
}

void TimeStretcher::reset(double sourceFrame) {
    if (rb_) rb_->reset();
    st_.clear();
    inputPos_ = static_cast<long long>(std::max(0.0, sourceFrame));
    nominal_ = static_cast<double>(inputPos_);
    tempo_ = 1.0;
    ended_ = false;
    flushed_ = false;
    final_ = false;
}

void TimeStretcher::process(const float* src, long long srcFrames, double tempo,
                            float* out, int frames) {
    if (frames <= 0) return;
    tempo = std::clamp(tempo, 0.5, 2.0);
    if (std::fabs(tempo - tempo_) > 1e-6) {
        if (rb_) rb_->setTimeRatio(1.0 / tempo);
        else st_.setTempo(tempo);
        tempo_ = tempo;
    }

    int produced = 0;
    int guard = 0;
    while (produced < frames && guard++ < 4096) {
        if (useRubber_) {
            if (!rb_) break;
            const int avail = static_cast<int>(rb_->available());
            if (avail > 0) {
                const int n = std::min(avail, frames - produced);
                float* outp[2] = {rboL_, rboR_};
                rb_->retrieve(outp, static_cast<size_t>(n));
                for (int i = 0; i < n; ++i) {
                    out[(produced + i) * 2]     = rboL_[i];
                    out[(produced + i) * 2 + 1] = rboR_[i];
                }
                produced += n;
                continue;
            }
            if (inputPos_ < srcFrames) {
                const int n = static_cast<int>(
                    std::min<long long>(srcFrames - inputPos_, 2048));
                buildFeed(src, srcFrames, n);
                for (int i = 0; i < n; ++i) {
                    rbiL_[i] = feed_[i * 2];
                    rbiR_[i] = feed_[i * 2 + 1];
                }
                const float* inp[2] = {rbiL_, rbiR_};
                rb_->process(inp, static_cast<size_t>(n), false);
                inputPos_ += n;
            } else {
                if (!final_) {
                    const float* inp[2] = {rbiL_, rbiR_};
                    rb_->process(inp, 0, true);
                    final_ = true;
                } else if (rb_->available() == 0) {
                    ended_ = true;
                    break;
                }
            }
        } else {
            const uint got = st_.receiveSamples(out + produced * 2,
                                                static_cast<uint>(frames - produced));
            produced += static_cast<int>(got);
            if (produced >= frames) break;
            if (inputPos_ < srcFrames) {
                const int n = static_cast<int>(
                    std::min<long long>(srcFrames - inputPos_, 2048));
                buildFeed(src, srcFrames, n);
                st_.putSamples(feed_, static_cast<uint>(n));
                inputPos_ += n;
            } else {
                if (!flushed_) { st_.flush(); flushed_ = true; }
                if (st_.numSamples() == 0) { ended_ = true; break; }
            }
        }
    }

    for (int i = produced; i < frames; ++i) {
        out[i * 2] = 0.0f;
        out[i * 2 + 1] = 0.0f;
    }
    nominal_ = mapPos(static_cast<double>(inputPos_));
}

} // namespace dj
