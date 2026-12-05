#pragma once

#include <string>
#include <unordered_map>

#include "analyze/Analysis.h"

namespace dj {

// Persistent per-track analysis cache (BPM + beat grid) stored outside the
// port folder, so app updates do not wipe it. Keyed by the full track path and
// validated against the file's size/mtime.
class AnalysisCache {
public:
    static void configure(const std::string& dir);
    static std::string directory();

    static bool load(const std::string& trackPath, Analysis& out);
    static bool save(const std::string& trackPath, const Analysis& in);

    // Fill path -> BPM for the browser. Only validates cached entries that
    // still match the track file.
    static void loadBpmIndex(std::unordered_map<std::string, double>& out);
};

} // namespace dj
