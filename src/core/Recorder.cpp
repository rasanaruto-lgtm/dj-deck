#include "Recorder.h"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace dj {

namespace {

std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

bool fileNonEmpty(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fclose(f);
    return n > 0;
}

} // namespace

Recorder::~Recorder() { stop(); }

bool Recorder::start(const std::string& path, int width, int height, int outWidth,
                     int outHeight, int fps, int sampleRate, int channels) {
    if (active_.load()) stop();
    if (path.empty() || width <= 0 || height <= 0 || outWidth <= 0 ||
        outHeight <= 0 || fps <= 0 || sampleRate <= 0 || channels <= 0) {
        return false;
    }

    width_ = width;
    height_ = height;
    outW_ = outWidth;
    outH_ = outHeight;
    fps_ = fps;
    sampleRate_ = sampleRate;
    channels_ = channels;
    outPath_ = path;
    vidPath_ = path + ".tmp.avi";
    audPath_ = path + ".tmp.pcm";
    lastPath_.clear();
    audioFrames_.store(0);
    videoFrames_.store(0);
    startTime_ = std::chrono::steady_clock::now();

    std::remove(vidPath_.c_str());
    std::remove(audPath_.c_str());

    audio_ = std::fopen(audPath_.c_str(), "wb");
    if (!audio_) {
        std::fprintf(stderr, "recorder: cannot open %s\n", audPath_.c_str());
        return false;
    }
    std::setvbuf(audio_, nullptr, _IOFBF, 1 << 16);
    pcm_.assign(static_cast<size_t>(16384) * channels_, 0);

    // A dead encoder child must not kill the app on the next fwrite().
    std::signal(SIGPIPE, SIG_IGN);

    std::string cmd =
        "ffmpeg -hide_banner -loglevel error -y"
        " -f rawvideo -pix_fmt rgba -s " + std::to_string(width_) + "x" +
        std::to_string(height_) + " -r " + std::to_string(fps_) + " -i pipe:0 -an";
    if (outW_ != width_ || outH_ != height_) {
        cmd += " -vf scale=" + std::to_string(outW_) + ":" + std::to_string(outH_) +
               ":flags=neighbor";
    }
    cmd += " -c:v mpeg4 -q:v 6 -threads 2 -pix_fmt yuv420p -f avi " +
           shellQuote(vidPath_);
    std::fprintf(stderr, "recorder: %s\n", cmd.c_str());
    video_ = popen(cmd.c_str(), "w");
    if (!video_) {
        std::fprintf(stderr, "recorder: could not start ffmpeg\n");
        std::fclose(audio_);
        audio_ = nullptr;
        std::remove(audPath_.c_str());
        return false;
    }
    std::setvbuf(video_, nullptr, _IOFBF, 1 << 20);

    active_.store(true, std::memory_order_relaxed);
    std::fprintf(stderr, "recorder: started -> %s\n", outPath_.c_str());
    return true;
}

void Recorder::pushAudio(const float* interleaved, int frames) {
    if (!active_.load(std::memory_order_relaxed) || !interleaved || frames <= 0)
        return;
    const int n = frames * channels_;
    if (static_cast<int>(pcm_.size()) < n) pcm_.resize(n);
    for (int i = 0; i < n; ++i) {
        float s = interleaved[i];
        if (s > 1.0f) s = 1.0f;
        else if (s < -1.0f) s = -1.0f;
        pcm_[i] = static_cast<int16_t>(std::lrintf(s * 32767.0f));
    }
    std::lock_guard<std::mutex> lock(audioMutex_);
    if (audio_) {
        std::fwrite(pcm_.data(), sizeof(int16_t), n, audio_);
        audioFrames_.fetch_add(static_cast<uint64_t>(frames));
    }
}

void Recorder::pushFrame(const unsigned char* rgba, int width, int height,
                         int pitch) {
    if (!active_.load(std::memory_order_relaxed) || !video_ || !rgba) return;
    if (width != width_ || height != height_) return;
    const size_t row = static_cast<size_t>(width_) * 4;
    if (pitch == static_cast<int>(row)) {
        std::fwrite(rgba, 1, row * height_, video_);
    } else {
        for (int y = 0; y < height_; ++y)
            std::fwrite(rgba + static_cast<size_t>(y) * pitch, 1, row, video_);
    }
    videoFrames_.fetch_add(1);
}

void Recorder::closeFiles() {
    {
        std::lock_guard<std::mutex> lock(audioMutex_);
        if (audio_) {
            std::fflush(audio_);
            std::fclose(audio_);
            audio_ = nullptr;
        }
    }
    if (video_) {
        pclose(video_);
        video_ = nullptr;
    }
}

void Recorder::stop() {
    if (!active_.exchange(false)) return;
    closeFiles();

    if (!fileNonEmpty(vidPath_)) {
        std::fprintf(stderr, "recorder: no video written\n");
        std::remove(vidPath_.c_str());
        std::remove(audPath_.c_str());
        return;
    }

    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - startTime_).count();
    std::fprintf(stderr,
                 "recorder: stopped after %lld ms; audio=%llu frames (%.2fs), "
                 "video=%llu frames (%.2fs)\n",
                 static_cast<long long>(elapsedMs),
                 static_cast<unsigned long long>(audioFrames_.load()),
                 static_cast<double>(audioFrames_.load()) / sampleRate_,
                 static_cast<unsigned long long>(videoFrames_.load()),
                 static_cast<double>(videoFrames_.load()) / fps_);

    const bool hasAudio = fileNonEmpty(audPath_);
    std::string cmd =
        "ffmpeg -hide_banner -loglevel error -y -i " + shellQuote(vidPath_);
    if (hasAudio) {
        cmd += " -f s16le -ar " + std::to_string(sampleRate_) + " -ac " +
               std::to_string(channels_) + " -i " + shellQuote(audPath_);
    }
    cmd += " -c:v copy";
    if (hasAudio) cmd += " -c:a aac -b:a 160k";
    else cmd += " -an";
    cmd += " -shortest -movflags +faststart -f mp4 " + shellQuote(outPath_);

    std::fprintf(stderr, "recorder: mux -> %s\n", outPath_.c_str());
    const int rc = std::system(cmd.c_str());
    if (rc == 0 && fileNonEmpty(outPath_)) {
        lastPath_ = outPath_;
        std::remove(vidPath_.c_str());
        std::remove(audPath_.c_str());
        std::fprintf(stderr, "recorder: saved %s\n", outPath_.c_str());
    } else {
        std::fprintf(stderr, "recorder: mux failed (%d); keeping temp files\n", rc);
    }
}

} // namespace dj
