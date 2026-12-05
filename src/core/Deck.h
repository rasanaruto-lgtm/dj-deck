#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "AudioFormat.h"
#include "BeatGrid.h"
#include "Equalizer.h"
#include "ModFx.h"
#include "TimeStretcher.h"

namespace dj {

struct DeckSnapshot;

// One turntable: owns its decoded PCM, transport position and per-deck DSP.
// Produces its own post-EQ / pre-crossfader stereo signal so the crossfader
// stays in the mixer (Engine) rather than baked into the deck.
class Deck {
public:
    explicit Deck(double sampleRate);
    ~Deck();

    bool load(const std::string& path, std::string& error);

    // Render `frames` interleaved stereo frames into `out`. Safe to call from
    // the audio thread; writes silence when stopped/empty.
    void process(float* out, int frames);

    // Transport / parameters (called from the UI thread).
    void togglePlay();
    void setPlaying(bool playing);
    void seekNorm(double norm);
    void setLoop(double startSec, double endSec);
    void clearLoop();
    void setSlip(double startSec, double lenSec);
    void clearSlip();
    void cue();
    // CDJ affordance: hold at the cue point to audition; release stops + snaps back.
    void cuePress();
    void cueRelease();

    void setVolume(float v);
    void setTempo(double tempo);
    void setEq(int band, float db);
    void setFilter(float v);
    void setReverb(float v);
    void setDelay(float v);
    void setBpm(double b) { bpm_.store(b); }
    // Jog nudge: -1 back / 0 release / +1 forward.
    void setNudge(int dir) { nudgeDir_.store(dir < 0 ? -1 : (dir > 0 ? 1 : 0)); }

    // Scratch pad: fire a short, BPM-synced scratch gesture. dir is 0 up,
    // 1 down, 2 left, 3 right (each direction is a different motion). The
    // gesture only moves the read head around the current playhead and always
    // returns to it, so playback stays perfectly in time afterwards.
    void triggerScratch(int dir);

    // Snapshot (one mutex acquisition for all locked fields).
    DeckSnapshot snapshot() const;

    // Snapshot accessors (thread-safe).
    bool   loaded() const { return loaded_.load(); }
    bool   playing() const { return playing_.load(); }
    bool   hasCue() const { return hasCue_.load(); }
    double positionSec() const;
    double durationSec() const;
    double cueSec() const { return cuePos_.load() / sr_; }
    double bpm() const { return bpm_.load(); }
    double tempo() const { return tempo_.load(); }
    float  volume() const { return volume_.load(); }
    float  eq(int band) const;
    float  filter() const { return filter_.load(); }
    float  reverb() const { return reverb_.load(); }
    float  delay() const { return delay_.load(); }
    double sampleRate() const { return sr_; }
    bool   scratching() const { return scratchOn_.load(); }
    int    scratchDir() const { return scratchDirNow_.load(); }

    std::string name() const;
    std::shared_ptr<const std::vector<WaveformPeak>> peaks() const;
    std::string key() const;
    std::shared_ptr<const BeatGrid> grid() const;

private:
    double renderDirect(const std::vector<float>& samples, long long frameCount,
                        double pos, double rate, float* out, int frames,
                        bool& ended) const;
    double renderDirectUnity(const std::vector<float>& samples, long long frameCount,
                             double pos, float* out, int frames, bool& ended) const;

    // Scratch pad (audio thread). Renders up to `frames` while the gesture is
    // active and advances the *nominal* position at the normal rate, so the
    // nominal playhead is untouched by the excursion.
    int  renderScratch(const std::vector<float>& samples, long long frameCount,
                       float* out, int frames, double rate);
    void beginScratch(int dir, double rate);

    double sr_;

    mutable std::mutex mutex_;
    std::shared_ptr<const std::vector<float>> samples_; // interleaved stereo at sr_
    long long frameCount_ = 0;
    std::string name_;
    std::shared_ptr<std::vector<WaveformPeak>> peaks_;
    std::string key_;
    std::shared_ptr<const BeatGrid> grid_;

    std::atomic<bool>   loaded_{false};
    std::atomic<bool>   playing_{false};
    std::atomic<bool>   hasCue_{false};
    std::atomic<double> position_{0.0};
    std::atomic<double> cuePos_{0.0};
    std::atomic<bool>   cuePreview_{false}; // true while auditioning via held CUE
    // Seeks are queued and applied by the audio thread (which owns position_),
    // so UI seeks can't be overwritten mid-block.
    std::atomic<bool>   seekReq_{false};
    std::atomic<double> seekPos_{0.0};
    std::atomic<double> tempo_{1.0};
    std::atomic<bool>   resetRate_{false}; // new track: restart tempo glide at 1x
    std::atomic<float>  volume_{1.0f};
    std::atomic<float>  eqLow_{0.0f};
    std::atomic<float>  eqMid_{0.0f};
    std::atomic<float>  eqHigh_{0.0f};
    std::atomic<float>  filter_{0.0f};
    std::atomic<float>  reverb_{0.0f};
    std::atomic<float>  delay_{0.0f};
    std::atomic<double> bpm_{120.0};
    std::atomic<int>    nudgeDir_{0};

    // Scratch pad. The UI posts a direction; the audio thread owns the running
    // gesture so its timing is sample-accurate and independent of frame rate.
    std::atomic<int>  scratchReq_{-1};
    std::atomic<bool> scratchOn_{false};
    std::atomic<int>  scratchDirNow_{0};
    std::atomic<bool>   loopActive_{false};
    std::atomic<double> loopStartSec_{0.0};
    std::atomic<double> loopEndSec_{0.0};
    bool   loopOn_ = false;
    double loopStartF_ = 0.0;
    double loopEndF_ = 0.0;
    std::atomic<bool>   slipActive_{false};
    std::atomic<double> slipStartSec_{0.0};
    std::atomic<double> slipLenSec_{0.0};
    bool   slipOn_ = false;
    double slipStartF_ = 0.0;
    double slipLenF_ = 0.0;
    bool   scratchRun_ = false;
    int    scratchDirRun_ = 0;
    double scratchT_ = 0.0;      // seconds elapsed in the gesture
    double scratchDur_ = 0.0;    // gesture length (one beat)
    double scratchCycles_ = 1.0; // forward/back cycles
    double scratchSign_ = 1.0;   // +1 forward-first, -1 backward-first
    double scratchK_ = 2.2;      // peak rate modulation (scratch depth)
    double scratchAmp_ = 0.2;    // keyframed gesture excursion (seconds)
    double scratchReleaseP_ = 1.0; // gesture fraction where the cut/snap happens
    bool   scratchSnap_ = false;   // true = cut to the live playhead at release
    int    fadeInFrames_ = 0;      // normal playback fade-in after a snap
    int    fadeInTotal_ = 1;
    float  scratchLpL_ = 0.0f;   // one-pole low-pass state while scratching
    float  scratchLpR_ = 0.0f;

    Equalizer eq_;
    ModFx mod_;
    bool eqWasNeutral_ = true;
    float smoothGain_ = 0.0f;
    double rateSmooth_ = 1.0;   // audio-thread tempo glide (sync = smooth)
    TimeStretcher stretcher_;
    std::vector<float> crossBuf_; // direct-path scratch for stretcher hand-off
    std::vector<float> scratchBuf_; // scratch is mixed after EQ/filter
    bool stretching_ = false;   // true while using the WSOLA stretch path
    double scrubHold_ = 0.0;    // seconds of held scrub (accelerates)

    std::thread analysisThread_;
    std::atomic<unsigned> analysisGen_{0};
};

} // namespace dj
