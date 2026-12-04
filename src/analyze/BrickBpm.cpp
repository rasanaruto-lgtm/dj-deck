#include "BrickBpm.h"

#include <cmath>

#include "brickbpm/bpm.h"
#include "brickbpm/wav.h"

namespace dj {

Analysis detectBrickBpm(const std::vector<float>& stereo, long long frames, int sr) {
    Analysis out;
    if (frames <= 0 || sr <= 0) return out;

    WavData wav;
    wav.samples = stereo; // interleaved float
    wav.channels = 2;
    wav.sample_rate = sr;
    wav.bits_per_sample = 32;
    wav.format = 3; // IEEE float

    const BpmResult r = analyze_bpm(wav, BpmOptions{});
    if (!r.ok || r.bpm <= 0.0) return out;

    out.bpm = r.bpm;
    out.key.clear();

    BeatGrid g;
    g.bpm = r.bpm;
    g.beats = r.beats; // already a uniform grid at r.bpm from brick-cdj
    if (g.beats.empty()) return out;

    g.downbeat.assign(g.beats.size(), 0);
    if (!r.downbeats.empty()) {
        size_t di = 0;
        for (size_t i = 0; i < g.beats.size() && di < r.downbeats.size(); ++i) {
            if (std::fabs(g.beats[i] - r.downbeats[di]) < 0.15) {
                g.downbeat[i] = 1;
                ++di;
            }
        }
    } else {
        for (size_t i = 0; i < g.downbeat.size(); i += 4) g.downbeat[i] = 1;
    }
    out.grid = g;
    return out;
}

} // namespace dj
