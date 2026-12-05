#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace dj {

// In-app screen+audio recorder.
//
// Video: the UI thread hands rendered RGBA frames to an ffmpeg child through a
// pipe (MPEG-4 in a temporary AVI). Audio: the audio callback writes raw s16le
// PCM to a temporary file. On stop, the two are muxed into an MP4 with ffmpeg.
// Nothing here touches the deck/crossfader path; it just records the master.
class Recorder {
public:
    Recorder() = default;
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    bool start(const std::string& path, int width, int height, int outWidth,
               int outHeight, int fps, int sampleRate, int channels);
    void stop();
    bool active() const { return active_.load(std::memory_order_relaxed); }
    const std::string& lastPath() const { return lastPath_; }

    // Audio thread. `interleaved` is float stereo at the configured rate.
    void pushAudio(const float* interleaved, int frames);

    // UI thread. `rgba` is width*height*4 bytes (row pitch may differ).
    void pushFrame(const unsigned char* rgba, int width, int height, int pitch);

private:
    void closeFiles();

    std::atomic<bool> active_{false};
    std::mutex audioMutex_;
    FILE* audio_ = nullptr;
    FILE* video_ = nullptr;

    int width_ = 0, height_ = 0, outW_ = 0, outH_ = 0, fps_ = 24;
    int sampleRate_ = 48000, channels_ = 2;
    std::string outPath_, vidPath_, audPath_;
    std::string lastPath_;
    std::vector<int16_t> pcm_;
    std::atomic<uint64_t> audioFrames_{0};
    std::atomic<uint64_t> videoFrames_{0};
    std::chrono::steady_clock::time_point startTime_;
};

} // namespace dj
