#pragma once

#include <memory>
#include <string>
#include <vector>

#include "AudioFormat.h"
#include "BeatGrid.h"

namespace dj {

// Plain, copyable snapshot handed to the UI. The UI never sees DSP state,
// buffers or locks -- only this. This is the seam that lets the sound engine be
// swapped without touching the widgets.
struct DeckSnapshot {
    bool   loaded   = false;
    bool   playing  = false;
    bool   hasCue   = false;
    bool   synced   = false;
    std::string name;
    std::string key; // analyzed musical key, e.g. "Am"

    double position = 0.0; // seconds
    double duration = 0.0; // seconds
    double cuePos   = 0.0; // seconds
    double bpm      = 120.0;
    double tempo    = 1.0; // playback rate multiplier

    float volume = 0.85f;
    float eqLow  = 0.0f; // dB
    float eqMid  = 0.0f; // dB
    float eqHigh = 0.0f; // dB
    float filter = 0.0f; // -1 = full low-pass, 0 = open, +1 = full high-pass
    float reverb = 0.0f; // 0 = dry, 1 = full reverb
    float delay = 0.0f;  // 0 = dry, 1 = full delay

    bool scratching = false; // scratch gesture currently sounding
    int  scratchDir = 0;     // 0 up, 1 down, 2 left, 3 right

    bool   loopActive = false;
    double loopStart = 0.0;  // source seconds
    double loopEnd = 0.0;
    bool   slipActive = false; // slip roll: audio loops, live playhead keeps moving
    double slipStart = 0.0;
    double slipEnd = 0.0;

    bool filterLocked = false; // UI latch on the filter block

    bool dubActive = false;  // dub siren sounding (deck A)
    int  dubDir = -1;        // 0 up, 1 down, 2 left, 3 right, -1 idle

    bool  breakActive = false;  // break pad sounding (deck B UI)
    bool  breakLoading = false;
    int   breakCount = 0;
    double breakBpm = 0.0;
    std::string breakName;

    std::shared_ptr<const std::vector<WaveformPeak>> peaks;
    std::shared_ptr<const BeatGrid> grid;
};

// Everything the UI is allowed to talk to. Implement this however you like;
// the view code compiles against this header only.
class IAudioEngine {
public:
    enum Band { Low = 0, Mid = 1, High = 2 };
    static constexpr int DeckCount = 2;

    virtual ~IAudioEngine() = default;

    virtual bool loadTrack(int deck, const std::string& path) = 0;

    virtual void togglePlay(int deck) = 0;
    virtual void setPlaying(int deck, bool playing) = 0;
    virtual void seek(int deck, double norm) = 0;
    virtual void setLoop(int deck, double startSec, double endSec) = 0;
    virtual void clearLoop(int deck) = 0;
    virtual void setSlip(int deck, double startSec, double lenSec) = 0;
    virtual void clearSlip(int deck) = 0;
    // CDJ-style cue: paused -> arm cue at playhead; playing -> jump to cue, pause.
    virtual void cue(int deck) = 0;
    // Cue audition: press while paused-at-cue plays; release stops and snaps back.
    virtual void cuePress(int deck) = 0;
    virtual void cueRelease(int deck) = 0;
    // Jog nudge: dir = -1 (back) / 0 (release) / +1 (forward). While playing this
    // rate-bends smoothly (no dropouts, pitch preserved); while paused it scrubs.
    virtual void nudge(int deck, int dir) = 0;

    // Scratch pad: fire a short BPM-synced scratch gesture. dir = 0 up, 1 down,
    // 2 left, 3 right, each a different motion. Always returns to the nominal
    // playhead so the track stays in time.
    virtual void scratch(int deck, int dir) = 0;

    // Dub siren (deck A): hold direction/intensity while the stick is deflected.
    virtual void dubSiren(int deck, int dir, float intensity) = 0;
    virtual void dubSirenRelease(int deck) = 0;

    // Jungle break pad (deck B UI): plays a random break from assets/breaks
    // while held, tempo-matched to `targetBpm`.
    virtual void loadBreaks(const std::string& dir) = 0;
    virtual void breakPress(double targetBpm) = 0;
    virtual void breakSetTarget(double targetBpm) = 0;
    virtual void breakRelease() = 0;
    virtual void breakSlip(double beats) = 0; // 0 = return to normal break

    virtual void setVolume(int deck, float v) = 0;
    virtual void setTempo(int deck, double tempo) = 0;
    virtual void setEq(int deck, int band, float db) = 0;
    virtual void setFilter(int deck, float v) = 0;
    virtual void setReverb(int deck, float v) = 0;
    virtual void setDelay(int deck, float v) = 0;
    // Cheap atomic read for continuous control (avoids a full snapshot).
    virtual float filter(int deck) const = 0;

    // Match the tempo of `deckTo` to `deckFrom` using their BPMs.
    virtual void sync(int deckTo, int deckFrom) = 0;
    virtual void setSynced(int deck, bool on) = 0;

    virtual void  setCrossfader(float v) = 0;
    virtual float crossfader() const = 0;

    virtual void  setMasterGain(float v) = 0;
    virtual float masterGain() const = 0;
    // Master limiter gain (1.0 = no reduction, <1.0 = compressing over 0 dB).
    virtual float limiterReduction() const = 0;

    virtual DeckSnapshot deck(int index) const = 0;
    virtual const std::string& lastError() const = 0;
};

} // namespace dj
