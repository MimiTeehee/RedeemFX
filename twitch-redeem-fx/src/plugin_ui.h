#pragma once

#include "config.h"
#include "twitch_http.h"

#include <functional>
#include <string>
#include <vector>

namespace trfx {

struct UiCallbacks {
    std::function<PluginConfig()> get_config;
    std::function<void(const PluginConfig &)> save_config;
    std::function<void(const std::string &client_id)> start_device_auth;
    std::function<void()> disconnect_twitch;
    std::function<void()> reconnect_twitch;
    std::function<void()> refresh_twitch_rewards;
    std::function<void(const RedeemRule &)> test_rule;
    std::function<void(const RedeemRule &)> create_twitch_reward;
    std::function<void()> auto_create_missing_rewards;
};

void ui_init(UiCallbacks cb);
void ui_show_window();
bool ui_is_window_visible();
void ui_destroy_window();

// Thread-safe UI update notifications
void ui_post_status(const std::string &status_text, bool connected);
void ui_post_log(const std::string &line);
void ui_post_rewards_list(const std::vector<TwitchRewardInfo> &rewards);

} // namespace trfx
