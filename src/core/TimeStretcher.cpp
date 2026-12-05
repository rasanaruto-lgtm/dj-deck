#include "TimeStretcher.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dj {

namespace {
constexpr int kAccExtra = 8192;
}

void TimeStretcher::configure(int sampleRate) {
    sr_ = sampleRate > 0 ? sampleRate : 48000;
    N_ = static_cast<int>(sr_ * 0.0213);  // ~21 ms
    Hs_ = N_ / 4;
    if (N_ < 512) N_ = 512;
    if (N_ < 4 * 64) N_ = 256 * 4;
    Hs_ = N_ / 4;

    win_.resize(static_cast<size_t>(N_));
    for (int i = 0; i < N_; ++i)
        win_[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265358979323846f *
                                         static_cast<float>(i) /
                                         static_cast<float>(N_));
    acc_.assign(static_cast<size_t>(N_ + kAccExtra) * 2, 0.0f);
    reset(0.0);
}

void TimeStretcher::reset(double sourceFrame) {
    std::fill(acc_.begin(), acc_.end(), 0.0f);
    avail_ = 0;
    writePos_ = 0;
    nominal_ = std::max(0.0, sourceFrame);
    prevStart_ = -1;
    started_ = false;
    ended_ = false;
    curTempo_ = 1.0;
}

void TimeStretcher::addGrain(const float* src, long long a) {
    const int start = writePos_;
    const int i0 = start < 0 ? -start : 0;   // part already behind the head
    const int dstPos = start < 0 ? 0 : start;
    if (i0 >= N_) { writePos_ += Hs_; return; }
    const int need = (dstPos + (N_ - i0)) * 2;
    if (need <= 0 || static_cast<size_t>(need) > acc_.size()) return;
    float* dst = acc_.data() + static_cast<size_t>(dstPos) * 2;
    const float* in = src + a * 2;
    for (int i = i0; i < N_; ++i) {
        const float w = win_[i];
        dst[(i - i0) * 2]     += in[i * 2]     * w;
        dst[(i - i0) * 2 + 1] += in[i * 2 + 1] * w;
    }
    avail_ = std::max(avail_, start + N_);
    writePos_ += Hs_;
}

long long TimeStretcher::chooseStart(const float* src, long long srcFrames) const {
    const long long maxStart = srcFrames - N_;
    if (maxStart < 0) return -1;
    long long nominal = static_cast<long long>(std::llround(nominal_));
    nominal = std::clamp(nominal, 0LL, maxStart);
    if (!started_ || prevStart_ < 0) return nominal;

    const int L = N_ - Hs_;                 // overlap with the previous grain
    const long long ref = prevStart_ + Hs_; // natural continuation
    if (ref < 0 || ref + L > srcFrames) return nominal;

    const int S = Hs_;                      // search +/- one hop
    const long long lo = std::max<long long>(0, nominal - S);
    const long long hi = std::min<long long>(maxStart, nominal + S);
    if (hi < lo) return nominal;

    auto cost = [&](long long a) -> double {
        double c = 0.0;
        const float* t = src + ref * 2;
        const float* u = src + a * 2;
        for (int i = 0; i < L; ++i) {
            const float d = (t[i * 2] + t[i * 2 + 1]) -
                            (u[i * 2] + u[i * 2 + 1]);
            c += static_cast<double>(d) * d;
        }
        return c / static_cast<double>(L);
    };

    long long best = nominal;
    double bestC = cost(nominal);
    for (long long a = lo; a <= hi; a += 4) {
        const double c = cost(a);
        if (c < bestC) { bestC = c; best = a; }
    }
    const long long flo = std::max(lo, best - 4);
    const long long fhi = std::min(hi, best + 4);
    for (long long a = flo; a <= fhi; ++a) {
        const double c = cost(a);
        if (c < bestC) { bestC = c; best = a; }
    }
    return best;
}

void TimeStretcher::process(const float* src, long long srcFrames, double tempo,
                            float* out, int frames) {
    if (frames <= 0) return;
    const size_t need = static_cast<size_t>(N_ + frames + Hs_ * 2 + kAccExtra) * 2;
    if (acc_.size() < need) acc_.resize(need, 0.0f);

    tempo = std::clamp(tempo, 0.5, 2.0);
    int guard = 0;
    while (writePos_ < frames && !ended_ && guard++ < 4096) {
        const long long a = chooseStart(src, srcFrames);
        if (a < 0 || a + N_ > srcFrames) {
            ended_ = true;
            break;
        }
        // Clear the future part of the accumulator (stale after shifting).
        const int clearFrom = avail_;
        const int clearTo = std::min<int>(N_ + kAccExtra, avail_ + N_ + Hs_);
        if (clearTo > clearFrom) {
            std::fill(acc_.begin() + static_cast<size_t>(clearFrom) * 2,
                      acc_.begin() + static_cast<size_t>(clearTo) * 2, 0.0f);
        }
        addGrain(src, a);
        prevStart_ = a;
        started_ = true;
        nominal_ += static_cast<double>(Hs_) * curTempo_;
        curTempo_ += (tempo - curTempo_) * 0.08;
    }

    const int n = std::min(frames, avail_);
    for (int i = 0; i < n; ++i) {
        out[i * 2]     = acc_[i * 2] * 0.5f;
        out[i * 2 + 1] = acc_[i * 2 + 1] * 0.5f;
    }
    for (int i = n; i < frames; ++i) {
        out[i * 2] = 0.0f;
        out[i * 2 + 1] = 0.0f;
    }

    if (avail_ > frames) {
        const int keep = avail_ - frames;
        std::memmove(acc_.data(), acc_.data() + static_cast<size_t>(frames) * 2,
                     static_cast<size_t>(keep) * 2 * sizeof(float));
        avail_ = keep;
    } else {
        avail_ = 0;
    }
    writePos_ -= frames;
    const int clearTo = std::min<int>(N_ + kAccExtra, avail_ + N_ + Hs_);
    if (clearTo > avail_) {
        std::fill(acc_.begin() + static_cast<size_t>(avail_) * 2,
                  acc_.begin() + static_cast<size_t>(clearTo) * 2, 0.0f);
    }
}

} // namespace dj
