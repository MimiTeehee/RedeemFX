#pragma once

#include "config.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace trfx {

struct ObsSourceLists {
    std::vector<std::string> all_sources;
    std::vector<std::string> media_sources;
    std::vector<std::string> text_sources;
    std::vector<std::string> audio_inputs;
};

struct PendingTrigger {
    RedeemRule  rule;
    std::string user_name;
    std::string user_input;
    int         tomato_slot = -1;
};

struct ActiveEffectTimer {
    RedeemRule  rule;
    std::string user_name;
    std::string user_input;
    bool        pending_on = false;
    std::chrono::steady_clock::time_point pending_on_at{};
    std::chrono::steady_clock::time_point expires_at{};
    int         base_duration_ms = 0;
    int         corner_extensions = 0;
    int         tomato_slot = -1;
    std::deque<PendingTrigger> queued;
};

struct ActiveCooldown {
    std::string reward_title;
    std::string reward_id;
    std::chrono::steady_clock::time_point expires_at{};
};

struct AutoSetupResult {
    bool        ok = false;
    std::string summary;
    std::string text_source_name;
    std::string audio_source_name;
    std::string wspeed_filter_name;
    std::string laser_filter_name;
    std::string phonk_filter_name;
    std::string wobble_filter_name;
    std::string octave_filter_name;
    std::string lowbitrate_filter_name;
    std::string hasan_filter_name;
    std::string boss_filter_name;
    std::string punch_filter_name;
    std::string current_scene_name;
    std::string detected_mic_name;
};

class ObsExecutor {
    std::mutex mu_;
    std::condition_variable cv_;
    std::unordered_map<std::string, ActiveEffectTimer> active_timers_;
    std::unordered_map<std::string, ActiveCooldown> active_cooldowns_;
    std::atomic<bool> stop_requested_{false};
    std::thread worker_;
    std::function<void(const std::string &)> on_log_;
    std::function<void(bool active, const std::string &initial_text, const std::string &mic_device)> on_boss_state_;
    std::function<void(const std::string &reward_title, const std::string &reward_id, bool on_cooldown, int cooldown_sec, bool sync_unpause)> on_cooldown_state_;
    bool niceshot_hide_pending_ = false;
    std::chrono::steady_clock::time_point niceshot_hide_at_{};

    void worker_loop();
    void dispatch_on(const RedeemRule &rule, const std::string &user_name, const std::string &user_input, bool cycle_restart, int tomato_slot = -1);
    void dispatch_off(const RedeemRule &rule, int tomato_slot = -1);
    void on_bounce_corner_hit(const std::string &key);

public:
    ObsExecutor() = default;
    ~ObsExecutor();

    void start(
        std::function<void(const std::string &)> log_cb,
        std::function<void(bool active, const std::string &initial_text, const std::string &mic_device)> boss_cb = nullptr,
        std::function<void(const std::string &reward_title, const std::string &reward_id, bool on_cooldown, int cooldown_sec, bool sync_unpause)> cooldown_cb = nullptr
    );
    void stop();

    void enqueue_rule(const RedeemRule &rule, const std::string &user_name, const std::string &user_input, bool is_test = false, const std::string &reward_id = "");
    void force_on_rule(const RedeemRule &rule, const std::string &user_name, const std::string &user_input);
    void force_off_rule(const RedeemRule &rule);
    static std::string effect_key_for_rule(const RedeemRule &rule);

    // Must be called from UI thread
    static ObsSourceLists list_obs_sources();
    static std::vector<std::string> list_obs_filters_for_source(const std::string &source_name);
    static void apply_laser_eyes_settings(const RedeemRule &rule);
    static void apply_wobble_settings(const RedeemRule &rule);
    static void apply_octave_settings(const RedeemRule &rule);
    static void apply_low_bitrate_settings(const RedeemRule &rule);
    static void reset_all_managed_filters_off(const std::vector<RedeemRule> &rules);
    static void silence_all_managed_media_sources(const std::vector<RedeemRule> &rules);
    static int reload_all_shadertastic_filters(const std::function<void(const std::string &)> &log_cb = nullptr);
    static int refresh_redeemfx_browser_sources(const std::function<void(const std::string &)> &log_cb = nullptr);
    static int ensure_wspeed_on_all_scenes(const std::string &filter_name, const std::string &text_source_name);
    static int ensure_phonk_on_all_scenes(const std::string &filter_name, const std::string &text_source_name, bool mobile_bars, double duration_sec);
    static AutoSetupResult generate_wspeed_assets(const std::string &target_source_name, bool all_scenes);
    static AutoSetupResult generate_laser_assets(const std::string &webcam_source_name, const std::string &audio_source_name, bool full_gain);
    static AutoSetupResult generate_phonk_assets(const std::string &target_source_name, bool all_scenes, bool mobile_bars, double duration_sec);
    static AutoSetupResult generate_wobble_assets(const std::string &audio_source_name, double rate_hz, double depth_st, bool chaotic);
    static AutoSetupResult generate_octave_assets(const std::string &audio_source_name, bool octave_down, double semitones = 5.0);
    static AutoSetupResult generate_low_bitrate_assets(const std::string &audio_source_name, double bitrate_kbps = 8.0);
    static AutoSetupResult generate_bounce_assets(const std::string &webcam_source_name);
    static AutoSetupResult generate_hasan_assets(const std::string &webcam_source_name);
    static AutoSetupResult generate_emote_rain_assets(bool all_scenes);
    static AutoSetupResult generate_boss_edit_assets(const std::string &target_source_name, bool all_scenes);
    static AutoSetupResult generate_musor_drop_assets(bool all_scenes);
    static AutoSetupResult generate_tomato_assets(bool all_scenes);
    static AutoSetupResult generate_face_punch_assets(const std::string &webcam_source_name);
};

} // namespace trfx
