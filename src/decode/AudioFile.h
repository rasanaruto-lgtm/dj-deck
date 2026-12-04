#pragma once

#include <string>
#include <vector>

#include "core/AudioFormat.h"

namespace dj {

// Unified audio file loader: dispatches to WAV or MP3 based on the file header,
// returns interleaved stereo float at the project sample rate.
class AudioFile {
public:
    static bool load(const std::string& path, int projectRate,
                     std::vector<float>& interleaved, long long& frameCount,
                     std::string& error);

    static void computePeaks(const std::vector<float>& interleaved, long long frames,
                             std::vector<WaveformPeak>& out, int buckets, int sampleRate);
};

} // namespace dj
