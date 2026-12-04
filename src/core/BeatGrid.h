#pragma once

#include <vector>

namespace dj {

// Result of offline track analysis, in project sample-rate seconds.
struct BeatGrid {
    double bpm = 0.0;
    std::vector<double> beats;  // beat times in seconds
    int downbeatOffset = 0;     // index into `beats` of the first downbeat
    std::vector<unsigned char> downbeat; // parallel to `beats`; 1 = downbeat
};

} // namespace dj
