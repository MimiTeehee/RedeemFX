#pragma once

#include <string>
#include <utility>
#include <vector>

namespace trfx {

struct HttpResponse {
    int         status_code = 0;
    std::string body;
    std::string error;
};

struct DeviceFlowInfo {
    std::string device_code;
    std::string user_code;
    std::string verification_uri;
    int         interval_sec = 5;
    int         expires_in   = 1800;
};

struct TwitchTokens {
    std::string access_token;
    std::string refresh_token;
    int         expires_in = 0;
};

struct TwitchRewardInfo {
    std::string id;
    std::string title;
    int         cost = 0;
    bool        is_enabled = true;
    bool        is_paused = false;
    bool        is_user_input_required = false;
    std::string prompt;
};

std::string url_encode(const std::string &value);

HttpResponse https_request(
    const std::string &method,
    const std::string &host,
    const std::string &path,
    const std::vector<std::pair<std::string, std::string>> &headers,
    const std::string &body = "",
    int timeout_ms = 15000
);

bool twitch_start_device_flow(const std::string &client_id, DeviceFlowInfo &out, std::string &err);
bool twitch_poll_device_token(const std::string &client_id, const std::string &device_code, TwitchTokens &out, bool &out_pending, std::string &err);
bool twitch_refresh_token(const std::string &client_id, const std::string &refresh_token, TwitchTokens &out, std::string &err);
bool twitch_validate_token(const std::string &access_token, std::string &out_user_id, std::string &out_login, int &out_status, std::string &err);

bool twitch_get_custom_rewards(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    std::vector<TwitchRewardInfo> &out_rewards,
    int &out_status,
    std::string &err
);

bool twitch_create_custom_reward(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &title,
    int cost,
    const std::string &prompt,
    bool require_user_input,
    const std::string &background_color,
    int &out_status,
    std::string &err
);

bool twitch_set_custom_reward_paused(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &reward_id,
    bool paused,
    int &out_status,
    std::string &err,
    int timeout_ms = 10000
);

bool twitch_subscribe_redemptions(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &session_id,
    int &out_status,
    std::string &err
);

bool twitch_subscribe_cheers(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &session_id,
    int &out_status,
    std::string &err
);

} // namespace trfx
