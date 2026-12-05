#include "AudioFile.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace dj {

namespace {

#ifdef _WIN32
#define DJ_POPEN _popen
#define DJ_PCLOSE _pclose
#define DJ_POPEN_MODE "rb"
#else
#define DJ_POPEN popen
#define DJ_PCLOSE pclose
#define DJ_POPEN_MODE "r"  // glibc popen rejects "rb" (EINVAL)
#endif

// Decode any audio file the ffmpeg CLI understands into raw interleaved stereo
// f32 at projectRate, via a temp file.
bool decodeFfmpeg(const std::string& path, int projectRate, std::vector<float>& out,
                  long long& frames, std::string& error, double maxSeconds) {
    // Pipe ffmpeg's raw f32le output straight into memory (no big temp file),
    // so the track becomes playable faster. Run the decoder at a lower priority
    // so loading a new track cannot steal cycles from the audio callback.
    std::string cmd;
#ifndef _WIN32
    cmd = "nice -n 10 ";
#endif
    cmd += "ffmpeg -threads 2 -v error -nostdin -i \"";
    cmd += path;
    cmd += "\"";
    if (maxSeconds > 0.0) {
        char tb[32];
        std::snprintf(tb, sizeof tb, " -t %.3f", maxSeconds);
        cmd += tb;
    }
    cmd += " -f f32le -acodec pcm_f32le -ac 2 -ar ";
    cmd += std::to_string(projectRate);
    cmd += " -";

    FILE* pipe = DJ_POPEN(cmd.c_str(), DJ_POPEN_MODE);
    if (!pipe) { error = std::string("cannot run ffmpeg: ") + std::strerror(errno); return false; }

    // Read ffmpeg's f32le stream directly into the final float vector. The old
    // byte buffer + memcpy doubled peak memory for a whole track, which could
    // push the handheld into reclaim while another deck was playing.
    out.clear();
    {
        std::vector<float> chunk(1 << 14);
        size_t n = 0;
        while ((n = std::fread(chunk.data(), sizeof(float), chunk.size(), pipe)) > 0) {
            out.insert(out.end(), chunk.begin(), chunk.begin() + n);
        }
    }
    DJ_PCLOSE(pipe);

    if (out.size() < 8) { error = "no audio data (is ffmpeg on PATH?)"; return false; }
    frames = static_cast<long long>(out.size() / 2);
    if (frames <= 0) { error = "no audio data"; return false; }
    return true;
}

} // namespace

bool AudioFile::load(const std::string& path, int projectRate,
                     std::vector<float>& interleaved, long long& frameCount,
                     std::string& error, double maxSeconds) {
    std::vector<float> out;
    long long frames = 0;
    std::string err;
    if (!decodeFfmpeg(path, projectRate, out, frames, err, maxSeconds)) {
        error = err.empty() ? "decode failed" : err;
        return false;
    }
    interleaved.swap(out);
    frameCount = frames;
    return true;
}

void AudioFile::computePeaks(const std::vector<float>& interleaved, long long frames,
                             std::vector<WaveformPeak>& out, int buckets, int sampleRate) {
    if (buckets <= 0) return;
    out.assign(static_cast<size_t>(buckets), WaveformPeak{});
    if (frames <= 0) return;

    const double sr = sampleRate > 0 ? sampleRate : 48000.0;
    const double pi = 3.14159265358979323846;
    auto coef = [&](double f) { return 1.0 - std::exp(-2.0 * pi * f / sr); };
    const double aLow = coef(150.0);   // one-pole low/high split for band colouring
    const double aHigh = coef(4000.0);
    double lowState = 0.0;
    double lpHighState = 0.0;

    for (int b = 0; b < buckets; ++b) {
        long long s = static_cast<long long>(static_cast<double>(frames) * b / buckets);
        long long e = static_cast<long long>(static_cast<double>(frames) * (b + 1) / buckets);
        if (e <= s) e = s + 1;

        float lo = 0.0f, hi = 0.0f;
        double sumAll = 0.0, sumLow = 0.0, sumMid = 0.0, sumHigh = 0.0;
        long long cnt = 0;
        for (long long i = s; i < e && i < frames; ++i) {
            const double m = 0.5 * (interleaved[i * 2] + interleaved[i * 2 + 1]);
            lowState += aLow * (m - lowState);
            lpHighState += aHigh * (m - lpHighState);
            const double bandLow = lowState;
            const double bandHigh = m - lpHighState;
            const double bandMid = lpHighState - lowState;

            lo = std::min(lo, static_cast<float>(m));
            hi = std::max(hi, static_cast<float>(m));
            sumAll += m * m;
            sumLow += bandLow * bandLow;
            sumMid += bandMid * bandMid;
            sumHigh += bandHigh * bandHigh;
            ++cnt;
        }
        if (cnt <= 0) cnt = 1;
        auto rms = [&](double ss) {
            return static_cast<float>(std::min(1.0, std::sqrt(ss / static_cast<double>(cnt))));
        };
        WaveformPeak& p = out[static_cast<size_t>(b)];
        p.low = lo;
        p.high = hi;
        p.rms = rms(sumAll);
        p.bandLow = rms(sumLow);
        p.bandMid = rms(sumMid);
        p.bandHigh = rms(sumHigh);
    }
}

} // namespace dj
