#include "bpm.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "kiss_fftr.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> to_mono(const WavData& wav) {
    const int ch = std::max(1, wav.channels);
    const size_t frames = static_cast<size_t>(wav.frames());
    std::vector<float> mono(frames);
    for (size_t i = 0; i < frames; ++i) {
        float sum = 0.0f;
        for (int c = 0; c < ch; ++c) {
            sum += wav.samples[i * ch + c];
        }
        mono[i] = sum / ch;
    }
    return mono;
}

std::vector<float> resample_linear(const std::vector<float>& in, int in_rate, int out_rate) {
    if (in.empty() || in_rate <= 0 || out_rate <= 0) return {};
    if (in_rate == out_rate) return in;
    const double ratio = static_cast<double>(out_rate) / in_rate;
    const size_t out_n = static_cast<size_t>(std::llround(in.size() * ratio));
    std::vector<float> out(out_n);
    for (size_t i = 0; i < out_n; ++i) {
        const double src = i / ratio;
        const size_t i0 = std::min(in.size() - 1, static_cast<size_t>(src));
        const size_t i1 = std::min(in.size() - 1, i0 + 1);
        const double t = src - i0;
        out[i] = static_cast<float>(in[i0] * (1.0 - t) + in[i1] * t);
    }
    return out;
}

double interpolate(const std::vector<double>& v, double x) {
    if (v.empty()) return 0.0;
    if (x <= 0.0) return v.front();
    if (x >= static_cast<double>(v.size() - 1)) return v.back();
    const size_t i = static_cast<size_t>(x);
    const double t = x - i;
    return v[i] * (1.0 - t) + v[i + 1] * t;
}

struct OnsetData {
    std::vector<double> envelope;
    std::vector<double> low_envelope;
    double fps = 0.0;
};

OnsetData compute_onsets(const std::vector<float>& mono, int sample_rate,
                         int fft_size, int hop_size, int band_count) {
    OnsetData out;
    out.fps = static_cast<double>(sample_rate) / hop_size;
    if (mono.size() < static_cast<size_t>(fft_size)) return out;

    kiss_fftr_cfg cfg = kiss_fftr_alloc(fft_size, 0, nullptr, nullptr);
    if (!cfg) return out;
    std::vector<double> window(fft_size);
    for (int i = 0; i < fft_size; ++i) {
        window[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (fft_size - 1));
    }
    std::vector<double> frame(fft_size);
    std::vector<kiss_fft_cpx> spec(fft_size / 2 + 1);

    const int bins = fft_size / 2 + 1;
    const double bin_hz = static_cast<double>(sample_rate) / fft_size;
    const double f_min = 30.0;
    const double f_max = std::min(10000.0, sample_rate * 0.45);
    std::vector<int> edges(band_count + 1);
    for (int b = 0; b <= band_count; ++b) {
        const double f = f_min * std::pow(f_max / f_min, static_cast<double>(b) / band_count);
        edges[b] = std::clamp(static_cast<int>(std::round(f / bin_hz)), 0, bins - 1);
    }
    for (int b = 1; b <= band_count; ++b) {
        if (edges[b] <= edges[b - 1]) edges[b] = std::min(bins - 1, edges[b - 1] + 1);
    }

    std::vector<std::vector<float>> prev_log(band_count);
    const size_t frames = (mono.size() - fft_size) / hop_size + 1;
    out.envelope.reserve(frames);
    out.low_envelope.reserve(frames);

    for (size_t t = 0; t < frames; ++t) {
        const size_t offset = t * hop_size;
        for (int i = 0; i < fft_size; ++i) {
            frame[i] = mono[offset + i] * window[i];
        }
        kiss_fftr(cfg, frame.data(), spec.data());
        double flux = 0.0;
        double low_flux = 0.0;
        for (int b = 0; b < band_count; ++b) {
            double mag = 0.0;
            for (int k = edges[b]; k < edges[b + 1]; ++k) {
                const double re = spec[k].r;
                const double im = spec[k].i;
                mag += std::sqrt(re * re + im * im);
            }
            const float logmag = static_cast<float>(std::log1p(mag));
            if (!prev_log[b].empty()) {
                const float d = std::max(0.0f, logmag - prev_log[b].back());
                flux += d;
                if (b < band_count / 6) low_flux += d;
            }
            prev_log[b].push_back(logmag);
        }
        out.envelope.push_back(flux);
        out.low_envelope.push_back(low_flux);
    }
    kiss_fftr_free(cfg);

    auto normalize = [](std::vector<double>& v) {
        if (v.empty()) return;
        const size_t w = 43;  // ~0.5 s at 86 fps
        std::vector<double> local(v.size());
        for (size_t i = 0; i < v.size(); ++i) {
            const size_t a = i > w ? i - w : 0;
            const size_t b = std::min(v.size(), i + w + 1);
            double s = 0.0;
            for (size_t k = a; k < b; ++k) s += v[k];
            local[i] = s / (b - a);
        }
        for (size_t i = 0; i < v.size(); ++i) {
            v[i] = std::max(0.0, v[i] - local[i]);
        }
        // Remove a constant DC-ish floor while preserving pulse dynamics.
        double m = 0.0;
        for (double x : v) m += x;
        m /= v.size();
        for (double& x : v) x = std::max(0.0, x - 0.25 * m);
    };
    normalize(out.envelope);
    normalize(out.low_envelope);
    return out;
}

}  // namespace

BpmResult analyze_bpm(const WavData& wav, const BpmOptions& options) {
    BpmResult r;
    r.sample_rate = wav.sample_rate;
    r.channels = wav.channels;
    r.duration_sec = wav.duration();
    if (wav.samples.empty() || wav.channels <= 0 || wav.sample_rate <= 0) {
        r.error = "empty or invalid audio";
        return r;
    }

    std::vector<float> mono = to_mono(wav);
    mono = resample_linear(mono, wav.sample_rate, options.target_sample_rate);
    const int sr = options.target_sample_rate;
    const double onset_latency = 0.75 * options.fft_size / sr;
    const size_t max_samples =
        static_cast<size_t>(options.max_analysis_seconds * sr);
    if (mono.size() > max_samples) mono.resize(max_samples);
    r.analysis_sec = static_cast<double>(mono.size()) / sr;

    OnsetData onsets = compute_onsets(mono, sr, options.fft_size, options.hop_size,
                                      options.bands);
    if (onsets.envelope.size() < 32) {
        r.error = "too little audio for onset analysis";
        return r;
    }
    const double fps = onsets.fps;
    const std::vector<double>& env = onsets.envelope;
    const double n = static_cast<double>(env.size());

    double best_score = -1.0;
    double best_bpm = 0.0;
    double best_phase = 0.0;
    std::vector<double> bpm_scores;
    const double bpm_step = 0.1;
    for (double bpm = options.min_bpm; bpm <= options.max_bpm + 1e-9; bpm += bpm_step) {
        const double period = fps * 60.0 / bpm;
        if (period < 2.0) continue;
        const double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 125.0) / 0.9, 2.0));
        double local_best = -1.0;
        double local_phase = 0.0;
        const double phase_step = std::max(0.25, period / 96.0);
        for (double phase = 0.0; phase < period; phase += phase_step) {
            double sum = 0.0;
            int count = 0;
            for (double t = phase; t < n; t += period) {
                sum += interpolate(env, t);
                ++count;
            }
            if (count > 0) {
                const double score = (sum / std::sqrt(static_cast<double>(count))) * prior;
                if (score > local_best) {
                    local_best = score;
                    local_phase = phase;
                }
            }
        }
        bpm_scores.push_back(local_best);
        if (local_best > best_score) {
            best_score = local_best;
            best_bpm = bpm;
            best_phase = local_phase;
        }
    }
    if (best_bpm <= 0.0 || best_score <= 0.0) {
        r.error = "tempo search failed";
        return r;
    }

    // Parabolic refinement in BPM space.
    double refined = best_bpm;
    const size_t idx = static_cast<size_t>(
        std::round((best_bpm - options.min_bpm) / bpm_step));
    if (idx > 0 && idx + 1 < bpm_scores.size()) {
        const double y0 = bpm_scores[idx - 1];
        const double y1 = bpm_scores[idx];
        const double y2 = bpm_scores[idx + 1];
        const double denom = (y0 - 2.0 * y1 + y2);
        if (std::abs(denom) > 1e-12) {
            const double delta = 0.5 * (y0 - y2) / denom;
            refined = best_bpm + std::clamp(delta, -0.5, 0.5) * bpm_step;
        }
    }
    r.bpm = refined;
    r.first_beat_sec = best_phase / fps + onset_latency;

    const double beat_period = 60.0 / r.bpm;
    if (r.first_beat_sec >= beat_period) {
        r.first_beat_sec =
            std::fmod(r.first_beat_sec, beat_period);
    }
    if (r.first_beat_sec < 0.0) r.first_beat_sec = 0.0;
    r.bpm_half = r.bpm / 2.0;
    r.bpm_double = r.bpm * 2.0;

    // Confidence: separation from the strongest non-octave competitor.
    double second = 0.0;
    for (double bpm = options.min_bpm; bpm <= options.max_bpm + 1e-9; bpm += bpm_step) {
        if (std::abs(bpm - r.bpm) < 0.03 * r.bpm) continue;
        const double ratio = bpm / r.bpm;
        const bool octave = std::abs(ratio - 0.5) < 0.06 || std::abs(ratio - 2.0) < 0.12;
        if (octave) continue;
        const size_t i = static_cast<size_t>(std::round((bpm - options.min_bpm) / bpm_step));
        if (i < bpm_scores.size()) second = std::max(second, bpm_scores[i]);
    }
    r.confidence = std::clamp((best_score - second) / (best_score + 1e-9) * 3.0, 0.0, 1.0);

    // One authoritative grid: the final tempo/phase line over the whole track.
    for (double t = r.first_beat_sec; t < r.duration_sec; t += beat_period) {
        if (t >= 0.0) r.beats.push_back(t);
    }

    int best_bar = 0;
    double best_bar_score = -1.0;
    for (int bar = 0; bar < 4; ++bar) {
        double s = 0.0;
        int count = 0;
        for (size_t i = bar; i < r.beats.size(); i += 4) {
            s += interpolate(onsets.low_envelope, r.beats[i] * fps);
            ++count;
        }
        if (count > 0) s /= count;
        if (s > best_bar_score) {
            best_bar_score = s;
            best_bar = bar;
        }
    }
    r.downbeat_offset = static_cast<double>(best_bar);
    for (size_t i = 0; i < r.beats.size(); ++i) {
        if (static_cast<int>((i + 4 - static_cast<size_t>(best_bar)) % 4) == 0) {
            r.downbeats.push_back(r.beats[i]);
        }
    }
    r.ok = true;
    return r;
}
