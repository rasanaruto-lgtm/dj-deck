#pragma once

#include <algorithm>
#include <vector>

namespace dj {

// Beats shown across the waveform width. Beat-scaled so that beatmatched decks
// (same effective BPM) show identical beat spacing and scroll speed, regardless
// of their source BPM / tempo.
constexpr int kBeatsVisible = 16;

inline double beatPeriodSeconds(double bpm, const std::vector<double>& beats) {
    // Must match the BPM used for tempo/sync (which is 60/least-squares period).
    // Using the median of intervals here instead caused decks with the same
    // effective BPM to scroll at different speeds on real (non-uniform) beats.
    (void)beats;
    if (bpm > 0.0) return 60.0 / bpm;
    return 0.5;
}

inline double windowSecondsForBeat(double beatPeriod) {
    return kBeatsVisible * beatPeriod;
}

// Shared real-time waveform scale: pixels per real second is constant for every
// deck, so beat spacing on screen depends only on the *effective* BPM. Two
// beatmatched decks therefore line up, while different tempos visibly diverge.
constexpr double kScrollPxPerSec =
    640.0 * 128.0 / (static_cast<double>(kBeatsVisible) * 60.0);
inline double pxPerAudioSecond(double tempo) {
    return kScrollPxPerSec / (tempo > 1e-6 ? tempo : 1.0);
}

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

// Everything below the fixed watch bar (y >= 206). Deck A is the left panel,
// deck B the right panel; both use identical internal geometry.
struct DeckLayout {
    Rect wave;        // this deck's half of the fixed waveform strip (0..160)
    Rect cell[4];     // 0 LOW, 1 MID, 2 HIGH, 3 FILTER metric cells
    Rect volFader;    // bipolar volume fader (spans two grid rows)
    Rect footer[3];   // three empty grid blocks in the bottom row
};

struct Layout {
    DeckLayout deck[2];
    Rect barSync[2];  // SYNC hit-areas inside the watch bar (computed each frame)
    Rect waveStrip;   // whole edge-to-edge waveform strip
    Rect meter;       // master output level meter
    Rect error;       // error / status line at the bottom
};

Layout computeLayout();

} // namespace dj
