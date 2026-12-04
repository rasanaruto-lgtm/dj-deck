#pragma once

#include "wav.h"

#include <string>
#include <vector>

struct BpmOptions {
    double min_bpm = 60.0;
    double max_bpm = 200.0;
    double max_analysis_seconds = 120.0;
    int target_sample_rate = 22050;
    int fft_size = 2048;
    int hop_size = 256;
    int bands = 48;
};

struct BpmResult {
    bool ok = false;
    std::string error;
    double bpm = 0.0;
    double bpm_half = 0.0;
    double bpm_double = 0.0;
    double first_beat_sec = 0.0;
    double downbeat_offset = 0.0;  // 0..3 beat index of the bar start
    double confidence = 0.0;
    double duration_sec = 0.0;
    double analysis_sec = 0.0;
    int sample_rate = 0;
    int channels = 0;
    std::vector<double> beats;
    std::vector<double> downbeats;
};

BpmResult analyze_bpm(const WavData& wav, const BpmOptions& options);
