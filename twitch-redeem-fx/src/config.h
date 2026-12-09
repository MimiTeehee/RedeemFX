#pragma once

#include <string>
#include <vector>

namespace trfx {

enum class TriggerMode {
    TimedBurst = 0, // Cycles filter OFF->ON (resetting effect_time), plays audio, turns OFF after duration_sec
    Toggle     = 1  // Toggles filter ON/OFF on each redemption (plays audio when toggled ON)
};

enum class EffectKind {
    WSpeed      = 0,
    LaserEyes   = 1,
    PhonkEdit   = 2,
    AudioWobble = 3,
    OctavePitch = 4,
    Bounce      = 5,
    Hasan       = 6,
    EmoteRain   = 7,
    BossEdit     = 8,
    MusorDrop    = 9,
    Generic      = 10,
    TomatoSplat  = 11,
    FacePunch    = 12,
    ToggleAll    = 13,
    RandomEffect = 14,
    LowBitrate   = 15
};

struct RedeemRule {
    bool        enabled             = true;
    std::string reward_title        = "W Speed";
    int         reward_cost         = 500;
    int         bits_amount         = 0;         // 0 = disabled, >0 = exact Twitch Bits cheer amount trigger
    bool        require_viewer_text = false;
    std::string target_source       = "";
    std::string filter_name         = "[CapCut] W Speed Slow-Mo (Shadertastic)";
    bool        apply_all_scenes    = false;     // Apply filter across every OBS scene
    TriggerMode mode                = TriggerMode::TimedBurst;
    double      duration_sec        = 4.35;
    std::string audio_source        = "";        // W Speed / Phonk / Generic media sound clip
    std::string text_source         = "";        // W Speed / Phonk Text (GDI+) source
    std::string text_template       = "*W SPEED*";
    // Laser Eyes specific settings
    std::string laser_audio_source  = "";        // OBS audio input driving Laser Eyes volume
    bool        laser_full_gain     = false;     // false = Audio Volume reactive, true = Full Gain
    // Phonk Edit specific settings
    bool        phonk_mobile_bars   = true;      // 9:16 vertical mobile black bars
    // Audio Wobble (Pitch LFO / Vintage Exciter) specific settings
    double      wobble_rate         = 3.5;       // LFO speed in Hz (0.5 .. 12.0)
    double      wobble_depth        = 3.5;       // Pitch swing +/- semitones (0.5 .. 8.0)
    bool        wobble_chaotic      = false;     // false = Smooth Tape LFO, true = Goofy Dual-LFO + Vintage Exciter
    // Octave Pitch Shift (+semitones / -semitones) specific settings
    bool        octave_down         = false;     // false = Pitch Up (+semitones), true = Pitch Down (-semitones)
    double      pitch_semitones     = 5.0;       // Pitch shift amount in semitones (0.5 .. 12.0)
    // Low Bitrate Mic (8 kbps) specific settings
    double      bitrate_kbps        = 8.0;       // Target simulated bitrate in kbps (4.0 .. 32.0)
    // Webcam Bounce (obs-bounce) specific settings
    bool        bounce_throw_mode   = false;     // false = DVD Bounce, true = Throw & Bounce
    double      bounce_speed        = 6.0;       // DVD pixels per 60fps tick (1..30)
    // Emote Rain (Twitch / BTTV / 7TV) specific settings
    int         emote_rain_count    = 65;        // Number of falling emotes (10..180)
    int         emote_rain_size     = 96;        // Base emote size in pixels (40..200)
    // Boss Edit live captions mic device (empty = Windows default microphone)
    std::string boss_mic_device     = "";
    // Stack / queue cap & automatic cooldown (0 = unlimited stack)
    int         max_queue_size      = 0;
    int         cooldown_sec        = 210;
};

struct PluginConfig {
    std::string client_id;
    std::string access_token;
    std::string refresh_token;
    std::string broadcaster_id;
    std::string broadcaster_login;
    bool        auto_connect = true;
    std::vector<RedeemRule> rules;
};

PluginConfig make_default_config();
bool load_config_file(const std::string &path, PluginConfig &out);
bool save_config_file(const std::string &path, const PluginConfig &cfg);

// Case-insensitive string utilities, effect detection & template expansion
std::string to_lower_ascii(const std::string &s);
std::string trim_ascii(const std::string &s);
EffectKind detect_effect_kind(const RedeemRule &rule);
int default_max_queue_for_rule(const RedeemRule &rule);
bool reward_matches(const RedeemRule &rule, const std::string &reward_title);
bool bits_matches(const RedeemRule &rule, int64_t bits);
std::string strip_cheer_tokens(const std::string &message);
std::string render_text_template(const RedeemRule &rule, const std::string &user_name, const std::string &user_input);

} // namespace trfx
