#include "config.h"
#include "emote_rain.h"
#include "live_captions.h"
#include "obs_executor.h"
#include "obs_min_api.h"
#include "plugin_ui.h"
#include "twitch_eventsub.h"
#include "twitch_http.h"
#include "win_util.h"

#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>

using namespace trfx;

namespace {

std::mutex g_cfg_mu;
PluginConfig g_cfg;
std::string g_cfg_path;

TwitchEventSubClient g_eventsub;
ObsExecutor g_executor;
EmoteRainService g_emote_rain;
LiveCaptioner g_captioner;

std::atomic<bool> g_auth_cancel{false};
std::thread g_auth_thread;
std::atomic<bool> g_shutdown_done{false};
std::atomic<int> g_bg_jobs{0};
std::mutex g_meta_mu;
bool g_toggle_all_active = false;
std::string g_last_random_title;
std::mutex g_reward_id_mu;
std::unordered_map<std::string, std::string> g_known_reward_ids;

static void remember_reward_ids(const std::vector<TwitchRewardInfo> &rewards) {
    std::lock_guard<std::mutex> lk(g_reward_id_mu);
    for (const auto &rw : rewards) {
        std::string key = to_lower_ascii(trim_ascii(rw.title));
        if (!key.empty() && !rw.id.empty()) {
            g_known_reward_ids[key] = rw.id;
        }
    }
}

static std::string lookup_reward_id_by_title(const std::string &title) {
    std::string key = to_lower_ascii(trim_ascii(title));
    if (key.empty()) return "";
    std::lock_guard<std::mutex> lk(g_reward_id_mu);
    auto it = g_known_reward_ids.find(key);
    return (it != g_known_reward_ids.end()) ? it->second : "";
}

static std::mt19937 make_meta_rng() {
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

struct BgJobGuard {
    BgJobGuard() { g_bg_jobs.fetch_add(1, std::memory_order_acq_rel); }
    ~BgJobGuard() { g_bg_jobs.fetch_sub(1, std::memory_order_acq_rel); }
};

static void copy_text_to_clipboard(const std::string &text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (hMem) {
        void *p = GlobalLock(hMem);
        if (p) {
            memcpy(p, text.c_str(), text.size() + 1);
            GlobalUnlock(hMem);
            SetClipboardData(CF_TEXT, hMem);
        }
    }
    CloseClipboard();
}

static void log_both(const std::string &msg) {
    blog(LOG_INFO, "[redeemfx] %s", msg.c_str());
    ui_post_log(msg);
}

static void fetch_rewards_async() {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }
    if (snap.client_id.empty() || snap.access_token.empty() || snap.broadcaster_id.empty()) {
        return;
    }
    std::thread([snap]() {
        BgJobGuard guard;
        if (g_shutdown_done.load()) return;
        std::vector<TwitchRewardInfo> rewards;
        int status = 0;
        std::string err;
        if (twitch_get_custom_rewards(snap.client_id, snap.access_token, snap.broadcaster_id, rewards, status, err)) {
            if (!g_shutdown_done.load()) {
                remember_reward_ids(rewards);
                ui_post_rewards_list(rewards);
                log_both("Loaded " + std::to_string(rewards.size()) + " Twitch Channel Point reward(s).");
            }
        } else if (!g_shutdown_done.load()) {
            log_both("Note: Could not list custom rewards (" + err + ") — you can still type any reward title manually.");
        }
    }).detach();
}

static std::string pick_reward_color(const RedeemRule &r) {
    std::string lo = to_lower_ascii(r.reward_title);
    if (lo.find("all effects") != std::string::npos || lo.find("toggle all") != std::string::npos ||
        lo.find("every effect") != std::string::npos || lo.find("chaos") != std::string::npos) return "#FF9F0A";
    if (lo.find("random") != std::string::npos || lo.find("roulette") != std::string::npos ||
        lo.find("mystery") != std::string::npos) return "#32ADE6";
    if (lo.find("tomato") != std::string::npos || lo.find("splat") != std::string::npos) return "#FF3B30";
    if (lo.find("punch") != std::string::npos || lo.find("glove") != std::string::npos) return "#FF2D55";
    if (lo.find("speed") != std::string::npos) return "#1FB844";
    if (lo.find("laser") != std::string::npos) return "#E5A800";
    if (lo.find("phonk") != std::string::npos) return "#222226";
    if (lo.find("musor") != std::string::npos) return "#30D158";
    if (lo.find("boss") != std::string::npos || lo.find("sigma") != std::string::npos) return "#FFD60A";
    if (lo.find("emote") != std::string::npos || lo.find("rain") != std::string::npos) return "#BF5AF2";
    if (lo.find("bitrate") != std::string::npos || lo.find("8kbps") != std::string::npos ||
        lo.find("8kb/s") != std::string::npos || lo.find("8 kb") != std::string::npos ||
        lo.find("potato mic") != std::string::npos) return "#FF6B00";
    if (lo.find("pitch up") != std::string::npos || lo.find("pitch down") != std::string::npos || lo.find("octave") != std::string::npos) return "#5E5CE6";
    if (lo.find("wobble") != std::string::npos || lo.find("lfo") != std::string::npos ||
        lo.find("vibrato") != std::string::npos || lo.find("exciter") != std::string::npos ||
        lo.find("pitch") != std::string::npos) return "#0A84FF";
    if (lo.find("bounce") != std::string::npos || lo.find("dvd") != std::string::npos) return "#FF375F";
    if (lo.find("hasan") != std::string::npos || lo.find("thunder") != std::string::npos || lo.find("lightning") != std::string::npos || lo.find("aura") != std::string::npos) return "#00B8FF";
    return "#9147FF";
}

static std::string pick_reward_prompt(const RedeemRule &r) {
    if (r.require_viewer_text) {
        return "Type custom text to show on stream with " + r.reward_title + "!";
    }
    return "Triggers " + r.reward_title + " effect live on stream!";
}

static void create_single_reward_async(const RedeemRule &rule) {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }
    if (snap.client_id.empty() || snap.access_token.empty() || snap.broadcaster_id.empty()) {
        log_both("Cannot create reward: click 'Connect Twitch' first.");
        return;
    }
    std::thread([snap, rule]() {
        BgJobGuard guard;
        if (g_shutdown_done.load()) return;
        int status = 0;
        std::string err;
        log_both("Creating Twitch reward '" + rule.reward_title + "' (" + std::to_string(rule.reward_cost) + " pts)...");
        bool ok = twitch_create_custom_reward(
            snap.client_id,
            snap.access_token,
            snap.broadcaster_id,
            rule.reward_title,
            rule.reward_cost,
            pick_reward_prompt(rule),
            rule.require_viewer_text,
            pick_reward_color(rule),
            status,
            err
        );
        if (ok) {
            log_both("Created Twitch Channel Point reward '" + rule.reward_title + "' successfully!");
            fetch_rewards_async();
        } else if (status == 401 || (status == 403 && err.find("Missing scope") != std::string::npos)) {
            log_both("Permission needed: click 'Connect Twitch' once to authorize channel:manage:redemptions (" + err + ")");
        } else if (status == 403 && (err.find("affiliate") != std::string::npos || err.find("partner") != std::string::npos)) {
            log_both("Twitch only allows Channel Point rewards on Affiliate or Partner accounts (" + err + ").");
        } else if (status == 400 && err.find("DUPLICATE") != std::string::npos) {
            log_both("Reward '" + rule.reward_title + "' already exists on your Twitch channel!");
            fetch_rewards_async();
        } else {
            log_both(err);
        }
    }).detach();
}

static void auto_create_missing_rewards_async() {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }
    if (snap.client_id.empty() || snap.access_token.empty() || snap.broadcaster_id.empty()) {
        log_both("Cannot create rewards: click 'Connect Twitch' first.");
        return;
    }
    std::thread([snap]() {
        BgJobGuard guard;
        if (g_shutdown_done.load()) return;
        std::vector<TwitchRewardInfo> existing;
        int get_status = 0;
        std::string get_err;
        if (!twitch_get_custom_rewards(snap.client_id, snap.access_token, snap.broadcaster_id, existing, get_status, get_err)) {
            if (get_status == 401) {
                log_both("Auth needed: click 'Connect Twitch' once to authorize reward management (" + get_err + ")");
            } else {
                log_both("Could not check existing rewards: " + get_err);
            }
            return;
        }
        remember_reward_ids(existing);

        int created_count = 0;
        for (const auto &rule : snap.rules) {
            if (!rule.enabled || rule.reward_title.empty()) continue;
            bool exists = false;
            std::string want = to_lower_ascii(trim_ascii(rule.reward_title));
            for (const auto &ex : existing) {
                if (to_lower_ascii(trim_ascii(ex.title)) == want) {
                    exists = true;
                    break;
                }
            }
            if (exists) {
                log_both("Reward '" + rule.reward_title + "' already exists on Twitch — skipped.");
                continue;
            }
            int st = 0;
            std::string err;
            bool ok = twitch_create_custom_reward(
                snap.client_id,
                snap.access_token,
                snap.broadcaster_id,
                rule.reward_title,
                rule.reward_cost,
                pick_reward_prompt(rule),
                rule.require_viewer_text,
                pick_reward_color(rule),
                st,
                err
            );
            if (ok) {
                ++created_count;
                log_both("Created Twitch reward '" + rule.reward_title + "' (" + std::to_string(rule.reward_cost) + " pts)!");
            } else if (st == 401 || (st == 403 && err.find("Missing scope") != std::string::npos)) {
                log_both("Permission needed: click 'Connect Twitch' once to authorize channel:manage:redemptions.");
                return;
            } else if (st == 403 && (err.find("affiliate") != std::string::npos || err.find("partner") != std::string::npos)) {
                log_both("Twitch only allows Channel Point rewards on Affiliate or Partner channels.");
                return;
            } else {
                log_both("Failed creating '" + rule.reward_title + "': " + err);
            }
        }
        if (created_count > 0) {
            fetch_rewards_async();
        } else {
            log_both("All enabled rule rewards already exist on your Twitch channel.");
        }
    }).detach();
}

static void start_eventsub_from_config() {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }
    if (snap.client_id.empty() || (snap.access_token.empty() && snap.refresh_token.empty())) {
        ui_post_status("Disconnected (enter Client ID & click Connect Twitch)", false);
        return;
    }
    g_eventsub.start(snap.client_id, snap.access_token, snap.refresh_token, snap.broadcaster_id, snap.broadcaster_login);
}

static void stop_device_auth() {
    g_auth_cancel.store(true);
    if (g_auth_thread.joinable()) {
        g_auth_thread.join();
    }
}

static void begin_device_auth(const std::string &client_id) {
    stop_device_auth();
    g_eventsub.stop();

    g_auth_cancel.store(false);
    g_auth_thread = std::thread([client_id]() {
        ui_post_status("Requesting Twitch device code...", false);
        log_both("Starting Twitch Device Code Grant login...");

        DeviceFlowInfo info;
        std::string err;
        if (!twitch_start_device_flow(client_id, info, err)) {
            ui_post_status("Auth failed — check Client ID", false);
            log_both(err);
            return;
        }

        copy_text_to_clipboard(info.user_code);
        ui_post_status("Authorize in browser — Code copied: " + info.user_code, false);
        log_both("Open " + info.verification_uri + " and approve code: " + info.user_code + " (copied to clipboard!)");

        std::wstring wuri = utf8_to_wide(info.verification_uri);
        ShellExecuteW(nullptr, L"open", wuri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);

        int interval = (std::max)(info.interval_sec, 3);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds((std::max)(info.expires_in, 60));

        while (!g_auth_cancel.load() && std::chrono::steady_clock::now() < deadline) {
            for (int i = 0; i < interval * 10 && !g_auth_cancel.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (g_auth_cancel.load()) return;

            TwitchTokens tokens;
            bool pending = false;
            std::string poll_err;
            if (twitch_poll_device_token(client_id, info.device_code, tokens, pending, poll_err)) {
                std::string uid, login, val_err;
                int val_status = 0;
                if (!twitch_validate_token(tokens.access_token, uid, login, val_status, val_err)) {
                    log_both("Token obtained but validation failed: " + val_err);
                    ui_post_status("Token validation failed", false);
                    return;
                }
                {
                    std::lock_guard<std::mutex> lk(g_cfg_mu);
                    g_cfg.client_id         = client_id;
                    g_cfg.access_token      = tokens.access_token;
                    g_cfg.refresh_token     = tokens.refresh_token;
                    g_cfg.broadcaster_id    = uid;
                    g_cfg.broadcaster_login = login;
                    save_config_file(g_cfg_path, g_cfg);
                }
                log_both("Twitch linked as @" + login + " (id=" + uid + ")!");
                g_emote_rain.refresh_caches_async(uid, client_id, tokens.access_token);
                fetch_rewards_async();
                start_eventsub_from_config();
                return;
            }
            if (!pending) {
                log_both(poll_err);
                ui_post_status("Auth failed/cancelled", false);
                return;
            }
        }
        if (!g_auth_cancel.load()) {
            ui_post_status("Device code expired — click Connect Twitch again", false);
            log_both("Device code expired.");
        }
    });
}

static bool is_rule_ready_for_meta(const RedeemRule &r) {
    if (!r.enabled) return false;
    EffectKind k = detect_effect_kind(r);
    if (k == EffectKind::ToggleAll || k == EffectKind::RandomEffect) return false;
    if (k == EffectKind::WSpeed || k == EffectKind::PhonkEdit || k == EffectKind::BossEdit ||
        k == EffectKind::EmoteRain || k == EffectKind::MusorDrop || k == EffectKind::TomatoSplat) {
        return r.apply_all_scenes || !r.target_source.empty();
    }
    return !r.target_source.empty();
}

static std::vector<RedeemRule> collect_meta_candidates(const PluginConfig &snap, bool deduplicate_keys) {
    std::vector<RedeemRule> raw;
    for (const auto &r : snap.rules) {
        if (is_rule_ready_for_meta(r)) raw.push_back(r);
    }
    if (!deduplicate_keys || raw.size() <= 1) return raw;

    std::unordered_map<std::string, std::vector<RedeemRule>> by_key;
    std::vector<std::string> key_order;
    for (const auto &r : raw) {
        EffectKind k = detect_effect_kind(r);
        std::string key = (k == EffectKind::EmoteRain) ? "EMOTE_RAIN" : ObsExecutor::effect_key_for_rule(r);
        if (by_key.find(key) == by_key.end()) {
            key_order.push_back(key);
        }
        by_key[key].push_back(r);
    }

    auto rng = make_meta_rng();
    std::vector<RedeemRule> out;
    out.reserve(key_order.size());
    for (const auto &key : key_order) {
        const auto &bucket = by_key[key];
        if (bucket.size() == 1) {
            out.push_back(bucket[0]);
        } else {
            std::uniform_int_distribution<size_t> dist(0, bucket.size() - 1);
            out.push_back(bucket[dist(rng)]);
        }
    }
    return out;
}

static void trigger_single_concrete_rule(
    const RedeemRule &rule,
    const PluginConfig &snap,
    const std::string &user_name,
    const std::string &user_input,
    bool is_test,
    const std::string &reward_id = ""
) {
    if (detect_effect_kind(rule) == EffectKind::EmoteRain) {
        const std::string rain_in = (is_test && trim_ascii(user_input).empty())
            ? std::string("/default-emote.png")
            : user_input;
        g_emote_rain.trigger_rain_async(
            rain_in,
            snap.broadcaster_id,
            snap.client_id,
            snap.access_token,
            rule.emote_rain_count,
            rule.duration_sec,
            rule.emote_rain_size
        );
    } else {
        g_executor.enqueue_rule(rule, user_name, user_input, is_test, reward_id);
    }
}

static void trigger_rule(
    const RedeemRule &rule,
    const PluginConfig &snap,
    const std::string &user_name,
    const std::string &user_input,
    bool is_test,
    const std::string &source_tag,
    const std::string &reward_id = ""
) {
    EffectKind k = detect_effect_kind(rule);
    if (k == EffectKind::ToggleAll) {
        auto chosen = collect_meta_candidates(snap, true);
        if (chosen.empty()) {
            log_both(source_tag + " -> no enabled & configured effects found to toggle!");
            return;
        }
        if (rule.mode == TriggerMode::Toggle) {
            bool turn_on = true;
            {
                std::lock_guard<std::mutex> lk(g_meta_mu);
                g_toggle_all_active = !g_toggle_all_active;
                turn_on = g_toggle_all_active;
            }
            for (const auto &cand : chosen) {
                if (detect_effect_kind(cand) == EffectKind::EmoteRain) {
                    if (turn_on) {
                        const std::string rain_in = (is_test && trim_ascii(user_input).empty())
                            ? std::string("/default-emote.png")
                            : user_input;
                        g_emote_rain.trigger_rain_async(rain_in, snap.broadcaster_id, snap.client_id, snap.access_token, cand.emote_rain_count, cand.duration_sec, cand.emote_rain_size);
                    }
                } else if (turn_on) {
                    g_executor.force_on_rule(cand, user_name, user_input);
                } else {
                    g_executor.force_off_rule(cand);
                }
            }
            log_both(source_tag + " -> toggled ALL " + std::to_string(chosen.size()) + " effect(s) " + (turn_on ? "ON!" : "OFF!"));
        } else {
            for (const auto &cand : chosen) {
                RedeemRule run_r = cand;
                if (run_r.mode == TriggerMode::Toggle) {
                    run_r.mode = TriggerMode::TimedBurst;
                    run_r.duration_sec = rule.duration_sec;
                }
                trigger_single_concrete_rule(run_r, snap, user_name, user_input, is_test);
            }
            log_both(source_tag + " -> triggered ALL " + std::to_string(chosen.size()) + " effect(s) at once!");
        }
        return;
    }

    if (k == EffectKind::RandomEffect) {
        auto candidates = collect_meta_candidates(snap, false);
        if (candidates.empty()) {
            log_both(source_tag + " -> no enabled & configured effects found to roll!");
            return;
        }
        auto rng = make_meta_rng();
        std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
        size_t idx = dist(rng);
        {
            std::lock_guard<std::mutex> lk(g_meta_mu);
            if (candidates.size() > 1) {
                for (int tries = 0; tries < 4; ++tries) {
                    if (to_lower_ascii(candidates[idx].reward_title) != to_lower_ascii(g_last_random_title)) break;
                    idx = dist(rng);
                }
            }
            g_last_random_title = candidates[idx].reward_title;
        }
        RedeemRule run_r = candidates[idx];
        if (rule.mode == TriggerMode::Toggle) {
            run_r.mode = TriggerMode::Toggle;
        } else if (run_r.mode == TriggerMode::Toggle) {
            run_r.mode = TriggerMode::TimedBurst;
            run_r.duration_sec = rule.duration_sec;
        }
        trigger_single_concrete_rule(run_r, snap, user_name, user_input, is_test);
        log_both(source_tag + " -> randomly rolled '" + run_r.reward_title + "'!");
        return;
    }

    trigger_single_concrete_rule(rule, snap, user_name, user_input, is_test, reward_id);
    log_both(source_tag + " -> triggered '" + (k == EffectKind::EmoteRain ? std::string("Emote Rain") : rule.filter_name) + "'");
}

static void handle_redemption(const RedemptionEvent &ev) {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }

    if (!ev.reward_id.empty() && !ev.reward_title.empty()) {
        std::lock_guard<std::mutex> lk(g_reward_id_mu);
        g_known_reward_ids[to_lower_ascii(trim_ascii(ev.reward_title))] = ev.reward_id;
    }

    std::string tag = "Redeem '" + ev.reward_title + "' by " + ev.user_name +
                      (ev.user_input.empty() ? "" : (" (\"" + ev.user_input + "\")"));
    int matched = 0;
    for (const auto &rule : snap.rules) {
        if (reward_matches(rule, ev.reward_title)) {
            ++matched;
            trigger_rule(rule, snap, ev.user_name, ev.user_input, false, tag, ev.reward_id);
        }
    }
    if (matched == 0) {
        log_both("Ignored redeem '" + ev.reward_title + "' by " + ev.user_name + " (no matching rule).");
    }
}

static void handle_cheer(const CheerEvent &ev) {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }

    std::string who = ev.user_name.empty() ? (ev.is_anonymous ? "Anonymous" : "Cheerer") : ev.user_name;
    std::string clean_msg = strip_cheer_tokens(ev.message);
    std::string tag = "Cheer " + std::to_string(ev.bits) + " bits by " + who +
                      (clean_msg.empty() ? "" : (" (\"" + clean_msg + "\")"));

    int matched = 0;
    for (const auto &rule : snap.rules) {
        if (bits_matches(rule, ev.bits)) {
            ++matched;
            trigger_rule(rule, snap, who, clean_msg, false, tag);
        }
    }
    if (matched == 0) {
        log_both("Ignored cheer of " + std::to_string(ev.bits) + " bits by " + who + " (no rule set for " + std::to_string(ev.bits) + " bits).");
    }
}

static void do_shutdown() {
    if (g_shutdown_done.exchange(true)) return;
    stop_device_auth();
    g_eventsub.stop();
    g_executor.stop();
    g_captioner.shutdown();
    g_emote_rain.stop();
    {
        std::vector<RedeemRule> rules_snap;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            rules_snap = g_cfg.rules;
        }
        ObsExecutor::reset_all_managed_filters_off(rules_snap);
    }
    ui_destroy_window();
    // Wait for any in-flight detached Twitch HTTP threads before FreeLibrary unmaps the core DLL
    for (int i = 0; i < 300 && g_bg_jobs.load(std::memory_order_acquire) > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

static void auto_connect_if_enabled() {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }
    if (snap.auto_connect && !snap.client_id.empty() && (!snap.access_token.empty() || !snap.refresh_token.empty())) {
        log_both("Auto-connecting to Twitch EventSub...");
        fetch_rewards_async();
        start_eventsub_from_config();
    }
}

} // namespace

extern "C" {

OBS_MODULE_EXPORT bool redeemfx_core_init(const char *cfg_path, bool obs_already_loaded) {
    g_shutdown_done.store(false);
    g_cfg_path = cfg_path ? std::string(cfg_path) : "";

    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        if (!load_config_file(g_cfg_path, g_cfg)) {
            save_config_file(g_cfg_path, g_cfg);
        }
    }

    g_executor.start(
        [](const std::string &m) { log_both(m); },
        [](bool active, const std::string &, const std::string &mic_device) {
            if (active) {
                // Keep captions hidden until real speech is transcribed (never show placeholder text)
                g_emote_rain.push_boss_caption("", false, false);
                g_captioner.start(
                    mic_device,
                    [](const std::string &txt, bool is_final) {
                        std::string clean = trim_ascii(txt);
                        if (!clean.empty()) {
                            g_emote_rain.push_boss_caption(clean, is_final, true);
                        }
                        if (is_final && !clean.empty()) {
                            log_both("Live Captions: \"" + clean + "\"");
                        }
                    },
                    [](const std::string &m) { log_both(m); }
                );
            } else {
                g_captioner.stop();
                g_emote_rain.push_boss_caption("", false, false);
            }
        },
        [](const std::string &reward_title, const std::string &reward_id, bool on_cooldown, int cooldown_sec, bool sync_unpause) {
            std::string rid = reward_id.empty() ? lookup_reward_id_by_title(reward_title) : reward_id;
            PluginConfig snap;
            {
                std::lock_guard<std::mutex> lk(g_cfg_mu);
                snap = g_cfg;
            }
            if (!sync_unpause) {
                if (on_cooldown) {
                    log_both("Queue limit reached for '" + reward_title + "' — on cooldown for " + std::to_string(cooldown_sec) + "s.");
                } else {
                    log_both("Cooldown ended for '" + reward_title + "' — ready again!");
                }
            }
            if (snap.client_id.empty() || snap.access_token.empty() || snap.broadcaster_id.empty() || rid.empty()) {
                return;
            }
            auto run_patch = [snap, reward_title, rid, on_cooldown, sync_unpause]() {
                int st = 0;
                std::string err;
                bool ok = twitch_set_custom_reward_paused(
                    snap.client_id, snap.access_token, snap.broadcaster_id, rid, on_cooldown, st, err,
                    sync_unpause ? 3000 : 8000
                );
                if (!sync_unpause && !g_shutdown_done.load()) {
                    if (ok) {
                        log_both(std::string(on_cooldown ? "Paused Twitch reward '" : "Resumed Twitch reward '") + reward_title + "'.");
                    } else if (st == 403) {
                        log_both("Local cooldown active for '" + reward_title + "' (Twitch only allows auto-pausing rewards created by RedeemFX).");
                    } else if (!err.empty()) {
                        log_both("Note: Twitch reward " + std::string(on_cooldown ? "pause" : "resume") + " skipped (" + err + ").");
                    }
                }
            };
            if (sync_unpause) {
                run_patch();
            } else if (!g_shutdown_done.load()) {
                std::thread([run_patch]() {
                    BgJobGuard guard;
                    if (!g_shutdown_done.load()) run_patch();
                }).detach();
            }
        }
    );
    g_emote_rain.start([](const std::string &m) { log_both(m); });
    {
        PluginConfig snap;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            snap = g_cfg;
        }
        g_emote_rain.refresh_caches_async(snap.broadcaster_id, snap.client_id, snap.access_token);
    }

    EventSubCallbacks es_cb;
    es_cb.on_status = [](const std::string &st, bool conn) {
        ui_post_status(st, conn);
    };
    es_cb.on_log = [](const std::string &line) {
        log_both(line);
    };
    es_cb.on_redemption = [](const RedemptionEvent &ev) {
        handle_redemption(ev);
    };
    es_cb.on_cheer = [](const CheerEvent &ev) {
        handle_cheer(ev);
    };
    es_cb.on_tokens_updated = [](const TwitchTokens &tok, const std::string &uid, const std::string &login) {
        std::string cid;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            g_cfg.access_token      = tok.access_token;
            g_cfg.refresh_token     = tok.refresh_token;
            g_cfg.broadcaster_id    = uid;
            g_cfg.broadcaster_login = login;
            cid                     = g_cfg.client_id;
            save_config_file(g_cfg_path, g_cfg);
        }
        g_emote_rain.refresh_caches_async(uid, cid, tok.access_token);
    };
    g_eventsub.set_callbacks(std::move(es_cb));

    UiCallbacks ui_cb;
    ui_cb.get_config = []() -> PluginConfig {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        return g_cfg;
    };
    ui_cb.save_config = [](const PluginConfig &updated) {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        // Never overwrite live OAuth tokens/identity from UI snapshots
        g_cfg.client_id    = updated.client_id;
        g_cfg.auto_connect = updated.auto_connect;
        g_cfg.rules        = updated.rules;
        save_config_file(g_cfg_path, g_cfg);
    };
    ui_cb.start_device_auth = [](const std::string &cid) {
        begin_device_auth(cid);
    };
    ui_cb.disconnect_twitch = []() {
        stop_device_auth();
        g_eventsub.stop();
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            g_cfg.access_token.clear();
            g_cfg.refresh_token.clear();
            g_cfg.broadcaster_id.clear();
            g_cfg.broadcaster_login.clear();
            save_config_file(g_cfg_path, g_cfg);
        }
        ui_post_status("Disconnected", false);
        log_both("Disconnected Twitch account and cleared saved tokens.");
    };
    ui_cb.reconnect_twitch = []() {
        stop_device_auth();
        fetch_rewards_async();
        start_eventsub_from_config();
    };
    ui_cb.refresh_twitch_rewards = []() {
        fetch_rewards_async();
    };
    ui_cb.test_rule = [](const RedeemRule &r) {
        PluginConfig snap;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            snap = g_cfg;
        }
        trigger_rule(r, snap, "TestViewer", "", true, "Manual test trigger '" + r.reward_title + "'");
    };
    ui_cb.create_twitch_reward = [](const RedeemRule &r) {
        create_single_reward_async(r);
    };
    ui_cb.auto_create_missing_rewards = []() {
        auto_create_missing_rewards_async();
    };
    ui_init(std::move(ui_cb));

    if (obs_already_loaded) {
        {
            std::vector<RedeemRule> rules_snap;
            {
                std::lock_guard<std::mutex> lk(g_cfg_mu);
                rules_snap = g_cfg.rules;
            }
            ObsExecutor::reset_all_managed_filters_off(rules_snap);
        }
        {
            std::lock_guard<std::mutex> lk(g_meta_mu);
            g_toggle_all_active = false;
        }
        ObsExecutor::reload_all_shadertastic_filters(log_both);
        ObsExecutor::refresh_redeemfx_browser_sources(log_both);
        auto_connect_if_enabled();
    }
    return true;
}

OBS_MODULE_EXPORT void redeemfx_core_on_frontend_finished_loading(void) {
    {
        std::lock_guard<std::mutex> lk(g_meta_mu);
        g_toggle_all_active = false;
    }
    {
        std::vector<RedeemRule> rules_snap;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            rules_snap = g_cfg.rules;
        }
        // Ensure no timed filter or media source stays stuck ON / auto-plays from a previous OBS session
        ObsExecutor::reset_all_managed_filters_off(rules_snap);
    }
    auto_connect_if_enabled();
}

OBS_MODULE_EXPORT void redeemfx_core_show_ui(void) {
    ui_show_window();
}

OBS_MODULE_EXPORT bool redeemfx_core_is_ui_visible(void) {
    return ui_is_window_visible();
}

OBS_MODULE_EXPORT void redeemfx_core_shutdown(void) {
    do_shutdown();
}

} // extern "C"
