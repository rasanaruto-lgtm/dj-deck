#pragma once

namespace dj {

// The one and only internal sample format. Everything upstream (decoders) is
// converted to this, and everything downstream (sinks) is rendered from it.
struct AudioFormat {
    int sampleRate = 48000;
    int channels   = 2;
};

// Per-bucket waveform summary, Mixxx-style: min/max envelope plus RMS and
// low/mid/high band levels (0..1) used to colour the waveform.
struct WaveformPeak {
    float low  = 0.0f;
    float high = 0.0f;
    float rms  = 0.0f;
    float bandLow  = 0.0f;
    float bandMid  = 0.0f;
    float bandHigh = 0.0f;
};

} // namespace dj
