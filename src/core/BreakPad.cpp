#include "BreakPad.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <regex>

#include "decode/AudioFile.h"

namespace dj {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isAudioExt(const std::string& ext) {
    static const char* kExts[] = {".wav", ".mp3", ".flac", ".ogg", ".opus",
                                  ".m4a", ".aac", ".aiff", ".aif", ".wma"};
    for (const char* e : kExts) if (ext == e) return true;
    return false;
}

} // namespace

namespace {

double findBpmInName(const std::string& lowerName) {
    static const std::regex bpmRe(
        R"((\d{2,3}(?:\.\d+)?)\s*[-_ ]*\s*bpm|bpm\s*[-_ ]*\s*(\d{2,3}(?:\.\d+)?))",
        std::regex::icase);
    std::smatch m;
    if (std::regex_search(lowerName, m, bpmRe)) {
        try {
            const double v = std::stod(m[1].matched ? m[1].str() : m[2].str());
            if (v >= 60.0 && v <= 220.0) return v;
        } catch (...) {
        }
    }
    static const std::regex numRe(R"((\d{2,3}(?:\.\d+)?))");
    for (std::sregex_iterator it(lowerName.begin(), lowerName.end(), numRe), end;
         it != end; ++it) {
        try {
            const double v = std::stod(it->str());
            if (v >= 60.0 && v <= 220.0) return v;
        } catch (...) {
        }
    }
    return 0.0;
}

} // namespace

double BreakPad::parseBpm(const std::string& path) {
    const std::filesystem::path p(path);

    // 1) the file name, 2) up to three parent folder names. This pack stores
    // BPM in folders such as "Drum Loops/Apache 165.5/Apache 01.wav".
    double v = findBpmInName(lower(p.filename().string()));
    if (v > 0.0) return v;
    std::filesystem::path dir = p.parent_path();
    for (int level = 0; level < 3 && !dir.empty(); ++level) {
        v = findBpmInName(lower(dir.filename().string()));
        if (v > 0.0) return v;
        dir = dir.parent_path();
    }
    return 170.0; // jungle default
}

bool BreakPad::loadDirectory(const std::string& dir) {
    entries_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        std::fprintf(stderr, "breaks: no folder at %s\n", dir.c_str());
        return false;
    }
    for (const auto& p : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (!p.is_regular_file()) continue;
        const std::string ext = lower(p.path().extension().string());
        if (!isAudioExt(ext)) continue;
        Entry e;
        e.path = p.path().string();
        e.bpm = parseBpm(e.path);
        entries_.push_back(std::move(e));
    }
    std::fprintf(stderr, "breaks: %zu files in %s\n", entries_.size(), dir.c_str());
    return !entries_.empty();
}

void BreakPad::press(double targetBpm) {
    held_.store(true);
    if (entries_.empty()) {
        loading_.store(false);
        std::fprintf(stderr, "breaks: press with no files\n");
        return;
    }
    loading_.store(true);

    std::uniform_int_distribution<int> dist(0, static_cast<int>(entries_.size()) - 1);
    int idx = dist(rng_);
    if (entries_.size() > 1 && idx == lastIndex_) idx = (idx + 1) % entries_.size();
    lastIndex_ = idx;
    const Entry entry = entries_[idx];

    std::vector<float> pcm;
    long long frames = 0;
    std::string err;
    if (!AudioFile::load(entry.path, 48000, pcm, frames, err)) {
        std::fprintf(stderr, "breaks: decode failed: %s\n", err.c_str());
        loading_.store(false);
        return;
    }
    if (frames < 1000) {
        loading_.store(false);
        return;
    }

    // Crossfade-loop: blend the tail into the head and shorten by the fade so
    // the wrap from the last sample back to the first is continuous.
    const int len = static_cast<int>(frames);
    const int xf = std::min(240, len / 8); // ~5 ms at 48 kHz
    const int newLen = len - xf;
    std::vector<float> loop(static_cast<size_t>(newLen) * 2, 0.0f);
    for (int i = 0; i < xf; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xf);
        for (int ch = 0; ch < 2; ++ch) {
            loop[i * 2 + ch] = pcm[i * 2 + ch] * a +
                               pcm[(len - xf + i) * 2 + ch] * (1.0f - a);
        }
    }
    for (int i = xf; i < newLen; ++i) {
        loop[i * 2] = pcm[i * 2];
        loop[i * 2 + 1] = pcm[i * 2 + 1];
    }

    if (!held_.load()) { // released while decoding
        loading_.store(false);
        return;
    }

    const double target = std::clamp(targetBpm, 40.0, 300.0);
    const double breakBpm = entry.bpm > 0.0 ? entry.bpm : 170.0;
    const double ratio = std::clamp(target / breakBpm, 0.5, 2.0);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        loop_ = std::make_shared<const std::vector<float>>(std::move(loop));
        loopFrames_ = newLen;
        ratio_ = ratio;
        readPos_ = 0.0;
        env_ = 0.0f;
        name_ = std::filesystem::path(entry.path).filename().string();
        bpm_ = breakBpm;
    }
    active_.store(true);
    loading_.store(false);
    std::fprintf(stderr, "breaks: %s  %.1f bpm -> %.0f (rate %.2fx)\n",
                 name_.c_str(), breakBpm, target, ratio);
}

void BreakPad::setTargetBpm(double targetBpm) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (bpm_ <= 0.0) return;
    ratio_ = std::clamp(std::clamp(targetBpm, 40.0, 300.0) / bpm_, 0.5, 2.0);
}

void BreakPad::release() {
    held_.store(false);
    loading_.store(false);
}

void BreakPad::process(float* out, int frames, float gain) {
    if (!active_.load(std::memory_order_relaxed)) return;

    std::shared_ptr<const std::vector<float>> loop;
    int len = 0;
    double ratio = 1.0, pos = 0.0;
    float env = 0.0f;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        loop = loop_;
        len = loopFrames_;
        ratio = ratio_;
        pos = readPos_;
        env = env_;
    }
    if (!loop || len < 2) {
        active_.store(false);
        return;
    }

    const bool held = held_.load(std::memory_order_relaxed);
    const float atk = 1.0f - std::exp(-1.0f / (0.005f * 48000.0f));
    const float rel = std::exp(-1.0f / (0.030f * 48000.0f));

    for (int i = 0; i < frames; ++i) {
        if (!active_.load(std::memory_order_relaxed)) break;
        if (held) env += (1.0f - env) * atk;
        else env *= rel;
        if (!held && env < 0.001f) {
            env = 0.0f;
            active_.store(false);
            break;
        }

        const int i0 = static_cast<int>(pos);
        const double frac = pos - i0;
        const int i1 = (i0 + 1 < len) ? i0 + 1 : 0;
        const float l = static_cast<float>((*loop)[i0 * 2] * (1.0 - frac) +
                                           (*loop)[i1 * 2] * frac);
        const float r = static_cast<float>((*loop)[i0 * 2 + 1] * (1.0 - frac) +
                                           (*loop)[i1 * 2 + 1] * frac);
        out[i * 2]     += l * env * gain;
        out[i * 2 + 1] += r * env * gain;

        pos += ratio;
        if (pos >= len) pos -= len;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        readPos_ = pos;
        env_ = env;
    }
}

} // namespace dj
