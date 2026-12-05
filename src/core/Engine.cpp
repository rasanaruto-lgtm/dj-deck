#include "Engine.h"

#include <algorithm>
#include <cmath>

namespace dj {

namespace {
constexpr int kMaxBlock = 4096; // frames of scratch per deck
}

Engine::Engine(const AudioFormat& fmt)
    : fmt_(fmt), a_(fmt.sampleRate), b_(fmt.sampleRate) {
    tmpA_.resize(kMaxBlock * 2);
    tmpB_.resize(kMaxBlock * 2);
    limiter_.configure(fmt.sampleRate);
    dub_.configure(fmt.sampleRate);
}

void Engine::loadBreaks(const std::string& dir) { breaks_.loadDirectory(dir); }
void Engine::breakPress(double targetBpm) { breaks_.press(targetBpm); }
void Engine::breakSetTarget(double targetBpm) { breaks_.setTargetBpm(targetBpm); }
void Engine::breakRelease() { breaks_.release(); }
void Engine::breakSlip(double beats) { breaks_.setSlip(beats); }

Deck& Engine::deckRef(int index) { return index == 0 ? a_ : b_; }
const Deck& Engine::deckRef(int index) const { return index == 0 ? a_ : b_; }

void Engine::renderMaster(float* out, int frames) {
    frames = std::min(frames, kMaxBlock);

    a_.process(tmpA_.data(), frames);
    b_.process(tmpB_.data(), frames);

    const float c = std::clamp(cross_.load(), 0.0f, 1.0f);
    // Equal-power crossfade.
    const float gA = std::cos(c * 0.5f * static_cast<float>(kPi));
    const float gB = std::sin(c * 0.5f * static_cast<float>(kPi));
    const float m  = master_.load();

    // Mix both decks, then add the dub siren on the master bus. The siren is
    // independent of deck A's fader and the crossfader; master gain and the
    // limiter still apply.
    for (int i = 0; i < frames; ++i) {
        out[i * 2]     = tmpA_[i * 2]     * gA + tmpB_[i * 2]     * gB;
        out[i * 2 + 1] = tmpA_[i * 2 + 1] * gA + tmpB_[i * 2 + 1] * gB;
    }
    // Performance voices follow the loudest deck fader (at least unity) so
    // they stay audible and never sit quieter than the track.
    const float faderMax = std::max(a_.volume(), b_.volume());
    const float fxGain = std::max(1.0f, faderMax);
    dub_.process(out, frames, fxGain);
    breaks_.process(out, frames, fxGain);
    for (int i = 0; i < frames; ++i) {
        out[i * 2]     *= m;
        out[i * 2 + 1] *= m;
    }

    // Zero-latency three-band limiter: per-band control avoids bass pumping,
    // and the final stage guarantees no sample leaves above 0 dBFS.
    float reduction = 1.0f;
    limiter_.process(out, frames, reduction);
    limiterReduction_.store(reduction);
}

bool Engine::loadTrack(int deck, const std::string& path) {
    std::string err;
    if (!deckRef(deck).load(path, err)) {
        error_ = "deck " + std::to_string(deck + 1) + ": " + err;
        return false;
    }
    error_.clear();
    return true;
}

bool Engine::loadTrackQuiet(int deck, const std::string& path) {
    std::string err;
    return deckRef(deck).load(path, err);
}

void Engine::togglePlay(int deck) { deckRef(deck).togglePlay(); }
void Engine::setPlaying(int deck, bool playing) { deckRef(deck).setPlaying(playing); }
void Engine::seek(int deck, double norm) { deckRef(deck).seekNorm(norm); }
void Engine::setLoop(int deck, double startSec, double endSec) {
    deckRef(deck).setLoop(startSec, endSec);
}
void Engine::clearLoop(int deck) { deckRef(deck).clearLoop(); }
void Engine::setSlip(int deck, double startSec, double lenSec) {
    deckRef(deck).setSlip(startSec, lenSec);
}
void Engine::clearSlip(int deck) { deckRef(deck).clearSlip(); }
void Engine::cue(int deck) { deckRef(deck).cue(); }
void Engine::cuePress(int deck) { deckRef(deck).cuePress(); }
void Engine::cueRelease(int deck) { deckRef(deck).cueRelease(); }
void Engine::nudge(int deck, int dir) { deckRef(deck).setNudge(dir); }
void Engine::scratch(int deck, int dir) { deckRef(deck).triggerScratch(dir); }
void Engine::dubSiren(int deck, int dir, float intensity) {
    if (deck != 0) return; // one master dub siren for now
    dub_.setGate(true);
    dub_.setDirection(dir);
    dub_.setIntensity(intensity);
}
void Engine::dubSirenRelease(int deck) {
    if (deck != 0) return;
    dub_.setGate(false);
}
void Engine::setVolume(int deck, float v) { deckRef(deck).setVolume(v); }
void Engine::setTempo(int deck, double tempo) { deckRef(deck).setTempo(tempo); }
void Engine::setEq(int deck, int band, float db) { deckRef(deck).setEq(band, db); }
void Engine::setFilter(int deck, float v) { deckRef(deck).setFilter(v); }
void Engine::setReverb(int deck, float v) { deckRef(deck).setReverb(v); }
void Engine::setDelay(int deck, float v) { deckRef(deck).setDelay(v); }

void Engine::sync(int deckTo, int deckFrom) {
    if (deckTo == deckFrom) return;
    const DeckSnapshot f = deck(deckFrom);
    const DeckSnapshot t = deck(deckTo);
    if (f.bpm <= 0.0 || t.bpm <= 0.0) return;

    double effFrom = f.bpm * f.tempo; // effective BPM of the reference deck
    if (effFrom <= 0.0) return;

    // Fold the leader's tempo by octaves (x2 / /2) to the one nearest the
    // follower's own BPM. This fixes half/double-time detection: e.g. a leader
    // detected at 70 matched to a 145 follower becomes 140, not 70.
    double ratio = effFrom / t.bpm;
    while (ratio < 0.70710678) { effFrom *= 2.0; ratio *= 2.0; }
    while (ratio >= 1.41421356) { effFrom /= 2.0; ratio /= 2.0; }

    // Tempo sync: match the playback rate so effective BPMs are equal. The
    // playhead stays exactly where it is (no seek); beats are aligned by the
    // user with jog nudge, so the synced BPM is always exactly the leader's.
    const double rate = effFrom / t.bpm;
    deckRef(deckTo).setTempo(rate);
}

void Engine::setCrossfader(float v) { cross_.store(std::clamp(v, 0.0f, 1.0f)); }
void Engine::setMasterGain(float v) { master_.store(std::clamp(v, 0.0f, 1.5f)); }

void Engine::setSynced(int deck, bool on) {
    (deck == 0 ? syncedA_ : syncedB_).store(on);
}

DeckSnapshot Engine::deck(int index) const {
    DeckSnapshot s = deckRef(index).snapshot();
    s.synced = (index == 0 ? syncedA_ : syncedB_).load();
    if (index == 0) {
        s.dubActive = dub_.sounding();
        s.dubDir = dub_.liveDir();
    }
    if (index == 1) {
        s.breakActive = breaks_.active();
        s.breakLoading = breaks_.loading();
        s.breakCount = breaks_.count();
        s.breakBpm = breaks_.targetBpm();
        s.breakName = breaks_.name();
    }
    return s;
}

} // namespace dj
