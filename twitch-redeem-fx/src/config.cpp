#include "config.h"
#include "mini_json.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

namespace trfx {

std::string to_lower_ascii(const std::string &s) {
    std::string out = s;
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string trim_ascii(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

EffectKind detect_effect_kind(const RedeemRule &rule) {
    std::string flt = to_lower_ascii(rule.filter_name);
    std::string rew = to_lower_ascii(rule.reward_title);
    // Meta-effects first so titles like "Random Effect" or "All Effects" never mis-match
    if (rew.find("all effects") != std::string::npos || flt.find("all effects") != std::string::npos ||
        rew.find("toggle all") != std::string::npos || flt.find("toggle all") != std::string::npos ||
        rew.find("every effect") != std::string::npos || rew.find("everything") != std::string::npos ||
        rew.find("chaos") != std::string::npos) {
        return EffectKind::ToggleAll;
    }
    if (rew.find("random") != std::string::npos || flt.find("random") != std::string::npos ||
        rew.find("roulette") != std::string::npos || rew.find("mystery") != std::string::npos) {
        return EffectKind::RandomEffect;
    }
    if (flt.find("tomato") != std::string::npos || rew.find("tomato") != std::string::npos ||
        flt.find("splat") != std::string::npos || rew.find("splat") != std::string::npos) {
        return EffectKind::TomatoSplat;
    }
    if (flt.find("punch") != std::string::npos || rew.find("punch") != std::string::npos ||
        flt.find("glove") != std::string::npos || rew.find("glove") != std::string::npos) {
        return EffectKind::FacePunch;
    }
    if (flt.find("laser") != std::string::npos || rew.find("laser") != std::string::npos) {
        return EffectKind::LaserEyes;
    }
    if (flt.find("phonk") != std::string::npos || rew.find("phonk") != std::string::npos) {
        return EffectKind::PhonkEdit;
    }
    if (flt.find("musor") != std::string::npos || rew.find("musor") != std::string::npos) {
        return EffectKind::MusorDrop;
    }
    if (flt.find("boss") != std::string::npos || rew.find("boss") != std::string::npos ||
        rew.find("sigma") != std::string::npos || rew.find("caption") != std::string::npos) {
        return EffectKind::BossEdit;
    }
    if (flt.find("emote") != std::string::npos || rew.find("emote") != std::string::npos ||
        rew.find("rain") != std::string::npos) {
        return EffectKind::EmoteRain;
    }
    if (flt.find("lowbitrate") != std::string::npos || flt.find("low bitrate") != std::string::npos ||
        flt.find("8 kbps") != std::string::npos || rew.find("bitrate") != std::string::npos ||
        rew.find("8kbps") != std::string::npos || rew.find("8kb/s") != std::string::npos ||
        rew.find("8 kb") != std::string::npos || rew.find("potato mic") != std::string::npos) {
        return EffectKind::LowBitrate;
    }
    if (flt.find("octave") != std::string::npos || rew.find("octave") != std::string::npos ||
        rew.find("pitch up") != std::string::npos || rew.find("pitch down") != std::string::npos) {
        return EffectKind::OctavePitch;
    }
    if (flt.find("wobble") != std::string::npos || rew.find("wobble") != std::string::npos ||
        flt.find("pitch") != std::string::npos || rew.find("pitch") != std::string::npos ||
        rew.find("lfo") != std::string::npos || rew.find("vibrato") != std::string::npos ||
        rew.find("exciter") != std::string::npos) {
        return EffectKind::AudioWobble;
    }
    if (flt.find("bounce") != std::string::npos || rew.find("bounce") != std::string::npos ||
        rew.find("dvd") != std::string::npos) {
        return EffectKind::Bounce;
    }
    if (flt.find("hasan") != std::string::npos || rew.find("hasan") != std::string::npos ||
        flt.find("thunder") != std::string::npos || rew.find("thunder") != std::string::npos ||
        rew.find("lightning") != std::string::npos || rew.find("aura") != std::string::npos) {
        return EffectKind::Hasan;
    }
    if (flt.find("speed") != std::string::npos || rew.find("speed") != std::string::npos) {
        return EffectKind::WSpeed;
    }
    return EffectKind::Generic;
}

int default_max_queue_for_rule(const RedeemRule &rule) {
    EffectKind k = detect_effect_kind(rule);
    switch (k) {
        case EffectKind::WSpeed:
        case EffectKind::PhonkEdit:
        case EffectKind::AudioWobble:
        case EffectKind::OctavePitch:
        case EffectKind::LowBitrate:
        case EffectKind::Hasan:
        case EffectKind::BossEdit:
        case EffectKind::MusorDrop:
        case EffectKind::FacePunch:
            return 5;
        case EffectKind::Generic:
            return trim_ascii(rule.audio_source).empty() ? 0 : 5;
        case EffectKind::LaserEyes:
        case EffectKind::Bounce:
        case EffectKind::EmoteRain:
        case EffectKind::TomatoSplat:
        case EffectKind::ToggleAll:
        case EffectKind::RandomEffect:
        default:
            return 0;
    }
}

static std::string pick_random_phonk_phrase() {
    static const char *kPhrases[] = {
        "THOSE WHO KNOW",
        "WHEN I ENTER THE GAME",
        "POV: YOU'RE TOO GOOD",
        "MOMENTS BEFORE DISASTER",
        "THIS IS GOING TO BE EPIC",
        "SIGMA GRINDSET",
        "COLD AS ICE",
        "BRO...",
        "I AM INEVITABLE",
        "LITERALLY ME",
        "MAIN CHARACTER MOMENT",
        "NOBODY CAN STOP ME",
        "THIS IS HOW I PLAY",
        "LEGENDARY",
        "ABSOLUTE CINEMA"
    };
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<size_t> dist(0, (sizeof(kPhrases) / sizeof(kPhrases[0])) - 1);
    return kPhrases[dist(rng)];
}

bool reward_matches(const RedeemRule &rule, const std::string &reward_title) {
    if (!rule.enabled) return false;
    std::string a = to_lower_ascii(trim_ascii(rule.reward_title));
    std::string b = to_lower_ascii(trim_ascii(reward_title));
    if (a.empty() || b.empty()) return false;
    return a == b;
}

bool bits_matches(const RedeemRule &rule, int64_t bits) {
    if (!rule.enabled) return false;
    if (rule.bits_amount <= 0 || bits <= 0) return false;
    return bits == static_cast<int64_t>(rule.bits_amount);
}

static bool is_known_cheermote_prefix(const std::string &lo_prefix) {
    static const char *kPrefixes[] = {
        "cheer", "doodlecheer", "biblethump", "cheerwhal", "corgo", "scoops",
        "uni", "showlove", "party", "seemsgood", "pride", "kappa", "frankerz",
        "heyguys", "dansgame", "elegiggle", "trihard", "kreygasm", "4head",
        "swiftrage", "notlikethis", "failfish", "vohiyo", "pogchamp", "pjsalt",
        "mrdestructoid", "brokeback", "ripcheer", "shamrock", "bitboss",
        "streamlabs", "muxy", "holidaycheer", "goal", "anon", "charity",
        "pirate", "bits"
    };
    for (const char *p : kPrefixes) {
        if (lo_prefix == p) return true;
    }
    return false;
}

static bool is_cheer_token(const std::string &tok) {
    if (tok.size() < 2) return false;
    size_t digit_start = tok.size();
    while (digit_start > 0 && tok[digit_start - 1] >= '0' && tok[digit_start - 1] <= '9') {
        --digit_start;
    }
    if (digit_start == 0 || digit_start == tok.size()) return false;

    std::string prefix = tok.substr(0, digit_start);
    std::string digits = tok.substr(digit_start);
    long long val = 0;
    for (char c : digits) {
        val = val * 10 + (c - '0');
        if (val > 10000000LL) break;
    }
    if (val <= 0) return false;

    std::string lo = to_lower_ascii(prefix);
    if (is_known_cheermote_prefix(lo)) return true;

    // Also strip custom channel cheermotes like "mychan100" (>=2 alpha chars + >=10 bits)
    if (prefix.size() >= 2 && val >= 10) {
        bool all_alpha = true;
        for (char c : prefix) {
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) {
                all_alpha = false;
                break;
            }
        }
        if (all_alpha) return true;
    }
    return false;
}

std::string strip_cheer_tokens(const std::string &message) {
    std::istringstream iss(message);
    std::string tok;
    std::string out;
    while (iss >> tok) {
        if (is_cheer_token(tok)) continue;
        if (!out.empty()) out += ' ';
        out += tok;
    }
    return out;
}

static std::string replace_all(std::string s, const std::string &from, const std::string &to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string render_text_template(const RedeemRule &rule, const std::string &user_name, const std::string &user_input) {
    if (rule.text_template.empty()) return "";

    std::string clean_in = trim_ascii(user_input);
    std::string clean_user = trim_ascii(user_name);
    if (clean_user.empty()) clean_user = "SPEED";
    if (clean_in.empty()) clean_in = "W SPEED";

    std::string upper_user = clean_user;
    for (char &c : upper_user) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    std::string upper_in = clean_in;
    for (char &c : upper_in) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }

    std::string tmpl = rule.text_template;
    if (tmpl.find("{random}") != std::string::npos) {
        tmpl = replace_all(tmpl, "{random}", pick_random_phonk_phrase());
    }
    tmpl = replace_all(tmpl, "{input}", upper_in);
    tmpl = replace_all(tmpl, "{input_raw}", clean_in);
    tmpl = replace_all(tmpl, "{user}", upper_user);
    tmpl = replace_all(tmpl, "{user_raw}", clean_user);
    return tmpl;
}

PluginConfig make_default_config() {
    PluginConfig cfg;
    cfg.auto_connect = true;

    RedeemRule wspeed;
    wspeed.enabled             = true;
    wspeed.reward_title        = "W Speed";
    wspeed.reward_cost         = 500;
    wspeed.require_viewer_text = false;
    wspeed.target_source       = "";
    wspeed.filter_name         = "[CapCut] W Speed Slow-Mo (Shadertastic)";
    wspeed.apply_all_scenes    = true;
    wspeed.mode                = TriggerMode::TimedBurst;
    wspeed.duration_sec        = 4.35;
    wspeed.audio_source        = "W Speed Audio";
    wspeed.text_source         = "W Speed Text";
    wspeed.text_template       = "*W SPEED*";
    cfg.rules.push_back(wspeed);

    RedeemRule laser;
    laser.enabled             = true;
    laser.reward_title        = "Laser Eyes";
    laser.reward_cost         = 500;
    laser.require_viewer_text = false;
    laser.target_source       = "";
    laser.filter_name         = "[Face Tracking] Overdrive Laser Eyes (Shadertastic)";
    laser.mode                = TriggerMode::TimedBurst;
    laser.duration_sec        = 15.0;
    laser.laser_audio_source  = "";
    laser.laser_full_gain     = false;
    cfg.rules.push_back(laser);

    RedeemRule phonk;
    phonk.enabled             = true;
    phonk.reward_title        = "Phonk Edit";
    phonk.reward_cost         = 500;
    phonk.require_viewer_text = false;
    phonk.target_source       = "";
    phonk.filter_name         = "[Phonk] Phonk Edit (Shadertastic)";
    phonk.apply_all_scenes    = true;
    phonk.mode                = TriggerMode::TimedBurst;
    phonk.duration_sec        = 3.0;
    phonk.audio_source        = "Phonk Audio";
    phonk.text_source         = "Phonk Text";
    phonk.text_template       = "{random}";
    phonk.phonk_mobile_bars   = true;
    cfg.rules.push_back(phonk);

    RedeemRule wobble;
    wobble.enabled             = true;
    wobble.reward_title        = "Audio Wobble";
    wobble.reward_cost         = 500;
    wobble.target_source       = "";
    wobble.filter_name         = "[RedeemFX] Audio Wobble (Pitch LFO)";
    wobble.mode                = TriggerMode::TimedBurst;
    wobble.duration_sec        = 15.0;
    wobble.wobble_rate         = 3.5;
    wobble.wobble_depth        = 3.5;
    wobble.wobble_chaotic      = false;
    cfg.rules.push_back(wobble);

    RedeemRule pitch_up;
    pitch_up.enabled           = true;
    pitch_up.reward_title      = "Pitch Up";
    pitch_up.reward_cost       = 500;
    pitch_up.target_source     = "";
    pitch_up.filter_name       = "[RedeemFX] Octave Pitch Shift";
    pitch_up.mode              = TriggerMode::TimedBurst;
    pitch_up.duration_sec      = 15.0;
    pitch_up.octave_down       = false;
    pitch_up.pitch_semitones   = 5.0;
    cfg.rules.push_back(pitch_up);

    RedeemRule pitch_down;
    pitch_down.enabled         = true;
    pitch_down.reward_title    = "Pitch Down";
    pitch_down.reward_cost     = 500;
    pitch_down.target_source   = "";
    pitch_down.filter_name     = "[RedeemFX] Octave Pitch Shift";
    pitch_down.mode            = TriggerMode::TimedBurst;
    pitch_down.duration_sec    = 15.0;
    pitch_down.octave_down     = true;
    pitch_down.pitch_semitones = 5.0;
    cfg.rules.push_back(pitch_down);

    RedeemRule bounce;
    bounce.enabled            = true;
    bounce.reward_title       = "Webcam Bounce";
    bounce.reward_cost        = 500;
    bounce.target_source      = "";
    bounce.filter_name        = "Webcam Bounce";
    bounce.mode               = TriggerMode::TimedBurst;
    bounce.duration_sec       = 10.0;
    bounce.bounce_throw_mode  = false;
    bounce.bounce_speed       = 6.0;
    cfg.rules.push_back(bounce);

    RedeemRule hasan;
    hasan.enabled             = true;
    hasan.reward_title        = "HASAN";
    hasan.reward_cost         = 500;
    hasan.target_source       = "";
    hasan.filter_name         = "[Face Tracking] HASAN (Shadertastic)";
    hasan.mode                = TriggerMode::TimedBurst;
    hasan.duration_sec        = 10.0;
    hasan.audio_source        = "HASAN Audio";
    cfg.rules.push_back(hasan);

    RedeemRule emote_rain;
    emote_rain.enabled             = true;
    emote_rain.reward_title        = "Emote Rain";
    emote_rain.reward_cost         = 300;
    emote_rain.require_viewer_text = true;
    emote_rain.apply_all_scenes    = true;
    emote_rain.filter_name         = "Emote Rain Overlay";
    emote_rain.mode                = TriggerMode::TimedBurst;
    emote_rain.duration_sec        = 6.0;
    emote_rain.emote_rain_count    = 65;
    emote_rain.emote_rain_size     = 96;
    cfg.rules.push_back(emote_rain);

    RedeemRule boss_edit;
    boss_edit.enabled             = true;
    boss_edit.reward_title        = "Boss Edit";
    boss_edit.reward_cost         = 500;
    boss_edit.require_viewer_text = false;
    boss_edit.apply_all_scenes    = true;
    boss_edit.filter_name         = "[TikTok] Boss Edit (Shadertastic)";
    boss_edit.mode                = TriggerMode::TimedBurst;
    boss_edit.duration_sec        = 15.0;
    boss_edit.audio_source        = "Boss Edit Audio";
    cfg.rules.push_back(boss_edit);

    RedeemRule musor;
    musor.enabled                 = true;
    musor.reward_title            = "Musor Drop";
    musor.reward_cost             = 500;
    musor.require_viewer_text     = false;
    musor.apply_all_scenes        = true;
    musor.filter_name             = "Musor Drop Video";
    musor.mode                    = TriggerMode::TimedBurst;
    musor.duration_sec            = 6.1;
    cfg.rules.push_back(musor);

    RedeemRule tomato;
    tomato.enabled                = true;
    tomato.reward_title           = "Tomato Splat";
    tomato.reward_cost            = 400;
    tomato.require_viewer_text    = false;
    tomato.apply_all_scenes       = true;
    tomato.filter_name            = "Tomato Splat Video";
    tomato.mode                   = TriggerMode::TimedBurst;
    tomato.duration_sec           = 7.8;
    cfg.rules.push_back(tomato);

    RedeemRule punch;
    punch.enabled                 = true;
    punch.reward_title            = "Face Punch";
    punch.reward_cost             = 500;
    punch.require_viewer_text     = false;
    punch.apply_all_scenes        = false;
    punch.filter_name             = "[Face Tracking] Face Punch (Shadertastic)";
    punch.mode                    = TriggerMode::TimedBurst;
    punch.duration_sec            = 5.4;
    punch.audio_source            = "";
    cfg.rules.push_back(punch);

    RedeemRule toggle_all;
    toggle_all.enabled            = true;
    toggle_all.reward_title       = "All Effects";
    toggle_all.reward_cost        = 2500;
    toggle_all.filter_name        = "All Effects";
    toggle_all.mode               = TriggerMode::TimedBurst;
    toggle_all.duration_sec       = 10.0;
    cfg.rules.push_back(toggle_all);

    RedeemRule rand_fx;
    rand_fx.enabled               = true;
    rand_fx.reward_title          = "Random Effect";
    rand_fx.reward_cost           = 500;
    rand_fx.filter_name           = "Random Effect";
    rand_fx.mode                  = TriggerMode::TimedBurst;
    rand_fx.duration_sec          = 10.0;
    cfg.rules.push_back(rand_fx);

    RedeemRule low_br;
    low_br.enabled                = true;
    low_br.reward_title           = "8kbps Mic";
    low_br.reward_cost            = 400;
    low_br.target_source          = "";
    low_br.filter_name            = "[RedeemFX] Low Bitrate Mic (8 kbps)";
    low_br.mode                   = TriggerMode::TimedBurst;
    low_br.duration_sec           = 15.0;
    low_br.bitrate_kbps           = 8.0;
    cfg.rules.push_back(low_br);

    for (auto &rule : cfg.rules) {
        rule.max_queue_size = default_max_queue_for_rule(rule);
        rule.cooldown_sec   = 210;
    }

    return cfg;
}

static std::filesystem::path utf8_path(const std::string &s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}

bool load_config_file(const std::string &path, PluginConfig &out) {
    std::ifstream in(utf8_path(path), std::ios::binary);
    if (!in.is_open()) {
        out = make_default_config();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    mini_json::Value root;
    if (!mini_json::parse(ss.str(), root) || !root.is_object()) {
        out = make_default_config();
        return false;
    }

    PluginConfig cfg;
    cfg.client_id         = root.get_string("client_id");
    cfg.access_token      = root.get_string("access_token");
    cfg.refresh_token     = root.get_string("refresh_token");
    cfg.broadcaster_id    = root.get_string("broadcaster_id");
    cfg.broadcaster_login = root.get_string("broadcaster_login");
    cfg.auto_connect      = root.get_bool("auto_connect", true);

    const mini_json::Value *rules_val = root.get("rules");
    if (rules_val && rules_val->is_array()) {
        for (const auto &item : rules_val->arr) {
            if (!item.is_object()) continue;
            RedeemRule r;
            r.enabled             = item.get_bool("enabled", true);
            r.reward_title        = item.get_string("reward_title");
            r.reward_cost         = static_cast<int>(item.get_int("reward_cost", 500));
            r.bits_amount         = static_cast<int>(item.get_int("bits_amount", 0));
            if (r.bits_amount < 0) r.bits_amount = 0;
            r.require_viewer_text = item.get_bool("require_viewer_text", false);
            r.target_source       = item.get_string("target_source");
            r.filter_name         = item.get_string("filter_name");
            r.apply_all_scenes    = item.get_bool("apply_all_scenes", false);
            r.mode          = (item.get_string("mode") == "toggle") ? TriggerMode::Toggle : TriggerMode::TimedBurst;
            r.duration_sec  = item.get_number("duration_sec", 4.35);
            r.audio_source        = item.get_string("audio_source");
            r.text_source         = item.get_string("text_source");
            r.text_template       = item.get_string("text_template");
            if (r.text_template.empty()) {
                r.text_template = item.get_string("fallback_text");
            }
            r.laser_audio_source  = item.get_string("laser_audio_source");
            r.laser_full_gain     = item.get_bool("laser_full_gain", false);
            r.phonk_mobile_bars   = item.get_bool("phonk_mobile_bars", true);
            r.wobble_rate         = item.get_number("wobble_rate", 3.5);
            r.wobble_depth        = item.get_number("wobble_depth", 3.5);
            r.wobble_chaotic      = item.get_bool("wobble_chaotic", false);
            r.octave_down         = item.get_bool("octave_down", false);
            r.pitch_semitones     = item.get_number("pitch_semitones", 5.0);
            if (r.pitch_semitones < 0.5) r.pitch_semitones = 0.5;
            if (r.pitch_semitones > 12.0) r.pitch_semitones = 12.0;
            r.bitrate_kbps        = item.get_number("bitrate_kbps", 8.0);
            if (r.bitrate_kbps < 4.0) r.bitrate_kbps = 4.0;
            if (r.bitrate_kbps > 32.0) r.bitrate_kbps = 32.0;
            r.bounce_throw_mode   = item.get_bool("bounce_throw_mode", false);
            r.bounce_speed        = item.get_number("bounce_speed", 6.0);
            r.emote_rain_count    = static_cast<int>(item.get_int("emote_rain_count", 65));
            r.emote_rain_size     = static_cast<int>(item.get_int("emote_rain_size", 96));
            r.boss_mic_device     = item.get_string("boss_mic_device");
            if (item.get("max_queue_size") != nullptr) {
                r.max_queue_size = static_cast<int>((std::clamp)(item.get_int("max_queue_size", 0), int64_t{0}, int64_t{50}));
            } else {
                r.max_queue_size = default_max_queue_for_rule(r);
            }
            r.cooldown_sec        = static_cast<int>((std::clamp)(item.get_int("cooldown_sec", 210), int64_t{0}, int64_t{3600}));
            if (detect_effect_kind(r) == EffectKind::FacePunch) {
                if (to_lower_ascii(r.audio_source) == "face punch audio") {
                    r.audio_source.clear();
                }
                if (r.duration_sec <= 4.5 || std::fabs(r.duration_sec - 6.3) < 0.05) {
                    r.duration_sec = 5.4;
                }
            }
            cfg.rules.push_back(std::move(r));
        }
    }

    if (cfg.rules.empty()) {
        cfg.rules = make_default_config().rules;
    }

    out = std::move(cfg);
    return true;
}

bool save_config_file(const std::string &path, const PluginConfig &cfg) {
    try {
        std::filesystem::path p = utf8_path(path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
    } catch (...) {
        return false;
    }

    mini_json::Value root = mini_json::Value::make_object();
    root.set("client_id", mini_json::Value::make_string(cfg.client_id));
    root.set("access_token", mini_json::Value::make_string(cfg.access_token));
    root.set("refresh_token", mini_json::Value::make_string(cfg.refresh_token));
    root.set("broadcaster_id", mini_json::Value::make_string(cfg.broadcaster_id));
    root.set("broadcaster_login", mini_json::Value::make_string(cfg.broadcaster_login));
    root.set("auto_connect", mini_json::Value::make_bool(cfg.auto_connect));

    mini_json::Value rules_arr = mini_json::Value::make_array();
    for (const auto &r : cfg.rules) {
        mini_json::Value obj = mini_json::Value::make_object();
        obj.set("enabled", mini_json::Value::make_bool(r.enabled));
        obj.set("reward_title", mini_json::Value::make_string(r.reward_title));
        obj.set("reward_cost", mini_json::Value::make_number(static_cast<double>(r.reward_cost)));
        obj.set("bits_amount", mini_json::Value::make_number(static_cast<double>(r.bits_amount)));
        obj.set("require_viewer_text", mini_json::Value::make_bool(r.require_viewer_text));
        obj.set("target_source", mini_json::Value::make_string(r.target_source));
        obj.set("filter_name", mini_json::Value::make_string(r.filter_name));
        obj.set("apply_all_scenes", mini_json::Value::make_bool(r.apply_all_scenes));
        obj.set("mode", mini_json::Value::make_string(r.mode == TriggerMode::Toggle ? "toggle" : "timed_burst"));
        obj.set("duration_sec", mini_json::Value::make_number(r.duration_sec));
        obj.set("audio_source", mini_json::Value::make_string(r.audio_source));
        obj.set("text_source", mini_json::Value::make_string(r.text_source));
        obj.set("text_template", mini_json::Value::make_string(r.text_template));
        obj.set("laser_audio_source", mini_json::Value::make_string(r.laser_audio_source));
        obj.set("laser_full_gain", mini_json::Value::make_bool(r.laser_full_gain));
        obj.set("phonk_mobile_bars", mini_json::Value::make_bool(r.phonk_mobile_bars));
        obj.set("wobble_rate", mini_json::Value::make_number(r.wobble_rate));
        obj.set("wobble_depth", mini_json::Value::make_number(r.wobble_depth));
        obj.set("wobble_chaotic", mini_json::Value::make_bool(r.wobble_chaotic));
        obj.set("octave_down", mini_json::Value::make_bool(r.octave_down));
        obj.set("pitch_semitones", mini_json::Value::make_number(r.pitch_semitones));
        obj.set("bitrate_kbps", mini_json::Value::make_number(r.bitrate_kbps));
        obj.set("bounce_throw_mode", mini_json::Value::make_bool(r.bounce_throw_mode));
        obj.set("bounce_speed", mini_json::Value::make_number(r.bounce_speed));
        obj.set("emote_rain_count", mini_json::Value::make_number(static_cast<double>(r.emote_rain_count)));
        obj.set("emote_rain_size", mini_json::Value::make_number(static_cast<double>(r.emote_rain_size)));
        obj.set("boss_mic_device", mini_json::Value::make_string(r.boss_mic_device));
        obj.set("max_queue_size", mini_json::Value::make_number(static_cast<double>(r.max_queue_size)));
        obj.set("cooldown_sec", mini_json::Value::make_number(static_cast<double>(r.cooldown_sec)));
        rules_arr.push_back(std::move(obj));
    }
    root.set("rules", std::move(rules_arr));

    std::ofstream out(utf8_path(path), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out << mini_json::dump(root, true);
    return out.good();
}

} // namespace trfx
