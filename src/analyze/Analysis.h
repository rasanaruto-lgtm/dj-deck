#pragma once

#include <string>

#include "core/BeatGrid.h"

namespace dj {

struct Analysis {
    double bpm = 0.0;
    std::string key; // e.g. "Am", "C#", "F#m"
    BeatGrid grid;
};

} // namespace dj
