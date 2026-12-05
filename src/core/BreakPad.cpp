#include "BreakPad.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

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

// Find a plausible BPM in a name: the first number in [60, 220].
double findBpmInName(const std::string& lowerName) {
    const size_t n = lowerName.size();
    for (size_t i = 0; i < n;) {
        if (std::isdigit(static_cast<unsigned char>(lowerName[i]))) {
            size_t j = i;
            while (j < n && std::isdigit(static_cast<unsigned char>(lowerName[j]))) ++j;
            if (j < n && lowerName[j] == '.' && j + 1 < n &&
                std::isdigit(static_cast<unsigned char>(lowerName[j + 1]))) {
                ++j;
                while (j < n && std::isdigit(static_cast<unsigned char>(lowerName[j]))) ++j;
            }
            try {
                const double v = std::stod(lowerName.substr(i, j - i));
                if (v >= 60.0 && v <= 220.0) return v;
            } catch (...) {
            }
            i = j;
        } else {
            ++i;
        }
    }
    return 0.0;
}

// Fast path for the sample pack: PCM16 WAV, mono/stereo, any rate -> 48 kHz
// stereo float. Everything else falls back to ffmpeg in the background worker.
bool loadWav16(const std::string& path, int outRate,
               std::vector<float>& out, long long& frames) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    char hdr[12];
    if (!f.read(hdr, 12) || std::memcmp(hdr, "RIFF", 4) != 0 ||
        std::memcmp(hdr + 8, "WAVE", 4) != 0) {
        return false;
    }

    uint16_t fmt = 0, channels = 0, bits = 0;
    uint32_t rate = 0, dataSize = 0;
    std::streamoff dataOff = 0;

    char id[4];
    uint32_t sz = 0;
    while (f.read(id, 4) && f.read(reinterpret_cast<char*>(&sz), 4)) {
        const std::streamoff dataStart = static_cast<std::streamoff>(f.tellg());
        if (std::memcmp(id, "fmt ", 4) == 0) {
            if (sz < 16) return false;
            uint16_t af = 0, block = 0, bps = 0;
            uint32_t sr = 0, br = 0;
            f.read(reinterpret_cast<char*>(&af), 2);
            f.read(reinterpret_cast<char*>(&channels), 2);
            f.read(reinterpret_cast<char*>(&sr), 4);
            f.read(reinterpret_cast<char*>(&br), 4);
            f.read(reinterpret_cast<char*>(&block), 2);
            f.read(reinterpret_cast<char*>(&bps), 2);
            fmt = af; rate = sr; bits = bps;
        } else if (std::memcmp(id, "data", 4) == 0) {
            dataOff = dataStart;
            dataSize = sz;
            break;
        }
        f.seekg(dataStart + static_cast<std::streamoff>(sz) + (sz & 1));
    }

    if (fmt != 1 || bits != 16 || (channels != 1 && channels != 2) ||
        rate == 0 || dataSize < 4 || dataSize > (1u << 30)) {
        return false;
    }

    std::vector<int16_t> pcm(dataSize / 2);
    f.clear();
    f.seekg(dataOff);
    f.read(reinterpret_cast<char*>(pcm.data()), dataSize);
    const long long got = static_cast<long long>(f.gcount()) / 2;
    const long long srcFrames = got / channels;
    if (srcFrames < 2) return false;

    const double step = static_cast<double>(rate) / static_cast<double>(outRate);
    const long long outFrames = static_cast<long long>(srcFrames / step);
    out.resize(static_cast<size_t>(outFrames) * 2);

    for (long long i = 0; i < outFrames; ++i) {
        const double pos = i * step;
        long long i0 = static_cast<long long>(pos);
        if (i0 >= srcFrames - 1) i0 = srcFrames - 1;
        const double frac = pos - i0;
        const long long i1 = (i0 + 1 < srcFrames) ? i0 + 1 : i0;
        const float l0 = pcm[i0 * channels] / 32768.0f;
        const float l1 = pcm[i1 * channels] / 32768.0f;
        out[i * 2] = l0 + (l1 - l0) * static_cast<float>(frac);
        if (channels == 1) {
            out[i * 2 + 1] = out[i * 2];
        } else {
            const float r0 = pcm[i0 * channels + 1] / 32768.0f;
            const float r1 = pcm[i1 * channels + 1] / 32768.0f;
            out[i * 2 + 1] = r0 + (r1 - r0) * static_cast<float>(frac);
        }
    }
    frames = outFrames;
    return true;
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
    return 170.0;
}

BreakPad::~BreakPad() { stopWorker(); }

void BreakPad::startWorker() {
    if (worker_.joinable()) return;
    workerStop_.store(false);
    {
        std::lock_guard<std::mutex> lock(prepMutex_);
        needPrep_ = true;
        prepared_.reset();
    }
    worker_ = std::thread([this] { workerLoop(); });
}

void BreakPad::stopWorker() {
    {
        std::lock_guard<std::mutex> lock(prepMutex_);
        workerStop_.store(true);
        needPrep_ = false;
    }
    prepCv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool BreakPad::loadDirectory(const std::string& dir) {
    stopWorker();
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
    if (!entries_.empty()) startWorker();
    return !entries_.empty();
}

BreakPad::Prepared BreakPad::prepareRandom() {
    Prepared p;
    if (entries_.empty()) return p;

    int idx = 0;
    {
        std::lock_guard<std::mutex> lock(pickMutex_);
        std::uniform_int_distribution<int> dist(0, static_cast<int>(entries_.size()) - 1);
        idx = dist(rng_);
        if (entries_.size() > 1 && idx == lastIndex_) idx = (idx + 1) % entries_.size();
        lastIndex_ = idx;
    }
    const Entry entry = entries_[idx];

    std::vector<float> pcm;
    long long frames = 0;
    if (!loadWav16(entry.path, 48000, pcm, frames)) {
        std::string err;
        if (!AudioFile::load(entry.path, 48000, pcm, frames, err)) {
            std::fprintf(stderr, "breaks: decode failed: %s\n", err.c_str());
            return p;
        }
    }
    if (frames < 1000) return p;

    // Crossfade-loop: blend the tail into the head and shorten by the fade so
    // the wrap from the last sample back to the first is continuous.
    const int len = static_cast<int>(frames);
    const int xf = std::min(240, len / 8); // ~5 ms at 48 kHz
    const int newLen = len - xf;
    std::vector<float> loop(static_cast<size_t>(newLen) * 2, 0.0f);
    for (int i = 0; i < xf; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xf);
        loop[i * 2] = pcm[i * 2] * a + pcm[(len - xf + i) * 2] * (1.0f - a);
        loop[i * 2 + 1] = pcm[i * 2 + 1] * a +
                          pcm[(len - xf + i) * 2 + 1] * (1.0f - a);
    }
    for (int i = xf; i < newLen; ++i) {
        loop[i * 2] = pcm[i * 2];
        loop[i * 2 + 1] = pcm[i * 2 + 1];
    }

    p.loop = std::make_shared<const std::vector<float>>(std::move(loop));
    p.frames = newLen;
    p.bpm = entry.bpm > 0.0 ? entry.bpm : 170.0;
    p.name = std::filesystem::path(entry.path).filename().string();
    return p;
}

void BreakPad::workerLoop() {
    while (true) {
        {
            std::unique_lock<std::mutex> lock(prepMutex_);
            prepCv_.wait(lock, [this] {
                return workerStop_.load() || needPrep_;
            });
            if (workerStop_.load()) return;
            needPrep_ = false;
        }

        Prepared p = prepareRandom();
        if (workerStop_.load()) return;

        if (p.loop) {
            auto sp = std::make_shared<const Prepared>(std::move(p));
            std::lock_guard<std::mutex> lock(prepMutex_);
            if (!prepared_) prepared_ = sp;
        }
    }
}

void BreakPad::press(double targetBpm) {
    held_.store(true);
    if (entries_.empty()) {
        loading_.store(false);
        std::fprintf(stderr, "breaks: press with no files\n");
        return;
    }

    std::shared_ptr<const Prepared> p;
    {
        std::lock_guard<std::mutex> lock(prepMutex_);
        p = prepared_;
        prepared_.reset();
        needPrep_ = true;
    }
    prepCv_.notify_one();

    if (!p || !p->loop) {
        // Should only happen if R3 is hit before the first prefetch finishes.
        // The native WAV path keeps this to a few tens of milliseconds.
        Prepared fresh = prepareRandom();
        if (!fresh.loop) {
            loading_.store(false);
            return;
        }
        p = std::make_shared<const Prepared>(std::move(fresh));
    }

    const double target = std::clamp(targetBpm, 40.0, 300.0);
    const double breakBpm = p->bpm > 0.0 ? p->bpm : 170.0;
    const double ratio = std::clamp(target / breakBpm, 0.5, 2.0);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        loop_ = p->loop;
        loopFrames_ = p->frames;
        ratio_ = ratio;
        readPos_ = 0.0;
        env_ = 0.0f;
        name_ = p->name;
        bpm_ = breakBpm;
    }
    slipBeats_.store(0.0, std::memory_order_relaxed);
    slipOn_ = false;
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

double BreakPad::targetBpm() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return bpm_ > 0.0 ? ratio_ * bpm_ : bpm_;
}

void BreakPad::release() {
    held_.store(false);
    loading_.store(false);
    slipBeats_.store(0.0, std::memory_order_relaxed);
}

void BreakPad::setSlip(double beats) {
    slipBeats_.store(std::max(0.0, beats), std::memory_order_relaxed);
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
    const double sb = slipBeats_.load(std::memory_order_relaxed);
    const double srcBpm = bpm_ > 1.0 ? bpm_ : 120.0;
    if (sb > 0.0) {
        if (!slipOn_ || sb != slipBeatsCur_) {
            slipStart_ = pos;
            slipLen_ = sb * 60.0 / srcBpm * 48000.0;
            if (slipLen_ > static_cast<double>(len) - slipStart_)
                slipLen_ = static_cast<double>(len) - slipStart_;
            if (slipLen_ < 8.0) slipLen_ = 8.0;
            slipBeatsCur_ = sb;
            slipOn_ = true;
        }
    } else {
        slipOn_ = false;
    }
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

        double rp = pos;
        if (slipOn_ && slipLen_ > 1.0) {
            double d = pos - slipStart_;
            if (d < 0.0) d = 0.0;
            rp = slipStart_ + std::fmod(d, slipLen_);
        }
        int i0 = static_cast<int>(rp);
        if (i0 < 0) i0 = 0;
        if (i0 >= len) i0 = len - 1;
        const double frac = rp - i0;
        const int i1 = (i0 + 1 < len) ? i0 + 1 : 0;
        const float l = static_cast<float>((*loop)[i0 * 2] * (1.0 - frac) +
                                           (*loop)[i1 * 2] * frac);
        const float r = static_cast<float>((*loop)[i0 * 2 + 1] * (1.0 - frac) +
                                           (*loop)[i1 * 2 + 1] * frac);
        out[i * 2] += l * env * gain;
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
