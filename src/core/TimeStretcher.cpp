#include "TimeStretcher.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace dj {

namespace {
constexpr double kPi = 3.14159265358979323846;
// Per-grain tempo smoothing (~one 20 ms grain). Makes tempo steps (e.g. pressing
// sync) glide instead of jumping, which avoids a transient/dropout artefact.
constexpr double kTempoSmooth = 0.35;
}

void TimeStretcher::configure(int sampleRate) {
    sr_ = sampleRate > 0 ? sampleRate : 48000;

    // ~20 ms hop / ~40 ms grain: measured cleaner transients than 60 ms grains
    // at 1.06-1.10x (all impulse hits detected, ~5 ms phase error) with lower
    // latency, while keeping pitch unchanged.
    H_ = std::max(256, static_cast<int>(std::lround(sr_ * 0.020)));
    H_ &= ~1;            // even
    N_ = 2 * H_;

    // Periodic Hann window; with 50% overlap the sum of adjacent windows is 1.
    win_.resize(N_);
    for (int n = 0; n < N_; ++n) {
        win_[n] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * n / N_));
    }

    cap_ = 1;
    while (cap_ < static_cast<long long>(8 * N_ + 16384)) cap_ <<= 1;
    ring_.assign(static_cast<size_t>(cap_) * 2, 0.0f);
    monoRef_.assign(static_cast<size_t>(N_), 0.0f);
    monoWin_.assign(static_cast<size_t>(8 * N_ + 256), 0.0f);

    reset(0.0);
}

void TimeStretcher::reset(double startFrame) {
    if (startFrame < 0.0) startFrame = 0.0;
    produced_ = 0;
    consumed_ = 0;
    prevStart_ = -1;
    // Pre-roll one grain when possible so the first delivered output is the
    // full-overlap middle of the window (no fade-in click when sync engages).
    const double preRoll = (startFrame >= static_cast<double>(H_))
                               ? static_cast<double>(H_)
                               : 0.0;
    nominal_ = startFrame - preRoll;
    uiPos_ = startFrame;
    tempo_ = 1.0;
    curTempo_ = 1.0;
    started_ = false;
    primed_ = (preRoll == 0.0);
    ended_ = false;
    std::fill(ring_.begin(), ring_.end(), 0.0f);
}

long long TimeStretcher::chooseStart(const float* src, long long srcFrames) {
    const int H = H_;
    const int N = N_;
    long long maxStart = srcFrames - N;
    if (maxStart < 0) maxStart = 0;

    long long seed = static_cast<long long>(std::llround(nominal_));
    if (seed > maxStart) seed = maxStart;
    if (seed < 0) seed = 0;

    // First grain (or after a reset) has no previous grain to align against.
    if (!started_) {
        started_ = true;
        return seed;
    }

    const long long ref = prevStart_ + H; // natural continuation of the last grain
    if (ref < 0 || ref + H > srcFrames) return seed;

    // The natural continuation of the previous grain is `ref`; the nominal
    // analysis position is `seed`. At tempo != 1x these diverge by
    // H*(tempo-1), so search a window that always contains both. This is what
    // keeps faster-synced tracks from developing phase/comb artefacts.
    // Search around the midpoint between the nominal analysis position and the
    // previous grain's natural continuation. This covers both for sync's tempo
    // range without the transient-smearing of a full seed..ref span.
    const long long delta = H / 4;
    const long long center = (seed + ref) / 2;
    long long lo = center - delta;
    long long hi = center + delta;
    lo = std::max(lo, seed - 2 * H);
    hi = std::min(hi, seed + 2 * H);
    if (lo < 0) lo = 0;
    if (hi > maxStart) hi = maxStart;
    if (hi < lo) return seed;

    // Correlation cost dominates the render thread. Precompute the mono
    // reference grain and the whole mono search window once per grain, then run
    // the coarse/fine scan over that compact float data. This removes repeated
    // stereo loads, mono sums and double conversions for every candidate.
    const long long winLen = (hi + N) - lo;
    if (winLen <= 0 || static_cast<size_t>(winLen) > monoWin_.size()) return seed;
    for (long long i = 0; i < winLen; ++i) {
        const float* s = src + (lo + i) * 2;
        monoWin_[static_cast<size_t>(i)] = 0.5f * (s[0] + s[1]);
    }
    for (int n = 0; n < H; ++n) {
        const float* s = src + (ref + n) * 2;
        monoRef_[static_cast<size_t>(n)] = 0.5f * (s[0] + s[1]);
    }
    const float* monoRef = monoRef_.data();
    const float* monoWin = monoWin_.data();

    auto scoreAt = [&](long long a) -> float {
        const float* x = monoWin + (a - lo);
        float dot = 0.0f, energy = 0.0f;
        // Stride 4 on the mono sum: cheap but robust to hard-panned material.
        for (int n = 0; n < H; n += 4) {
            const float x0 = x[n];
            dot += x0 * monoRef[n];
            energy += x0 * x0;
        }
        return dot / std::sqrt(energy + 1e-9f);
    };

    float bestScore = -1e30f;
    long long best = seed;
    const long long coarse = 8;
    for (long long a = lo; a <= hi; a += coarse) {
        const float score = scoreAt(a);
        if (score > bestScore) { bestScore = score; best = a; }
    }
    if (best != hi) { // make sure the far edge is considered too
        const float score = scoreAt(hi);
        if (score > bestScore) { bestScore = score; best = hi; }
    }
    const long long flo = std::max(lo, best - coarse);
    const long long fhi = std::min(hi, best + coarse);
    for (long long a = flo; a <= fhi; ++a) {
        const float score = scoreAt(a);
        if (score > bestScore) { bestScore = score; best = a; }
    }
    return best;
}

void TimeStretcher::addGrain(const float* src, long long a) {
    const int H = H_;
    const int N = N_;
    const long long mask = cap_ - 1;
    const long long s = produced_;

    // First half overlaps the previous grain's tail and must be added; the
    // second half starts a fresh overlap for the next grain, so overwrite it.
    for (int n = 0; n < H; ++n) {
        const float w = win_[n];
        const long long idx = ((s + n) & mask) * 2;
        ring_[idx] += src[(a + n) * 2] * w;
        ring_[idx + 1] += src[(a + n) * 2 + 1] * w;
    }
    for (int n = H; n < N; ++n) {
        const float w = win_[n];
        const long long idx = ((s + n) & mask) * 2;
        ring_[idx] = src[(a + n) * 2] * w;
        ring_[idx + 1] = src[(a + n) * 2 + 1] * w;
    }

    prevStart_ = a;
    produced_ += H;
}

void TimeStretcher::process(const float* src, long long srcFrames, double tempo,
                            float* out, int frames) {
    ended_ = false;
    tempo_ = tempo;

    const long long maxStart = srcFrames - N_;

    // Prime two grains and drop the first half-window. Output then starts in the
    // full-overlap region, so switching to the stretcher does not fade in.
    if (!primed_) {
        int guard = 0;
        while (produced_ < 2 * H_ && guard++ < 8) {
            if (maxStart < 0 || nominal_ >= static_cast<double>(maxStart)) {
                ended_ = true;
                break;
            }
            const long long a = chooseStart(src, srcFrames);
            if (a + N_ > srcFrames) {
                ended_ = true;
                break;
            }
            addGrain(src, a);
            curTempo_ += (tempo_ - curTempo_) * kTempoSmooth;
            nominal_ += static_cast<double>(H_) * curTempo_;
        }
        consumed_ = std::min<long long>(produced_, static_cast<long long>(H_));
        primed_ = true;
    }

    while (produced_ - consumed_ < frames) {
        if (maxStart < 0 || nominal_ >= static_cast<double>(maxStart)) {
            ended_ = true;
            break;
        }
        const long long a = chooseStart(src, srcFrames);
        if (a + N_ > srcFrames) {
            ended_ = true;
            break;
        }
        addGrain(src, a);
        curTempo_ += (tempo_ - curTempo_) * kTempoSmooth;
        nominal_ += static_cast<double>(H_) * curTempo_;
    }

    const long long mask = cap_ - 1;
    for (int i = 0; i < frames; ++i) {
        if (consumed_ < produced_) {
            const long long idx = (consumed_ & mask) * 2;
            out[i * 2] = ring_[idx];
            out[i * 2 + 1] = ring_[idx + 1];
            ++consumed_;
            uiPos_ += curTempo_;
        } else {
            out[i * 2] = 0.0f;
            out[i * 2 + 1] = 0.0f;
        }
    }
    if (uiPos_ > static_cast<double>(srcFrames)) uiPos_ = static_cast<double>(srcFrames);
}

} // namespace dj
