#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace trfx {

namespace detail {

inline uint16_t read_u16_le(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void write_u32_le(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline std::filesystem::path mixer_utf8_path(const std::string &s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}

} // namespace detail

inline bool load_pcm16_wav_stereo(const std::string &path, std::vector<float> &out_interleaved_lr, int &out_sample_rate) {
    out_interleaved_lr.clear();
    out_sample_rate = 0;
    if (path.empty()) return false;

    std::ifstream in(detail::mixer_utf8_path(path), std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    std::streamsize sz_s = in.tellg();
    if (sz_s < 44 || sz_s > 64 * 1024 * 1024) return false;
    size_t sz = static_cast<size_t>(sz_s);
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(sz);
    if (!in.read(reinterpret_cast<char *>(buf.data()), sz_s)) return false;

    if (std::memcmp(buf.data(), "RIFF", 4) != 0 || std::memcmp(buf.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool have_fmt = false;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    size_t pos = 12;

    while (pos + 8 <= sz) {
        uint32_t chunk_sz = detail::read_u32_le(buf.data() + pos + 4);
        size_t data_pos = pos + 8;
        size_t next_pos = data_pos + static_cast<size_t>(chunk_sz) + (chunk_sz & 1u);
        if (data_pos + chunk_sz > sz) break;

        if (std::memcmp(buf.data() + pos, "fmt ", 4) == 0 && chunk_sz >= 16) {
            uint16_t audio_fmt = detail::read_u16_le(buf.data() + data_pos);
            channels           = detail::read_u16_le(buf.data() + data_pos + 2);
            sample_rate        = detail::read_u32_le(buf.data() + data_pos + 4);
            uint16_t bits      = detail::read_u16_le(buf.data() + data_pos + 14);
            if (audio_fmt == 1 && (channels == 1 || channels == 2) && sample_rate > 0 && bits == 16) {
                have_fmt = true;
            }
        } else if (std::memcmp(buf.data() + pos, "data", 4) == 0 && have_fmt) {
            size_t frame_bytes = static_cast<size_t>(channels) * 2u;
            size_t n_frames = chunk_sz / frame_bytes;
            out_interleaved_lr.resize(n_frames * 2u);
            const uint8_t *p = buf.data() + data_pos;
            for (size_t i = 0; i < n_frames; ++i) {
                int16_t s0 = static_cast<int16_t>(detail::read_u16_le(p + i * frame_bytes));
                int16_t s1 = (channels == 2)
                    ? static_cast<int16_t>(detail::read_u16_le(p + i * frame_bytes + 2))
                    : s0;
                out_interleaved_lr[2u * i]      = static_cast<float>(s0) / 32768.0f;
                out_interleaved_lr[2u * i + 1u] = static_cast<float>(s1) / 32768.0f;
            }
            out_sample_rate = static_cast<int>(sample_rate);
            return n_frames > 0;
        }

        if (next_pos <= pos) break;
        pos = next_pos;
    }
    return false;
}

inline bool build_randomized_punch_mix_wav(
    const std::vector<std::string> &sfx_paths,
    const std::string &out_wav_path,
    uint64_t seed = 0
) {
    struct LoadedSfx {
        std::vector<float> lr;
        int sr = 44100;
        size_t frames = 0;
    };
    std::vector<LoadedSfx> bank;
    for (const auto &p : sfx_paths) {
        LoadedSfx sfx;
        if (load_pcm16_wav_stereo(p, sfx.lr, sfx.sr) && sfx.lr.size() >= 4) {
            sfx.frames = sfx.lr.size() / 2u;
            bank.push_back(std::move(sfx));
        }
    }
    if (bank.empty() || out_wav_path.empty()) return false;

    static constexpr int kOutSr = 44100;
    static constexpr double kOutSec = 5.55;
    const size_t n_out = static_cast<size_t>(kOutSec * static_cast<double>(kOutSr));
    std::vector<float> mix(n_out * 2u, 0.0f);

    static std::atomic<uint64_t> g_seq{ 1 };
    if (seed == 0) {
        std::random_device rd;
        uint64_t clk = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
        uint64_t seq = g_seq.fetch_add(1, std::memory_order_relaxed);
        seed = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()) ^ clk ^ (seq * 0x9E3779B97F4A7C15ULL);
    }
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<size_t> pick_sfx(0, bank.size() - 1);
    std::uniform_real_distribution<float> pick_pitch(0.80f, 1.25f);
    std::uniform_real_distribution<float> pick_gain(0.88f, 1.04f);

    static constexpr double kHitTimes[7] = { 0.36, 0.99, 2.03, 2.97, 3.50, 4.03, 5.23 };

    for (double ht : kHitTimes) {
        const auto &sfx = bank[pick_sfx(rng)];
        float pitch = pick_pitch(rng);
        float gain  = pick_gain(rng);
        double step = static_cast<double>(pitch) * (static_cast<double>(sfx.sr) / static_cast<double>(kOutSr));

        double onset_sec = (std::max)(0.0, ht - 0.030);
        size_t start_frame = static_cast<size_t>(onset_sec * static_cast<double>(kOutSr));
        if (start_frame >= n_out || sfx.frames < 2) continue;

        double pos = 0.0;
        for (size_t dst = start_frame; dst < n_out; ++dst) {
            size_t i0 = static_cast<size_t>(pos);
            if (i0 + 1u >= sfx.frames) break;
            float frac = static_cast<float>(pos - static_cast<double>(i0));
            float l0 = sfx.lr[2u * i0];
            float r0 = sfx.lr[2u * i0 + 1u];
            float l1 = sfx.lr[2u * (i0 + 1u)];
            float r1 = sfx.lr[2u * (i0 + 1u) + 1u];
            mix[2u * dst]      += (l0 + (l1 - l0) * frac) * gain;
            mix[2u * dst + 1u] += (r0 + (r1 - r0) * frac) * gain;
            pos += step;
        }
    }

    const uint32_t data_bytes = static_cast<uint32_t>(n_out * 4u);
    std::vector<uint8_t> out_bytes(44u + data_bytes);
    std::memcpy(out_bytes.data() + 0,  "RIFF", 4);
    detail::write_u32_le(out_bytes.data() + 4,  36u + data_bytes);
    std::memcpy(out_bytes.data() + 8,  "WAVE", 4);
    std::memcpy(out_bytes.data() + 12, "fmt ", 4);
    detail::write_u32_le(out_bytes.data() + 16, 16u);
    detail::write_u16_le(out_bytes.data() + 20, 1u);
    detail::write_u16_le(out_bytes.data() + 22, 2u);
    detail::write_u32_le(out_bytes.data() + 24, static_cast<uint32_t>(kOutSr));
    detail::write_u32_le(out_bytes.data() + 28, static_cast<uint32_t>(kOutSr * 4));
    detail::write_u16_le(out_bytes.data() + 32, 4u);
    detail::write_u16_le(out_bytes.data() + 34, 16u);
    std::memcpy(out_bytes.data() + 36, "data", 4);
    detail::write_u32_le(out_bytes.data() + 40, data_bytes);

    for (size_t i = 0; i < n_out * 2u; ++i) {
        float v = mix[i];
        float av = std::fabs(v);
        if (av > 0.90f) {
            float soft = 0.90f + 0.09f * std::tanh((av - 0.90f) / 0.10f);
            v = std::copysign(soft, v);
        }
        v = (std::clamp)(v, -0.99f, 0.99f);
        int16_t s = static_cast<int16_t>(std::lround(v * 32767.0f));
        detail::write_u16_le(out_bytes.data() + 44u + i * 2u, static_cast<uint16_t>(s));
    }

    try {
        std::filesystem::path op = detail::mixer_utf8_path(out_wav_path);
        if (op.has_parent_path()) std::filesystem::create_directories(op.parent_path());
        std::ofstream out(op, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(reinterpret_cast<const char *>(out_bytes.data()), static_cast<std::streamsize>(out_bytes.size()));
        return out.good();
    } catch (...) {
        return false;
    }
}

} // namespace trfx
