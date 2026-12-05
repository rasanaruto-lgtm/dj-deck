#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace dj {

// Break pad: holds a folder of jungle breaks and plays a random one, looped and
// tempo-matched, while the pad is held. BPM comes from the filename (e.g.
// "170bpm_break.wav", "break_174_bpm.wav", "LTJ_165") with a 170 BPM fallback.
// Playback is varispeed pitch/tempo (like pitching a break on a turntable);
// the loop seam is crossfaded.
class BreakPad {
public:
    bool loadDirectory(const std::string& dir);
    int count() const { return static_cast<int>(entries_.size()); }

    // UI thread: press decodes the chosen break synchronously, then swaps the
    // loop in. Release fades out.
    void press(double targetBpm);
    void setTargetBpm(double targetBpm);
    void release();

    // Audio thread: add the held break into interleaved stereo `out`.
    void process(float* out, int frames, float gain);

    bool active() const { return active_.load(std::memory_order_relaxed); }
    bool loading() const { return loading_.load(std::memory_order_relaxed); }
    std::string name() const { return name_; }
    double bpm() const { return bpm_; }

private:
    struct Entry {
        std::string path;
        double bpm = 170.0;
    };

    static double parseBpm(const std::string& path);

    std::vector<Entry> entries_;
    std::mt19937 rng_{std::random_device{}()};
    int lastIndex_ = -1;

    // Loop state shared with the audio thread.
    mutable std::mutex mutex_;
    std::shared_ptr<const std::vector<float>> loop_;
    int loopFrames_ = 0;
    double ratio_ = 1.0;
    double readPos_ = 0.0;
    float env_ = 0.0f;

    // UI-thread only (the Engine snapshot reads these on the UI thread).
    std::string name_;
    double bpm_ = 0.0;

    std::atomic<bool> active_{false};
    std::atomic<bool> loading_{false};
    std::atomic<bool> held_{false};
};

} // namespace dj
