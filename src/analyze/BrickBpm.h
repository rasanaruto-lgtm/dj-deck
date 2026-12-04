#pragma once

#include <vector>

#include "Analysis.h"

namespace dj {

// BPM/beat detector lifted from brick-cdj (src/bpm.cpp): spectral-flux onsets ->
// comb/phase tempo search -> uniform beat grid + downbeats.
Analysis detectBrickBpm(const std::vector<float>& interleavedStereo, long long frames,
                        int sampleRate);

} // namespace dj
