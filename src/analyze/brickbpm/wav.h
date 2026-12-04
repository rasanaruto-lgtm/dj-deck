#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct WavData {
    std::vector<float> samples;  // interleaved
    int channels = 0;
    int sample_rate = 0;
    int bits_per_sample = 0;
    int format = 0;  // 1 = PCM, 3 = IEEE float
    uint64_t frames() const {
        return channels > 0 ? samples.size() / static_cast<uint64_t>(channels) : 0;
    }
    double duration() const {
        return sample_rate > 0 ? static_cast<double>(frames()) / sample_rate : 0.0;
    }
};

bool load_wav(const std::string& path, WavData& out, std::string& error);
bool write_wav_pcm16(const std::string& path, const std::vector<float>& interleaved,
                     int channels, int sample_rate, std::string& error);
