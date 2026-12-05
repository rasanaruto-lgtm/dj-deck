#include "Deck.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#include "decode/AudioFile.h"
#include "analyze/AnalysisCache.h"
#include "analyze/BrickBpm.h"
#include "IAudioEngine.h"

namespace dj {

namespace {
// Jog nudge feel: a slight tempo bend while playing, a gentle scrub when paused.
constexpr double kNudgeBend  = 0.06; // +-6% playback-rate bend while playing
constexpr double kNudgeScrub = 0.15; // source-frames per output frame when paused

// Human scratch gestures, modelled the way fynv/Scratcher does it: a time-map
// (record displacement over the gesture) plus a separate volume curve for the
// crossfader cuts. The old sine-rate gestures had no cuts, which made flare and
// tear sound like a synth wobble. Displacement uses a smoothstep between
// keyframes, so each stroke accelerates and decelerates like a hand and the
// read speed is exactly nominal at both ends (no jump when the gesture ends).
struct ScratchPoint {
    double p; // 0..1 within the gesture
    double v; // displacement (for the time-map) or gain (for the volume curve)
};

double scratchDisp(const ScratchPoint* k, int n, double p) {
    if (p <= k[0].p) return k[0].v;
    for (int i = 0; i + 1 < n; ++i) {
        if (p <= k[i + 1].p) {
            const double t = (p - k[i].p) / (k[i + 1].p - k[i].p);
            const double s = t * t * (3.0 - 2.0 * t);
            return k[i].v + (k[i + 1].v - k[i].v) * s;
        }
    }
    return k[n - 1].v;
}

double scratchEnv(const ScratchPoint* k, int n, double p) {
    if (p <= k[0].p) return k[0].v;
    for (int i = 0; i + 1 < n; ++i) {
        if (p <= k[i + 1].p) {
            const double t = (p - k[i].p) / (k[i + 1].p - k[i].p);
            return k[i].v + (k[i + 1].v - k[i].v) * t;
        }
    }
    return k[n - 1].v;
}

// Gestures are split into an audible scratch and a cut "snap" back to the live
// playhead. The snap is hidden under the crossfader (the way flare's backstrokes
// are), so there is no audible motor catch-up / pitch glide at the end.

// Baby: backswing, slow forward, quick back; the return is cut.
const ScratchPoint kBabyDisp[] = {{0.00, 0.0}, {0.05, -0.08}, {0.46, 1.0},
                                   {0.74, -0.30}};
const ScratchPoint kBabyGain[] = {{0.00, 1.0}, {1.00, 1.0}};

// Chirp: one slow forward push with the fader open, then cut home.
const ScratchPoint kChirpDisp[] = {{0.00, 0.0}, {0.48, 1.0}};
const ScratchPoint kChirpGain[] = {{0.00, 1.0}, {0.46, 1.0}, {0.49, 0.0}};

// Flare: one punchy forward push with the backstroke chopped, then cut home.
const ScratchPoint kFlareDisp[] = {{0.00, 0.0}, {0.30, 1.0}};
const ScratchPoint kFlareGain[] = {{0.00, 1.0}, {0.28, 1.0}, {0.31, 0.0}};

// A browser BPM scan caches the first ~45 s of beats. When a deck loads that
// analysis, extend the uniform grid to the whole track so sync/beat display
// keep working after the scanned section.
void extendGridToTrack(BeatGrid& g, double bpm, double durationSec) {
    if (g.beats.size() < 2) return;
    const double period = bpm > 0.0 ? 60.0 / bpm
                                    : (g.bpm > 0.0 ? 60.0 / g.bpm : 0.0);
    if (period <= 0.05 || durationSec <= g.beats.back()) return;
    if (bpm > 0.0) g.bpm = bpm;
    int idx = static_cast<int>(g.beats.size());
    const int off = g.downbeatOffset;
    double t = g.beats.back() + period;
    const double end = durationSec - 0.001;
    while (t < end) {
        g.beats.push_back(t);
        g.downbeat.push_back(
            (idx >= off && ((idx - off) % 4) == 0) ? 1 : 0);
        ++idx;
        t += period;
    }
}
} // namespace

Deck::Deck(double sampleRate) : sr_(sampleRate) {
    stretcher_.configure(static_cast<int>(sr_));
    mod_.configure(sr_);
    crossBuf_.resize(8192 * 2);
    scratchBuf_.resize(8192 * 2);
}

Deck::~Deck() {
    if (analysisThread_.joinable()) analysisThread_.join();
}

bool Deck::load(const std::string& path, std::string& error) {
    std::vector<float> data;
    long long frames = 0;
    if (!AudioFile::load(path, static_cast<int>(sr_), data, frames, error)) {
        return false;
    }
    if (frames < 2) {
        error = "track too short";
        return false;
    }

    auto peaks = std::make_shared<std::vector<WaveformPeak>>();
    const double durationSec = static_cast<double>(frames) / sr_;
    int peakBuckets = static_cast<int>(durationSec * 200.0);
    peakBuckets = std::clamp(peakBuckets, 8000, 400000);
    AudioFile::computePeaks(data, frames, *peaks, peakBuckets, static_cast<int>(sr_));

    auto buf = std::make_shared<const std::vector<float>>(std::move(data));

    Analysis cached;
    const bool haveCache =
        AnalysisCache::load(path, cached) && cached.bpm > 0.0;

    std::string base = path;
    const auto slash = base.find_last_of("/\\");
    if (slash != std::string::npos) base = base.substr(slash + 1);

    // Stop any analysis still running for the previous track (outside the lock,
    // since the analysis thread locks mutex_ to publish its results).
    if (analysisThread_.joinable()) analysisThread_.join();

    unsigned gen = 0;
    std::shared_ptr<const std::vector<float>> oldSamples;
    std::shared_ptr<std::vector<WaveformPeak>> oldPeaks;
    std::shared_ptr<const BeatGrid> oldGrid;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        playing_.store(false);
        // Move the old (possibly huge) buffers out of the critical section. The
        // audio thread locks this mutex every callback; freeing hundreds of MB
        // inside it caused a short playback freeze when loading a track.
        oldSamples = std::move(samples_);
        oldPeaks = std::move(peaks_);
        oldGrid = std::move(grid_);
        samples_ = buf;
        frameCount_ = frames;
        name_ = base;
        peaks_ = peaks;
        key_.clear();
        eq_.reset();
        eqWasNeutral_ = true;
        smoothGain_ = 0.0f;
        position_.store(0.0);
        // New track starts at its original speed: clear tempo/sync/nudge/preview.
        // Publish tempo before queuing the seek so the audio thread can restart
        // the tempo glide from 1x for this track.
        tempo_.store(1.0);
        resetRate_.store(true);
        loopActive_.store(false, std::memory_order_relaxed);
        // Ask the audio thread to reset the time-stretcher for the new track.
        seekPos_.store(0.0);
        seekReq_.store(true);
        hasCue_.store(true);
        cuePos_.store(0.0);
        bpm_.store(120.0);
        if (haveCache) {
            BeatGrid g = cached.grid;
            extendGridToTrack(g, cached.bpm, durationSec);
            grid_ = std::make_shared<BeatGrid>(g);
            bpm_.store(cached.bpm);
            key_ = cached.key;
        }
        nudgeDir_.store(0);
        cuePreview_.store(false);
        loaded_.store(true);
        gen = ++analysisGen_;
    }

    // Peaks/grid are not touched by the audio thread, so they can be released
    // immediately after unlocking.
    oldPeaks.reset();
    oldGrid.reset();

    // Analyze in the background (and cache it) only when this track has not
    // already been analyzed by the browser or an earlier deck load.
    if (!haveCache) {
        analysisThread_ = std::thread([this, buf, frames, gen, path]() {
#ifdef _WIN32
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#else
            setpriority(PRIO_PROCESS, 0, 10);
#endif
            const Analysis a = detectBrickBpm(*buf, frames, static_cast<int>(sr_));
            if (a.bpm > 0.0) AnalysisCache::save(path, a);
            std::lock_guard<std::mutex> lock(mutex_);
            if (gen != analysisGen_.load()) return; // superseded by a newer load
            key_ = a.key;
            grid_ = std::make_shared<BeatGrid>(a.grid);
            if (a.bpm > 0.0) bpm_.store(a.bpm);
        });
    }

    // Hold the old sample buffer briefly. If the audio callback already copied
    // it just before the swap, let that block finish so the big vector is freed
    // here on this low-priority loader thread instead of inside the callback.
    if (oldSamples) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        oldSamples.reset();
    }
    return true;
}

// Straight varispeed read. Returns the source position after `frames`.
double Deck::renderDirect(const std::vector<float>& samples, long long fc,
                          double pos, double rate, float* out, int frames,
                          bool& ended) const {
    ended = false;
    for (int i = 0; i < frames; ++i) {
        if (pos >= static_cast<double>(fc - 1)) {
            for (int j = i; j < frames; ++j) {
                out[j * 2] = 0.0f;
                out[j * 2 + 1] = 0.0f;
            }
            ended = true;
            break;
        }
        double rp = pos;
        if (slipOn_ && slipLenF_ > 1.0) {
            double rel = pos - slipStartF_;
            if (rel < 0.0) rel = 0.0;
            rp = slipStartF_ + std::fmod(rel, slipLenF_);
        }
        const long long i0 = static_cast<long long>(rp);
        const double frac = rp - static_cast<double>(i0);
        out[i * 2] = static_cast<float>(
            samples[i0 * 2] * (1.0 - frac) + samples[(i0 + 1) * 2] * frac);
        out[i * 2 + 1] = static_cast<float>(
            samples[i0 * 2 + 1] * (1.0 - frac) + samples[(i0 + 1) * 2 + 1] * frac);
        pos += rate;
        if (loopOn_ && pos >= loopEndF_) {
            const double len = loopEndF_ - loopStartF_;
            if (len > 1.0) pos = loopStartF_ + std::fmod(pos - loopEndF_, len);
        }
    }
    return ended ? static_cast<double>(fc) : pos;
}

// Unity-rate contiguous read. Every unsynced deck at 1x takes this path, so it
// avoids per-sample interpolation and int conversion in the hot loop.
double Deck::renderDirectUnity(const std::vector<float>& samples, long long fc,
                               double pos, float* out, int frames,
                               bool& ended) const {
    ended = false;
    const long long start = static_cast<long long>(pos);
    const long long endIndex = fc - 1;  // sample at fc-1 is the last usable one
    if (start >= endIndex) {
        std::fill(out, out + frames * 2, 0.0f);
        ended = true;
        return static_cast<double>(fc);
    }

    const int n = static_cast<int>(
        std::min<long long>(static_cast<long long>(frames), endIndex - start));
    for (int i = 0; i < n; ++i) {
        out[i * 2]     = samples[(start + i) * 2];
        out[i * 2 + 1] = samples[(start + i) * 2 + 1];
    }
    if (n < frames) {
        std::fill(out + n * 2, out + frames * 2, 0.0f);
        ended = true;
        return static_cast<double>(fc);
    }
    return pos + static_cast<double>(n);
}

void Deck::triggerScratch(int dir) {
    if (!loaded_.load()) return;
    if (!playing_.load()) return;           // scratch only while the track plays
    if (dir < 0) dir = 0;
    if (dir > 3) dir = 3;
    scratchReq_.store(dir, std::memory_order_relaxed);
}

// Configure a gesture from the current effective BPM. One beat long, modelled
// on classic turntable techniques. Two beats (instead of one) gives the hand
// time to move the same distance more slowly, which keeps the pitch rise
// musical instead of shrill:
//   0 up    = baby scratch (slow forward, quicker back, fader open)
//   1 down  = chirp (slow forward open, quick backstroke cut)
//   2 left  = reverse baby (back first)
//   3 right = flare (two forward pushes with chopped backstrokes)
void Deck::beginScratch(int dir, double rate) {
    if (dir < 0) dir = 0;
    if (dir > 3) dir = 3;
    scratchDirRun_ = dir;

    // Use the exact playback rate (including the sync glide and jog nudge),
    // not just the target tempo, so the gesture matches the deck's real BPM.
    double eff = bpm_.load(std::memory_order_relaxed) * rate;
    if (!(eff > 0.0)) eff = 120.0;
    scratchDur_ = std::clamp(60.0 / eff, 0.18, 0.65); // one beat

    switch (dir) {
        // Only the reverse baby still uses the sine loop (the user liked it);
        // the others are keyframed with a volume curve for the fader cuts.
        case 0:  scratchCycles_ = 1.0; scratchSign_ = 1.0;  break; // baby
        case 1:  scratchCycles_ = 1.0; scratchSign_ = 1.0;  break; // chirp
        case 2:  scratchCycles_ = 1.0; scratchSign_ = -1.0; break; // reverse baby
        default: scratchCycles_ = 1.0; scratchSign_ = 1.0;  break; // flare
    }
    scratchK_ = 1.5;
    scratchSnap_ = true;
    if (dir == 0) {
        scratchAmp_ = std::clamp(0.22 * scratchDur_, 0.04, 0.16);
        scratchReleaseP_ = 0.74; // audible forward-back, then cut home
    } else if (dir == 1) {
        scratchAmp_ = std::clamp(0.22 * scratchDur_, 0.04, 0.15);
        scratchReleaseP_ = 0.50; // one forward chirp, then cut home
    } else if (dir == 2) {
        scratchReleaseP_ = 0.50; // the perfect reverse half, then cut home
    } else {
        scratchAmp_ = std::clamp(0.18 * scratchDur_, 0.03, 0.12);
        scratchReleaseP_ = 0.36; // one flare, half the old two-push pattern
    }
    scratchT_ = 0.0;
    fadeInFrames_ = 0;
    scratchLpL_ = scratchLpR_ = 0.0f;
    scratchRun_ = true;
    scratchOn_.store(true, std::memory_order_relaxed);
    scratchDirNow_.store(dir, std::memory_order_relaxed);
}

// Render an active gesture. The read head is `nominal + offset(t)` where the
// offset starts and ends at 0, so the nominal playhead (and therefore the song
// position and sync) is unaffected. `rate` advances the nominal playhead exactly
// as normal playback would. The reverse baby uses the smooth sine loop; the
// other directions use keyframed time-maps with a crossfader-cut volume curve.
int Deck::renderScratch(const std::vector<float>& samples, long long fc,
                        float* out, int frames, double rate) {
    if (!scratchRun_ || frames <= 0) return 0;

    const double w = 2.0 * kPi * scratchCycles_;
    const double depthSec = scratchDur_ * scratchK_ / w; // sine excursion scale
    const double maxFrame = static_cast<double>(fc - 1);
    double nominal = position_.load(std::memory_order_relaxed);

    // One-pole low-pass used as vinyl damping: fast scratch reads get bright,
    // so take the edge off without dulling the gesture.
    const float lpA = static_cast<float>(std::exp(-2.0 * kPi * 4500.0 / sr_));

    // Audible gesture ends at releaseP; the last few ms fade to silence and the
    // read head is then at the live playhead (a cut, like flare's backstrokes).
    const double relSec = scratchReleaseP_ * scratchDur_;
    const double fadeSec = 0.008; // 8 ms cut/snap fade

    int n = 0;
    while (n < frames && scratchRun_) {
        const double remain = relSec - scratchT_;
        if (remain <= 0.0) { scratchRun_ = false; break; }

        int run = frames - n;
        const int remFrames = static_cast<int>(std::ceil(remain * sr_));
        if (run > remFrames) run = remFrames;
        if (run < 1) run = 1;

        for (int i = 0; i < run; ++i) {
            const double t = scratchT_ + static_cast<double>(i) / sr_;
            double p = t / scratchDur_;
            if (p > 1.0) p = 1.0;

            double offSec;
            double gain = 1.0;
            if (scratchDirRun_ == 2) {
                // Reverse baby: keep the smooth sine loop that already felt good.
                offSec = scratchSign_ * depthSec * (1.0 - std::cos(w * p));
            } else if (scratchDirRun_ == 0) {
                offSec = scratchAmp_ * scratchDisp(kBabyDisp, 4, p);
                gain = scratchEnv(kBabyGain, 2, p);
            } else if (scratchDirRun_ == 1) {
                offSec = scratchAmp_ * scratchDisp(kChirpDisp, 2, p);
                gain = scratchEnv(kChirpGain, 3, p);
            } else {
                offSec = scratchAmp_ * scratchDisp(kFlareDisp, 2, p);
                gain = scratchEnv(kFlareGain, 3, p);
            }

            // Fade the scratch to silence over the last few ms before the snap.
            if (scratchSnap_ && t > relSec - fadeSec) {
                const double e = (relSec - t) / fadeSec;
                gain *= (e > 0.0 ? e : 0.0);
            }

            double rp = nominal + offSec * sr_;
            if (rp < 0.0) rp = 0.0;
            if (rp > maxFrame) rp = maxFrame;

            const long long i0 = static_cast<long long>(rp);
            const double frac = rp - static_cast<double>(i0);
            const long long i1 = (i0 + 1 <= fc - 1) ? i0 + 1 : i0;
            const float sL = static_cast<float>(
                samples[i0 * 2] * (1.0 - frac) + samples[i1 * 2] * frac);
            const float sR = static_cast<float>(
                samples[i0 * 2 + 1] * (1.0 - frac) + samples[i1 * 2 + 1] * frac);
            scratchLpL_ = lpA * scratchLpL_ + (1.0f - lpA) * sL;
            scratchLpR_ = lpA * scratchLpR_ + (1.0f - lpA) * sR;
            out[(n + i) * 2]     = scratchLpL_ * static_cast<float>(gain);
            out[(n + i) * 2 + 1] = scratchLpR_ * static_cast<float>(gain);
            nominal += rate;
        }

        scratchT_ += static_cast<double>(run) / sr_;
        n += run;
        if (scratchT_ >= relSec - 1.0e-9) { scratchRun_ = false; break; }
    }

    position_.store(nominal, std::memory_order_relaxed);
    if (!scratchRun_) {
        scratchOn_.store(false, std::memory_order_relaxed);
        if (scratchSnap_) {
            // Ease the live playback back in so the cut/snap is silent.
            fadeInTotal_ = std::max(1, static_cast<int>(fadeSec * sr_));
            fadeInFrames_ = fadeInTotal_;
            scratchSnap_ = false;
        }
    }
    return n;
}

void Deck::process(float* out, int frames) {
    // Snapshot the buffer with a very short lock, then do all DSP lock-free so
    // the UI thread is never blocked by the audio thread (or vice versa).
    std::shared_ptr<const std::vector<float>> buf;
    long long fc = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        buf = samples_;
        fc = frameCount_;
    }

    // Apply any queued seek on the audio thread (the owner of position_).
    if (seekReq_.exchange(false)) {
        double sp = seekPos_.load();
        if (sp < 0.0) sp = 0.0;
        if (fc > 0 && sp > static_cast<double>(fc)) sp = static_cast<double>(fc);
        position_.store(sp);
        stretcher_.reset(sp);
        stretching_ = false;
        loopActive_.store(false, std::memory_order_relaxed);
        loopOn_ = false;
        slipActive_.store(false, std::memory_order_relaxed);
        slipOn_ = false;
        scrubHold_ = 0.0;
        // A seek (or new track) cancels any running scratch gesture.
        scratchRun_ = false;
        scratchT_ = 0.0;
        scratchOn_.store(false, std::memory_order_relaxed);
        scratchReq_.store(-1, std::memory_order_relaxed);
        fadeInFrames_ = 0;
        scratchSnap_ = false;
        mod_.reset();
    }

    if (resetRate_.exchange(false, std::memory_order_relaxed)) {
        rateSmooth_ = tempo_.load(std::memory_order_relaxed);
    }

    eq_.configure(sr_);
    const float lowDb = eqLow_.load();
    const float midDb = eqMid_.load();
    const float highDb = eqHigh_.load();
    const float filter = filter_.load();
    eq_.update(lowDb, midDb, highDb, filter);
    const bool eqActive = !eq_.neutral();
    if (eqActive && eqWasNeutral_) {
        // Leaving the flat/bypass state: clear stale filter state once so the
        // first processed sample cannot click.
        eq_.reset();
        eq_.update(lowDb, midDb, highDb, filter);
    }
    eqWasNeutral_ = !eqActive;

    const int ndir = nudgeDir_.load(std::memory_order_relaxed);

    if (!playing_.load() || !buf || fc < 2) {
        // Paused: scrub the playhead; holding it accelerates the scrub.
        if (buf && fc >= 2 && ndir != 0) {
            scrubHold_ += static_cast<double>(frames) / sr_;
            const double speed = kNudgeScrub + std::min(scrubHold_ * 0.6, 1.8);
            const double step = static_cast<double>(frames) * speed * ndir;
            double sp = position_.load() + step;
            if (sp < 0.0) sp = 0.0;
            if (sp > static_cast<double>(fc)) sp = static_cast<double>(fc);
            position_.store(sp);
            stretching_ = false; // re-seed the stretcher if playback resumes stretched
        } else {
            scrubHold_ = 0.0;
        }
        rateSmooth_ = tempo_.load(std::memory_order_relaxed);
        // Pausing cancels any pending or running scratch gesture.
        scratchRun_ = false;
        scratchT_ = 0.0;
        scratchOn_.store(false, std::memory_order_relaxed);
        scratchReq_.store(-1, std::memory_order_relaxed);
        fadeInFrames_ = 0;
        scratchSnap_ = false;
        mod_.reset();
        std::fill(out, out + frames * 2, 0.0f);
        return;
    }

    scrubHold_ = 0.0;
    const std::vector<float>& samples = *buf;

    loopOn_ = loopActive_.load(std::memory_order_relaxed);
    loopStartF_ = loopStartSec_.load(std::memory_order_relaxed) * sr_;
    loopEndF_ = loopEndSec_.load(std::memory_order_relaxed) * sr_;
    if (loopOn_ && !(loopStartF_ >= 0.0 && loopEndF_ > loopStartF_ + 2.0 &&
                     loopEndF_ <= static_cast<double>(fc))) {
        loopOn_ = false;
    }
    if (loopOn_) stretching_ = false;

    slipOn_ = slipActive_.load(std::memory_order_relaxed);
    slipStartF_ = slipStartSec_.load(std::memory_order_relaxed) * sr_;
    slipLenF_ = slipLenSec_.load(std::memory_order_relaxed) * sr_;
    if (slipOn_ && !(slipStartF_ >= 0.0 && slipLenF_ > 2.0 &&
                     slipStartF_ + slipLenF_ <= static_cast<double>(fc))) {
        slipOn_ = false;
    }
    if (slipOn_) stretching_ = false;

    // Glide to the target tempo (~300 ms) so engaging sync while playing is a
    // smooth speed change rather than an instantaneous step.
    const double targetRate = tempo_.load(std::memory_order_relaxed);
    const double glide = 1.0 - std::exp(-static_cast<double>(frames) /
                                        (0.30 * sr_));
    rateSmooth_ += (targetRate - rateSmooth_) * glide;

    double rate = rateSmooth_;
    // Nudge is a jog bend. If the deck isn't synced (base rate 1x) we play it as
    // continuous varispeed so there's no WSOLA mode switch/click while scrubbing.
    if (ndir != 0) rate *= (1.0 + kNudgeBend * ndir);
    const float targetGain = volume_.load(std::memory_order_relaxed);

    bool ended = false;
    int written = 0;

    // Scratch pad: consume a pending gesture from the UI here on the audio
    // thread, so its timing is sample-accurate.
    const int sreq = scratchReq_.exchange(-1, std::memory_order_relaxed);
    if (sreq >= 0) beginScratch(sreq, rate);

    // An active gesture reads around the nominal playhead and always returns to
    // it; `position_` keeps advancing at the normal rate underneath.
    bool scratchPost = false;
    if (scratchRun_) {
        if (scratchBuf_.size() >= static_cast<size_t>(frames) * 2) {
            written = renderScratch(samples, fc, scratchBuf_.data(), frames, rate);
            scratchPost = true;
        } else {
            written = renderScratch(samples, fc, out, frames, rate);
        }
        if (!scratchRun_) {
            // Hand back to the normal path at exactly the nominal position. A
            // stretched deck re-primes its stretcher with the usual crossfade.
            stretching_ = false;
            stretcher_.reset(position_.load(std::memory_order_relaxed));
        }
    }

    // The scratch replaces the track for its frames; keep that region silent
    // through the EQ/filter stage, then drop the scratch in afterwards.
    if (scratchPost && written > 0)
        std::fill(out, out + written * 2, 0.0f);

    const int rem = frames - written;
    if (rem > 0) {
        float* dst = out + written * 2;
        // Direct path (not synced): straight read at `rate` (1x, or nudge
        // varispeed), no WSOLA. Keeps two decks cheap and scrubbing click-free.
        const bool useStretch =
            !loopOn_ && !slipOn_ && std::fabs(rateSmooth_ - 1.0) >= 0.012;
        if (!useStretch) {
            stretching_ = false;
            const double pos = position_.load(std::memory_order_relaxed);
            const double end =
                (!loopOn_ && !slipOn_ && rate == 1.0 && pos == std::floor(pos))
                    ? renderDirectUnity(samples, fc, pos, dst, rem, ended)
                    : renderDirect(samples, fc, pos, rate, dst, rem, ended);
            position_.store(end, std::memory_order_relaxed);
        } else {
            if (!stretching_) {
                // Entering WSOLA: read the same block direct, then crossfade into
                // the primed stretcher so engaging sync does not click.
                const double pos = position_.load(std::memory_order_relaxed);
                bool directEnded = false;
                if (crossBuf_.size() >= static_cast<size_t>(rem) * 2) {
                    renderDirect(samples, fc, pos, rate, crossBuf_.data(), rem,
                                 directEnded);
                }
                stretcher_.reset(pos);
                stretching_ = true;

                stretcher_.process(samples.data(), fc, rate, dst, rem);
                if (crossBuf_.size() >= static_cast<size_t>(rem) * 2) {
                    const int fadeN = std::min(rem, static_cast<int>(sr_ * 0.010));
                    for (int i = 0; i < fadeN; ++i) {
                        const float a = static_cast<float>(i + 1) /
                                        static_cast<float>(std::max(1, fadeN));
                        dst[i * 2]     = crossBuf_[i * 2]     * (1.0f - a) +
                                         dst[i * 2]     * a;
                        dst[i * 2 + 1] = crossBuf_[i * 2 + 1] * (1.0f - a) +
                                         dst[i * 2 + 1] * a;
                    }
                }
            } else {
                // Pitch-preserving time-stretch (keylock) for tempo/nudge changes.
                stretcher_.process(samples.data(), fc, rate, dst, rem);
            }
            position_.store(stretcher_.positionFrames(), std::memory_order_relaxed);
            if (stretcher_.ended() && stretcher_.exhausted()) {
                ended = true;
                position_.store(static_cast<double>(fc), std::memory_order_relaxed);
            }
        }
    }

    // After a cut/snap, ease the live playback back in so the jump is silent.
    if (fadeInFrames_ > 0 && frames > written) {
        const int nf = std::min(fadeInFrames_, frames - written);
        for (int i = 0; i < nf; ++i) {
            const float a = static_cast<float>(fadeInTotal_ - fadeInFrames_ + i + 1) /
                            static_cast<float>(std::max(1, fadeInTotal_));
            out[(written + i) * 2]     *= a;
            out[(written + i) * 2 + 1] *= a;
        }
        fadeInFrames_ -= nf;
    }

    if (std::fabs(targetGain - smoothGain_) < 1.0e-4f) smoothGain_ = targetGain;
    float g = smoothGain_;
    {
        const double bpm = bpm_.load(std::memory_order_relaxed);
        if (bpm > 0.0) mod_.setTempo(bpm * rateSmooth_);
    }
    mod_.setAmounts(delay_.load(), reverb_.load());
    const bool modActive = mod_.active();
    if (!eqActive && !modActive && targetGain == 1.0f && smoothGain_ == 1.0f) {
        // Unity gain, flat EQ and dry FX: the render is already the final signal.
    } else {
        for (int i = 0; i < frames; ++i) {
            g += (targetGain - g) * 0.002f;
            float l = out[i * 2];
            float r = out[i * 2 + 1];
            if (eqActive) {
                l = eq_.process(l, 0);
                r = eq_.process(r, 1);
            }
            if (modActive) mod_.process(l, r);
            out[i * 2]     = l * g;
            out[i * 2 + 1] = r * g;
        }
    }
    smoothGain_ = g;

    // Scratch is post-EQ/filter: it stays clear when the track is filtered.
    // The deck volume/crossfader still apply.
    if (scratchPost && written > 0) {
        const float gs = smoothGain_;
        for (int i = 0; i < written; ++i) {
            out[i * 2]     = scratchBuf_[i * 2]     * gs;
            out[i * 2 + 1] = scratchBuf_[i * 2 + 1] * gs;
        }
    }

    if (ended) playing_.store(false);
}

void Deck::togglePlay() {
    // While auditioning with CUE held, PLAY "latches" playback: it keeps
    // playing after CUE is released.
    if (cuePreview_.load()) {
        cuePreview_.store(false);
        playing_.store(true);
        return;
    }
    setPlaying(!playing_.load());
}

void Deck::setPlaying(bool playing) {
    if (!loaded_.load()) return;
    if (playing) cuePreview_.store(false); // latch: PLAY commits the audition
    long long fc = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fc = frameCount_;
    }
    // Restart from the top when hitting play at the very end.
    if (playing && position_.load() >= static_cast<double>(fc - 1)) {
        seekPos_.store(0.0);
        seekReq_.store(true);
    }
    playing_.store(playing);
}

void Deck::seekNorm(double norm) {
    long long fc = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!loaded_.load()) return;
        fc = frameCount_;
    }
    norm = std::clamp(norm, 0.0, 1.0);
    seekPos_.store(norm * static_cast<double>(fc > 0 ? fc - 1 : 0));
    seekReq_.store(true);
}

void Deck::setLoop(double startSec, double endSec) {
    if (endSec <= startSec + 0.02) { clearLoop(); return; }
    loopStartSec_.store(startSec, std::memory_order_relaxed);
    loopEndSec_.store(endSec, std::memory_order_relaxed);
    loopActive_.store(true, std::memory_order_relaxed);
}

void Deck::clearLoop() {
    loopActive_.store(false, std::memory_order_relaxed);
}

void Deck::setSlip(double startSec, double lenSec) {
    if (lenSec <= 0.02) { clearSlip(); return; }
    slipStartSec_.store(startSec, std::memory_order_relaxed);
    slipLenSec_.store(lenSec, std::memory_order_relaxed);
    slipActive_.store(true, std::memory_order_relaxed);
}

void Deck::clearSlip() {
    slipActive_.store(false, std::memory_order_relaxed);
}

void Deck::cue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!loaded_.load()) return;
    if (playing_.load()) {
        // CDJ behaviour: while playing, CUE returns to the cue point and pauses.
        seekPos_.store(cuePos_.load());
        seekReq_.store(true);
        playing_.store(false);
    } else {
        // While stopped, CUE sets the cue point at the current playhead.
        const double cur = seekReq_.load() ? seekPos_.load() : position_.load();
        cuePos_.store(cur);
        hasCue_.store(true);
    }
}

void Deck::cuePress() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!loaded_.load()) return;

    if (playing_.load()) {
        // While playing, CUE jumps back to the cue point and pauses (CDJ).
        seekPos_.store(cuePos_.load());
        seekReq_.store(true);
        playing_.store(false);
        cuePreview_.store(false);
        return;
    }

    // Paused: if we're sitting on the cue point, audition (play) while held.
    const double cur = seekReq_.load() ? seekPos_.load() : position_.load();
    const double cue = cuePos_.load();
    const double tol = 0.02 * sr_; // ~20 ms
    if (hasCue_.load() && std::fabs(cur - cue) <= tol) {
        seekPos_.store(cue);
        seekReq_.store(true);
        playing_.store(true);
        cuePreview_.store(true);
    } else {
        // Otherwise arm/set the cue point here (no playback).
        cuePos_.store(cur);
        hasCue_.store(true);
        cuePreview_.store(false);
    }
}

void Deck::cueRelease() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (cuePreview_.exchange(false)) {
        // Stop the audition and snap back to the cue point.
        playing_.store(false);
        seekPos_.store(cuePos_.load());
        seekReq_.store(true);
    }
}

void Deck::setVolume(float v) { volume_.store(std::clamp(v, 0.0f, 2.0f)); }

void Deck::setTempo(double tempo) { tempo_.store(std::clamp(tempo, 0.25, 4.0)); }

void Deck::setEq(int band, float db) {
    db = std::clamp(db, -24.0f, 12.0f);
    if (band == 0) eqLow_.store(db);
    else if (band == 1) eqMid_.store(db);
    else eqHigh_.store(db);
}

void Deck::setFilter(float v) { filter_.store(std::clamp(v, -1.0f, 1.0f)); }
void Deck::setReverb(float v) { reverb_.store(std::clamp(v, 0.0f, 1.0f)); }
void Deck::setDelay(float v) { delay_.store(std::clamp(v, 0.0f, 1.0f)); }

DeckSnapshot Deck::snapshot() const {
    DeckSnapshot s;
    long long fc = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        s.name = name_;
        s.key = key_;
        s.peaks = peaks_;
        s.grid = grid_;
        fc = frameCount_;
    }
    s.loaded   = loaded_.load();
    s.playing  = playing_.load();
    s.hasCue   = hasCue_.load();
    s.position = position_.load() / sr_;
    s.duration = static_cast<double>(fc) / sr_;
    s.cuePos   = cuePos_.load() / sr_;
    s.bpm      = bpm_.load();
    s.tempo    = tempo_.load();
    s.volume   = volume_.load();
    s.eqLow    = eqLow_.load();
    s.eqMid    = eqMid_.load();
    s.eqHigh   = eqHigh_.load();
    s.filter   = filter_.load();
    s.reverb   = reverb_.load();
    s.delay    = delay_.load();
    s.scratching = scratchOn_.load();
    s.scratchDir = scratchDirNow_.load();
    s.loopActive = loopActive_.load();
    s.loopStart = loopStartSec_.load();
    s.loopEnd = loopEndSec_.load();
    s.slipActive = slipActive_.load();
    s.slipStart = slipStartSec_.load();
    s.slipEnd = slipStartSec_.load() + slipLenSec_.load();
    return s;
}

double Deck::positionSec() const {
    return position_.load() / sr_;
}

double Deck::durationSec() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<double>(frameCount_) / sr_;
}

float Deck::eq(int band) const {
    if (band == 0) return eqLow_.load();
    if (band == 1) return eqMid_.load();
    return eqHigh_.load();
}

std::string Deck::name() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return name_;
}

std::shared_ptr<const std::vector<WaveformPeak>> Deck::peaks() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return peaks_;
}

std::string Deck::key() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return key_;
}

std::shared_ptr<const BeatGrid> Deck::grid() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return grid_;
}

} // namespace dj
