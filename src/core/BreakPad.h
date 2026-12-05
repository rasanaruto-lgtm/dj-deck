#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace dj {

// Break pad: holds a folder of jungle breaks and plays a random one, looped and
// tempo-matched, while the pad is held. BPM comes from the filename or a parent
// folder name (e.g. "Drum Loops/Apache 165.5/...").
//
// WAV breaks are decoded by a small native reader (no ffmpeg subprocess), and a
// background worker pre-decodes one random break so pressing the pad is instant.
class BreakPad {
public:
    BreakPad() = default;
    ~BreakPad();
    BreakPad(const BreakPad&) = delete;
    BreakPad& operator=(const BreakPad&) = delete;

    bool loadDirectory(const std::string& dir);
    int count() const { return static_cast<int>(entries_.size()); }

    void press(double targetBpm);
    void setTargetBpm(double targetBpm);
    void release();
    void setSlip(double beats); // slip-roll the break; 0 returns to live
    void process(float* out, int frames, float gain);

    bool active() const { return active_.load(std::memory_order_relaxed); }
    bool loading() const { return loading_.load(std::memory_order_relaxed); }
    std::string name() const { return name_; }
    double bpm() const { return bpm_; }
    // The tempo actually playing (source break BPM x current stretch ratio).
    double targetBpm() const;

private:
    struct Entry {
        std::string path;
        double bpm = 170.0;
    };
    struct Prepared {
        std::shared_ptr<const std::vector<float>> loop;
        int frames = 0;
        double bpm = 170.0;
        std::string name;
    };

    static double parseBpm(const std::string& path);
    Prepared prepareRandom();
    void workerLoop();
    void startWorker();
    void stopWorker();

    std::vector<Entry> entries_;

    std::mt19937 rng_{std::random_device{}()};
    std::mutex pickMutex_;
    int lastIndex_ = -1;

    // Loop state shared with the audio thread.
    mutable std::mutex mutex_;
    std::shared_ptr<const std::vector<float>> loop_;
    int loopFrames_ = 0;
    double ratio_ = 1.0;
    double readPos_ = 0.0;
    float env_ = 0.0f;
    std::atomic<double> slipBeats_{0.0};
    bool   slipOn_ = false;
    double slipStart_ = 0.0;
    double slipLen_ = 0.0;
    double slipBeatsCur_ = 0.0;

    // UI-thread only (the Engine snapshot reads these on the UI thread).
    std::string name_;
    double bpm_ = 0.0;

    std::atomic<bool> active_{false};
    std::atomic<bool> loading_{false};
    std::atomic<bool> held_{false};

    std::thread worker_;
    std::condition_variable prepCv_;
    std::mutex prepMutex_;
    std::shared_ptr<const Prepared> prepared_;
    bool needPrep_ = false;
    std::atomic<bool> workerStop_{false};
};

} // namespace dj
