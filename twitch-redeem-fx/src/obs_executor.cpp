#include "obs_executor.h"
#include "emote_rain.h"
#include "obs_min_api.h"
#include "punch_sfx_mixer.h"
#include "win_util.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>

namespace trfx {

namespace {

struct FilterActionTask {
    std::string target_source;
    std::string filter_name;
    bool        apply_all_scenes   = false;
    std::string audio_source;
    std::string text_source;
    std::string text_value;
    bool        is_laser_eyes      = false;
    std::string laser_audio_source;
    bool        laser_full_gain    = false;
    bool        is_phonk_edit      = false;
    bool        phonk_mobile_bars  = true;
    int         phonk_skull_index  = 0;
    bool        is_audio_wobble    = false;
    double      wobble_rate        = 3.5;
    double      wobble_depth       = 3.5;
    bool        wobble_chaotic     = false;
    bool        is_octave_pitch    = false;
    bool        octave_down        = false;
    double      pitch_semitones    = 5.0;
    bool        is_low_bitrate     = false;
    double      bitrate_kbps       = 8.0;
    bool        is_boss_edit       = false;
    bool        is_face_punch      = false;
    double      duration_sec       = 3.0;
    bool        enable             = true;
    bool        cycle_restart      = false;
    bool        toggle_mode        = false;
    bool        restart_audio      = false;
    bool        stop_audio_on_off  = false;
    std::string boss_intro_text;
    std::string boss_mic_device;
    std::function<void(bool, const std::string &, const std::string &)> boss_toggle_cb;
    std::function<void(const std::string &)> log_cb;
};

static std::mt19937 make_seeded_rng() {
    static std::atomic<uint64_t> counter{0};
    std::random_device rd;
    uint64_t t1 = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    uint64_t t2 = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    uint64_t c  = counter.fetch_add(1, std::memory_order_relaxed) + 0x9e3779b97f4a7c15ULL;
    std::seed_seq seq{
        rd(), rd(),
        static_cast<uint32_t>(t1), static_cast<uint32_t>(t1 >> 32),
        static_cast<uint32_t>(t2), static_cast<uint32_t>(t2 >> 32),
        static_cast<uint32_t>(c),  static_cast<uint32_t>(c >> 32)
    };
    return std::mt19937(seq);
}

static bool is_top_level_scene(obs_source_t *src) {
    if (!src || obs_source_is_group(src)) return false;
    const char *id = obs_source_get_unversioned_id(src);
    return id && std::strcmp(id, "scene") == 0;
}

static void set_source_visible_in_all_scenes_ui(const std::string &source_name, bool visible) {
    if (source_name.empty()) return;
    struct VisCtx { std::string name; bool vis; } ctx{ source_name, visible };
    obs_enum_scenes(
        [](void *p, obs_source_t *sc_src) -> bool {
            auto *c = static_cast<VisCtx *>(p);
            if (!is_top_level_scene(sc_src)) return true;
            obs_scene_t *sc = obs_scene_from_source(sc_src);
            if (!sc) return true;
            obs_sceneitem_t *item = obs_scene_find_source(sc, c->name.c_str());
            if (!item) item = obs_scene_find_source_recursive(sc, c->name.c_str());
            if (item) {
                obs_sceneitem_set_visible(item, c->vis);
            }
            return true;
        },
        &ctx
    );
}

static int add_hidden_source_to_scenes_ui(obs_source_t *src, const std::string &name, bool all_scenes) {
    if (!src || name.empty()) return 0;
    int added = 0;
    if (all_scenes) {
        struct AddCtx { obs_source_t *src; std::string name; int added; } ctx{ src, name, 0 };
        obs_enum_scenes(
            [](void *p, obs_source_t *sc_src) -> bool {
                auto *c = static_cast<AddCtx *>(p);
                if (!is_top_level_scene(sc_src)) return true;
                obs_scene_t *sc = obs_scene_from_source(sc_src);
                if (!sc) return true;
                obs_sceneitem_t *it = obs_scene_find_source(sc, c->name.c_str());
                if (!it) {
                    it = obs_scene_add(sc, c->src);
                    if (it) {
                        obs_sceneitem_set_visible(it, false);
                        ++c->added;
                    }
                }
                return true;
            },
            &ctx
        );
        added = ctx.added;
    } else {
        obs_source_t *cur_sc_src = obs_frontend_get_current_scene();
        obs_scene_t  *cur_sc     = cur_sc_src ? obs_scene_from_source(cur_sc_src) : nullptr;
        if (cur_sc) {
            obs_sceneitem_t *it = obs_scene_find_source(cur_sc, name.c_str());
            if (!it) {
                it = obs_scene_add(cur_sc, src);
                if (it) {
                    obs_sceneitem_set_visible(it, false);
                    added = 1;
                }
            }
        }
        if (cur_sc_src) obs_source_release(cur_sc_src);
    }
    return added;
}

static void apply_text_update_ui(const std::string &text_src_name, const std::string &text_val) {
    if (text_src_name.empty() || text_val.empty()) return;
    obs_source_t *src = obs_get_source_by_name(text_src_name.c_str());
    if (!src) return;
    obs_data_t *settings = obs_source_get_settings(src);
    if (settings) {
        obs_data_set_string(settings, "text", text_val.c_str());
        obs_source_update(src, settings);
        obs_data_release(settings);
    }
    obs_source_release(src);
}

static long long pick_random_laser_color_abgr() {
    // Vibrant Blue, Red, and Yellow in OBS 0xAABBGGRR format
    static const long long kColors[3] = {
        0xFFFF961ELL, // Electric Blue   (#FF1E96FF)
        0xFF1E1EFFLL, // Blazing Red     (#FFFF1E1E)
        0xFF26D9FFLL  // Overdrive Yellow (#FFFFD926)
    };
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<int> dist(0, 2);
    return kColors[dist(rng)];
}

static void apply_laser_settings_to_filter(obs_source_t *flt, const std::string &laser_audio_source, bool laser_full_gain, bool randomize_color) {
    if (!flt) return;
    obs_data_t *settings = obs_source_get_settings(flt);
    if (!settings) return;
    if (!laser_audio_source.empty()) {
        obs_data_set_string(settings, "face_detection_overdrive_laser_eyes.audio_level", laser_audio_source.c_str());
    }
    obs_data_set_double(settings, "face_detection_overdrive_laser_eyes.manual_gain", laser_full_gain ? 1.0 : 0.0);
    if (randomize_color) {
        obs_data_set_int(settings, "face_detection_overdrive_laser_eyes.laser_color", pick_random_laser_color_abgr());
    }
    obs_source_update(flt, settings);
    obs_data_release(settings);
}

static void apply_phonk_settings_to_filter(obs_source_t *flt, int skull_idx, bool mobile_bars, double duration_sec) {
    if (!flt) return;
    obs_data_t *settings = obs_source_get_settings(flt);
    if (!settings) return;
    if (skull_idx >= 1 && skull_idx <= 10) {
        obs_data_set_int(settings, "phonk_edit.skull_index", skull_idx);
    }
    obs_data_set_bool(settings, "phonk_edit.mobile_bars", mobile_bars);
    obs_data_set_double(settings, "phonk_edit.effect_duration", (std::clamp)(duration_sec, 1.0, 10.0));
    obs_source_update(flt, settings);
    obs_data_release(settings);
}

static bool attach_phonk_filter_to_source(obs_source_t *target, const std::string &filter_name, const std::string &text_source_name, bool mobile_bars, double duration_sec) {
    if (!target || filter_name.empty()) return false;
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_string(s, "effect", "phonk_edit");
    if (!text_source_name.empty()) {
        obs_data_set_string(s, "phonk_edit.custom_text_source", text_source_name.c_str());
    }
    obs_data_set_bool(s, "phonk_edit.mobile_bars", mobile_bars);
    obs_data_set_double(s, "phonk_edit.effect_duration", (std::clamp)(duration_sec, 1.0, 10.0));
    obs_source_t *flt = obs_source_create("shadertastic_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

static std::string find_bundled_data_file(const char *rel_name) {
    namespace fs = std::filesystem;
    fs::path p = get_plugin_data_dir() / utf8_to_wide(rel_name ? rel_name : "");
    return p.generic_string();
}

static std::string join_bullet_notes(const std::vector<std::string> &notes) {
    std::string out;
    for (size_t i = 0; i < notes.size(); ++i) {
        if (i > 0) out += "\n";
        out += "• " + notes[i];
    }
    return out;
}

static std::string pick_random_phonk_audio_file() {
    namespace fs = std::filesystem;
    fs::path d = get_plugin_data_dir() / L"phonk";
    std::vector<std::string> files;
    std::error_code ec;
    if (fs::exists(d, ec)) {
        for (const auto &entry : fs::directory_iterator(d, ec)) {
            if (!entry.is_regular_file()) continue;
            std::string ext = to_lower_ascii(entry.path().extension().string());
            if (ext == ".ogg" || ext == ".mp3" || ext == ".wav") {
                files.push_back(entry.path().generic_string());
            }
        }
    }
    if (files.empty()) return "";
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<size_t> dist(0, files.size() - 1);
    return files[dist(rng)];
}

static int pick_random_skull_index() {
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<int> dist(1, 10);
    return dist(rng);
}

static bool pick_random_phonk_mobile_bars(bool allow_mobile_bars) {
    if (!allow_mobile_bars) return false;
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<int> coin(0, 1);
    return coin(rng) == 1;
}

static void apply_wobble_settings_to_filter(obs_source_t *flt, double rate_hz, double depth_st, bool chaotic) {
    if (!flt) return;
    obs_data_t *settings = obs_source_get_settings(flt);
    if (!settings) return;
    obs_data_set_double(settings, "lfo_rate", (std::clamp)(rate_hz, 0.5, 12.0));
    obs_data_set_double(settings, "lfo_depth", (std::clamp)(depth_st, 0.5, 8.0));
    obs_data_set_bool(settings, "chaotic_mode", chaotic);
    obs_source_update(flt, settings);
    obs_data_release(settings);
}

static bool attach_wobble_filter_to_source(obs_source_t *target, const std::string &filter_name, double rate_hz, double depth_st, bool chaotic) {
    if (!target || filter_name.empty()) return false;
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        apply_wobble_settings_to_filter(existing, rate_hz, depth_st, chaotic);
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_double(s, "lfo_rate", (std::clamp)(rate_hz, 0.5, 12.0));
    obs_data_set_double(s, "lfo_depth", (std::clamp)(depth_st, 0.5, 8.0));
    obs_data_set_bool(s, "chaotic_mode", chaotic);
    obs_source_t *flt = obs_source_create("redeemfx_pitch_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

static std::string format_semitones_label(bool octave_down, double semitones) {
    double st = (std::clamp)(semitones, 0.5, 12.0);
    double rounded = std::round(st);
    char buf[32];
    if (std::fabs(st - rounded) < 0.05) {
        std::snprintf(buf, sizeof(buf), "%s%d st", octave_down ? "-" : "+", static_cast<int>(rounded));
    } else {
        std::snprintf(buf, sizeof(buf), "%s%.1f st", octave_down ? "-" : "+", st);
    }
    return std::string(buf);
}

static void apply_octave_settings_to_filter(obs_source_t *flt, bool octave_down, double semitones) {
    if (!flt) return;
    obs_data_t *settings = obs_source_get_settings(flt);
    if (!settings) return;
    obs_data_set_bool(settings, "octave_down", octave_down);
    obs_data_set_double(settings, "semitones", (std::clamp)(semitones, 0.5, 12.0));
    obs_source_update(flt, settings);
    obs_data_release(settings);
}

static bool attach_octave_filter_to_source(obs_source_t *target, const std::string &filter_name, bool octave_down, double semitones) {
    if (!target || filter_name.empty()) return false;
    double st = (std::clamp)(semitones, 0.5, 12.0);
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        apply_octave_settings_to_filter(existing, octave_down, st);
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_bool(s, "octave_down", octave_down);
    obs_data_set_double(s, "semitones", st);
    obs_source_t *flt = obs_source_create("redeemfx_octave_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

static void apply_low_bitrate_settings_to_filter(obs_source_t *flt, double bitrate_kbps) {
    if (!flt) return;
    obs_data_t *settings = obs_source_get_settings(flt);
    if (!settings) return;
    obs_data_set_double(settings, "bitrate_kbps", (std::clamp)(bitrate_kbps, 4.0, 32.0));
    obs_source_update(flt, settings);
    obs_data_release(settings);
}

static bool attach_low_bitrate_filter_to_source(obs_source_t *target, const std::string &filter_name, double bitrate_kbps) {
    if (!target || filter_name.empty()) return false;
    double br = (std::clamp)(bitrate_kbps, 4.0, 32.0);
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        apply_low_bitrate_settings_to_filter(existing, br);
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_double(s, "bitrate_kbps", br);
    obs_source_t *flt = obs_source_create("redeemfx_lowbitrate_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

// -----------------------------------------------------------------------------
// Native OBS Webcam Bounce Engine (inspired by insin/obs-bounce, MIT)
// All obs_sceneitem_* calls run strictly on OBS_TASK_UI!
// -----------------------------------------------------------------------------

struct UiBounceState {
    std::string scene_name;
    std::string source_name;
    vec2 orig_pos{0.0f, 0.0f};
    vec2 cur_pos{0.0f, 0.0f};
    vec2 return_start_pos{0.0f, 0.0f};
    bool throw_mode = false;
    float speed = 6.0f;
    float dvd_vx = 6.0f;
    float dvd_vy = 6.0f;
    int ticks_alive = 0;
    int corner_cooldown = 0;
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    int wait_frames = 0;
    bool returning = false;
    int return_frame = 0;
    std::function<void(const std::string &)> on_corner_hit;
    static constexpr int RETURN_FRAMES = 22; // ~350ms smooth cubic ease-out back home
};

// Accessed ONLY on OBS UI thread!
static std::unordered_map<std::string, UiBounceState> g_ui_bounces;
static std::atomic<int> g_ui_bounce_count{0};
static std::atomic<bool> g_bounce_tick_inflight{false};

constexpr float BOUNCE_SPACE_W = 1920.0f;
constexpr float BOUNCE_SPACE_H = 1080.0f;

static obs_sceneitem_t *find_item_in_scene_by_name(const std::string &scene_name, const std::string &source_name) {
    obs_source_t *sc_src = scene_name.empty()
        ? obs_frontend_get_current_scene()
        : obs_get_source_by_name(scene_name.c_str());
    if (!sc_src) return nullptr;
    obs_scene_t *sc = obs_scene_from_source(sc_src);
    obs_sceneitem_t *item = nullptr;
    if (sc) {
        // Prefer direct top-level scene item (exact 1920x1080 canvas coordinates) before nested groups
        item = obs_scene_find_source(sc, source_name.c_str());
        if (!item) {
            item = obs_scene_find_source_recursive(sc, source_name.c_str());
        }
    }
    obs_source_release(sc_src);
    return item;
}

static void compute_item_canvas_rect(obs_sceneitem_t *item, float &out_left, float &out_top, float &out_right, float &out_bottom) {
    obs_matrix4 m{};
    obs_sceneitem_get_box_transform(item, &m);

    float xs[4] = {
        m.t.x,
        m.x.x + m.t.x,
        m.y.x + m.t.x,
        m.x.x + m.y.x + m.t.x
    };
    float ys[4] = {
        m.t.y,
        m.x.y + m.t.y,
        m.y.y + m.t.y,
        m.x.y + m.y.y + m.t.y
    };
    float l = (std::min)({xs[0], xs[1], xs[2], xs[3]});
    float r = (std::max)({xs[0], xs[1], xs[2], xs[3]});
    float t = (std::min)({ys[0], ys[1], ys[2], ys[3]});
    float b = (std::max)({ys[0], ys[1], ys[2], ys[3]});

    if ((r - l) >= 1.0f && (b - t) >= 1.0f) {
        out_left = l;
        out_top = t;
        out_right = r;
        out_bottom = b;
        return;
    }

    // Fallback when source dimensions/box_transform are not initialized yet
    obs_source_t *src = obs_sceneitem_get_source(item);
    float raw_w = (src && obs_source_get_width(src) > 0)  ? static_cast<float>(obs_source_get_width(src))  : 320.0f;
    float raw_h = (src && obs_source_get_height(src) > 0) ? static_cast<float>(obs_source_get_height(src)) : 180.0f;

    obs_sceneitem_crop crop{};
    obs_sceneitem_get_crop(item, &crop);
    float cropped_w = (std::max)(16.0f, raw_w - static_cast<float>(crop.left + crop.right));
    float cropped_h = (std::max)(16.0f, raw_h - static_cast<float>(crop.top + crop.bottom));

    vec2 sc{};
    obs_sceneitem_get_scale(item, &sc);
    float disp_w = cropped_w;
    float disp_h = cropped_h;
    enum obs_bounds_type bt = obs_sceneitem_get_bounds_type(item);
    if (bt != OBS_BOUNDS_NONE) {
        vec2 bnd{};
        obs_sceneitem_get_bounds(item, &bnd);
        if (bnd.x > 1.0f && bnd.y > 1.0f) {
            disp_w = bnd.x;
            disp_h = bnd.y;
        }
    } else {
        float sx = std::fabs(sc.x) < 0.01f ? 1.0f : std::fabs(sc.x);
        float sy = std::fabs(sc.y) < 0.01f ? 1.0f : std::fabs(sc.y);
        disp_w = cropped_w * sx;
        disp_h = cropped_h * sy;
    }

    uint32_t align = obs_sceneitem_get_alignment(item);
    float ax = (align & OBS_ALIGN_LEFT) ? 0.0f : ((align & OBS_ALIGN_RIGHT)  ? 1.0f : 0.5f);
    float ay = (align & OBS_ALIGN_TOP)  ? 0.0f : ((align & OBS_ALIGN_BOTTOM) ? 1.0f : 0.5f);
    if (sc.x < 0.0f) ax = 1.0f - ax;
    if (sc.y < 0.0f) ay = 1.0f - ay;

    vec2 pos{};
    obs_sceneitem_get_pos(item, &pos);
    float rad = obs_sceneitem_get_rot(item) * 0.0174532925f;
    float cs = std::cos(rad);
    float sn = std::sin(rad);
    float lx0 = -ax * disp_w, lx1 = (1.0f - ax) * disp_w;
    float ly0 = -ay * disp_h, ly1 = (1.0f - ay) * disp_h;
    float cx[4] = { lx0, lx1, lx0, lx1 };
    float cy[4] = { ly0, ly0, ly1, ly1 };
    out_left = out_right = pos.x + cx[0] * cs - cy[0] * sn;
    out_top  = out_bottom = pos.y + cx[0] * sn + cy[0] * cs;
    for (int i = 1; i < 4; ++i) {
        float px = pos.x + cx[i] * cs - cy[i] * sn;
        float py = pos.y + cx[i] * sn + cy[i] * cs;
        out_left   = (std::min)(out_left, px);
        out_right  = (std::max)(out_right, px);
        out_top    = (std::min)(out_top, py);
        out_bottom = (std::max)(out_bottom, py);
    }
}

static void compute_item_bounds_extents(obs_sceneitem_t *item, float &min_x, float &max_x, float &min_y, float &max_y, float scene_w, float scene_h) {
    float rl = 0.0f, rt = 0.0f, rr = 0.0f, rb = 0.0f;
    compute_item_canvas_rect(item, rl, rt, rr, rb);

    vec2 pos{};
    obs_sceneitem_get_pos(item, &pos);

    float off_left   = pos.x - rl;
    float off_right  = rr - pos.x;
    float off_top    = pos.y - rt;
    float off_bottom = rb - pos.y;

    min_x = off_left;
    max_x = scene_w - off_right;
    if (max_x < min_x) {
        float mid = 0.5f * (min_x + max_x);
        min_x = max_x = mid;
    }

    min_y = off_top;
    max_y = scene_h - off_bottom;
    if (max_y < min_y) {
        float mid = 0.5f * (min_y + max_y);
        min_y = max_y = mid;
    }
}

static bool ensure_niceshot_audio_source_ui() {
    const char *name = "DVD Nice Shot Audio";
    obs_source_t *asrc = obs_get_source_by_name(name);
    if (!asrc) {
        std::string afile = find_bundled_data_file("niceshot.wav");
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        obs_data_set_string(s, "local_file", afile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", true);
        asrc = obs_source_create("ffmpeg_source", name, s, nullptr);
        obs_data_release(s);
        if (!asrc) return false;
        obs_source_set_volume(asrc, 0.65f);
        add_hidden_source_to_scenes_ui(asrc, name, true);
        obs_source_media_stop(asrc);
        obs_source_release(asrc);
        return true;
    }
    obs_data_t *s = obs_source_get_settings(asrc);
    if (s) {
        if (!obs_data_get_bool(s, "close_when_inactive")) {
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_source_update(asrc, s);
        }
        obs_data_release(s);
    }
    add_hidden_source_to_scenes_ui(asrc, name, true);
    obs_source_release(asrc);
    return false;
}

static void play_niceshot_audio_ui() {
    const char *name = "DVD Nice Shot Audio";
    ensure_niceshot_audio_source_ui();
    obs_source_t *asrc = obs_get_source_by_name(name);
    if (asrc) {
        set_source_visible_in_all_scenes_ui(name, true);
        obs_source_media_restart(asrc);
        obs_source_release(asrc);
    }
}

static void stop_niceshot_audio_ui(void *) {
    const char *name = "DVD Nice Shot Audio";
    obs_source_t *asrc = obs_get_source_by_name(name);
    if (asrc) {
        obs_source_media_stop(asrc);
        obs_source_release(asrc);
    }
    set_source_visible_in_all_scenes_ui(name, false);
}

struct BounceCmdTask {
    std::string source_name;
    bool start_cmd  = false;
    bool toggle_cmd = false;
    bool stop_cmd   = false;
    bool instant_restore = false;
    bool throw_mode = false;
    float speed     = 6.0f;
    std::function<void(const std::string &)> on_corner_hit;
    std::function<void(const std::string &)> log_cb;
};

static void run_bounce_cmd_ui(void *param) {
    auto *cmd = static_cast<BounceCmdTask *>(param);
    std::string key = to_lower_ascii(cmd->source_name);

    if (cmd->instant_restore) {
        for (auto &kv : g_ui_bounces) {
            obs_sceneitem_t *item = find_item_in_scene_by_name(kv.second.scene_name, kv.second.source_name);
            if (!item) item = find_item_in_scene_by_name("", kv.second.source_name);
            if (item) {
                obs_sceneitem_set_pos(item, &kv.second.orig_pos);
            }
        }
        g_ui_bounces.clear();
        g_ui_bounce_count.store(0);
        delete cmd;
        return;
    }

    if (cmd->toggle_cmd) {
        auto it = g_ui_bounces.find(key);
        if (it != g_ui_bounces.end() && !it->second.returning) {
            it->second.returning = true;
            it->second.return_frame = 0;
            it->second.return_start_pos = it->second.cur_pos;
            delete cmd;
            return;
        }
        cmd->start_cmd = true;
    }

    if (cmd->stop_cmd) {
        auto it = g_ui_bounces.find(key);
        if (it != g_ui_bounces.end()) {
            it->second.returning = true;
            it->second.return_frame = 0;
            it->second.return_start_pos = it->second.cur_pos;
        }
        delete cmd;
        return;
    }

    if (cmd->start_cmd) {
        if (cmd->source_name.empty()) {
            if (cmd->log_cb) cmd->log_cb("Warning: Select a Webcam/Source for Webcam Bounce.");
            delete cmd;
            return;
        }
        obs_source_t *cur_sc = obs_frontend_get_current_scene();
        std::string sc_name = (cur_sc && obs_source_get_name(cur_sc)) ? obs_source_get_name(cur_sc) : "";
        if (cur_sc) obs_source_release(cur_sc);

        obs_sceneitem_t *item = find_item_in_scene_by_name(sc_name, cmd->source_name);
        if (!item) {
            if (cmd->log_cb) cmd->log_cb("Warning: Source '" + cmd->source_name + "' not found in current scene '" + sc_name + "'.");
            delete cmd;
            return;
        }

        auto rng = make_seeded_rng();
        std::uniform_int_distribution<int> coin(0, 1);
        std::uniform_real_distribution<float> ang_dist(0.38f, 1.19f); // ~22 deg to 68 deg (never flat or stuck at 45!)

        auto it = g_ui_bounces.find(key);
        UiBounceState st;
        if (it != g_ui_bounces.end() && it->second.scene_name == sc_name) {
            // Preserve true original home position if restarting mid-bounce or mid-return!
            st = it->second;
            obs_sceneitem_get_pos(item, &st.cur_pos);
            st.returning = false;
            st.return_frame = 0;
        } else {
            st.scene_name  = sc_name;
            st.source_name = cmd->source_name;
            obs_sceneitem_get_pos(item, &st.orig_pos);
            st.cur_pos = st.orig_pos;
        }
        st.throw_mode    = cmd->throw_mode;
        st.speed         = (std::clamp)(cmd->speed, 1.0f, 30.0f);
        st.on_corner_hit = cmd->on_corner_hit;
        st.ticks_alive   = 0;
        st.corner_cooldown = 0;

        if (!st.throw_mode) {
            float min_x = 0.0f, max_x = BOUNCE_SPACE_W, min_y = 0.0f, max_y = BOUNCE_SPACE_H;
            compute_item_bounds_extents(item, min_x, max_x, min_y, max_y, BOUNCE_SPACE_W, BOUNCE_SPACE_H);
            float theta = ang_dist(rng);
            float sx = (coin(rng) == 1) ? 1.0f : -1.0f;
            float sy = (coin(rng) == 1) ? 1.0f : -1.0f;
            if (st.cur_pos.x <= min_x + 4.0f) sx = 1.0f;
            else if (st.cur_pos.x >= max_x - 4.0f) sx = -1.0f;
            if (st.cur_pos.y <= min_y + 4.0f) sy = 1.0f;
            else if (st.cur_pos.y >= max_y - 4.0f) sy = -1.0f;
            float total_spd = st.speed * 1.41421356f;
            st.dvd_vx = sx * std::cos(theta) * total_spd;
            st.dvd_vy = sy * std::sin(theta) * total_spd;
        } else {
            std::uniform_real_distribution<float> vx_dist(-45.0f, 45.0f);
            std::uniform_real_distribution<float> vy_dist(-38.0f, -20.0f);
            st.vel_x = vx_dist(rng);
            if (std::fabs(st.vel_x) < 12.0f) st.vel_x = (st.vel_x < 0.0f) ? -22.0f : 22.0f;
            st.vel_y = vy_dist(rng);
            st.wait_frames = 0;
        }

        g_ui_bounces[key] = std::move(st);
        g_ui_bounce_count.store(static_cast<int>(g_ui_bounces.size()));
    }
    delete cmd;
}

static void run_bounce_tick_ui(void *) {
    static thread_local std::mt19937 rng = make_seeded_rng();

    for (auto it = g_ui_bounces.begin(); it != g_ui_bounces.end();) {
        UiBounceState &st = it->second;
        obs_sceneitem_t *item = find_item_in_scene_by_name(st.scene_name, st.source_name);
        if (!item) item = find_item_in_scene_by_name("", st.source_name);
        if (!item) {
            it = g_ui_bounces.erase(it);
            continue;
        }

        if (st.returning) {
            ++st.return_frame;
            float t = (std::min)(1.0f, static_cast<float>(st.return_frame) / static_cast<float>(UiBounceState::RETURN_FRAMES));
            // Smooth cubic ease-out back to exact original coordinates
            float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
            vec2 p{};
            p.x = st.return_start_pos.x + (st.orig_pos.x - st.return_start_pos.x) * ease;
            p.y = st.return_start_pos.y + (st.orig_pos.y - st.return_start_pos.y) * ease;
            st.cur_pos = p;
            obs_sceneitem_set_pos(item, &p);
            if (st.return_frame >= UiBounceState::RETURN_FRAMES) {
                obs_sceneitem_set_pos(item, &st.orig_pos);
                it = g_ui_bounces.erase(it);
                continue;
            }
            ++it;
            continue;
        }

        // Always bounce strictly within 1920x1080 canvas space
        float min_x = 0.0f, max_x = BOUNCE_SPACE_W, min_y = 0.0f, max_y = BOUNCE_SPACE_H;
        compute_item_bounds_extents(item, min_x, max_x, min_y, max_y, BOUNCE_SPACE_W, BOUNCE_SPACE_H);
        vec2 next = st.cur_pos;

        if (!st.throw_mode) {
            ++st.ticks_alive;
            if (st.corner_cooldown > 0) --st.corner_cooldown;

            bool can_move_x = (max_x - min_x > 8.0f);
            bool can_move_y = (max_y - min_y > 8.0f);
            bool hit_x = false;
            bool hit_y = false;

            next.x += st.dvd_vx;
            next.y += st.dvd_vy;

            if (next.x >= max_x) {
                next.x = max_x;
                st.dvd_vx = -std::fabs(st.dvd_vx);
                if (can_move_x) hit_x = true;
            } else if (next.x <= min_x) {
                next.x = min_x;
                st.dvd_vx = std::fabs(st.dvd_vx);
                if (can_move_x) hit_x = true;
            }

            if (next.y >= max_y) {
                next.y = max_y;
                st.dvd_vy = -std::fabs(st.dvd_vy);
                if (can_move_y) hit_y = true;
            } else if (next.y <= min_y) {
                next.y = min_y;
                st.dvd_vy = std::fabs(st.dvd_vy);
                if (can_move_y) hit_y = true;
            }

            float corner_tol = (std::max)(26.0f, st.speed * 3.5f);
            bool near_x_edge = can_move_x && ((next.x - min_x) <= corner_tol || (max_x - next.x) <= corner_tol);
            bool near_y_edge = can_move_y && ((next.y - min_y) <= corner_tol || (max_y - next.y) <= corner_tol);
            bool corner_hit = (st.ticks_alive >= 15) && (st.corner_cooldown == 0) &&
                              ((hit_x && hit_y) || (hit_x && near_y_edge) || (hit_y && near_x_edge));
            if (corner_hit) {
                st.corner_cooldown = 35;
                play_niceshot_audio_ui();
                if (st.on_corner_hit) {
                    st.on_corner_hit(it->first);
                }
            }
        } else {
            // Exact insin/obs-bounce Throw & Bounce physics
            if (st.vel_x == 0.0f && st.vel_y == 0.0f && st.wait_frames > 0) {
                --st.wait_frames;
                if (st.wait_frames == 0) {
                    std::uniform_real_distribution<float> vx_d(-48.0f, 48.0f);
                    std::uniform_real_distribution<float> vy_d(-40.0f, -20.0f);
                    st.vel_x = vx_d(rng);
                    if (std::fabs(st.vel_x) < 12.0f) st.vel_x = (st.vel_x < 0.0f) ? -22.0f : 22.0f;
                    st.vel_y = vy_d(rng);
                }
                ++it;
                continue;
            }
            if (st.vel_y == 0.0f && std::fabs(st.vel_x) < 0.75f) {
                st.vel_x = 0.0f;
                st.wait_frames = 35;
                ++it;
                continue;
            }

            bool was_bottomed = (next.y >= max_y - 0.5f);
            next.x += st.vel_x;
            next.y += st.vel_y;

            if (next.y >= max_y) {
                next.y = max_y;
                st.vel_y = was_bottomed ? 0.0f : -(st.vel_y * 0.80f);
            } else if (next.y <= min_y) {
                next.y = min_y;
                st.vel_y = -(st.vel_y * 0.80f);
            }

            if (next.x >= max_x) {
                next.x = max_x;
                st.vel_x = -(st.vel_x * 0.80f);
            } else if (next.x <= min_x) {
                next.x = min_x;
                st.vel_x = -(st.vel_x * 0.80f);
            }

            if (st.vel_y != 0.0f) {
                st.vel_y += 0.98f;
                st.vel_y *= 0.99f;
            }
            st.vel_x *= 0.99f;
            if (next.y >= max_y - 0.5f) {
                st.vel_x *= 0.95f;
            }
        }

        st.cur_pos = next;
        obs_sceneitem_set_pos(item, &next);
        ++it;
    }

    g_ui_bounce_count.store(static_cast<int>(g_ui_bounces.size()));
    g_bounce_tick_inflight.store(false);
}

static bool attach_boss_filter_to_source(obs_source_t *target, const std::string &filter_name) {
    if (!target || filter_name.empty()) return false;
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_string(s, "effect", "boss_tiktok_edit");
    obs_source_t *flt = obs_source_create("shadertastic_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

static void remove_filter_by_name_ui(obs_source_t *src, const char *filter_name) {
    if (!src || !filter_name) return;
    obs_source_t *flt = obs_source_get_filter_by_name(src, filter_name);
    if (flt) {
        obs_source_set_enabled(flt, false);
        obs_source_filter_remove(src, flt);
        obs_source_release(flt);
    }
}

static bool attach_face_punch_filter_to_source(obs_source_t *target, const std::string &filter_name) {
    if (!target || filter_name.empty()) return false;
    static constexpr const char *kEffectId = "face_detection_face_punch_v3";
    static constexpr const char *kSrcProp  = "face_detection_face_punch_v3.punch_video_source";
    static constexpr const char *kVidName  = "Face Punch Video";

    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        std::string cur_eff, cur_src;
        obs_data_t *es = obs_source_get_settings(existing);
        if (es) {
            const char *eff = obs_data_get_string(es, "effect");
            if (eff) cur_eff = eff;
            const char *ps = obs_data_get_string(es, kSrcProp);
            if (ps) cur_src = ps;
            if (cur_eff == kEffectId) {
                if (cur_src != kVidName) {
                    obs_data_set_string(es, kSrcProp, kVidName);
                    obs_source_update(existing, es);
                }
                obs_data_release(es);
                obs_source_release(existing);
                return false;
            }
            obs_data_release(es);
        }
        obs_source_set_enabled(existing, false);
        obs_source_filter_remove(target, existing);
        obs_source_release(existing);
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_string(s, "effect", kEffectId);
    obs_data_set_string(s, kSrcProp, kVidName);
    obs_source_t *flt = obs_source_create("shadertastic_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

// -----------------------------------------------------------------------------
// Musor Drop Engine (UI-thread audio ducking + 10% black dim + chroma-keyed video)
// -----------------------------------------------------------------------------

static std::unordered_map<std::string, float> g_musor_saved_vols;
static bool g_musor_active = false;

struct MusorCmdTask {
    bool enable = true;
    std::function<void(const std::string &)> log_cb;
};

static void run_musor_cmd_ui(void *param) {
    auto *cmd = static_cast<MusorCmdTask *>(param);
    const std::string dim_name = "Musor Drop Dim";
    const std::string vid_name = "Musor Drop Video";

    if (cmd->enable) {
        if (!g_musor_active) {
            g_musor_saved_vols.clear();
            struct DuckCtx {
                std::string skip_name;
                std::unordered_map<std::string, float> *saved;
            } dctx{ to_lower_ascii(vid_name), &g_musor_saved_vols };

            obs_enum_sources(
                [](void *p, obs_source_t *src) -> bool {
                    auto *c = static_cast<DuckCtx *>(p);
                    if (!(obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO)) return true;
                    const char *nm = obs_source_get_name(src);
                    if (!nm || !nm[0]) return true;
                    std::string sname(nm);
                    if (to_lower_ascii(sname) == c->skip_name) return true;
                    float vol = obs_source_get_volume(src);
                    (*c->saved)[sname] = vol;
                    obs_source_set_volume(src, vol * 0.55f); // Gently dip other audio sources (~-5.2 dB)
                    return true;
                },
                &dctx
            );
            g_musor_active = true;
        }

        set_source_visible_in_all_scenes_ui(dim_name, true);
        set_source_visible_in_all_scenes_ui(vid_name, true);

        obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str());
        if (vsrc) {
            obs_source_media_restart(vsrc);
            obs_source_release(vsrc);
        } else if (cmd->log_cb) {
            cmd->log_cb("Warning: 'Musor Drop Video' not found — click Generate Assets on Musor Drop first.");
        }
    } else {
        obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str());
        if (vsrc) {
            obs_source_media_stop(vsrc);
            obs_source_release(vsrc);
        }
        set_source_visible_in_all_scenes_ui(vid_name, false);
        set_source_visible_in_all_scenes_ui(dim_name, false);

        if (g_musor_active) {
            for (const auto &kv : g_musor_saved_vols) {
                obs_source_t *src = obs_get_source_by_name(kv.first.c_str());
                if (src) {
                    obs_source_set_volume(src, kv.second);
                    obs_source_release(src);
                }
            }
            g_musor_saved_vols.clear();
            g_musor_active = false;
        }
    }
    delete cmd;
}

// -----------------------------------------------------------------------------
// Tomato Splat Engine (Blue-screen tomato throw+splat video keyed over webcam)
// -----------------------------------------------------------------------------

static void position_overlay_box_on_item_ui(obs_sceneitem_t *ov_item, float target_cx, float target_cy, float box_w, float box_h) {
    if (!ov_item) return;
    uint32_t tal = obs_sceneitem_get_alignment(ov_item);
    float tax = (tal & OBS_ALIGN_LEFT) ? 0.0f : ((tal & OBS_ALIGN_RIGHT)  ? 1.0f : 0.5f);
    float tay = (tal & OBS_ALIGN_TOP)  ? 0.0f : ((tal & OBS_ALIGN_BOTTOM) ? 1.0f : 0.5f);
    vec2 pos{};
    pos.x = target_cx - (0.5f - tax) * box_w;
    pos.y = target_cy - (0.5f - tay) * box_h;
    vec2 bnd{ box_w, box_h };
    obs_sceneitem_set_pos(ov_item, &pos);
    obs_sceneitem_set_bounds_type(ov_item, OBS_BOUNDS_SCALE_INNER);
    obs_sceneitem_set_bounds(ov_item, &bnd);
    obs_sceneitem_set_bounds_alignment(ov_item, OBS_ALIGN_CENTER);
}

static void attach_chroma_key_ui(obs_source_t *src, const char *filter_name, const char *color_type, int similarity, int smoothness, int spill) {
    if (!src || !filter_name) return;
    obs_source_t *ck = obs_source_get_filter_by_name(src, filter_name);
    if (!ck) {
        obs_data_t *ks = obs_data_create();
        obs_data_set_string(ks, "key_color_type", color_type);
        obs_data_set_int(ks, "similarity", similarity);
        obs_data_set_int(ks, "smoothness", smoothness);
        obs_data_set_int(ks, "spill", spill);
        ck = obs_source_create("chroma_key_filter_v2", filter_name, ks, nullptr);
        if (!ck) ck = obs_source_create("chroma_key_filter", filter_name, ks, nullptr);
        obs_data_release(ks);
        if (ck) {
            obs_source_filter_add(src, ck);
        }
    } else {
        obs_data_t *ks = obs_source_get_settings(ck);
        if (ks) {
            obs_data_set_string(ks, "key_color_type", color_type);
            obs_data_set_int(ks, "similarity", similarity);
            obs_data_set_int(ks, "smoothness", smoothness);
            obs_data_set_int(ks, "spill", spill);
            obs_source_update(ck, ks);
            obs_data_release(ks);
        }
    }
    if (ck) obs_source_release(ck);
}

constexpr int MAX_TOMATO_SLOTS = 8;

static std::string tomato_slot_source_name(int slot_idx) {
    if (slot_idx <= 0) return "Tomato Splat Video";
    return "Tomato Splat Video " + std::to_string(slot_idx + 1);
}

static obs_source_t *ensure_tomato_slot_source_ui(int slot_idx, bool add_all_scenes) {
    std::string vid_name = tomato_slot_source_name(slot_idx);
    std::string vfile = find_bundled_data_file("tomato_splat.mp4");

    obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str());
    if (!vsrc) {
        if (vfile.empty()) return nullptr;
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        obs_data_set_string(s, "local_file", vfile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", true);
        vsrc = obs_source_create("ffmpeg_source", vid_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (!vsrc) return nullptr;
        obs_source_set_volume(vsrc, slot_idx == 0 ? 0.70f : 0.45f);
        obs_source_media_stop(vsrc);
    } else {
        obs_data_t *s = obs_source_get_settings(vsrc);
        if (s) {
            const char *cur_lf = obs_data_get_string(s, "local_file");
            bool changed = false;
            if (!obs_data_get_bool(s, "close_when_inactive")) {
                obs_data_set_bool(s, "close_when_inactive", true);
                obs_data_set_bool(s, "restart_on_activate", true);
                changed = true;
            }
            if (!vfile.empty() && (!cur_lf || std::strcmp(cur_lf, vfile.c_str()) != 0)) {
                obs_data_set_bool(s, "is_local_file", true);
                obs_data_set_string(s, "local_file", vfile.c_str());
                changed = true;
            }
            if (changed) obs_source_update(vsrc, s);
            obs_data_release(s);
        }
    }

    attach_chroma_key_ui(vsrc, "Tomato Splat Blue Key", "blue", 400, 80, 100);

    auto attach_to_scene = [&](obs_scene_t *sc) {
        if (!sc) return;
        if (!obs_scene_find_source(sc, vid_name.c_str())) {
            obs_sceneitem_t *it = obs_scene_add(sc, vsrc);
            if (it) {
                vec2 pos{0.0f, 0.0f};
                vec2 bnd{1920.0f, 1080.0f};
                obs_sceneitem_set_pos(it, &pos);
                obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
                obs_sceneitem_set_bounds(it, &bnd);
                obs_sceneitem_set_bounds_alignment(it, OBS_ALIGN_CENTER);
                obs_sceneitem_set_visible(it, false);
            }
        }
    };

    if (add_all_scenes) {
        struct TCtx { decltype(attach_to_scene) *fn; } tctx{ &attach_to_scene };
        obs_enum_scenes(
            [](void *p, obs_source_t *sc_src) -> bool {
                auto *c = static_cast<TCtx *>(p);
                if (!is_top_level_scene(sc_src)) return true;
                (*c->fn)(obs_scene_from_source(sc_src));
                return true;
            },
            &tctx
        );
    } else {
        obs_source_t *cur_sc = obs_frontend_get_current_scene();
        if (cur_sc) {
            attach_to_scene(obs_scene_from_source(cur_sc));
            obs_source_release(cur_sc);
        }
    }
    return vsrc;
}

struct TomatoCmdTask {
    bool enable = true;
    int slot_index = 0; // <0 on disable means stop & hide all tomato slots
    bool apply_all_scenes = true;
    std::string target_source;
    std::function<void(const std::string &)> log_cb;
};

static void run_tomato_cmd_ui(void *param) {
    auto *cmd = static_cast<TomatoCmdTask *>(param);

    if (cmd->enable) {
        std::string vid_name = tomato_slot_source_name(cmd->slot_index);
        obs_source_t *vsrc = ensure_tomato_slot_source_ui(cmd->slot_index, cmd->apply_all_scenes);
        if (!vsrc) {
            if (cmd->log_cb) cmd->log_cb("Warning: '" + vid_name + "' not found — click Generate Assets on Tomato Splat first.");
            delete cmd;
            return;
        }

        obs_source_t *cur_sc_src = obs_frontend_get_current_scene();
        if (cur_sc_src) {
            obs_scene_t *sc = obs_scene_from_source(cur_sc_src);
            if (sc) {
                obs_sceneitem_t *t_item = obs_scene_find_source(sc, vid_name.c_str());
                if (t_item) {
                    auto rng = make_seeded_rng();
                    bool is_mega = (std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < 0.30f);
                    bool positioned_on_cam = false;

                    if (!cmd->target_source.empty()) {
                        obs_sceneitem_t *cam_item = obs_scene_find_source(sc, cmd->target_source.c_str());
                        if (!cam_item) cam_item = obs_scene_find_source_recursive(sc, cmd->target_source.c_str());
                        if (cam_item) {
                            float cl = 0.0f, ct = 0.0f, cr = 0.0f, cb = 0.0f;
                            compute_item_canvas_rect(cam_item, cl, ct, cr, cb);
                            float cw = cr - cl;
                            float ch = cb - ct;
                            float cx = 0.5f * (cl + cr);
                            float cy = 0.5f * (ct + cb);
                            float scale_mult = is_mega
                                ? std::uniform_real_distribution<float>(2.35f, 3.10f)(rng)
                                : std::uniform_real_distribution<float>(1.30f, 2.25f)(rng);
                            float bw = (std::clamp)(cw * scale_mult, 480.0f, 2500.0f);
                            float bh = (std::clamp)(ch * scale_mult, 300.0f, 1500.0f);
                            float jx = std::uniform_real_distribution<float>(-0.34f, 0.34f)(rng) * cw;
                            float jy = std::uniform_real_distribution<float>(-0.28f, 0.28f)(rng) * ch;
                            position_overlay_box_on_item_ui(t_item, cx + jx, cy + jy, bw, bh);
                            positioned_on_cam = true;
                        }
                    }

                    if (!positioned_on_cam) {
                        float scale_mult = is_mega
                            ? std::uniform_real_distribution<float>(1.40f, 1.85f)(rng)
                            : std::uniform_real_distribution<float>(0.75f, 1.35f)(rng);
                        float bw = 1920.0f * scale_mult;
                        float bh = 1080.0f * scale_mult;
                        float jx = std::uniform_real_distribution<float>(-420.0f, 420.0f)(rng);
                        float jy = std::uniform_real_distribution<float>(-240.0f, 240.0f)(rng);
                        position_overlay_box_on_item_ui(t_item, 960.0f + jx, 540.0f + jy, bw, bh);
                    }
                }
            }
            obs_source_release(cur_sc_src);
        }

        set_source_visible_in_all_scenes_ui(vid_name, true);
        obs_source_media_restart(vsrc);
        obs_source_release(vsrc);
    } else {
        int start_s = (cmd->slot_index < 0) ? 0 : cmd->slot_index;
        int end_s   = (cmd->slot_index < 0) ? (MAX_TOMATO_SLOTS - 1) : cmd->slot_index;
        for (int s = start_s; s <= end_s; ++s) {
            std::string vid_name = tomato_slot_source_name(s);
            obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str());
            if (vsrc) {
                obs_source_media_stop(vsrc);
                obs_source_release(vsrc);
            }
            set_source_visible_in_all_scenes_ui(vid_name, false);
        }
    }
    delete cmd;
}

static std::string make_punch_temp_mix_path() {
    static std::atomic<int> g_mix_slot{ 0 };
    int slot = g_mix_slot.fetch_add(1, std::memory_order_relaxed) & 1;
    try {
        std::filesystem::path p = std::filesystem::temp_directory_path() /
            ("redeemfx_punch_mix_" + std::to_string(slot) + ".wav");
        auto u8 = p.u8string();
        return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
    } catch (...) {
        return "";
    }
}

static obs_source_t *ensure_punch_video_source_ui(bool *out_created = nullptr) {
    if (out_created) *out_created = false;
    const std::string vid_name = "Face Punch Video";
    std::string vfile = find_bundled_data_file("face_punch.mp4");
    obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str());
    if (!vsrc) {
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        if (!vfile.empty()) obs_data_set_string(s, "local_file", vfile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", false);
        obs_data_set_bool(s, "clear_on_media_end", true);
        vsrc = obs_source_create("ffmpeg_source", vid_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (vsrc && out_created) *out_created = true;
    } else {
        obs_data_t *s = obs_source_get_settings(vsrc);
        if (s) {
            obs_data_set_bool(s, "is_local_file", true);
            if (!vfile.empty()) obs_data_set_string(s, "local_file", vfile.c_str());
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_data_set_bool(s, "looping", false);
            obs_data_set_bool(s, "close_when_inactive", false);
            obs_data_set_bool(s, "clear_on_media_end", true);
            obs_source_update(vsrc, s);
            obs_data_release(s);
        }
    }
    if (vsrc) {
        obs_source_set_volume(vsrc, 0.0f);
        remove_filter_by_name_ui(vsrc, "Face Punch Chroma Key");
        add_hidden_source_to_scenes_ui(vsrc, vid_name, true);
        set_source_visible_in_all_scenes_ui(vid_name, false);
    }
    return vsrc;
}

static obs_source_t *ensure_punch_audio_source_ui(const std::string &wav_path, bool *out_created = nullptr) {
    if (out_created) *out_created = false;
    const std::string aud_name = "Face Punch Audio";
    obs_source_t *asrc = obs_get_source_by_name(aud_name.c_str());
    if (!asrc) {
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        if (!wav_path.empty()) obs_data_set_string(s, "local_file", wav_path.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", true);
        asrc = obs_source_create("ffmpeg_source", aud_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (asrc) {
            obs_source_set_volume(asrc, 0.85f);
            if (out_created) *out_created = true;
        }
    } else {
        obs_data_t *s = obs_source_get_settings(asrc);
        if (s) {
            obs_data_set_bool(s, "is_local_file", true);
            if (!wav_path.empty()) obs_data_set_string(s, "local_file", wav_path.c_str());
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_data_set_bool(s, "looping", false);
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_source_update(asrc, s);
            obs_data_release(s);
        }
    }
    if (asrc) {
        add_hidden_source_to_scenes_ui(asrc, aud_name, true);
    }
    return asrc;
}

static void set_face_punch_video_active_ui(bool enable) {
    const std::string vid_name = "Face Punch Video";
    const std::string aud_name = "Face Punch Audio";
    if (!enable) {
        if (obs_source_t *vsrc = obs_get_source_by_name(vid_name.c_str())) {
            obs_source_media_stop(vsrc);
            obs_source_release(vsrc);
        }
        set_source_visible_in_all_scenes_ui(vid_name, false);
        if (obs_source_t *asrc = obs_get_source_by_name(aud_name.c_str())) {
            obs_source_media_stop(asrc);
            obs_source_release(asrc);
        }
        set_source_visible_in_all_scenes_ui(aud_name, false);
        return;
    }

    if (obs_source_t *vsrc = ensure_punch_video_source_ui()) {
        obs_source_media_restart(vsrc);
        obs_source_release(vsrc);
    }

    std::string sfx1 = find_bundled_data_file("punch_sfx_1.wav");
    std::string sfx2 = find_bundled_data_file("punch_sfx_2.wav");
    std::string mix_path = make_punch_temp_mix_path();
    std::string audio_file = sfx1;
    if (!mix_path.empty() && build_randomized_punch_mix_wav({ sfx1, sfx2 }, mix_path)) {
        audio_file = mix_path;
    }
    if (obs_source_t *asrc = ensure_punch_audio_source_ui(audio_file)) {
        set_source_visible_in_all_scenes_ui(aud_name, true);
        obs_source_media_restart(asrc);
        obs_source_release(asrc);
    }
}

static bool attach_wspeed_filter_to_source(obs_source_t *target, const std::string &filter_name, const std::string &text_source_name) {
    if (!target || filter_name.empty()) return false;
    obs_source_t *existing = obs_source_get_filter_by_name(target, filter_name.c_str());
    if (existing) {
        obs_source_release(existing);
        return false;
    }
    obs_data_t *s = obs_data_create();
    obs_data_set_string(s, "effect", "w_speed_slowmo");
    if (!text_source_name.empty()) {
        obs_data_set_string(s, "w_speed_slowmo.custom_text_source", text_source_name.c_str());
    }
    obs_source_t *flt = obs_source_create("shadertastic_filter", filter_name.c_str(), s, nullptr);
    obs_data_release(s);
    if (!flt) return false;
    obs_source_set_enabled(flt, false);
    obs_source_filter_add(target, flt);
    obs_source_release(flt);
    return true;
}

static void run_filter_task_on_ui(void *param) {
    auto *task = static_cast<FilterActionTask *>(param);

    if (!task->is_laser_eyes && !task->text_source.empty() && !task->text_value.empty()) {
        apply_text_update_ui(task->text_source, task->text_value);
    }

    bool final_enabled = task->enable;

    if (task->apply_all_scenes && !task->filter_name.empty()) {
        // Determine target toggle state from current scene first so all scenes stay in sync
        if (task->toggle_mode) {
            obs_source_t *cur = obs_frontend_get_current_scene();
            if (cur) {
                obs_source_t *flt = obs_source_get_filter_by_name(cur, task->filter_name.c_str());
                if (flt) {
                    final_enabled = !obs_source_enabled(flt);
                    obs_source_release(flt);
                } else {
                    final_enabled = true;
                }
                obs_source_release(cur);
            }
        }

        struct AllScenesCtx {
            FilterActionTask *task;
            bool final_enabled;
            int touched;
        } ctx{ task, final_enabled, 0 };

        obs_enum_scenes(
            [](void *p, obs_source_t *src) -> bool {
                auto *c = static_cast<AllScenesCtx *>(p);
                if (!is_top_level_scene(src)) return true;
                obs_source_t *flt = obs_source_get_filter_by_name(src, c->task->filter_name.c_str());
                if (!flt && c->final_enabled && !c->task->is_laser_eyes) {
                    if (c->task->is_phonk_edit) {
                        attach_phonk_filter_to_source(src, c->task->filter_name, c->task->text_source, c->task->phonk_mobile_bars, c->task->duration_sec);
                    } else if (c->task->is_boss_edit) {
                        attach_boss_filter_to_source(src, c->task->filter_name);
                    } else {
                        attach_wspeed_filter_to_source(src, c->task->filter_name, c->task->text_source);
                    }
                    flt = obs_source_get_filter_by_name(src, c->task->filter_name.c_str());
                }
                if (flt) {
                    if (c->task->is_phonk_edit && c->final_enabled) {
                        apply_phonk_settings_to_filter(flt, c->task->phonk_skull_index, c->task->phonk_mobile_bars, c->task->duration_sec);
                    }
                    if (c->task->cycle_restart && c->final_enabled && !c->task->toggle_mode) {
                        obs_source_set_enabled(flt, false);
                        obs_source_set_enabled(flt, true);
                    } else {
                        obs_source_set_enabled(flt, c->final_enabled);
                    }
                    ++c->touched;
                    obs_source_release(flt);
                }
                return true;
            },
            &ctx
        );
        if (ctx.touched == 0 && task->log_cb) {
            task->log_cb("Warning: Filter '" + task->filter_name + "' not found on any OBS scene.");
        }
    } else if (!task->target_source.empty() && !task->filter_name.empty()) {
        obs_source_t *src = obs_get_source_by_name(task->target_source.c_str());
        if (src) {
            if (task->is_face_punch && task->enable) {
                attach_face_punch_filter_to_source(src, task->filter_name);
            }
            obs_source_t *flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
            if (!flt && task->enable && !task->is_laser_eyes) {
                if (task->is_audio_wobble) {
                    attach_wobble_filter_to_source(src, task->filter_name, task->wobble_rate, task->wobble_depth, task->wobble_chaotic);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (task->is_octave_pitch) {
                    attach_octave_filter_to_source(src, task->filter_name, task->octave_down, task->pitch_semitones);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (task->is_low_bitrate) {
                    attach_low_bitrate_filter_to_source(src, task->filter_name, task->bitrate_kbps);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (task->is_phonk_edit) {
                    attach_phonk_filter_to_source(src, task->filter_name, task->text_source, task->phonk_mobile_bars, task->duration_sec);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (task->is_boss_edit) {
                    attach_boss_filter_to_source(src, task->filter_name);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (task->is_face_punch) {
                    attach_face_punch_filter_to_source(src, task->filter_name);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                } else if (to_lower_ascii(task->filter_name).find("speed") != std::string::npos) {
                    attach_wspeed_filter_to_source(src, task->filter_name, task->text_source);
                    flt = obs_source_get_filter_by_name(src, task->filter_name.c_str());
                }
            }
            if (flt) {
                if (task->is_laser_eyes && (task->enable || task->toggle_mode)) {
                    apply_laser_settings_to_filter(flt, task->laser_audio_source, task->laser_full_gain, true);
                } else if (task->is_phonk_edit && (task->enable || task->toggle_mode)) {
                    apply_phonk_settings_to_filter(flt, task->phonk_skull_index, task->phonk_mobile_bars, task->duration_sec);
                } else if (task->is_audio_wobble && (task->enable || task->toggle_mode)) {
                    apply_wobble_settings_to_filter(flt, task->wobble_rate, task->wobble_depth, task->wobble_chaotic);
                } else if (task->is_octave_pitch && (task->enable || task->toggle_mode)) {
                    apply_octave_settings_to_filter(flt, task->octave_down, task->pitch_semitones);
                } else if (task->is_low_bitrate && (task->enable || task->toggle_mode)) {
                    apply_low_bitrate_settings_to_filter(flt, task->bitrate_kbps);
                }
                if (task->toggle_mode) {
                    bool cur = obs_source_enabled(flt);
                    final_enabled = !cur;
                    obs_source_set_enabled(flt, final_enabled);
                } else if (task->cycle_restart && task->enable) {
                    obs_source_set_enabled(flt, false);
                    obs_source_set_enabled(flt, true);
                    final_enabled = true;
                } else {
                    obs_source_set_enabled(flt, task->enable);
                    final_enabled = task->enable;
                }
                obs_source_release(flt);
            } else if (task->log_cb) {
                task->log_cb("Warning: Filter '" + task->filter_name + "' not found on source '" + task->target_source + "'");
            }
            obs_source_release(src);
        } else if (task->log_cb) {
            task->log_cb("Warning: OBS source '" + task->target_source + "' not found");
        }
    } else if (task->enable && task->log_cb) {
        task->log_cb("Warning: Select an OBS source and filter before triggering.");
    }

    if (!task->is_laser_eyes && !task->audio_source.empty()) {
        if (task->restart_audio && final_enabled) {
            obs_source_t *asrc = obs_get_source_by_name(task->audio_source.c_str());
            if (asrc) {
                obs_data_t *s = obs_source_get_settings(asrc);
                if (s) {
                    bool changed = false;
                    if (!obs_data_get_bool(s, "close_when_inactive")) {
                        obs_data_set_bool(s, "close_when_inactive", true);
                        obs_data_set_bool(s, "restart_on_activate", true);
                        changed = true;
                    }
                    if (task->is_phonk_edit) {
                        std::string track = pick_random_phonk_audio_file();
                        if (!track.empty()) {
                            obs_data_set_bool(s, "is_local_file", true);
                            obs_data_set_string(s, "local_file", track.c_str());
                            changed = true;
                        }
                    }
                    if (changed) {
                        obs_source_update(asrc, s);
                    }
                    obs_data_release(s);
                }
                set_source_visible_in_all_scenes_ui(task->audio_source, true);
                obs_source_media_restart(asrc);
                obs_source_release(asrc);
            } else if (task->log_cb) {
                task->log_cb("Warning: Audio Media Source '" + task->audio_source + "' not found");
            }
        } else if (task->stop_audio_on_off && !final_enabled) {
            obs_source_t *asrc = obs_get_source_by_name(task->audio_source.c_str());
            if (asrc) {
                obs_source_media_stop(asrc);
                obs_source_release(asrc);
            }
            set_source_visible_in_all_scenes_ui(task->audio_source, false);
        }
    }

    if (task->is_face_punch) {
        set_face_punch_video_active_ui(final_enabled);
    }

    if (task->toggle_mode && task->is_boss_edit && task->boss_toggle_cb) {
        if (final_enabled) {
            task->boss_toggle_cb(true, task->boss_intro_text, task->boss_mic_device);
        } else {
            task->boss_toggle_cb(false, "", "");
        }
    }

    delete task;
}

} // namespace

static std::string make_effect_key(const RedeemRule &rule) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::Bounce) {
        return "BOUNCE::" + to_lower_ascii(rule.target_source);
    }
    if (k == EffectKind::MusorDrop) {
        return "MUSOR_DROP";
    }
    if (k == EffectKind::TomatoSplat) {
        return "TOMATO_SPLAT";
    }
    if (k == EffectKind::BossEdit) {
        return "BOSS_EDIT";
    }
    if (k == EffectKind::AudioWobble) {
        std::string flt = rule.filter_name.empty() ? "[RedeemFX] Audio Wobble (Pitch LFO)" : rule.filter_name;
        return to_lower_ascii(rule.target_source) + "::" + to_lower_ascii(flt);
    }
    if (k == EffectKind::OctavePitch) {
        std::string flt = rule.filter_name.empty() ? "[RedeemFX] Octave Pitch Shift" : rule.filter_name;
        return to_lower_ascii(rule.target_source) + "::" + to_lower_ascii(flt);
    }
    if (k == EffectKind::LowBitrate) {
        std::string flt = rule.filter_name.empty() ? "[RedeemFX] Low Bitrate Mic (8 kbps)" : rule.filter_name;
        return to_lower_ascii(rule.target_source) + "::" + to_lower_ascii(flt);
    }
    if (k != EffectKind::LaserEyes && rule.apply_all_scenes) {
        return "ALL_SCENES::" + to_lower_ascii(rule.filter_name);
    }
    return to_lower_ascii(rule.target_source) + "::" + to_lower_ascii(rule.filter_name);
}

std::string ObsExecutor::effect_key_for_rule(const RedeemRule &rule) {
    return make_effect_key(rule);
}

ObsExecutor::~ObsExecutor() {
    stop();
}

void ObsExecutor::start(
    std::function<void(const std::string &)> log_cb,
    std::function<void(bool active, const std::string &initial_text, const std::string &mic_device)> boss_cb,
    std::function<void(const std::string &reward_title, const std::string &reward_id, bool on_cooldown, int cooldown_sec, bool sync_unpause)> cooldown_cb
) {
    stop();
    {
        std::lock_guard<std::mutex> lk(mu_);
        on_log_            = std::move(log_cb);
        on_boss_state_     = std::move(boss_cb);
        on_cooldown_state_ = std::move(cooldown_cb);
        niceshot_hide_pending_ = false;
    }
    stop_requested_.store(false);
    worker_ = std::thread(&ObsExecutor::worker_loop, this);
}

void ObsExecutor::stop() {
    stop_requested_.store(true);
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    // Restore any active bounced webcam synchronously on the UI thread before DLL unload
    if (g_ui_bounce_count.load() > 0) {
        auto *restore = new BounceCmdTask();
        restore->instant_restore = true;
        run_bounce_cmd_ui(restore);
    }
    // Restore any ducked audio volumes and hide Musor Drop / Tomato Splat / Nice Shot sources before exit/unload
    if (g_musor_active) {
        auto *mc = new MusorCmdTask();
        mc->enable = false;
        run_musor_cmd_ui(mc);
    }
    {
        auto *tc = new TomatoCmdTask();
        tc->enable = false;
        tc->slot_index = -1;
        run_tomato_cmd_ui(tc);
    }
    set_face_punch_video_active_ui(false);
    stop_niceshot_audio_ui(nullptr);
    std::function<void(bool, const std::string &, const std::string &)> boss_cb;
    std::function<void(const std::string &, const std::string &, bool, int, bool)> cd_cb;
    std::vector<ActiveCooldown> active_cds;
    {
        std::lock_guard<std::mutex> lk(mu_);
        boss_cb = on_boss_state_;
        cd_cb   = on_cooldown_state_;
        niceshot_hide_pending_ = false;
        active_timers_.clear();
        for (auto &kv : active_cooldowns_) {
            active_cds.push_back(std::move(kv.second));
        }
        active_cooldowns_.clear();
    }
    for (const auto &cd : active_cds) {
        if (cd_cb) cd_cb(cd.reward_title, cd.reward_id, false, 0, true);
    }
    if (boss_cb) boss_cb(false, "", "");
}

void ObsExecutor::on_bounce_corner_hit(const std::string &key) {
    if (stop_requested_.load()) return;
    std::function<void(const std::string &)> log_cb_copy;
    std::string reward_name;
    double ext_sec = 0.0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto now = std::chrono::steady_clock::now();
        niceshot_hide_pending_ = true;
        niceshot_hide_at_      = now + std::chrono::milliseconds(2200);
        auto it = active_timers_.find(key);
        if (it != active_timers_.end() && !it->second.pending_on && it->second.corner_extensions < 3) {
            int ext_ms = it->second.base_duration_ms > 0
                ? it->second.base_duration_ms
                : static_cast<int>((std::max)(it->second.rule.duration_sec, 0.2) * 1000.0);
            it->second.expires_at += std::chrono::milliseconds(ext_ms);
            ++it->second.corner_extensions;
            ext_sec     = static_cast<double>(ext_ms) / 1000.0;
            reward_name = it->second.rule.reward_title;
            log_cb_copy = on_log_;
        }
    }
    cv_.notify_one();
    if (log_cb_copy && !reward_name.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "DVD CORNER HIT! Extended '%s' (+%.1fs, 2x duration) & played Nice Shot!", reward_name.c_str(), ext_sec);
        log_cb_copy(buf);
    }
}

void ObsExecutor::dispatch_on(const RedeemRule &rule, const std::string &user_name, const std::string &user_input, bool cycle_restart, int tomato_slot) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::Bounce) {
        auto *cmd = new BounceCmdTask();
        cmd->source_name = rule.target_source;
        cmd->start_cmd   = true;
        cmd->throw_mode  = rule.bounce_throw_mode;
        cmd->speed       = static_cast<float>(rule.bounce_speed);
        if (!rule.bounce_throw_mode) {
            cmd->on_corner_hit = [this](const std::string &bk) { this->on_bounce_corner_hit(bk); };
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            cmd->log_cb = on_log_;
        }
        obs_queue_task(OBS_TASK_UI, run_bounce_cmd_ui, cmd, false);
        return;
    }
    if (k == EffectKind::MusorDrop) {
        auto *mc = new MusorCmdTask();
        mc->enable = true;
        {
            std::lock_guard<std::mutex> lk(mu_);
            mc->log_cb = on_log_;
        }
        obs_queue_task(OBS_TASK_UI, run_musor_cmd_ui, mc, false);
        return;
    }
    if (k == EffectKind::TomatoSplat) {
        auto *tc = new TomatoCmdTask();
        tc->enable           = true;
        tc->slot_index       = (tomato_slot >= 0) ? tomato_slot : 0;
        tc->apply_all_scenes = rule.apply_all_scenes;
        tc->target_source    = rule.target_source;
        {
            std::lock_guard<std::mutex> lk(mu_);
            tc->log_cb = on_log_;
        }
        obs_queue_task(OBS_TASK_UI, run_tomato_cmd_ui, tc, false);
        return;
    }

    bool is_laser    = (k == EffectKind::LaserEyes);
    bool is_phonk    = (k == EffectKind::PhonkEdit);
    bool is_boss     = (k == EffectKind::BossEdit);
    bool is_punch    = (k == EffectKind::FacePunch);
    bool is_wobble   = (k == EffectKind::AudioWobble);
    bool is_octave   = (k == EffectKind::OctavePitch);
    bool is_lowbr    = (k == EffectKind::LowBitrate);
    bool is_audio_fx = is_wobble || is_octave || is_lowbr;

    if (is_boss) {
        std::function<void(bool, const std::string &, const std::string &)> bcb;
        {
            std::lock_guard<std::mutex> lk(mu_);
            bcb = on_boss_state_;
        }
        if (bcb) bcb(true, user_input, rule.boss_mic_device);
    }

    auto *task = new FilterActionTask();
    task->target_source      = rule.target_source;
    task->filter_name        = (is_wobble && rule.filter_name.empty()) ? "[RedeemFX] Audio Wobble (Pitch LFO)"
                             : (is_octave && rule.filter_name.empty()) ? "[RedeemFX] Octave Pitch Shift"
                             : (is_lowbr  && rule.filter_name.empty()) ? "[RedeemFX] Low Bitrate Mic (8 kbps)"
                             : (is_boss   && rule.filter_name.empty()) ? "[TikTok] Boss Edit (Shadertastic)"
                             : (is_punch  && rule.filter_name.empty()) ? "[Face Tracking] Face Punch (Shadertastic)"
                             : rule.filter_name;
    task->apply_all_scenes   = !is_laser && !is_punch && !is_audio_fx && rule.apply_all_scenes;
    task->audio_source       = rule.audio_source;
    task->text_source        = (is_laser || is_audio_fx || is_boss || is_punch) ? "" : rule.text_source;
    task->text_value         = (is_laser || is_audio_fx || is_boss || is_punch) ? "" : render_text_template(rule, user_name, user_input);
    task->is_laser_eyes      = is_laser;
    task->laser_audio_source = rule.laser_audio_source;
    task->laser_full_gain    = rule.laser_full_gain;
    task->is_phonk_edit      = is_phonk;
    task->phonk_mobile_bars  = is_phonk ? pick_random_phonk_mobile_bars(rule.phonk_mobile_bars) : false;
    task->phonk_skull_index  = is_phonk ? pick_random_skull_index() : 0;
    task->is_audio_wobble    = is_wobble;
    task->wobble_rate        = rule.wobble_rate;
    task->wobble_depth       = rule.wobble_depth;
    task->wobble_chaotic     = rule.wobble_chaotic;
    task->is_octave_pitch    = is_octave;
    task->octave_down        = rule.octave_down;
    task->pitch_semitones    = rule.pitch_semitones;
    task->is_low_bitrate     = is_lowbr;
    task->bitrate_kbps       = rule.bitrate_kbps;
    task->is_boss_edit       = is_boss;
    task->is_face_punch      = is_punch;
    task->duration_sec       = rule.duration_sec;
    task->enable             = true;
    task->cycle_restart      = cycle_restart && !is_audio_fx;
    task->restart_audio      = !is_laser && !is_audio_fx && !rule.audio_source.empty();
    {
        std::lock_guard<std::mutex> lk(mu_);
        task->log_cb = on_log_;
    }
    obs_queue_task(OBS_TASK_UI, run_filter_task_on_ui, task, false);
}

void ObsExecutor::dispatch_off(const RedeemRule &rule, int tomato_slot) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::Bounce) {
        auto *cmd = new BounceCmdTask();
        cmd->source_name = rule.target_source;
        cmd->stop_cmd    = true;
        obs_queue_task(OBS_TASK_UI, run_bounce_cmd_ui, cmd, false);
        return;
    }
    if (k == EffectKind::MusorDrop) {
        auto *mc = new MusorCmdTask();
        mc->enable = false;
        obs_queue_task(OBS_TASK_UI, run_musor_cmd_ui, mc, false);
        return;
    }
    if (k == EffectKind::TomatoSplat) {
        auto *tc = new TomatoCmdTask();
        tc->enable = false;
        tc->slot_index = tomato_slot;
        obs_queue_task(OBS_TASK_UI, run_tomato_cmd_ui, tc, false);
        return;
    }

    bool is_laser    = (k == EffectKind::LaserEyes);
    bool is_phonk    = (k == EffectKind::PhonkEdit);
    bool is_boss     = (k == EffectKind::BossEdit);
    bool is_punch    = (k == EffectKind::FacePunch);
    bool is_wobble   = (k == EffectKind::AudioWobble);
    bool is_octave   = (k == EffectKind::OctavePitch);
    bool is_lowbr    = (k == EffectKind::LowBitrate);
    bool is_audio_fx = is_wobble || is_octave || is_lowbr;

    if (is_boss) {
        std::function<void(bool, const std::string &, const std::string &)> bcb;
        {
            std::lock_guard<std::mutex> lk(mu_);
            bcb = on_boss_state_;
        }
        if (bcb) bcb(false, "", "");
    }

    auto *task = new FilterActionTask();
    task->target_source     = rule.target_source;
    task->filter_name       = (is_wobble && rule.filter_name.empty()) ? "[RedeemFX] Audio Wobble (Pitch LFO)"
                            : (is_octave && rule.filter_name.empty()) ? "[RedeemFX] Octave Pitch Shift"
                            : (is_lowbr  && rule.filter_name.empty()) ? "[RedeemFX] Low Bitrate Mic (8 kbps)"
                            : (is_boss   && rule.filter_name.empty()) ? "[TikTok] Boss Edit (Shadertastic)"
                            : (is_punch  && rule.filter_name.empty()) ? "[Face Tracking] Face Punch (Shadertastic)"
                            : rule.filter_name;
    task->apply_all_scenes  = !is_laser && !is_punch && !is_audio_fx && rule.apply_all_scenes;
    task->audio_source      = rule.audio_source;
    task->is_laser_eyes     = is_laser;
    task->is_phonk_edit     = is_phonk;
    task->is_audio_wobble   = is_wobble;
    task->is_octave_pitch   = is_octave;
    task->is_low_bitrate    = is_lowbr;
    task->is_boss_edit      = is_boss;
    task->is_face_punch     = is_punch;
    task->enable            = false;
    task->stop_audio_on_off = !is_laser && !is_audio_fx && !rule.audio_source.empty();
    obs_queue_task(OBS_TASK_UI, run_filter_task_on_ui, task, false);
}

void ObsExecutor::force_on_rule(const RedeemRule &rule, const std::string &user_name, const std::string &user_input) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::EmoteRain || k == EffectKind::ToggleAll || k == EffectKind::RandomEffect) return;
    std::string key = make_effect_key(rule);
    {
        std::lock_guard<std::mutex> lk(mu_);
        active_timers_.erase(key);
    }
    dispatch_on(rule, user_name, user_input, true);
    cv_.notify_one();
}

void ObsExecutor::force_off_rule(const RedeemRule &rule) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::EmoteRain || k == EffectKind::ToggleAll || k == EffectKind::RandomEffect) return;
    std::string key = make_effect_key(rule);
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (k == EffectKind::TomatoSplat) {
            for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
                active_timers_.erase("TOMATO_SLOT_" + std::to_string(s));
            }
        } else {
            active_timers_.erase(key);
        }
    }
    dispatch_off(rule, (k == EffectKind::TomatoSplat) ? -1 : -1);
    cv_.notify_one();
}

void ObsExecutor::enqueue_rule(const RedeemRule &rule, const std::string &user_name, const std::string &user_input, bool is_test, const std::string &reward_id) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::EmoteRain || k == EffectKind::ToggleAll || k == EffectKind::RandomEffect) return;
    bool is_laser    = (k == EffectKind::LaserEyes);
    bool is_phonk    = (k == EffectKind::PhonkEdit);
    bool is_boss     = (k == EffectKind::BossEdit);
    bool is_punch    = (k == EffectKind::FacePunch);
    bool is_wobble   = (k == EffectKind::AudioWobble);
    bool is_octave   = (k == EffectKind::OctavePitch);
    bool is_lowbr    = (k == EffectKind::LowBitrate);
    bool is_bounce   = (k == EffectKind::Bounce);
    bool is_audio_fx = is_wobble || is_octave || is_lowbr;
    std::string key  = make_effect_key(rule);

    if (rule.mode == TriggerMode::Toggle) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            active_timers_.erase(key);
        }
        if (is_bounce) {
            auto *cmd = new BounceCmdTask();
            cmd->source_name = rule.target_source;
            cmd->toggle_cmd  = true;
            cmd->throw_mode  = rule.bounce_throw_mode;
            cmd->speed       = static_cast<float>(rule.bounce_speed);
            if (!rule.bounce_throw_mode) {
                cmd->on_corner_hit = [this](const std::string &bk) { this->on_bounce_corner_hit(bk); };
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                cmd->log_cb = on_log_;
            }
            obs_queue_task(OBS_TASK_UI, run_bounce_cmd_ui, cmd, false);
            cv_.notify_one();
            return;
        }
        auto *task = new FilterActionTask();
        task->target_source      = rule.target_source;
        task->filter_name        = (is_wobble && rule.filter_name.empty()) ? "[RedeemFX] Audio Wobble (Pitch LFO)"
                                 : (is_octave && rule.filter_name.empty()) ? "[RedeemFX] Octave Pitch Shift"
                                 : (is_lowbr  && rule.filter_name.empty()) ? "[RedeemFX] Low Bitrate Mic (8 kbps)"
                                 : (is_boss   && rule.filter_name.empty()) ? "[TikTok] Boss Edit (Shadertastic)"
                                 : (is_punch  && rule.filter_name.empty()) ? "[Face Tracking] Face Punch (Shadertastic)"
                                 : rule.filter_name;
        task->apply_all_scenes   = !is_laser && !is_punch && !is_audio_fx && rule.apply_all_scenes;
        task->audio_source       = rule.audio_source;
        task->text_source        = (is_laser || is_audio_fx || is_boss || is_punch) ? "" : rule.text_source;
        task->text_value         = (is_laser || is_audio_fx || is_boss || is_punch) ? "" : render_text_template(rule, user_name, user_input);
        task->is_laser_eyes      = is_laser;
        task->laser_audio_source = rule.laser_audio_source;
        task->laser_full_gain    = rule.laser_full_gain;
        task->is_phonk_edit      = is_phonk;
        task->phonk_mobile_bars  = is_phonk ? pick_random_phonk_mobile_bars(rule.phonk_mobile_bars) : false;
        task->phonk_skull_index  = is_phonk ? pick_random_skull_index() : 0;
        task->is_audio_wobble    = is_wobble;
        task->wobble_rate        = rule.wobble_rate;
        task->wobble_depth       = rule.wobble_depth;
        task->wobble_chaotic     = rule.wobble_chaotic;
        task->is_octave_pitch    = is_octave;
        task->octave_down        = rule.octave_down;
        task->pitch_semitones    = rule.pitch_semitones;
        task->is_low_bitrate     = is_lowbr;
        task->bitrate_kbps       = rule.bitrate_kbps;
        task->is_boss_edit       = is_boss;
        task->is_face_punch      = is_punch;
        task->boss_intro_text    = user_input;
        task->boss_mic_device    = rule.boss_mic_device;
        task->duration_sec       = rule.duration_sec;
        task->toggle_mode        = true;
        task->restart_audio      = !is_laser && !is_audio_fx && !rule.audio_source.empty();
        task->stop_audio_on_off  = !is_laser && !is_audio_fx && !rule.audio_source.empty();
        {
            std::lock_guard<std::mutex> lk(mu_);
            task->log_cb = on_log_;
            if (is_boss) task->boss_toggle_cb = on_boss_state_;
        }
        obs_queue_task(OBS_TASK_UI, run_filter_task_on_ui, task, false);
        return;
    }

    auto now = std::chrono::steady_clock::now();
    int dur_ms = static_cast<int>((std::max)(rule.duration_sec, 0.2) * 1000.0);

    std::function<void(const std::string &)> log_cb_copy;
    std::function<void(const std::string &, const std::string &, bool, int, bool)> cd_cb_copy;
    ActiveCooldown expired_cd;
    bool has_expired_cd = false;
    bool blocked_by_cooldown = false;
    int cooldown_rem_sec = 0;
    bool blocked_by_cap = false;
    size_t cap_limit = static_cast<size_t>((std::max)(0, rule.max_queue_size));
    bool started_cooldown = false;
    int started_cooldown_sec = 0;

    if (k == EffectKind::TomatoSplat) {
        int first_slot = -1;
        bool dispatch_first_now = false;
        int volley_count = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            log_cb_copy = on_log_;
            cd_cb_copy  = on_cooldown_state_;

            if (!is_test) {
                auto cd_it = active_cooldowns_.find(key);
                if (cd_it != active_cooldowns_.end()) {
                    if (now < cd_it->second.expires_at) {
                        blocked_by_cooldown = true;
                        cooldown_rem_sec = static_cast<int>(
                            std::chrono::duration_cast<std::chrono::seconds>(cd_it->second.expires_at - now).count()) + 1;
                    } else {
                        expired_cd = std::move(cd_it->second);
                        has_expired_cd = true;
                        active_cooldowns_.erase(cd_it);
                    }
                }
            }

            if (!blocked_by_cooldown && !is_test && cap_limit > 0) {
                size_t active_tomatoes = 0;
                for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
                    if (active_timers_.find("TOMATO_SLOT_" + std::to_string(s)) != active_timers_.end()) {
                        ++active_tomatoes;
                    }
                }
                if (active_tomatoes >= cap_limit) {
                    blocked_by_cap = true;
                }
            }

            if (!blocked_by_cooldown && !blocked_by_cap) {
                auto rng = make_seeded_rng();
                volley_count = std::uniform_int_distribution<int>(2, 4)(rng);
                if (!is_test && cap_limit > 0) {
                    size_t active_tomatoes = 0;
                    for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
                        if (active_timers_.find("TOMATO_SLOT_" + std::to_string(s)) != active_timers_.end()) {
                            ++active_tomatoes;
                        }
                    }
                    size_t room = (cap_limit > active_tomatoes) ? (cap_limit - active_tomatoes) : 1;
                    if (static_cast<size_t>(volley_count) > room) {
                        volley_count = static_cast<int>(room);
                    }
                    if (active_tomatoes + static_cast<size_t>(volley_count) >= cap_limit && rule.cooldown_sec > 0) {
                        active_cooldowns_[key] = ActiveCooldown{
                            rule.reward_title,
                            reward_id,
                            now + std::chrono::seconds(rule.cooldown_sec)
                        };
                        started_cooldown = true;
                        started_cooldown_sec = rule.cooldown_sec;
                    }
                }

                int cum_delay_ms = 0;
                for (int t = 0; t < volley_count; ++t) {
                    int chosen_slot = -1;
                    for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
                        if (active_timers_.find("TOMATO_SLOT_" + std::to_string(s)) == active_timers_.end()) {
                            chosen_slot = s;
                            break;
                        }
                    }
                    if (chosen_slot < 0) {
                        auto earliest_time = (std::chrono::steady_clock::time_point::max)();
                        for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
                            auto it = active_timers_.find("TOMATO_SLOT_" + std::to_string(s));
                            if (it != active_timers_.end() && it->second.expires_at < earliest_time) {
                                earliest_time = it->second.expires_at;
                                chosen_slot = s;
                            }
                        }
                        if (chosen_slot < 0) chosen_slot = 0;
                    }

                    if (t > 0) {
                        cum_delay_ms += std::uniform_int_distribution<int>(150, 340)(rng);
                    }
                    ActiveEffectTimer timer;
                    timer.rule              = rule;
                    timer.user_name         = user_name;
                    timer.user_input        = user_input;
                    timer.base_duration_ms  = dur_ms;
                    timer.corner_extensions = 0;
                    timer.tomato_slot       = chosen_slot;
                    if (t == 0) {
                        timer.pending_on    = false;
                        timer.expires_at    = now + std::chrono::milliseconds(dur_ms);
                        first_slot          = chosen_slot;
                        dispatch_first_now  = true;
                    } else {
                        timer.pending_on    = true;
                        timer.pending_on_at = now + std::chrono::milliseconds(cum_delay_ms);
                        timer.expires_at    = timer.pending_on_at + std::chrono::milliseconds(dur_ms);
                    }
                    active_timers_["TOMATO_SLOT_" + std::to_string(chosen_slot)] = std::move(timer);
                }
            }
        }

        if (has_expired_cd && cd_cb_copy) {
            cd_cb_copy(expired_cd.reward_title, expired_cd.reward_id, false, 0, false);
        }
        if (blocked_by_cooldown) {
            if (log_cb_copy) {
                log_cb_copy("Cooldown active for '" + rule.reward_title + "' (" + std::to_string(cooldown_rem_sec) +
                            "s left) — ignored redeem by " + user_name + ".");
            }
            return;
        }
        if (blocked_by_cap) {
            if (log_cb_copy) {
                log_cb_copy("Stack limit (" + std::to_string(cap_limit) + ") reached for '" + rule.reward_title +
                            "' — skipped extra redeem by " + user_name + ".");
            }
            return;
        }
        if (started_cooldown && cd_cb_copy) {
            cd_cb_copy(rule.reward_title, reward_id, true, started_cooldown_sec, false);
        }
        if (dispatch_first_now) {
            dispatch_on(rule, user_name, user_input, true, first_slot);
        }
        if (log_cb_copy && volley_count > 1) {
            log_cb_copy("Tomato Splat: throwing " + std::to_string(volley_count) + " stacked tomatoes!");
        }
        cv_.notify_one();
        return;
    }

    bool already_active = false;
    bool was_queued = false;
    size_t queue_depth = 0;
    bool needs_off_pulse = (!is_laser && !is_audio_fx && !is_bounce && k != EffectKind::MusorDrop);
    {
        std::lock_guard<std::mutex> lk(mu_);
        log_cb_copy = on_log_;
        cd_cb_copy  = on_cooldown_state_;

        if (!is_test) {
            auto cd_it = active_cooldowns_.find(key);
            if (cd_it != active_cooldowns_.end()) {
                if (now < cd_it->second.expires_at) {
                    blocked_by_cooldown = true;
                    cooldown_rem_sec = static_cast<int>(
                        std::chrono::duration_cast<std::chrono::seconds>(cd_it->second.expires_at - now).count()) + 1;
                } else {
                    expired_cd = std::move(cd_it->second);
                    has_expired_cd = true;
                    active_cooldowns_.erase(cd_it);
                }
            }
        }

        if (!blocked_by_cooldown) {
            auto it = active_timers_.find(key);
            already_active = (it != active_timers_.end());

            if (!is_test && cap_limit > 0) {
                size_t in_flight = already_active ? (1 + it->second.queued.size()) : 0;
                if (in_flight >= cap_limit) {
                    blocked_by_cap = true;
                } else if (in_flight + 1 >= cap_limit && rule.cooldown_sec > 0) {
                    active_cooldowns_[key] = ActiveCooldown{
                        rule.reward_title,
                        reward_id,
                        now + std::chrono::seconds(rule.cooldown_sec)
                    };
                    started_cooldown = true;
                    started_cooldown_sec = rule.cooldown_sec;
                }
            }

            if (!blocked_by_cap) {
                if (already_active && !is_test) {
                    it->second.queued.push_back(PendingTrigger{rule, user_name, user_input, -1});
                    queue_depth = it->second.queued.size();
                    was_queued = true;
                } else {
                    ActiveEffectTimer timer;
                    timer.rule              = rule;
                    timer.user_name         = user_name;
                    timer.user_input        = user_input;
                    timer.base_duration_ms  = dur_ms;
                    timer.corner_extensions = 0;
                    if (already_active && needs_off_pulse) {
                        timer.pending_on    = true;
                        timer.pending_on_at = now + std::chrono::milliseconds(50);
                        timer.expires_at    = timer.pending_on_at + std::chrono::milliseconds(dur_ms);
                    } else {
                        timer.pending_on = false;
                        timer.expires_at = now + std::chrono::milliseconds(dur_ms);
                    }
                    active_timers_[key] = std::move(timer);
                }
            }
        }
    }

    if (has_expired_cd && cd_cb_copy) {
        cd_cb_copy(expired_cd.reward_title, expired_cd.reward_id, false, 0, false);
    }
    if (blocked_by_cooldown) {
        if (log_cb_copy) {
            log_cb_copy("Cooldown active for '" + rule.reward_title + "' (" + std::to_string(cooldown_rem_sec) +
                        "s left) — ignored redeem by " + user_name + ".");
        }
        return;
    }
    if (blocked_by_cap) {
        if (log_cb_copy) {
            log_cb_copy("Queue limit (" + std::to_string(cap_limit) + ") reached for '" + rule.reward_title +
                        "' — skipped extra redeem by " + user_name + ".");
        }
        return;
    }
    if (started_cooldown && cd_cb_copy) {
        cd_cb_copy(rule.reward_title, reward_id, true, started_cooldown_sec, false);
    }

    if (was_queued) {
        if (log_cb_copy) {
            log_cb_copy("Queued '" + rule.reward_title + "' by " + user_name + " (#" + std::to_string(queue_depth) + " in queue — will play next).");
        }
        cv_.notify_one();
        return;
    }

    if (already_active && needs_off_pulse) {
        dispatch_off(rule);
    } else {
        dispatch_on(rule, user_name, user_input, true);
    }
    cv_.notify_one();
}

void ObsExecutor::worker_loop() {
    while (!stop_requested_.load()) {
        std::vector<PendingTrigger> to_turn_on;
        std::vector<PendingTrigger> to_turn_off;
        std::vector<ActiveCooldown> expired_cds;
        std::function<void(const std::string &)> log_cb_copy;
        std::function<void(const std::string &, const std::string &, bool, int, bool)> cd_cb_copy;
        bool has_bounces = (g_ui_bounce_count.load() > 0);
        bool hide_niceshot = false;

        {
            std::unique_lock<std::mutex> lk(mu_);
            if (active_timers_.empty() && active_cooldowns_.empty() && !has_bounces && !niceshot_hide_pending_) {
                cv_.wait(lk, [&] {
                    return stop_requested_.load() ||
                           !active_timers_.empty() ||
                           !active_cooldowns_.empty() ||
                           g_ui_bounce_count.load() > 0 ||
                           niceshot_hide_pending_;
                });
            } else {
                int wait_ms = has_bounces ? 16 : ((!active_timers_.empty() || niceshot_hide_pending_) ? 25 : 250);
                cv_.wait_for(lk, std::chrono::milliseconds(wait_ms), [&] { return stop_requested_.load(); });
            }
            if (stop_requested_.load()) break;

            log_cb_copy = on_log_;
            cd_cb_copy  = on_cooldown_state_;
            auto now = std::chrono::steady_clock::now();
            if (niceshot_hide_pending_ && now >= niceshot_hide_at_) {
                niceshot_hide_pending_ = false;
                hide_niceshot = true;
            }
            for (auto cd_it = active_cooldowns_.begin(); cd_it != active_cooldowns_.end();) {
                if (now >= cd_it->second.expires_at) {
                    expired_cds.push_back(std::move(cd_it->second));
                    cd_it = active_cooldowns_.erase(cd_it);
                } else {
                    ++cd_it;
                }
            }
            for (auto it = active_timers_.begin(); it != active_timers_.end();) {
                if (it->second.pending_on && now >= it->second.pending_on_at) {
                    it->second.pending_on = false;
                    to_turn_on.push_back(PendingTrigger{it->second.rule, it->second.user_name, it->second.user_input, it->second.tomato_slot});
                    ++it;
                } else if (!it->second.pending_on && now >= it->second.expires_at) {
                    to_turn_off.push_back(PendingTrigger{it->second.rule, it->second.user_name, it->second.user_input, it->second.tomato_slot});
                    if (!it->second.queued.empty()) {
                        PendingTrigger next = std::move(it->second.queued.front());
                        it->second.queued.pop_front();
                        int next_ms = static_cast<int>((std::max)(next.rule.duration_sec, 0.2) * 1000.0);
                        int gap_ms = (detect_effect_kind(next.rule) == EffectKind::Bounce) ? 400 : 150;
                        it->second.rule              = std::move(next.rule);
                        it->second.user_name         = std::move(next.user_name);
                        it->second.user_input        = std::move(next.user_input);
                        it->second.tomato_slot       = next.tomato_slot;
                        it->second.pending_on        = true;
                        it->second.pending_on_at     = now + std::chrono::milliseconds(gap_ms);
                        it->second.expires_at        = it->second.pending_on_at + std::chrono::milliseconds(next_ms);
                        it->second.base_duration_ms  = next_ms;
                        it->second.corner_extensions = 0;
                        ++it;
                    } else {
                        it = active_timers_.erase(it);
                    }
                } else {
                    ++it;
                }
            }
        }

        if (hide_niceshot) {
            obs_queue_task(OBS_TASK_UI, stop_niceshot_audio_ui, nullptr, false);
        }
        for (const auto &cd : expired_cds) {
            if (cd_cb_copy) cd_cb_copy(cd.reward_title, cd.reward_id, false, 0, false);
        }
        for (const auto &t : to_turn_on) {
            if (log_cb_copy && !t.user_name.empty() && t.user_name != "TestViewer" &&
                detect_effect_kind(t.rule) != EffectKind::TomatoSplat) {
                log_cb_copy("Playing queued '" + t.rule.reward_title + "' by " + t.user_name + ".");
            }
            dispatch_on(t.rule, t.user_name, t.user_input, false, t.tomato_slot);
        }
        for (const auto &t : to_turn_off) {
            dispatch_off(t.rule, t.tomato_slot);
        }
        if (g_ui_bounce_count.load() > 0 && !g_bounce_tick_inflight.exchange(true)) {
            obs_queue_task(OBS_TASK_UI, run_bounce_tick_ui, nullptr, false);
        }
    }
}

ObsSourceLists ObsExecutor::list_obs_sources() {
    ObsSourceLists lists;
    auto collect_cb = [](void *param, obs_source_t *src) -> bool {
        auto *out = static_cast<ObsSourceLists *>(param);
        const char *name = obs_source_get_name(src);
        const char *id   = obs_source_get_unversioned_id(src);
        uint32_t flags   = obs_source_get_output_flags(src);
        if (!name || !name[0]) return true;
        std::string sname(name);
        out->all_sources.push_back(sname);
        if (flags & OBS_SOURCE_AUDIO) {
            out->audio_inputs.push_back(sname);
        }
        if (id) {
            if (std::strcmp(id, "ffmpeg_source") == 0) {
                out->media_sources.push_back(sname);
            } else if (std::strcmp(id, "text_gdiplus") == 0 || std::strcmp(id, "text_ft2_source") == 0) {
                out->text_sources.push_back(sname);
            }
        }
        return true;
    };
    obs_enum_sources(collect_cb, &lists);
    obs_enum_scenes(collect_cb, &lists);
    auto sort_uniq = [](std::vector<std::string> &v) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    };
    sort_uniq(lists.all_sources);
    sort_uniq(lists.media_sources);
    sort_uniq(lists.text_sources);
    sort_uniq(lists.audio_inputs);
    return lists;
}

void ObsExecutor::apply_laser_eyes_settings(const RedeemRule &rule) {
    if (detect_effect_kind(rule) != EffectKind::LaserEyes) return;
    if (rule.target_source.empty() || rule.filter_name.empty()) return;
    obs_source_t *src = obs_get_source_by_name(rule.target_source.c_str());
    if (!src) return;
    obs_source_t *flt = obs_source_get_filter_by_name(src, rule.filter_name.c_str());
    if (flt) {
        apply_laser_settings_to_filter(flt, rule.laser_audio_source, rule.laser_full_gain, false);
        obs_source_release(flt);
    }
    obs_source_release(src);
}

void ObsExecutor::silence_all_managed_media_sources(const std::vector<RedeemRule> &rules) {
    std::vector<std::string> known_names = {
        "W Speed Audio",
        "Phonk Audio",
        "HASAN Audio",
        "Boss Edit Audio",
        "Musor Drop Video",
        "DVD Nice Shot Audio",
        "Tomato Splat Video",
        "Face Punch Video",
        "Face Punch Audio"
    };
    for (int s = 1; s < MAX_TOMATO_SLOTS; ++s) {
        known_names.push_back(tomato_slot_source_name(s));
    }
    for (const auto &r : rules) {
        if (!r.audio_source.empty()) known_names.push_back(r.audio_source);
    }

    struct SilenceCtx {
        std::vector<std::string> names;
        std::string hasan_audio_path;
    } ctx{ std::move(known_names), find_bundled_data_file("thunder_aura_audio.mp3") };

    std::vector<std::string> targets;
    struct CollectMediaCtx {
        const SilenceCtx *sctx;
        std::vector<std::string> targets;
    } cctx{ &ctx, {} };

    obs_enum_sources(
        [](void *p, obs_source_t *src) -> bool {
            auto *c = static_cast<CollectMediaCtx *>(p);
            const char *id = obs_source_get_unversioned_id(src);
            const char *nm = obs_source_get_name(src);
            if (!id || !nm || !nm[0] || std::strcmp(id, "ffmpeg_source") != 0) return true;

            std::string sname(nm);
            std::string lo_name = to_lower_ascii(sname);
            bool match = false;
            for (const auto &kn : c->sctx->names) {
                if (to_lower_ascii(kn) == lo_name) {
                    match = true;
                    break;
                }
            }
            if (!match) {
                obs_data_t *s = obs_source_get_settings(src);
                if (s) {
                    const char *lf = obs_data_get_string(s, "local_file");
                    if (lf && to_lower_ascii(lf).find("twitch-redeem-fx") != std::string::npos) {
                        match = true;
                    }
                    obs_data_release(s);
                }
            }
            if (match) {
                c->targets.push_back(sname);
            }
            return true;
        },
        &cctx
    );

    for (const auto &sname : cctx.targets) {
        set_source_visible_in_all_scenes_ui(sname, false);
        obs_source_t *src = obs_get_source_by_name(sname.c_str());
        if (!src) continue;
        bool is_punch_vid = (to_lower_ascii(sname) == "face punch video");
        bool want_close   = !is_punch_vid;
        obs_source_media_stop(src);
        obs_data_t *s = obs_source_get_settings(src);
        if (s) {
            bool need_update = false;
            if (obs_data_get_bool(s, "close_when_inactive") != want_close) {
                obs_data_set_bool(s, "close_when_inactive", want_close);
                need_update = true;
            }
            if (!obs_data_get_bool(s, "restart_on_activate")) {
                obs_data_set_bool(s, "restart_on_activate", true);
                need_update = true;
            }
            if (is_punch_vid) {
                obs_source_set_volume(src, 0.0f);
            }
            if (to_lower_ascii(sname) == "hasan audio" && !ctx.hasan_audio_path.empty()) {
                const char *cur_lf = obs_data_get_string(s, "local_file");
                if (!cur_lf || std::strcmp(cur_lf, ctx.hasan_audio_path.c_str()) != 0) {
                    obs_data_set_bool(s, "is_local_file", true);
                    obs_data_set_string(s, "local_file", ctx.hasan_audio_path.c_str());
                    need_update = true;
                }
            }
            if (need_update) {
                obs_source_update(src, s);
                obs_source_media_stop(src);
            }
            obs_data_release(s);
        }
        obs_source_release(src);
    }
}

void ObsExecutor::reset_all_managed_filters_off(const std::vector<RedeemRule> &rules) {
    // Always make sure overlay videos and managed media sources are hidden & stopped on startup/shutdown
    set_source_visible_in_all_scenes_ui("Musor Drop Video", false);
    set_source_visible_in_all_scenes_ui("Musor Drop Dim", false);
    for (int s = 0; s < MAX_TOMATO_SLOTS; ++s) {
        set_source_visible_in_all_scenes_ui(tomato_slot_source_name(s), false);
    }
    set_source_visible_in_all_scenes_ui("Face Punch Video", false);
    silence_all_managed_media_sources(rules);

    for (const auto &rule : rules) {
        EffectKind k = detect_effect_kind(rule);
        if (k == EffectKind::Bounce || k == EffectKind::EmoteRain || k == EffectKind::MusorDrop ||
            k == EffectKind::TomatoSplat || k == EffectKind::ToggleAll || k == EffectKind::RandomEffect) continue;
        std::string flt_name = rule.filter_name;
        if (k == EffectKind::AudioWobble && flt_name.empty()) {
            flt_name = "[RedeemFX] Audio Wobble (Pitch LFO)";
        } else if (k == EffectKind::OctavePitch && flt_name.empty()) {
            flt_name = "[RedeemFX] Octave Pitch Shift";
        } else if (k == EffectKind::LowBitrate && flt_name.empty()) {
            flt_name = "[RedeemFX] Low Bitrate Mic (8 kbps)";
        } else if (k == EffectKind::BossEdit && flt_name.empty()) {
            flt_name = "[TikTok] Boss Edit (Shadertastic)";
        } else if (k == EffectKind::FacePunch && flt_name.empty()) {
            flt_name = "[Face Tracking] Face Punch (Shadertastic)";
        }
        if (flt_name.empty()) continue;

        if ((k == EffectKind::WSpeed || k == EffectKind::PhonkEdit || k == EffectKind::BossEdit) && rule.apply_all_scenes) {
            struct OffCtx { std::string name; } ctx{ flt_name };
            obs_enum_scenes(
                [](void *p, obs_source_t *sc) -> bool {
                    auto *c = static_cast<OffCtx *>(p);
                    if (!is_top_level_scene(sc)) return true;
                    obs_source_t *flt = obs_source_get_filter_by_name(sc, c->name.c_str());
                    if (flt) {
                        obs_source_set_enabled(flt, false);
                        obs_source_release(flt);
                    }
                    return true;
                },
                &ctx
            );
        } else if (!rule.target_source.empty()) {
            obs_source_t *src = obs_get_source_by_name(rule.target_source.c_str());
            if (src) {
                if (k == EffectKind::FacePunch) {
                    attach_face_punch_filter_to_source(src, flt_name);
                }
                obs_source_t *flt = obs_source_get_filter_by_name(src, flt_name.c_str());
                if (flt) {
                    obs_source_set_enabled(flt, false);
                    obs_source_release(flt);
                }
                obs_source_release(src);
            }
        }
    }
}

int ObsExecutor::reload_all_shadertastic_filters(const std::function<void(const std::string &)> &log_cb) {
    // Pass 1: Collect (owner_source_name, filter_name) pairs without holding OBS locks during reload callbacks
    struct CollectCtx {
        std::vector<std::pair<std::string, std::string>> targets;
    } ctx;

    auto collect_from_owner = [](void *param, obs_source_t *owner) -> bool {
        auto *c = static_cast<CollectCtx *>(param);
        const char *oname = obs_source_get_name(owner);
        if (!oname || !oname[0]) return true;
        struct FilterCtx {
            std::string owner_name;
            std::vector<std::pair<std::string, std::string>> *targets;
        } fctx{ std::string(oname), &c->targets };

        obs_source_enum_filters(
            owner,
            [](obs_source_t *, obs_source_t *flt, void *fp) {
                auto *fc = static_cast<FilterCtx *>(fp);
                const char *id = obs_source_get_unversioned_id(flt);
                const char *fname = obs_source_get_name(flt);
                if (id && std::strcmp(id, "shadertastic_filter") == 0 && fname && fname[0]) {
                    fc->targets->emplace_back(fc->owner_name, std::string(fname));
                }
            },
            &fctx
        );
        return true;
    };

    obs_enum_scenes(collect_from_owner, &ctx);
    obs_enum_sources(collect_from_owner, &ctx);

    std::sort(ctx.targets.begin(), ctx.targets.end());
    ctx.targets.erase(std::unique(ctx.targets.begin(), ctx.targets.end()), ctx.targets.end());

    // Pass 2: Invoke Shadertastic's reload_btn property callback on each filter (no OBS enum lock held)
    int reloaded = 0;
    int missing_dev_mode = 0;
    for (const auto &kv : ctx.targets) {
        obs_source_t *owner = obs_get_source_by_name(kv.first.c_str());
        if (!owner) continue;
        obs_source_t *flt = obs_source_get_filter_by_name(owner, kv.second.c_str());
        if (flt) {
            obs_properties_t *props = obs_source_properties(flt);
            if (props) {
                obs_property_t *btn = obs_properties_get(props, "reload_btn");
                if (!btn) btn = obs_properties_get(props, "__reload_btn");
                if (btn) {
                    obs_property_button_clicked(btn, flt);
                    ++reloaded;
                } else {
                    ++missing_dev_mode;
                }
                obs_properties_destroy(props);
            }
            obs_source_release(flt);
        }
        obs_source_release(owner);
    }

    if (log_cb) {
        if (reloaded > 0) {
            log_cb("Hot-reloaded " + std::to_string(reloaded) + " Shadertastic filter(s) live (no OBS restart needed).");
        } else if (missing_dev_mode > 0) {
            log_cb("Note: Enable Developer Mode in OBS -> Tools -> Shadertastic Settings to auto-reload shaders live on hot-reload.");
        }
    }
    return reloaded;
}

int ObsExecutor::refresh_redeemfx_browser_sources(const std::function<void(const std::string &)> &log_cb) {
    const char *names[] = { "Emote Rain Overlay", "Boss Edit Captions" };
    int refreshed = 0;
    for (const char *nm : names) {
        obs_source_t *src = obs_get_source_by_name(nm);
        if (!src) continue;
        const char *id = obs_source_get_unversioned_id(src);
        if (id && std::strcmp(id, "browser_source") == 0) {
            obs_properties_t *props = obs_source_properties(src);
            if (props) {
                obs_property_t *btn = obs_properties_get(props, "refreshnocache");
                if (btn) {
                    obs_property_button_clicked(btn, src);
                    ++refreshed;
                }
                obs_properties_destroy(props);
            }
        }
        obs_source_release(src);
    }
    if (log_cb && refreshed > 0) {
        log_cb("Refreshed " + std::to_string(refreshed) + " RedeemFX browser overlay(s) live.");
    }
    return refreshed;
}

void ObsExecutor::apply_wobble_settings(const RedeemRule &rule) {
    if (detect_effect_kind(rule) != EffectKind::AudioWobble) return;
    if (rule.target_source.empty()) return;
    std::string flt_name = rule.filter_name.empty() ? "[RedeemFX] Audio Wobble (Pitch LFO)" : rule.filter_name;
    obs_source_t *src = obs_get_source_by_name(rule.target_source.c_str());
    if (!src) return;
    obs_source_t *flt = obs_source_get_filter_by_name(src, flt_name.c_str());
    if (flt) {
        apply_wobble_settings_to_filter(flt, rule.wobble_rate, rule.wobble_depth, rule.wobble_chaotic);
        obs_source_release(flt);
    }
    obs_source_release(src);
}

void ObsExecutor::apply_octave_settings(const RedeemRule &rule) {
    if (detect_effect_kind(rule) != EffectKind::OctavePitch) return;
    if (rule.target_source.empty()) return;
    std::string flt_name = rule.filter_name.empty() ? "[RedeemFX] Octave Pitch Shift" : rule.filter_name;
    obs_source_t *src = obs_get_source_by_name(rule.target_source.c_str());
    if (!src) return;
    obs_source_t *flt = obs_source_get_filter_by_name(src, flt_name.c_str());
    if (flt) {
        apply_octave_settings_to_filter(flt, rule.octave_down, rule.pitch_semitones);
        obs_source_release(flt);
    }
    obs_source_release(src);
}

void ObsExecutor::apply_low_bitrate_settings(const RedeemRule &rule) {
    if (detect_effect_kind(rule) != EffectKind::LowBitrate) return;
    if (rule.target_source.empty()) return;
    std::string flt_name = rule.filter_name.empty() ? "[RedeemFX] Low Bitrate Mic (8 kbps)" : rule.filter_name;
    obs_source_t *src = obs_get_source_by_name(rule.target_source.c_str());
    if (!src) return;
    obs_source_t *flt = obs_source_get_filter_by_name(src, flt_name.c_str());
    if (flt) {
        apply_low_bitrate_settings_to_filter(flt, rule.bitrate_kbps);
        obs_source_release(flt);
    }
    obs_source_release(src);
}

std::vector<std::string> ObsExecutor::list_obs_filters_for_source(const std::string &source_name) {
    std::vector<std::string> filters;
    if (source_name.empty()) return filters;
    obs_source_t *src = obs_get_source_by_name(source_name.c_str());
    if (!src) return filters;
    obs_source_enum_filters(
        src,
        [](obs_source_t *, obs_source_t *filter, void *param) {
            auto *out = static_cast<std::vector<std::string> *>(param);
            const char *name = obs_source_get_name(filter);
            if (name && name[0]) {
                out->emplace_back(name);
            }
        },
        &filters
    );
    obs_source_release(src);
    return filters;
}

static std::string find_default_audio_input_source() {
    std::string best;
    obs_enum_sources(
        [](void *param, obs_source_t *src) -> bool {
            auto *out = static_cast<std::string *>(param);
            uint32_t flags = obs_source_get_output_flags(src);
            if (!(flags & OBS_SOURCE_AUDIO)) return true;
            const char *name = obs_source_get_name(src);
            const char *id   = obs_source_get_unversioned_id(src);
            if (!name || !name[0]) return true;
            std::string sname(name);
            std::string lo = to_lower_ascii(sname);
            if (lo.find("mic") != std::string::npos || (id && std::strcmp(id, "wasapi_input_capture") == 0)) {
                *out = sname;
                return false;
            }
            if (out->empty()) {
                *out = sname;
            }
            return true;
        },
        &best
    );
    return best;
}

int ObsExecutor::ensure_wspeed_on_all_scenes(const std::string &filter_name, const std::string &text_source_name) {
    struct Ctx {
        std::string flt_name;
        std::string txt_name;
        int added = 0;
    } ctx{ filter_name, text_source_name, 0 };

    obs_enum_scenes(
        [](void *p, obs_source_t *src) -> bool {
            auto *c = static_cast<Ctx *>(p);
            if (!is_top_level_scene(src)) return true;
            if (attach_wspeed_filter_to_source(src, c->flt_name, c->txt_name)) {
                ++c->added;
            }
            return true;
        },
        &ctx
    );
    return ctx.added;
}

AutoSetupResult ObsExecutor::generate_wspeed_assets(const std::string &target_source_name, bool all_scenes) {
    AutoSetupResult res;
    res.text_source_name   = "W Speed Text";
    res.audio_source_name  = "W Speed Audio";
    res.wspeed_filter_name = "[CapCut] W Speed Slow-Mo (Shadertastic)";

    obs_source_t *cur_scene_src = obs_frontend_get_current_scene();
    obs_scene_t  *cur_scene     = cur_scene_src ? obs_scene_from_source(cur_scene_src) : nullptr;
    if (cur_scene_src) {
        const char *sn = obs_source_get_name(cur_scene_src);
        if (sn) res.current_scene_name = sn;
    }

    std::vector<std::string> notes;

    // 1. Create or reuse hidden 'W Speed Text' (Text GDI+ with Google Sans Bold Italic)
    obs_source_t *text_src = obs_get_source_by_name(res.text_source_name.c_str());
    if (!text_src) {
        obs_data_t *settings = obs_data_create();
        obs_data_t *font_obj = obs_data_create();
        obs_data_set_string(font_obj, "face", "Google Sans");
        obs_data_set_string(font_obj, "style", "Bold Italic");
        obs_data_set_int(font_obj, "size", 72);
        obs_data_set_int(font_obj, "flags", 3); // BOLD (1) | ITALIC (2)

        obs_data_set_obj(settings, "font", font_obj);
        obs_data_set_string(settings, "text", "*W SPEED*");
        obs_data_set_int(settings, "color", 0xFF3CFF22LL); // Neon Green ABGR
        obs_data_set_string(settings, "align", "center");

        text_src = obs_source_create("text_gdiplus_v3", res.text_source_name.c_str(), settings, nullptr);
        if (!text_src) {
            text_src = obs_source_create("text_gdiplus", res.text_source_name.c_str(), settings, nullptr);
        }
        obs_data_release(font_obj);
        obs_data_release(settings);

        if (text_src && cur_scene) {
            obs_sceneitem_t *item = obs_scene_add(cur_scene, text_src);
            if (item) {
                obs_sceneitem_set_visible(item, false);
            }
            notes.push_back("Created hidden 'W Speed Text' (Google Sans Bold Italic)");
        }
    } else {
        notes.push_back("Found existing 'W Speed Text'");
    }
    if (text_src) obs_source_release(text_src);

    // 2. Create or reuse hidden 'W Speed Audio' Media Source (close_when_inactive so OBS never auto-plays at startup)
    obs_source_t *audio_src = obs_get_source_by_name(res.audio_source_name.c_str());
    if (!audio_src) {
        std::string audio_file = find_bundled_data_file("w_speed_meme_audio.mp3");
        obs_data_t *settings = obs_data_create();
        obs_data_set_bool(settings, "is_local_file", true);
        obs_data_set_string(settings, "local_file", audio_file.c_str());
        obs_data_set_bool(settings, "restart_on_activate", true);
        obs_data_set_bool(settings, "looping", false);
        obs_data_set_bool(settings, "close_when_inactive", true);

        audio_src = obs_source_create("ffmpeg_source", res.audio_source_name.c_str(), settings, nullptr);
        obs_data_release(settings);

        if (audio_src) {
            add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, all_scenes);
            obs_source_media_stop(audio_src);
            notes.push_back("Created hidden 'W Speed Audio'");
        }
    } else {
        obs_data_t *s = obs_source_get_settings(audio_src);
        if (s) {
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_source_update(audio_src, s);
            obs_data_release(s);
        }
        add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, all_scenes);
        set_source_visible_in_all_scenes_ui(res.audio_source_name, false);
        obs_source_media_stop(audio_src);
        notes.push_back("Updated existing 'W Speed Audio' (hidden until trigger)");
    }
    if (audio_src) obs_source_release(audio_src);

    // 3. Attach W Speed Slow-Mo to all scenes or to selected scene/source
    if (all_scenes) {
        int added = ensure_wspeed_on_all_scenes(res.wspeed_filter_name, res.text_source_name);
        if (added > 0) {
            notes.push_back("Added W Speed filter to " + std::to_string(added) + " scene(s)");
        } else {
            notes.push_back("W Speed filter already present on all scenes");
        }
    } else {
        obs_source_t *target = nullptr;
        std::string target_label = target_source_name;
        if (!target_source_name.empty()) {
            target = obs_get_source_by_name(target_source_name.c_str());
        } else if (cur_scene_src) {
            target = obs_get_source_by_name(res.current_scene_name.c_str());
            target_label = res.current_scene_name;
        }
        if (target) {
            if (attach_wspeed_filter_to_source(target, res.wspeed_filter_name, res.text_source_name)) {
                notes.push_back("Added W Speed filter to '" + target_label + "'");
            } else {
                notes.push_back("Found existing W Speed filter on '" + target_label + "'");
            }
            obs_source_release(target);
        } else {
            notes.push_back("Select a Scene or Source first to attach the W Speed filter.");
        }
    }

    if (cur_scene_src) obs_source_release(cur_scene_src);

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_laser_assets(const std::string &webcam_source_name, const std::string &audio_source_name, bool full_gain) {
    AutoSetupResult res;
    res.laser_filter_name = "[Face Tracking] Overdrive Laser Eyes (Shadertastic)";
    std::string audio = audio_source_name.empty() ? find_default_audio_input_source() : audio_source_name;
    res.detected_mic_name = audio;

    std::vector<std::string> notes;

    if (webcam_source_name.empty()) {
        res.ok = false;
        res.summary = "Select your Webcam source above first, then click Generate Assets.";
        return res;
    }

    obs_source_t *webcam = obs_get_source_by_name(webcam_source_name.c_str());
    if (!webcam) {
        res.ok = false;
        res.summary = "Webcam source '" + webcam_source_name + "' was not found in OBS.";
        return res;
    }

    obs_source_t *le_flt = obs_source_get_filter_by_name(webcam, res.laser_filter_name.c_str());
    if (!le_flt) {
        obs_data_t *s = obs_data_create();
        obs_data_set_string(s, "effect", "face_detection_overdrive_laser_eyes");
        if (!audio.empty()) {
            obs_data_set_string(s, "face_detection_overdrive_laser_eyes.audio_level", audio.c_str());
        }
        obs_data_set_double(s, "face_detection_overdrive_laser_eyes.manual_gain", full_gain ? 1.0 : 0.0);
        le_flt = obs_source_create("shadertastic_filter", res.laser_filter_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (le_flt) {
            obs_source_set_enabled(le_flt, false);
            obs_source_filter_add(webcam, le_flt);
            notes.push_back("Added Laser Eyes filter to '" + webcam_source_name + "'");
        }
    } else {
        apply_laser_settings_to_filter(le_flt, audio, full_gain, false);
        notes.push_back("Updated existing Laser Eyes filter on '" + webcam_source_name + "'");
    }

    if (!audio.empty()) {
        notes.push_back("Audio source: " + audio);
    }
    notes.push_back(std::string("Gain mode: ") + (full_gain ? "Full Gain" : "Audio Volume"));

    if (le_flt) obs_source_release(le_flt);
    obs_source_release(webcam);

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

int ObsExecutor::ensure_phonk_on_all_scenes(const std::string &filter_name, const std::string &text_source_name, bool mobile_bars, double duration_sec) {
    struct Ctx {
        std::string flt_name;
        std::string txt_name;
        bool mobile_bars;
        double dur;
        int added = 0;
    } ctx{ filter_name, text_source_name, mobile_bars, duration_sec, 0 };

    obs_enum_scenes(
        [](void *p, obs_source_t *src) -> bool {
            auto *c = static_cast<Ctx *>(p);
            if (!is_top_level_scene(src)) return true;
            if (attach_phonk_filter_to_source(src, c->flt_name, c->txt_name, c->mobile_bars, c->dur)) {
                ++c->added;
            }
            return true;
        },
        &ctx
    );
    return ctx.added;
}

AutoSetupResult ObsExecutor::generate_phonk_assets(const std::string &target_source_name, bool all_scenes, bool mobile_bars, double duration_sec) {
    AutoSetupResult res;
    res.text_source_name  = "Phonk Text";
    res.audio_source_name = "Phonk Audio";
    res.phonk_filter_name = "[Phonk] Phonk Edit (Shadertastic)";

    obs_source_t *cur_scene_src = obs_frontend_get_current_scene();
    obs_scene_t  *cur_scene     = cur_scene_src ? obs_scene_from_source(cur_scene_src) : nullptr;
    if (cur_scene_src) {
        const char *sn = obs_source_get_name(cur_scene_src);
        if (sn) res.current_scene_name = sn;
    }

    std::vector<std::string> notes;

    // 1. Create or reuse hidden 'Phonk Text' (Text GDI+, bold white uppercase)
    obs_source_t *text_src = obs_get_source_by_name(res.text_source_name.c_str());
    if (!text_src) {
        obs_data_t *settings = obs_data_create();
        obs_data_t *font_obj = obs_data_create();
        obs_data_set_string(font_obj, "face", "Google Sans");
        obs_data_set_string(font_obj, "style", "Bold");
        obs_data_set_int(font_obj, "size", 72);
        obs_data_set_int(font_obj, "flags", 1); // BOLD

        obs_data_set_obj(settings, "font", font_obj);
        obs_data_set_string(settings, "text", "THOSE WHO KNOW");
        obs_data_set_int(settings, "color", 0xFFFFFFFFLL); // Pure White
        obs_data_set_bool(settings, "outline", true);
        obs_data_set_int(settings, "outline_size", 4);
        obs_data_set_int(settings, "outline_color", 0xFF000000LL);
        obs_data_set_string(settings, "align", "center");

        text_src = obs_source_create("text_gdiplus_v3", res.text_source_name.c_str(), settings, nullptr);
        if (!text_src) {
            text_src = obs_source_create("text_gdiplus", res.text_source_name.c_str(), settings, nullptr);
        }
        obs_data_release(font_obj);
        obs_data_release(settings);

        if (text_src && cur_scene) {
            obs_sceneitem_t *item = obs_scene_add(cur_scene, text_src);
            if (item) {
                obs_sceneitem_set_visible(item, false);
            }
            notes.push_back("Created hidden 'Phonk Text'");
        }
    } else {
        notes.push_back("Found existing 'Phonk Text'");
    }
    if (text_src) obs_source_release(text_src);

    // 2. Create or reuse hidden 'Phonk Audio' Media Source (tracks shuffle automatically on trigger!)
    obs_source_t *audio_src = obs_get_source_by_name(res.audio_source_name.c_str());
    if (!audio_src) {
        std::string first_track = pick_random_phonk_audio_file();
        if (first_track.empty()) {
            first_track = find_bundled_data_file("phonk/phonk1.ogg");
        }
        obs_data_t *settings = obs_data_create();
        obs_data_set_bool(settings, "is_local_file", true);
        obs_data_set_string(settings, "local_file", first_track.c_str());
        obs_data_set_bool(settings, "restart_on_activate", true);
        obs_data_set_bool(settings, "looping", false);
        obs_data_set_bool(settings, "close_when_inactive", true);

        audio_src = obs_source_create("ffmpeg_source", res.audio_source_name.c_str(), settings, nullptr);
        obs_data_release(settings);

        if (audio_src) {
            add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, all_scenes);
            obs_source_media_stop(audio_src);
            notes.push_back("Created hidden 'Phonk Audio' (auto-shuffles all 9 phonk tracks)");
        }
    } else {
        obs_data_t *s = obs_source_get_settings(audio_src);
        if (s) {
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_source_update(audio_src, s);
            obs_data_release(s);
        }
        add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, all_scenes);
        set_source_visible_in_all_scenes_ui(res.audio_source_name, false);
        obs_source_media_stop(audio_src);
        notes.push_back("Updated existing 'Phonk Audio' (hidden until trigger)");
    }
    if (audio_src) obs_source_release(audio_src);

    // 3. Attach Phonk Edit filter to all scenes or selected scene/source
    if (all_scenes) {
        int added = ensure_phonk_on_all_scenes(res.phonk_filter_name, res.text_source_name, mobile_bars, duration_sec);
        if (added > 0) {
            notes.push_back("Added Phonk Edit filter to " + std::to_string(added) + " scene(s)");
        } else {
            notes.push_back("Phonk Edit filter already present on all scenes");
        }
    } else {
        obs_source_t *target = nullptr;
        std::string target_label = target_source_name;
        if (!target_source_name.empty()) {
            target = obs_get_source_by_name(target_source_name.c_str());
        } else if (cur_scene_src) {
            target = obs_get_source_by_name(res.current_scene_name.c_str());
            target_label = res.current_scene_name;
        }
        if (target) {
            if (attach_phonk_filter_to_source(target, res.phonk_filter_name, res.text_source_name, mobile_bars, duration_sec)) {
                notes.push_back("Added Phonk Edit filter to '" + target_label + "'");
            } else {
                notes.push_back("Found existing Phonk Edit filter on '" + target_label + "'");
            }
            obs_source_release(target);
        } else {
            notes.push_back("Select a Scene or Source first to attach the Phonk Edit filter.");
        }
    }

    if (cur_scene_src) obs_source_release(cur_scene_src);

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_wobble_assets(const std::string &audio_source_name, double rate_hz, double depth_st, bool chaotic) {
    AutoSetupResult res;
    res.wobble_filter_name = "[RedeemFX] Audio Wobble (Pitch LFO)";
    std::string target_name = audio_source_name.empty() ? find_default_audio_input_source() : audio_source_name;
    res.detected_mic_name = target_name;

    if (target_name.empty()) {
        res.ok = false;
        res.summary = "Select an Audio Source (e.g. Desktop Audio or Mic/Aux) above first.";
        return res;
    }

    obs_source_t *src = obs_get_source_by_name(target_name.c_str());
    if (!src) {
        res.ok = false;
        res.summary = "Audio source '" + target_name + "' was not found in OBS.";
        return res;
    }

    bool added = attach_wobble_filter_to_source(src, res.wobble_filter_name, rate_hz, depth_st, chaotic);
    obs_source_release(src);

    char info_buf[96];
    std::snprintf(info_buf, sizeof(info_buf), "%.1f Hz · ±%.1f st (%s)",
                  rate_hz, depth_st, chaotic ? "Goofy Exciter" : "Tape LFO");

    res.ok = true;
    res.summary = std::string(added ? "• Added '[RedeemFX] Audio Wobble (Pitch LFO)' to '" : "• Updated '[RedeemFX] Audio Wobble (Pitch LFO)' on '")
                + target_name + "'\n• Settings: " + info_buf;
    return res;
}

AutoSetupResult ObsExecutor::generate_octave_assets(const std::string &audio_source_name, bool octave_down, double semitones) {
    AutoSetupResult res;
    res.octave_filter_name = "[RedeemFX] Octave Pitch Shift";
    std::string target_name = audio_source_name.empty() ? find_default_audio_input_source() : audio_source_name;
    res.detected_mic_name = target_name;

    if (target_name.empty()) {
        res.ok = false;
        res.summary = "Select an Audio Source (e.g. Mic/Aux or Desktop Audio) above first.";
        return res;
    }

    obs_source_t *src = obs_get_source_by_name(target_name.c_str());
    if (!src) {
        res.ok = false;
        res.summary = "Audio source '" + target_name + "' was not found in OBS.";
        return res;
    }

    double st = (std::clamp)(semitones, 0.5, 12.0);
    bool added = attach_octave_filter_to_source(src, res.octave_filter_name, octave_down, st);
    obs_source_release(src);

    res.ok = true;
    res.summary = std::string(added ? "• Added '[RedeemFX] Octave Pitch Shift' to '" : "• Updated '[RedeemFX] Octave Pitch Shift' on '")
                + target_name + "'\n• Shift: " + format_semitones_label(octave_down, st);
    return res;
}

AutoSetupResult ObsExecutor::generate_low_bitrate_assets(const std::string &audio_source_name, double bitrate_kbps) {
    AutoSetupResult res;
    res.lowbitrate_filter_name = "[RedeemFX] Low Bitrate Mic (8 kbps)";
    std::string target_name = audio_source_name.empty() ? find_default_audio_input_source() : audio_source_name;
    res.detected_mic_name = target_name;

    if (target_name.empty()) {
        res.ok = false;
        res.summary = "Select an Audio Source (e.g. Mic/Aux) above first.";
        return res;
    }

    obs_source_t *src = obs_get_source_by_name(target_name.c_str());
    if (!src) {
        res.ok = false;
        res.summary = "Audio source '" + target_name + "' was not found in OBS.";
        return res;
    }

    double br = (std::clamp)(bitrate_kbps, 4.0, 32.0);
    bool added = attach_low_bitrate_filter_to_source(src, res.lowbitrate_filter_name, br);
    obs_source_release(src);

    char br_buf[32];
    std::snprintf(br_buf, sizeof(br_buf), "%.0f kbps", br);

    res.ok = true;
    res.summary = std::string(added ? "• Added '[RedeemFX] Low Bitrate Mic (8 kbps)' to '" : "• Updated '[RedeemFX] Low Bitrate Mic (8 kbps)' on '")
                + target_name + "'\n• Bitrate: " + br_buf;
    return res;
}

AutoSetupResult ObsExecutor::generate_bounce_assets(const std::string &webcam_source_name) {
    AutoSetupResult res;
    res.audio_source_name = "DVD Nice Shot Audio";
    bool created = ensure_niceshot_audio_source_ui();

    std::vector<std::string> notes;
    notes.push_back(created
        ? "Created hidden 'DVD Nice Shot Audio' (plays niceshot.wav on DVD corner hits)"
        : "Updated hidden 'DVD Nice Shot Audio' (plays niceshot.wav on DVD corner hits)");
    if (!webcam_source_name.empty()) {
        notes.push_back("Target webcam: '" + webcam_source_name + "'");
    }
    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_hasan_assets(const std::string &webcam_source_name) {
    AutoSetupResult res;
    res.hasan_filter_name = "[Face Tracking] HASAN (Shadertastic)";
    res.audio_source_name = "HASAN Audio";

    if (webcam_source_name.empty()) {
        res.ok = false;
        res.summary = "Select your Webcam source above first, then click Generate Assets.";
        return res;
    }

    obs_source_t *webcam = obs_get_source_by_name(webcam_source_name.c_str());
    if (!webcam) {
        res.ok = false;
        res.summary = "Webcam source '" + webcam_source_name + "' was not found in OBS.";
        return res;
    }

    std::vector<std::string> notes;

    // 1. Create or reuse hidden 'HASAN Audio' Media Source at a safe -12 dB (0.25) default volume
    std::string audio_file = find_bundled_data_file("thunder_aura_audio.mp3");
    obs_source_t *audio_src = obs_get_source_by_name(res.audio_source_name.c_str());
    if (!audio_src) {
        obs_data_t *as = obs_data_create();
        obs_data_set_bool(as, "is_local_file", true);
        obs_data_set_string(as, "local_file", audio_file.c_str());
        obs_data_set_bool(as, "restart_on_activate", true);
        obs_data_set_bool(as, "looping", true);
        obs_data_set_bool(as, "close_when_inactive", true);

        audio_src = obs_source_create("ffmpeg_source", res.audio_source_name.c_str(), as, nullptr);
        obs_data_release(as);
        if (audio_src) {
            obs_source_set_volume(audio_src, 0.25f); // Safe -12 dB default volume
            add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, true);
            obs_source_media_stop(audio_src);
            notes.push_back("Created hidden 'HASAN Audio' (default volume -12 dB)");
        }
    } else {
        obs_data_t *as = obs_source_get_settings(audio_src);
        if (as) {
            obs_data_set_bool(as, "is_local_file", true);
            obs_data_set_string(as, "local_file", audio_file.c_str());
            obs_data_set_bool(as, "restart_on_activate", true);
            obs_data_set_bool(as, "close_when_inactive", true);
            obs_source_update(audio_src, as);
            obs_data_release(as);
        }
        add_hidden_source_to_scenes_ui(audio_src, res.audio_source_name, true);
        set_source_visible_in_all_scenes_ui(res.audio_source_name, false);
        obs_source_media_stop(audio_src);
        notes.push_back("Updated 'HASAN Audio' with bundled thunder_aura_audio.mp3 (hidden until trigger)");
    }
    if (audio_src) obs_source_release(audio_src);

    // 2. Attach HASAN Shadertastic filter to webcam (disabled by default)
    bool added = false;
    obs_source_t *flt = obs_source_get_filter_by_name(webcam, res.hasan_filter_name.c_str());
    if (!flt) {
        obs_data_t *s = obs_data_create();
        obs_data_set_string(s, "effect", "face_detection_thunder_aura");
        flt = obs_source_create("shadertastic_filter", res.hasan_filter_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (flt) {
            obs_source_set_enabled(flt, false);
            obs_source_filter_add(webcam, flt);
            added = true;
        }
    }
    if (flt) obs_source_release(flt);
    obs_source_release(webcam);

    notes.push_back(std::string(added ? "Added HASAN filter to '" : "Found existing HASAN filter on '")
                    + webcam_source_name + "'");

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_emote_rain_assets(bool all_scenes) {
    AutoSetupResult res;
    const std::string overlay_name = "Emote Rain Overlay";
    const std::string url = EmoteRainService::overlay_url();

    obs_source_t *browser = obs_get_source_by_name(overlay_name.c_str());
    bool created = false;
    if (!browser) {
        obs_data_t *s = obs_data_create();
        obs_data_set_string(s, "url", url.c_str());
        obs_data_set_int(s, "width", 1920);
        obs_data_set_int(s, "height", 1080);
        obs_data_set_bool(s, "fps_custom", true);
        obs_data_set_int(s, "fps", 60);
        obs_data_set_bool(s, "shutdown", false);
        obs_data_set_bool(s, "restart_when_active", false);

        browser = obs_source_create("browser_source", overlay_name.c_str(), s, nullptr);
        obs_data_release(s);
        created = (browser != nullptr);
    } else {
        obs_data_t *s = obs_source_get_settings(browser);
        if (s) {
            obs_data_set_string(s, "url", url.c_str());
            obs_data_set_int(s, "width", 1920);
            obs_data_set_int(s, "height", 1080);
            obs_data_set_bool(s, "fps_custom", true);
            obs_data_set_int(s, "fps", 60);
            obs_data_set_bool(s, "shutdown", false);
            obs_data_set_bool(s, "restart_when_active", false);
            obs_source_update(browser, s);
            obs_data_release(s);
        }
    }

    if (!browser) {
        res.ok = false;
        res.summary = "Could not create OBS Browser Source. Make sure OBS browser plugin is installed.";
        return res;
    }

    int added_scenes = 0;
    if (all_scenes) {
        struct AddCtx {
            obs_source_t *src;
            std::string name;
            int count;
        } ctx{ browser, overlay_name, 0 };

        obs_enum_scenes(
            [](void *p, obs_source_t *sc_src) -> bool {
                auto *c = static_cast<AddCtx *>(p);
                if (!is_top_level_scene(sc_src)) return true;
                obs_scene_t *sc = obs_scene_from_source(sc_src);
                if (sc && !obs_scene_find_source(sc, c->name.c_str())) {
                    obs_scene_add(sc, c->src);
                    ++c->count;
                }
                return true;
            },
            &ctx
        );
        added_scenes = ctx.count;
    } else {
        obs_source_t *cur_sc = obs_frontend_get_current_scene();
        obs_scene_t *sc = cur_sc ? obs_scene_from_source(cur_sc) : nullptr;
        if (sc && !obs_scene_find_source(sc, overlay_name.c_str())) {
            obs_scene_add(sc, browser);
            added_scenes = 1;
        }
        if (cur_sc) obs_source_release(cur_sc);
    }

    obs_source_release(browser);

    res.ok = true;
    res.summary = std::string(created ? "• Created 1920x1080 Browser Source 'Emote Rain Overlay'\n" : "• Updated 'Emote Rain Overlay'\n")
                + "• URL: " + url + "\n"
                + (added_scenes > 0
                    ? ("• Added to " + std::to_string(added_scenes) + " scene(s)")
                    : "• Already present in your scene(s)");
    return res;
}

AutoSetupResult ObsExecutor::generate_boss_edit_assets(const std::string &target_source_name, bool all_scenes) {
    AutoSetupResult res;
    res.boss_filter_name  = "[TikTok] Boss Edit (Shadertastic)";
    res.audio_source_name = "Boss Edit Audio";
    const std::string cap_name = "Boss Edit Captions";
    const std::string cap_url  = EmoteRainService::boss_overlay_url();

    obs_source_t *cur_sc_src = obs_frontend_get_current_scene();
    obs_scene_t  *cur_sc     = cur_sc_src ? obs_scene_from_source(cur_sc_src) : nullptr;
    std::vector<std::string> notes;

    // 1. Create or reuse hidden 'Boss Edit Audio' Media Source (-9 dB default volume so mic stays clear)
    obs_source_t *asrc = obs_get_source_by_name(res.audio_source_name.c_str());
    if (!asrc) {
        std::string afile = find_bundled_data_file("boss_edit_audio.mp3");
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        obs_data_set_string(s, "local_file", afile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", true);
        obs_data_set_bool(s, "close_when_inactive", true);
        asrc = obs_source_create("ffmpeg_source", res.audio_source_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (asrc) {
            obs_source_set_volume(asrc, 0.35f); // -9 dB safe background level
            add_hidden_source_to_scenes_ui(asrc, res.audio_source_name, all_scenes);
            obs_source_media_stop(asrc);
            notes.push_back("Created hidden 'Boss Edit Audio' (default volume -9 dB)");
        }
    } else {
        obs_data_t *s = obs_source_get_settings(asrc);
        if (s) {
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_source_update(asrc, s);
            obs_data_release(s);
        }
        add_hidden_source_to_scenes_ui(asrc, res.audio_source_name, all_scenes);
        set_source_visible_in_all_scenes_ui(res.audio_source_name, false);
        obs_source_media_stop(asrc);
        notes.push_back("Updated existing 'Boss Edit Audio' (hidden until trigger)");
    }
    if (asrc) obs_source_release(asrc);

    // 2. Create or update 'Boss Edit Captions' 1920x1080 CapCut Browser Source
    obs_source_t *browser = obs_get_source_by_name(cap_name.c_str());
    if (!browser) {
        obs_data_t *s = obs_data_create();
        obs_data_set_string(s, "url", cap_url.c_str());
        obs_data_set_int(s, "width", 1920);
        obs_data_set_int(s, "height", 1080);
        obs_data_set_bool(s, "fps_custom", true);
        obs_data_set_int(s, "fps", 60);
        obs_data_set_bool(s, "shutdown", false);
        browser = obs_source_create("browser_source", cap_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (browser) notes.push_back("Created 1920x1080 'Boss Edit Captions' overlay");
    } else {
        obs_data_t *s = obs_source_get_settings(browser);
        if (s) {
            obs_data_set_string(s, "url", cap_url.c_str());
            obs_source_update(browser, s);
            obs_data_release(s);
        }
        notes.push_back("Found existing 'Boss Edit Captions' overlay");
    }
    if (browser) {
        if (all_scenes) {
            struct Ctx { obs_source_t *src; std::string name; } ctx{ browser, cap_name };
            obs_enum_scenes([](void *p, obs_source_t *sc_src) -> bool {
                auto *c = static_cast<Ctx *>(p);
                if (!is_top_level_scene(sc_src)) return true;
                obs_scene_t *sc = obs_scene_from_source(sc_src);
                if (sc && !obs_scene_find_source(sc, c->name.c_str())) obs_scene_add(sc, c->src);
                return true;
            }, &ctx);
        } else if (cur_sc && !obs_scene_find_source(cur_sc, cap_name.c_str())) {
            obs_scene_add(cur_sc, browser);
        }
        obs_source_release(browser);
    }

    // 3. Attach [TikTok] Boss Edit Shadertastic filter to all scenes or target source
    if (all_scenes) {
        struct FCtx { std::string fname; int added; } fctx{ res.boss_filter_name, 0 };
        obs_enum_scenes([](void *p, obs_source_t *sc_src) -> bool {
            auto *c = static_cast<FCtx *>(p);
            if (!is_top_level_scene(sc_src)) return true;
            if (attach_boss_filter_to_source(sc_src, c->fname)) ++c->added;
            return true;
        }, &fctx);
        notes.push_back(fctx.added > 0
            ? ("Added Boss Edit filter to " + std::to_string(fctx.added) + " scene(s)")
            : "Boss Edit filter already present on all scenes");
    } else {
        obs_source_t *tgt = target_source_name.empty() ? cur_sc_src : obs_get_source_by_name(target_source_name.c_str());
        if (tgt) {
            bool added = attach_boss_filter_to_source(tgt, res.boss_filter_name);
            notes.push_back(added ? "Added Boss Edit filter to target" : "Boss Edit filter already present");
            if (tgt != cur_sc_src) obs_source_release(tgt);
        }
    }

    if (cur_sc_src) obs_source_release(cur_sc_src);
    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_musor_drop_assets(bool all_scenes) {
    AutoSetupResult res;
    const std::string dim_name = "Musor Drop Dim";
    const std::string vid_name = "Musor Drop Video";
    const std::string key_name = "Musor Drop Chroma Key";

    std::vector<std::string> notes;

    // 1. 10% opacity solid black Color Source (1920x1080, ABGR 0x1A000000 = ~10% black)
    obs_source_t *dim = obs_get_source_by_name(dim_name.c_str());
    if (!dim) {
        obs_data_t *s = obs_data_create();
        obs_data_set_int(s, "color", 0x1A000000LL);
        obs_data_set_int(s, "width", 1920);
        obs_data_set_int(s, "height", 1080);
        dim = obs_source_create("color_source_v3", dim_name.c_str(), s, nullptr);
        if (!dim) dim = obs_source_create("color_source", dim_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (dim) notes.push_back("Created 10% opacity black dim ('Musor Drop Dim')");
    } else {
        notes.push_back("Found existing 'Musor Drop Dim'");
    }

    // 2. Green-screen Musor Drop video + native OBS Chroma Key (green) filter
    obs_source_t *vid = obs_get_source_by_name(vid_name.c_str());
    if (!vid) {
        std::string vfile = find_bundled_data_file("musor_drop.mp4");
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        obs_data_set_string(s, "local_file", vfile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", true);
        vid = obs_source_create("ffmpeg_source", vid_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (vid) {
            obs_source_set_volume(vid, 0.55f); // Clear punchy volume over ducked sources
            obs_source_media_stop(vid);
            notes.push_back("Created 'Musor Drop Video' (with audio)");
        }
    } else {
        obs_data_t *s = obs_source_get_settings(vid);
        if (s) {
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_source_update(vid, s);
            obs_data_release(s);
        }
        obs_source_media_stop(vid);
        notes.push_back("Found existing 'Musor Drop Video'");
    }

    if (vid) {
        obs_source_t *ck = obs_source_get_filter_by_name(vid, key_name.c_str());
        if (!ck) {
            obs_data_t *ks = obs_data_create();
            obs_data_set_string(ks, "key_color_type", "green");
            obs_data_set_int(ks, "similarity", 400);
            obs_data_set_int(ks, "smoothness", 80);
            obs_data_set_int(ks, "spill", 100);
            ck = obs_source_create("chroma_key_filter_v2", key_name.c_str(), ks, nullptr);
            if (!ck) ck = obs_source_create("chroma_key_filter", key_name.c_str(), ks, nullptr);
            obs_data_release(ks);
            if (ck) {
                obs_source_filter_add(vid, ck);
                notes.push_back("Added green-screen Chroma Key filter");
            }
        }
        if (ck) obs_source_release(ck);
    }

    // 3. Add hidden Dim (below) + hidden Video (above, 660x346 centered in 1920x1080 at (630, 367))
    auto add_pair_to_scene = [&](obs_scene_t *sc) -> bool {
        if (!sc) return false;
        bool added_any = false;
        if (dim) {
            obs_sceneitem_t *it = obs_scene_find_source(sc, dim_name.c_str());
            if (!it) {
                it = obs_scene_add(sc, dim);
                added_any = (it != nullptr);
            }
            if (it) {
                vec2 pos{0.0f, 0.0f};
                obs_sceneitem_set_pos(it, &pos);
                obs_sceneitem_set_visible(it, false);
            }
        }
        if (vid) {
            obs_sceneitem_t *it = obs_scene_find_source(sc, vid_name.c_str());
            if (!it) {
                it = obs_scene_add(sc, vid);
                added_any = true;
            }
            if (it) {
                // Exact 660x346 centered inside 1920x1080: x=(1920-660)/2=630, y=(1080-346)/2=367
                vec2 pos{630.0f, 367.0f};
                vec2 bnd{660.0f, 346.0f};
                obs_sceneitem_set_pos(it, &pos);
                obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
                obs_sceneitem_set_bounds(it, &bnd);
                obs_sceneitem_set_bounds_alignment(it, OBS_ALIGN_CENTER);
                obs_sceneitem_set_visible(it, false);
            }
        }
        return added_any;
    };

    int added_scenes = 0;
    if (all_scenes) {
        struct MCtx { decltype(add_pair_to_scene) *fn; int count; } mctx{ &add_pair_to_scene, 0 };
        obs_enum_scenes([](void *p, obs_source_t *sc_src) -> bool {
            auto *c = static_cast<MCtx *>(p);
            if (!is_top_level_scene(sc_src)) return true;
            obs_scene_t *sc = obs_scene_from_source(sc_src);
            if ((*c->fn)(sc)) ++c->count;
            return true;
        }, &mctx);
        added_scenes = mctx.count;
    } else {
        obs_source_t *cur_sc = obs_frontend_get_current_scene();
        obs_scene_t *sc = cur_sc ? obs_scene_from_source(cur_sc) : nullptr;
        if (add_pair_to_scene(sc)) added_scenes = 1;
        if (cur_sc) obs_source_release(cur_sc);
    }

    if (added_scenes > 0) {
        notes.push_back("Added hidden Musor Drop sources to " + std::to_string(added_scenes) + " scene(s)");
    }

    if (dim) obs_source_release(dim);
    if (vid) obs_source_release(vid);

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_tomato_assets(bool all_scenes) {
    AutoSetupResult res;
    const std::string vid_name = "Tomato Splat Video";
    std::string vfile = find_bundled_data_file("tomato_splat.mp4");
    std::vector<std::string> notes;

    obs_source_t *vid = obs_get_source_by_name(vid_name.c_str());
    if (!vid) {
        obs_data_t *s = obs_data_create();
        obs_data_set_bool(s, "is_local_file", true);
        obs_data_set_string(s, "local_file", vfile.c_str());
        obs_data_set_bool(s, "restart_on_activate", true);
        obs_data_set_bool(s, "looping", false);
        obs_data_set_bool(s, "close_when_inactive", true);
        vid = obs_source_create("ffmpeg_source", vid_name.c_str(), s, nullptr);
        obs_data_release(s);
        if (vid) {
            obs_source_set_volume(vid, 0.70f);
            obs_source_media_stop(vid);
            notes.push_back("Created hidden 'Tomato Splat Video' (blue-screen + audio)");
        }
    } else {
        obs_data_t *s = obs_source_get_settings(vid);
        if (s) {
            obs_data_set_bool(s, "is_local_file", true);
            obs_data_set_string(s, "local_file", vfile.c_str());
            obs_data_set_bool(s, "restart_on_activate", true);
            obs_data_set_bool(s, "looping", false);
            obs_data_set_bool(s, "close_when_inactive", true);
            obs_source_update(vid, s);
            obs_data_release(s);
        }
        obs_source_media_stop(vid);
        notes.push_back("Updated existing 'Tomato Splat Video' (blue-screen, hidden until trigger)");
    }

    if (!vid) {
        res.ok = false;
        res.summary = "Could not create 'Tomato Splat Video' Media Source.";
        return res;
    }

    attach_chroma_key_ui(vid, "Tomato Splat Blue Key", "blue", 400, 80, 100);
    notes.push_back("Ensured blue-screen Chroma Key filter on 'Tomato Splat Video'");

    auto add_to_scene = [&](obs_scene_t *sc) -> bool {
        if (!sc) return false;
        obs_sceneitem_t *it = obs_scene_find_source(sc, vid_name.c_str());
        bool is_new = false;
        if (!it) {
            it = obs_scene_add(sc, vid);
            is_new = (it != nullptr);
        }
        if (it) {
            vec2 pos{0.0f, 0.0f};
            vec2 bnd{1920.0f, 1080.0f};
            obs_sceneitem_set_pos(it, &pos);
            obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
            obs_sceneitem_set_bounds(it, &bnd);
            obs_sceneitem_set_bounds_alignment(it, OBS_ALIGN_CENTER);
            obs_sceneitem_set_visible(it, false);
        }
        return is_new;
    };

    int added_scenes = 0;
    if (all_scenes) {
        struct TCtx { decltype(add_to_scene) *fn; int count; } tctx{ &add_to_scene, 0 };
        obs_enum_scenes(
            [](void *p, obs_source_t *sc_src) -> bool {
                auto *c = static_cast<TCtx *>(p);
                if (!is_top_level_scene(sc_src)) return true;
                obs_scene_t *sc = obs_scene_from_source(sc_src);
                if ((*c->fn)(sc)) ++c->count;
                return true;
            },
            &tctx
        );
        added_scenes = tctx.count;
    } else {
        obs_source_t *cur_sc = obs_frontend_get_current_scene();
        obs_scene_t *sc = cur_sc ? obs_scene_from_source(cur_sc) : nullptr;
        if (add_to_scene(sc)) added_scenes = 1;
        if (cur_sc) obs_source_release(cur_sc);
    }

    if (added_scenes > 0) {
        notes.push_back("Added hidden 'Tomato Splat Video' to " + std::to_string(added_scenes) + " scene(s)");
    } else {
        notes.push_back("Tomato Splat already present in your scene(s)");
    }

    obs_source_release(vid);
    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

AutoSetupResult ObsExecutor::generate_face_punch_assets(const std::string &webcam_source_name) {
    AutoSetupResult res;
    res.punch_filter_name = "[Face Tracking] Face Punch (Shadertastic)";

    if (webcam_source_name.empty()) {
        res.ok = false;
        res.summary = "Select your Webcam source above first, then click Generate Assets.";
        return res;
    }

    obs_source_t *webcam = obs_get_source_by_name(webcam_source_name.c_str());
    if (!webcam) {
        res.ok = false;
        res.summary = "Webcam source '" + webcam_source_name + "' was not found in OBS.";
        return res;
    }

    std::vector<std::string> notes;
    bool v_created = false;
    if (obs_source_t *vsrc = ensure_punch_video_source_ui(&v_created)) {
        obs_source_media_stop(vsrc);
        obs_source_release(vsrc);
        notes.push_back(v_created
            ? "Created hidden 'Face Punch Video' (tracked to your face via shader)"
            : "Updated 'Face Punch Video' (hidden shader-tracked greenscreen gloves)");
    }

    bool a_created = false;
    std::string sfx1 = find_bundled_data_file("punch_sfx_1.wav");
    if (obs_source_t *asrc = ensure_punch_audio_source_ui(sfx1, &a_created)) {
        obs_source_media_stop(asrc);
        set_source_visible_in_all_scenes_ui("Face Punch Audio", false);
        obs_source_release(asrc);
        notes.push_back(a_created
            ? "Created hidden 'Face Punch Audio' (randomized + pitch-shifted punch SFX)"
            : "Updated 'Face Punch Audio' (randomized + pitch-shifted punch SFX)");
    }

    bool added = attach_face_punch_filter_to_source(webcam, res.punch_filter_name);
    obs_source_release(webcam);

    notes.push_back(std::string(added ? "Added Face Punch v3 face-tracked filter to '" : "Verified Face Punch v3 filter on '")
                    + webcam_source_name + "'");

    res.ok = true;
    res.summary = join_bullet_notes(notes);
    return res;
}

} // namespace trfx
