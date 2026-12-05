#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "BreakPad.h"
#include "Deck.h"
#include "DubSiren.h"
#include "IAudioEngine.h"
#include "MasterLimiter.h"

namespace dj {

class Engine : public IAudioEngine {
public:
    explicit Engine(const AudioFormat& fmt);

    // Audio-thread entry point: mixes both decks through the crossfader into
    // `out` (interleaved stereo). Call from exactly one audio clock.
    void renderMaster(float* out, int frames);

    // IAudioEngine ---------------------------------------------------------
    bool loadTrack(int deck, const std::string& path) override;
    void togglePlay(int deck) override;
    void setPlaying(int deck, bool playing) override;
    void seek(int deck, double norm) override;
    void setLoop(int deck, double startSec, double endSec) override;
    void clearLoop(int deck) override;
    void setSlip(int deck, double startSec, double lenSec) override;
    void clearSlip(int deck) override;
    void cue(int deck) override;
    bool loadTrackQuiet(int deck, const std::string& path); // no error_ write (thread-safe)
    void cuePress(int deck) override;
    void cueRelease(int deck) override;
    void nudge(int deck, int dir) override;
    void scratch(int deck, int dir) override;
    void dubSiren(int deck, int dir, float intensity) override;
    void dubSirenRelease(int deck) override;
    void loadBreaks(const std::string& dir) override;
    void breakPress(double targetBpm) override;
    void breakSetTarget(double targetBpm) override;
    void breakRelease() override;
    void breakSlip(double beats) override;
    void setVolume(int deck, float v) override;
    void setTempo(int deck, double tempo) override;
    void setEq(int deck, int band, float db) override;
    void setFilter(int deck, float v) override;
    void setReverb(int deck, float v) override;
    void setDelay(int deck, float v) override;
    float filter(int deck) const override { return deckRef(deck).filter(); }
    void sync(int deckTo, int deckFrom) override;
    void setSynced(int deck, bool on) override;

    void  setCrossfader(float v) override;
    float crossfader() const override { return cross_.load(); }
    void  setMasterGain(float v) override;
    float masterGain() const override { return master_.load(); }
    float limiterReduction() const override { return limiterReduction_.load(); }

    DeckSnapshot deck(int index) const override;
    const std::string& lastError() const override { return error_; }

private:
    Deck& deckRef(int index);
    const Deck& deckRef(int index) const;

    AudioFormat fmt_;
    Deck a_;
    Deck b_;

    std::atomic<float> cross_{0.5f};  // 0 = deck A, 1 = deck B
    std::atomic<float> master_{0.9f};
    MasterLimiter limiter_;
    DubSiren dub_; // master voice, independent of deck A
    BreakPad breaks_; // master break pad, deck B UI
    std::atomic<float> limiterReduction_{1.0f};   // published to UI
    std::atomic<bool> syncedA_{false};
    std::atomic<bool> syncedB_{false};

    std::string error_;

    // Scratch buffers reused every block (preallocated; no alloc on audio path).
    std::vector<float> tmpA_;
    std::vector<float> tmpB_;
};

} // namespace dj
