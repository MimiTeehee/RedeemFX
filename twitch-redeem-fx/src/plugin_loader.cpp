// twitch-redeem-fx.dll — Lightweight Hot-Reloadable OBS Proxy Loader + Native Audio Pitch DSP Filter
// Loads redeemfx-core.dll from a shadow copy in %TEMP%\redeemfx_live\ so RedeemFX-Setup.exe can
// update redeemfx-core.dll LIVE without ever closing or restarting OBS Studio!

#include "obs_min_api.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace {

// -----------------------------------------------------------------------------
// Native Real-Time OBS Audio Wobble / Pitch LFO + Vintage Exciter Filter
// ("redeemfx_pitch_filter" — kept under the same internal ID for seamless upgrades)
// Modulated cubic-interpolated delay line (true analog tape/vibrato LFO) plus
// optional dual-LFO goofy wobble & vintage harmonic exciter saturation.
// -----------------------------------------------------------------------------

constexpr size_t WOBBLE_BUF_SIZE = 32768;
constexpr size_t WOBBLE_BUF_MASK = WOBBLE_BUF_SIZE - 1;
constexpr float  WOBBLE_TWO_PI   = 6.2831853071795864769f;

struct WobbleFilterData {
    obs_source_t *context = nullptr;
    std::atomic<float> lfo_rate{3.5f};     // Hz (0.5 .. 12.0)
    std::atomic<float> lfo_depth{3.5f};    // +/- semitones (0.5 .. 8.0)
    std::atomic<bool>  chaotic{false};     // false = Smooth Tape LFO, true = Goofy Dual-LFO + Vintage Exciter
    float  ring[MAX_AV_PLANES][WOBBLE_BUF_SIZE]{};
    size_t write_pos[MAX_AV_PLANES]{};
    float  phase1[MAX_AV_PLANES]{};
    float  phase2[MAX_AV_PLANES]{};
    float  smooth_amp[MAX_AV_PLANES]{};
    float  exc_lp[MAX_AV_PLANES]{};
};

static const char *wobble_get_name(void *) {
    return "[RedeemFX] Audio Wobble (Pitch LFO)";
}

static void wobble_defaults(obs_data_t *settings) {
    obs_data_set_default_double(settings, "lfo_rate", 3.5);
    obs_data_set_default_double(settings, "lfo_depth", 3.5);
    obs_data_set_default_bool(settings, "chaotic_mode", false);
}

static obs_properties_t *wobble_properties(void *) {
    obs_properties_t *props = obs_properties_create();
    obs_properties_add_float_slider(props, "lfo_rate", "LFO Speed (Hz)", 0.5, 12.0, 0.1);
    obs_properties_add_float_slider(props, "lfo_depth", "Pitch Wobble Depth (Semitones)", 0.5, 8.0, 0.25);
    obs_properties_add_bool(props, "chaotic_mode", "Goofy Dual-LFO + Vintage Exciter");
    return props;
}

static void wobble_update(void *data, obs_data_t *settings) {
    auto *wf = static_cast<WobbleFilterData *>(data);
    double rate  = obs_data_get_double(settings, "lfo_rate");
    double depth = obs_data_get_double(settings, "lfo_depth");
    bool   chaos = obs_data_get_bool(settings, "chaotic_mode");
    if (rate < 0.5)  rate = 0.5;
    if (rate > 12.0) rate = 12.0;
    if (depth < 0.1) depth = 0.1;
    if (depth > 8.0) depth = 8.0;
    wf->lfo_rate.store(static_cast<float>(rate), std::memory_order_relaxed);
    wf->lfo_depth.store(static_cast<float>(depth), std::memory_order_relaxed);
    wf->chaotic.store(chaos, std::memory_order_relaxed);
}

static void *wobble_create(obs_data_t *settings, obs_source_t *source) {
    auto *wf = new WobbleFilterData();
    wf->context = source;
    wobble_update(wf, settings);
    return wf;
}

static void wobble_destroy(void *data) {
    delete static_cast<WobbleFilterData *>(data);
}

// 4-point Catmull-Rom / Hermite cubic delay-line interpolation (silky analog vibrato, zero grain)
static inline float read_ring_cubic(const float *buf, size_t wpos, float delay) {
    float rpos = static_cast<float>(wpos) - delay;
    while (rpos < 0.0f) rpos += static_cast<float>(WOBBLE_BUF_SIZE);
    size_t i1 = static_cast<size_t>(rpos) & WOBBLE_BUF_MASK;
    size_t i0 = (i1 + WOBBLE_BUF_SIZE - 1) & WOBBLE_BUF_MASK;
    size_t i2 = (i1 + 1) & WOBBLE_BUF_MASK;
    size_t i3 = (i1 + 2) & WOBBLE_BUF_MASK;
    float t = rpos - std::floor(rpos);

    float y0 = buf[i0], y1 = buf[i1], y2 = buf[i2], y3 = buf[i3];
    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

static struct obs_audio_data *wobble_filter_audio(void *data, struct obs_audio_data *audio) {
    auto *wf = static_cast<WobbleFilterData *>(data);
    if (!wf || !audio || audio->frames == 0) return audio;

    float rate  = wf->lfo_rate.load(std::memory_order_relaxed);
    float depth = wf->lfo_depth.load(std::memory_order_relaxed);
    bool  chaos = wf->chaotic.load(std::memory_order_relaxed);

    audio_t *aout = obs_get_audio();
    float sr = aout ? static_cast<float>(audio_output_get_sample_rate(aout)) : 48000.0f;
    if (sr < 8000.0f || sr > 192000.0f) sr = 48000.0f;

    // Exact analog delay-modulation excursion for +/- `depth` semitones at `rate` Hz
    float r_up = std::pow(2.0f, depth / 12.0f);
    float r_dn = std::pow(2.0f, -depth / 12.0f);
    float delta_ratio = 0.5f * (r_up - r_dn);
    float target_amp  = (delta_ratio * sr) / (WOBBLE_TWO_PI * rate);
    if (target_amp < 4.0f)     target_amp = 4.0f;
    if (target_amp > 11000.0f) target_amp = 11000.0f;

    float dph1 = WOBBLE_TWO_PI * rate / sr;
    float dph2 = WOBBLE_TWO_PI * (rate * 1.7320508f) / sr;

    for (size_t ch = 0; ch < MAX_AV_PLANES; ++ch) {
        if (!audio->data[ch]) continue;
        float *samples = reinterpret_cast<float *>(audio->data[ch]);
        float *buf = wf->ring[ch];
        size_t wp  = wf->write_pos[ch];
        float  p1  = wf->phase1[ch];
        float  p2  = wf->phase2[ch];
        float  amp = wf->smooth_amp[ch];
        float  lp  = wf->exc_lp[ch];

        for (uint32_t i = 0; i < audio->frames; ++i) {
            buf[wp] = samples[i];
            amp += (target_amp - amp) * 0.0015f;

            float mod = chaos
                ? (0.68f * std::sin(p1) + 0.32f * std::sin(p2 + 1.1f))
                : std::sin(p1);

            float delay = (amp + 10.0f) + amp * mod;
            if (delay < 4.0f) delay = 4.0f;
            float out = read_ring_cubic(buf, wp, delay);

            if (chaos) {
                // Vintage harmonic exciter sheen: high-pass shelf + warm asymmetric tube saturation
                lp += 0.18f * (out - lp);
                float hp  = out - lp;
                float exc = std::tanh(hp * 2.8f + 0.15f * hp * hp) * 0.32f;
                out = std::tanh((out + exc) * 1.12f);
            }

            samples[i] = out;

            wp = (wp + 1) & WOBBLE_BUF_MASK;
            p1 += dph1;
            if (p1 >= WOBBLE_TWO_PI) p1 -= WOBBLE_TWO_PI;
            p2 += dph2;
            if (p2 >= WOBBLE_TWO_PI) p2 -= WOBBLE_TWO_PI;
        }

        wf->write_pos[ch]  = wp;
        wf->phase1[ch]     = p1;
        wf->phase2[ch]     = p2;
        wf->smooth_amp[ch] = amp;
        wf->exc_lp[ch]     = lp;
    }
    return audio;
}

static void register_wobble_filter() {
    obs_source_info info{};
    info.id             = "redeemfx_pitch_filter";
    info.type           = OBS_SOURCE_TYPE_FILTER;
    info.output_flags   = OBS_SOURCE_AUDIO;
    info.get_name       = wobble_get_name;
    info.create         = wobble_create;
    info.destroy        = wobble_destroy;
    info.get_defaults   = wobble_defaults;
    info.get_properties = wobble_properties;
    info.update         = wobble_update;
    info.filter_audio   = wobble_filter_audio;
    obs_register_source_s(&info, sizeof(info));
}

// -----------------------------------------------------------------------------
// Native Real-Time OBS Octave Pitch Shift Filter ("redeemfx_octave_filter")
// Clean +1 Octave (+12 st, 2.0x) or -1 Octave (-12 st, 0.5x) Hann-windowed
// cubic-interpolated OLA pitch shifter (separate from Audio Wobble LFO).
// -----------------------------------------------------------------------------

constexpr size_t OCT_BUF_SIZE = 8192;
constexpr size_t OCT_BUF_MASK = OCT_BUF_SIZE - 1;
constexpr float  OCT_WIN_LEN  = 2048.0f;

struct OctaveFilterData {
    obs_source_t *context = nullptr;
    std::atomic<bool> octave_down{false};
    std::atomic<float> semitones{5.0f};
    float  ring[MAX_AV_PLANES][OCT_BUF_SIZE]{};
    size_t write_pos[MAX_AV_PLANES]{};
    float  phase[MAX_AV_PLANES]{};
};

static const char *octave_get_name(void *) {
    return "[RedeemFX] Octave Pitch Shift";
}

static void octave_defaults(obs_data_t *settings) {
    obs_data_set_default_bool(settings, "octave_down", false);
    obs_data_set_default_double(settings, "semitones", 5.0);
}

static obs_properties_t *octave_properties(void *) {
    obs_properties_t *props = obs_properties_create();
    obs_properties_add_bool(props, "octave_down", "Pitch Down (instead of Pitch Up)");
    obs_properties_add_float_slider(props, "semitones", "Pitch Shift Amount (Semitones)", 0.5, 12.0, 0.5);
    return props;
}

static void octave_update(void *data, obs_data_t *settings) {
    auto *of = static_cast<OctaveFilterData *>(data);
    of->octave_down.store(obs_data_get_bool(settings, "octave_down"), std::memory_order_relaxed);
    float st = static_cast<float>(obs_data_get_double(settings, "semitones"));
    if (st < 0.5f) st = 0.5f;
    if (st > 12.0f) st = 12.0f;
    of->semitones.store(st, std::memory_order_relaxed);
}

static void *octave_create(obs_data_t *settings, obs_source_t *source) {
    auto *of = new OctaveFilterData();
    of->context = source;
    octave_update(of, settings);
    return of;
}

static void octave_destroy(void *data) {
    delete static_cast<OctaveFilterData *>(data);
}

static inline float read_oct_cubic(const float *buf, size_t wpos, float delay) {
    float rpos = static_cast<float>(wpos) - delay;
    while (rpos < 0.0f) rpos += static_cast<float>(OCT_BUF_SIZE);
    size_t i1 = static_cast<size_t>(rpos) & OCT_BUF_MASK;
    size_t i0 = (i1 + OCT_BUF_SIZE - 1) & OCT_BUF_MASK;
    size_t i2 = (i1 + 1) & OCT_BUF_MASK;
    size_t i3 = (i1 + 2) & OCT_BUF_MASK;
    float t = rpos - std::floor(rpos);
    float y0 = buf[i0], y1 = buf[i1], y2 = buf[i2], y3 = buf[i3];
    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

static struct obs_audio_data *octave_filter_audio(void *data, struct obs_audio_data *audio) {
    auto *of = static_cast<OctaveFilterData *>(data);
    if (!of || !audio || audio->frames == 0) return audio;

    // Configurable pitch shift (+0.5..+12 or -0.5..-12 semitones, default +/-5 st)
    float st = of->semitones.load(std::memory_order_relaxed);
    if (st < 0.5f) st = 0.5f;
    if (st > 12.0f) st = 12.0f;
    float signed_st = of->octave_down.load(std::memory_order_relaxed) ? -st : st;
    float ratio = std::exp2(signed_st / 12.0f);
    float dph   = (1.0f - ratio) / OCT_WIN_LEN;

    for (size_t ch = 0; ch < MAX_AV_PLANES; ++ch) {
        if (!audio->data[ch]) continue;
        float *samples = reinterpret_cast<float *>(audio->data[ch]);
        float *buf = of->ring[ch];
        size_t wp  = of->write_pos[ch];
        float  ph  = of->phase[ch];

        for (uint32_t i = 0; i < audio->frames; ++i) {
            buf[wp] = samples[i];

            float ph1 = ph;
            float ph2 = ph + 0.5f;
            if (ph2 >= 1.0f) ph2 -= 1.0f;

            float g1 = 0.5f * (1.0f - std::cos(WOBBLE_TWO_PI * ph1));
            float g2 = 0.5f * (1.0f - std::cos(WOBBLE_TWO_PI * ph2));

            float d1 = 4.0f + ph1 * OCT_WIN_LEN;
            float d2 = 4.0f + ph2 * OCT_WIN_LEN;

            samples[i] = read_oct_cubic(buf, wp, d1) * g1 + read_oct_cubic(buf, wp, d2) * g2;

            wp = (wp + 1) & OCT_BUF_MASK;
            ph += dph;
            if (ph >= 1.0f) ph -= 1.0f;
            else if (ph < 0.0f) ph += 1.0f;
        }

        of->write_pos[ch] = wp;
        of->phase[ch]     = ph;
    }
    return audio;
}

static void register_octave_filter() {
    obs_source_info info{};
    info.id             = "redeemfx_octave_filter";
    info.type           = OBS_SOURCE_TYPE_FILTER;
    info.output_flags   = OBS_SOURCE_AUDIO;
    info.get_name       = octave_get_name;
    info.create         = octave_create;
    info.destroy        = octave_destroy;
    info.get_defaults   = octave_defaults;
    info.get_properties = octave_properties;
    info.update         = octave_update;
    info.filter_audio   = octave_filter_audio;
    obs_register_source_s(&info, sizeof(info));
}

// -----------------------------------------------------------------------------
// Native Real-Time OBS 8 kbps / Low-Bitrate Mic Codec Filter ("redeemfx_lowbitrate_filter")
// Simulates ultra-low-bitrate VoIP/codec speech degradation via pre-bandlimiting,
// decimation (sample-and-hold), algebraic logarithmic companding + coarse mid-tread
// quantization, and gentle post-smoothing.
// -----------------------------------------------------------------------------
struct LowBitrateFilterData {
    obs_source_t *context = nullptr;
    std::atomic<float> bitrate_kbps{8.0f};
    float pre_lp[MAX_AV_PLANES]{};
    float post_lp[MAX_AV_PLANES]{};
    float hp_lp[MAX_AV_PLANES]{};
    float held[MAX_AV_PLANES]{};
    int   hold_counter[MAX_AV_PLANES]{};
};

static const char *lowbitrate_get_name(void *) {
    return "[RedeemFX] Low Bitrate Mic (8 kbps)";
}

static void lowbitrate_defaults(obs_data_t *settings) {
    obs_data_set_default_double(settings, "bitrate_kbps", 8.0);
}

static obs_properties_t *lowbitrate_properties(void *) {
    obs_properties_t *props = obs_properties_create();
    obs_properties_add_float_slider(props, "bitrate_kbps", "Target Bitrate (kbps)", 4.0, 32.0, 1.0);
    return props;
}

static void lowbitrate_update(void *data, obs_data_t *settings) {
    auto *lf = static_cast<LowBitrateFilterData *>(data);
    float br = static_cast<float>(obs_data_get_double(settings, "bitrate_kbps"));
    if (br < 4.0f) br = 4.0f;
    if (br > 32.0f) br = 32.0f;
    lf->bitrate_kbps.store(br, std::memory_order_relaxed);
}

static void *lowbitrate_create(obs_data_t *settings, obs_source_t *source) {
    auto *lf = new LowBitrateFilterData();
    lf->context = source;
    lowbitrate_update(lf, settings);
    return lf;
}

static void lowbitrate_destroy(void *data) {
    delete static_cast<LowBitrateFilterData *>(data);
}

static struct obs_audio_data *lowbitrate_filter_audio(void *data, struct obs_audio_data *audio) {
    auto *lf = static_cast<LowBitrateFilterData *>(data);
    if (!lf || !audio || audio->frames == 0) return audio;

    float br = lf->bitrate_kbps.load(std::memory_order_relaxed);
    if (br < 4.0f) br = 4.0f;
    if (br > 32.0f) br = 32.0f;

    // Map 4..32 kbps -> ~5.4..23.6 kHz effective sample rate (8 kbps -> 8.0 kHz -> hold 6 @ 48 kHz)
    float target_sr = 2800.0f + br * 650.0f;
    int hold_n = static_cast<int>(48000.0f / target_sr + 0.5f);
    if (hold_n < 2) hold_n = 2;
    if (hold_n > 12) hold_n = 12;

    float lp_alpha = 0.22f + (br - 4.0f) * (0.58f / 28.0f);
    if (lp_alpha > 0.90f) lp_alpha = 0.90f;
    float levels = 6.0f + br * 1.25f;
    constexpr float kCompand = 10.0f;

    for (size_t ch = 0; ch < MAX_AV_PLANES; ++ch) {
        if (!audio->data[ch]) continue;
        float *samples = reinterpret_cast<float *>(audio->data[ch]);
        float pre  = lf->pre_lp[ch];
        float post = lf->post_lp[ch];
        float hplp = lf->hp_lp[ch];
        float held = lf->held[ch];
        int   cnt  = lf->hold_counter[ch];

        for (uint32_t i = 0; i < audio->frames; ++i) {
            float x = samples[i];

            hplp += 0.023f * (x - hplp);
            float hp = x - hplp;
            pre += lp_alpha * (hp - pre);

            if (cnt <= 0) {
                float drv = pre * 1.15f;
                if (drv > 1.0f) drv = 1.0f;
                else if (drv < -1.0f) drv = -1.0f;

                float c = (drv * (1.0f + kCompand)) / (1.0f + kCompand * std::fabs(drv));
                float q = std::round(c * levels) / levels;
                if (q > 1.0f) q = 1.0f;
                else if (q < -1.0f) q = -1.0f;
                held = q / ((1.0f + kCompand) - kCompand * std::fabs(q));
                cnt = hold_n;
            }
            --cnt;

            post += 0.68f * (held - post);
            samples[i] = post;
        }

        lf->pre_lp[ch]       = pre;
        lf->post_lp[ch]      = post;
        lf->hp_lp[ch]        = hplp;
        lf->held[ch]         = held;
        lf->hold_counter[ch] = cnt;
    }
    return audio;
}

static void register_lowbitrate_filter() {
    obs_source_info info{};
    info.id             = "redeemfx_lowbitrate_filter";
    info.type           = OBS_SOURCE_TYPE_FILTER;
    info.output_flags   = OBS_SOURCE_AUDIO;
    info.get_name       = lowbitrate_get_name;
    info.create         = lowbitrate_create;
    info.destroy        = lowbitrate_destroy;
    info.get_defaults   = lowbitrate_defaults;
    info.get_properties = lowbitrate_properties;
    info.update         = lowbitrate_update;
    info.filter_audio   = lowbitrate_filter_audio;
    obs_register_source_s(&info, sizeof(info));
}

// -----------------------------------------------------------------------------
// Shadow-Copy Hot-Reload Core Manager (redeemfx-core.dll)
// -----------------------------------------------------------------------------

using fn_core_init_t     = bool (*)(const char *cfg_path, bool obs_already_loaded);
using fn_core_void_t     = void (*)();
using fn_core_bool_t     = bool (*)();

HMODULE g_self_mod       = nullptr;
obs_module_t *g_obs_mod  = nullptr;
std::string g_cfg_path;
fs::path g_core_src_path;
fs::path g_shadow_dir;

HMODULE g_core_mod            = nullptr;
fn_core_init_t g_core_init    = nullptr;
fn_core_void_t g_core_loaded  = nullptr;
fn_core_void_t g_core_show_ui = nullptr;
fn_core_bool_t g_core_ui_vis  = nullptr;
fn_core_void_t g_core_shut    = nullptr;

std::atomic<bool> g_obs_loaded{false};
std::atomic<bool> g_exiting{false};
std::atomic<bool> g_reload_queued{false};
std::atomic<uint64_t> g_shadow_gen{0};

std::mutex g_stamp_mu;
fs::file_time_type g_loaded_mtime{};
uintmax_t g_loaded_size = 0;
bool g_has_loaded_stamp = false;

std::thread g_watch_thread;

static fs::path get_own_dll_dir() {
    wchar_t buf[MAX_PATH]{};
    if (g_self_mod && GetModuleFileNameW(g_self_mod, buf, MAX_PATH) > 0) {
        return fs::path(buf).parent_path();
    }
    return fs::path(L"C:\\ProgramData\\obs-studio\\plugins\\twitch-redeem-fx\\bin\\64bit");
}

static void cleanup_old_shadows() {
    std::error_code ec;
    if (!fs::exists(g_shadow_dir, ec)) return;
    for (const auto &entry : fs::directory_iterator(g_shadow_dir, ec)) {
        if (entry.is_regular_file()) {
            fs::remove(entry.path(), ec); // Fails harmlessly for currently loaded DLL
        }
    }
}

static void unload_core_on_ui() {
    if (g_core_shut) {
        g_core_shut();
    }
    g_core_init    = nullptr;
    g_core_loaded  = nullptr;
    g_core_show_ui = nullptr;
    g_core_ui_vis  = nullptr;
    g_core_shut    = nullptr;
    if (g_core_mod) {
        FreeLibrary(g_core_mod);
        g_core_mod = nullptr;
    }
}

static bool load_core_on_ui(bool obs_already_loaded) {
    std::error_code ec;
    if (!fs::exists(g_core_src_path, ec)) {
        blog(LOG_ERROR, "[redeemfx] redeemfx-core.dll not found next to loader.");
        return false;
    }

    fs::create_directories(g_shadow_dir, ec);
    cleanup_old_shadows();

    auto mtime = fs::last_write_time(g_core_src_path, ec);
    auto fsize = fs::file_size(g_core_src_path, ec);

    uint64_t gen = ++g_shadow_gen;
    fs::path shadow_path = g_shadow_dir / (L"redeemfx-core-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(gen) + L".dll");

    ec.clear();
    fs::copy_file(g_core_src_path, shadow_path, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        blog(LOG_ERROR, "[redeemfx] Failed creating shadow copy of redeemfx-core.dll: %s", ec.message().c_str());
        return false;
    }

    HMODULE mod = LoadLibraryW(shadow_path.c_str());
    if (!mod) {
        blog(LOG_ERROR, "[redeemfx] LoadLibraryW failed for shadow core (err=%lu)", GetLastError());
        return false;
    }

    auto p_init    = reinterpret_cast<fn_core_init_t>(GetProcAddress(mod, "redeemfx_core_init"));
    auto p_loaded  = reinterpret_cast<fn_core_void_t>(GetProcAddress(mod, "redeemfx_core_on_frontend_finished_loading"));
    auto p_show_ui = reinterpret_cast<fn_core_void_t>(GetProcAddress(mod, "redeemfx_core_show_ui"));
    auto p_ui_vis  = reinterpret_cast<fn_core_bool_t>(GetProcAddress(mod, "redeemfx_core_is_ui_visible"));
    auto p_shut    = reinterpret_cast<fn_core_void_t>(GetProcAddress(mod, "redeemfx_core_shutdown"));

    if (!p_init || !p_show_ui || !p_shut) {
        blog(LOG_ERROR, "[redeemfx] redeemfx-core.dll missing required exports.");
        FreeLibrary(mod);
        return false;
    }

    g_core_mod     = mod;
    g_core_init    = p_init;
    g_core_loaded  = p_loaded;
    g_core_show_ui = p_show_ui;
    g_core_ui_vis  = p_ui_vis;
    g_core_shut    = p_shut;

    {
        std::lock_guard<std::mutex> lk(g_stamp_mu);
        g_loaded_mtime     = mtime;
        g_loaded_size      = fsize;
        g_has_loaded_stamp = true;
    }

    g_core_init(g_cfg_path.c_str(), obs_already_loaded);
    blog(LOG_INFO, "[redeemfx] Loaded redeemfx-core.dll (gen=%llu, hot_reload=%d).", static_cast<unsigned long long>(gen), obs_already_loaded ? 1 : 0);
    return true;
}

struct PendingReload {
    HMODULE old_mod = nullptr;
    bool was_open   = false;
};

static void finish_hot_reload_ui_task(void *param) {
    auto *pr = static_cast<PendingReload *>(param);
    bool was_open = pr ? pr->was_open : false;
    HMODULE old_mod = pr ? pr->old_mod : nullptr;
    delete pr;

    if (old_mod) {
        FreeLibrary(old_mod);
    }
    g_reload_queued.store(false);
    if (g_exiting.load()) return;

    if (load_core_on_ui(true) && was_open && g_core_show_ui) {
        g_core_show_ui();
    }
}

static void hot_reload_ui_task(void *) {
    if (g_exiting.load()) {
        g_reload_queued.store(false);
        return;
    }

    bool was_open = g_core_ui_vis ? g_core_ui_vis() : false;
    blog(LOG_INFO, "[redeemfx] Live update detected! Hot-reloading redeemfx-core.dll without restarting OBS...");

    if (g_core_shut) {
        g_core_shut();
    }
    g_core_init    = nullptr;
    g_core_loaded  = nullptr;
    g_core_show_ui = nullptr;
    g_core_ui_vis  = nullptr;
    g_core_shut    = nullptr;

    // Defer FreeLibrary + reload to the next FIFO UI task so any previously queued
    // UI tasks from the old DLL drain completely before its code pages are unmapped.
    auto *pr = new PendingReload();
    pr->old_mod  = g_core_mod;
    pr->was_open = was_open;
    g_core_mod   = nullptr;
    obs_queue_task(OBS_TASK_UI, finish_hot_reload_ui_task, pr, false);
}

static void watch_loop() {
    while (!g_exiting.load()) {
        for (int i = 0; i < 8 && !g_exiting.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (g_exiting.load() || !g_obs_loaded.load() || g_reload_queued.load()) continue;

        std::error_code ec1, ec2;
        if (!fs::exists(g_core_src_path, ec1)) continue;
        auto mtime = fs::last_write_time(g_core_src_path, ec1);
        auto fsize = fs::file_size(g_core_src_path, ec2);
        if (ec1 || ec2 || fsize < 4096) continue;

        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(g_stamp_mu);
            if (!g_has_loaded_stamp || mtime != g_loaded_mtime || fsize != g_loaded_size) {
                changed = true;
            }
        }
        if (changed) {
            // Wait 300ms so installer finishes flushing file writes cleanly
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            if (g_exiting.load()) break;
            g_reload_queued.store(true);
            obs_queue_task(OBS_TASK_UI, hot_reload_ui_task, nullptr, false);
        }
    }
}

static void on_tools_menu_click(void *) {
    if (!g_core_mod) {
        load_core_on_ui(g_obs_loaded.load());
    }
    if (g_core_show_ui) {
        g_core_show_ui();
    }
}

static void on_frontend_event(enum obs_frontend_event ev, void *) {
    if (ev == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
        g_obs_loaded.store(true);
        if (g_core_loaded) {
            g_core_loaded();
        }
    } else if (ev == OBS_FRONTEND_EVENT_EXIT) {
        g_exiting.store(true);
        if (g_watch_thread.joinable()) {
            g_watch_thread.join();
        }
        unload_core_on_ui();
    }
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_self_mod = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

extern "C" {

OBS_MODULE_EXPORT void obs_module_set_pointer(obs_module_t *module) {
    g_obs_mod = module;
}

OBS_MODULE_EXPORT uint32_t obs_module_ver(void) {
    return LIBOBS_API_VER;
}

OBS_MODULE_EXPORT const char *obs_module_name(void) {
    return "RedeemFX";
}

OBS_MODULE_EXPORT const char *obs_module_description(void) {
    return "Hot-reloadable Twitch Channel Points & Bits FX suite (W Speed, Laser Eyes, Phonk Edit, Audio Wobble, Octave Pitch, 8kbps Mic, Webcam Bounce, HASAN, Emote Rain, Boss Edit, Musor Drop).";
}

OBS_MODULE_EXPORT const char *redeemfx_loader_tag(void) {
    return "REDEEMFX_LOADER_ABI_V4";
}

OBS_MODULE_EXPORT bool obs_module_load(void) {
    g_exiting.store(false);
    g_obs_loaded.store(false);
    g_reload_queued.store(false);

    register_wobble_filter();
    register_octave_filter();
    register_lowbitrate_filter();

    char *cfg_c = obs_module_get_config_path(g_obs_mod, "config.json");
    if (cfg_c) {
        g_cfg_path = cfg_c;
        bfree(cfg_c);
    }

    g_core_src_path = get_own_dll_dir() / L"redeemfx-core.dll";
    g_shadow_dir    = fs::temp_directory_path() / L"redeemfx_live";

    load_core_on_ui(false);

    obs_frontend_add_tools_menu_item("RedeemFX", on_tools_menu_click, nullptr);
    obs_frontend_add_event_callback(on_frontend_event, nullptr);

    g_watch_thread = std::thread(watch_loop);
    blog(LOG_INFO, "[redeemfx] Loader proxy ready (live hot-update enabled).");
    return true;
}

OBS_MODULE_EXPORT void obs_module_unload(void) {
    g_exiting.store(true);
    obs_frontend_remove_event_callback(on_frontend_event, nullptr);
    if (g_watch_thread.joinable()) {
        g_watch_thread.join();
    }
    unload_core_on_ui();
    cleanup_old_shadows();
    blog(LOG_INFO, "[redeemfx] Loader proxy unloaded.");
}

} // extern "C"
