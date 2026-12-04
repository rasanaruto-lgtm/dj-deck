#pragma once

#include <vector>

namespace dj {

// Pitch-preserving time stretcher (WSOLA: waveform-similarity overlap-add).
//
// Consumes an interleaved stereo source at `tempo`x the output rate while
// keeping the pitch unchanged. Output is produced in fixed grains that are
// windowed (Hann) and overlap-added; before each grain we search a small range
// of source offsets for the one whose waveform best continues the previous
// grain, which suppresses the phase/comb artefacts of plain overlap-add.
//
// The caller is expected to be the audio thread; reset() must be called from
// that same thread (Deck routes seeks through the audio thread).
class TimeStretcher {
public:
    void configure(int sampleRate);
    void reset(double startFrame);

    // Fill `frames` interleaved stereo frames into `out` from `src`
    // (interleaved stereo, `srcFrames` frames) at the given tempo (1.0 = normal).
    void process(const float* src, long long srcFrames, double tempo, float* out,
                 int frames);

    double positionFrames() const { return uiPos_; }
    bool ended() const { return ended_; }
    bool exhausted() const { return consumed_ >= produced_; }

private:
    long long chooseStart(const float* src, long long srcFrames);
    void addGrain(const float* src, long long a);

    int sr_ = 48000;
    int H_ = 960;   // synthesis hop (frames)
    int N_ = 1920;  // grain length (frames), N = 2H
    long long cap_ = 32768; // ring capacity (frames), power of two

    std::vector<float> win_;  // Hann window, length N_
    std::vector<float> ring_; // interleaved stereo accumulator, cap_ * 2
    std::vector<float> monoRef_; // precomputed mono reference grain
    std::vector<float> monoWin_; // precomputed mono search window

    long long produced_ = 0;  // total finalized output frames
    long long consumed_ = 0;  // total output frames delivered
    long long prevStart_ = -1; // source start of previous grain (for WSOLA)
    double nominal_ = 0.0;    // nominal next analysis position (source frames)
    double uiPos_ = 0.0;      // smooth source play position for the UI
    double tempo_ = 1.0;      // requested tempo
    double curTempo_ = 1.0;   // smoothed tempo actually used for the analysis hop
    bool started_ = false;
    bool primed_ = false;     // discard the first fade-in grain on entry
    bool ended_ = false;
};

} // namespace dj
