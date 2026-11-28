#include "config.h"
#include "emote_rain.h"
#include "live_captions.h"
#include "obs_executor.h"
#include "obs_min_api.h"
#include "plugin_ui.h"
#include "twitch_eventsub.h"
#include "twitch_http.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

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

struct BgJobGuard {
    BgJobGuard() { g_bg_jobs.fetch_add(1, std::memory_order_acq_rel); }
    ~BgJobGuard() { g_bg_jobs.fetch_sub(1, std::memory_order_acq_rel); }
};

static std::wstring utf8_to_wide_main(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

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
    blog(LOG_INFO, "[twitch-redeem-fx] %s", msg.c_str());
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
    if (lo.find("speed") != std::string::npos) return "#1FB844";
    if (lo.find("laser") != std::string::npos) return "#E5A800";
    if (lo.find("phonk") != std::string::npos) return "#222226";
    if (lo.find("musor") != std::string::npos) return "#30D158";
    if (lo.find("boss") != std::string::npos || lo.find("sigma") != std::string::npos) return "#FFD60A";
    if (lo.find("emote") != std::string::npos || lo.find("rain") != std::string::npos) return "#BF5AF2";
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

        std::wstring wuri = utf8_to_wide_main(info.verification_uri);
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

static void handle_redemption(const RedemptionEvent &ev) {
    PluginConfig snap;
    {
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        snap = g_cfg;
    }

    int matched = 0;
    for (const auto &rule : snap.rules) {
        if (reward_matches(rule, ev.reward_title)) {
            ++matched;
            if (detect_effect_kind(rule) == EffectKind::EmoteRain) {
                g_emote_rain.trigger_rain_async(
                    ev.user_input,
                    snap.broadcaster_id,
                    snap.client_id,
                    snap.access_token,
                    rule.emote_rain_count,
                    rule.duration_sec,
                    rule.emote_rain_size
                );
                log_both("Redeem '" + ev.reward_title + "' by " + ev.user_name +
                         (ev.user_input.empty() ? "" : (" (\"" + ev.user_input + "\")")) +
                         " -> triggered Emote Rain");
            } else {
                g_executor.enqueue_rule(rule, ev.user_name, ev.user_input);
                log_both("Redeem '" + ev.reward_title + "' by " + ev.user_name +
                         (ev.user_input.empty() ? "" : (" (\"" + ev.user_input + "\")")) +
                         " -> triggered '" + rule.filter_name + "'");
            }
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

    int matched = 0;
    for (const auto &rule : snap.rules) {
        if (bits_matches(rule, ev.bits)) {
            ++matched;
            if (detect_effect_kind(rule) == EffectKind::EmoteRain) {
                g_emote_rain.trigger_rain_async(
                    clean_msg,
                    snap.broadcaster_id,
                    snap.client_id,
                    snap.access_token,
                    rule.emote_rain_count,
                    rule.duration_sec,
                    rule.emote_rain_size
                );
                log_both("Cheer " + std::to_string(ev.bits) + " bits by " + who +
                         (clean_msg.empty() ? "" : (" (\"" + clean_msg + "\")")) +
                         " -> triggered Emote Rain ('" + rule.reward_title + "')");
            } else {
                g_executor.enqueue_rule(rule, who, clean_msg);
                log_both("Cheer " + std::to_string(ev.bits) + " bits by " + who +
                         (clean_msg.empty() ? "" : (" (\"" + clean_msg + "\")")) +
                         " -> triggered '" + rule.reward_title + "'");
            }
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
        [](bool active, const std::string &initial_text, const std::string &mic_device) {
            if (active) {
                std::string intro = trim_ascii(initial_text);
                if (intro.empty() || intro == "W SPEED") intro = "LOCKED IN";
                g_emote_rain.push_boss_caption(intro, false, true);
                g_captioner.start(
                    mic_device,
                    [](const std::string &txt, bool is_final) {
                        g_emote_rain.push_boss_caption(txt, is_final, true);
                        if (is_final) {
                            log_both("Live Captions: \"" + txt + "\"");
                        }
                    },
                    [](const std::string &m) { log_both(m); }
                );
            } else {
                g_captioner.stop();
                g_emote_rain.push_boss_caption("", false, false);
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
        std::lock_guard<std::mutex> lk(g_cfg_mu);
        g_cfg.access_token      = tok.access_token;
        g_cfg.refresh_token     = tok.refresh_token;
        g_cfg.broadcaster_id    = uid;
        g_cfg.broadcaster_login = login;
        save_config_file(g_cfg_path, g_cfg);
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
        log_both("Manual test trigger: '" + r.reward_title + "'");
        if (detect_effect_kind(r) == EffectKind::EmoteRain) {
            PluginConfig snap;
            {
                std::lock_guard<std::mutex> lk(g_cfg_mu);
                snap = g_cfg;
            }
            g_emote_rain.trigger_rain_async("KEKW", snap.broadcaster_id, snap.client_id, snap.access_token, r.emote_rain_count, r.duration_sec, r.emote_rain_size);
        } else {
            g_executor.enqueue_rule(r, "TestViewer", "W SPEED", true);
        }
    };
    ui_cb.create_twitch_reward = [](const RedeemRule &r) {
        create_single_reward_async(r);
    };
    ui_cb.auto_create_missing_rewards = []() {
        auto_create_missing_rewards_async();
    };
    ui_init(std::move(ui_cb));

    if (obs_already_loaded) {
        ObsExecutor::reload_all_shadertastic_filters(log_both);
        auto_connect_if_enabled();
    }
    return true;
}

OBS_MODULE_EXPORT void redeemfx_core_on_frontend_finished_loading(void) {
    {
        std::vector<RedeemRule> rules_snap;
        {
            std::lock_guard<std::mutex> lk(g_cfg_mu);
            rules_snap = g_cfg.rules;
        }
        // Ensure no timed filter (Laser Eyes, W Speed, Phonk, Thunder, Pitch) stays stuck ON from a previous OBS session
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
