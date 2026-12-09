#include "twitch_http.h"
#include "mini_json.h"
#include "win_util.h"

#include <winhttp.h>

#include <cstdio>

namespace trfx {

std::string url_encode(const std::string &value) {
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

HttpResponse https_request(
    const std::string &method,
    const std::string &host,
    const std::string &path,
    const std::vector<std::pair<std::string, std::string>> &headers,
    const std::string &body,
    int timeout_ms
) {
    HttpResponse resp;

    HINTERNET hSession = WinHttpOpen(
        L"RedeemFX-OBS/1.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) {
        resp.error = "WinHttpOpen failed (" + std::to_string(GetLastError()) + ")";
        return resp;
    }

    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    std::wstring wHost = utf8_to_wide(host);
    HINTERNET hConnect = WinHttpConnect(hSession, wHost.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        resp.error = "WinHttpConnect failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hSession);
        return resp;
    }

    std::wstring wMethod = utf8_to_wide(method);
    std::wstring wPath   = utf8_to_wide(path);
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        wMethod.c_str(),
        wPath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hRequest) {
        resp.error = "WinHttpOpenRequest failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    std::wstring allHeaders;
    for (const auto &[k, v] : headers) {
        allHeaders += utf8_to_wide(k + ": " + v + "\r\n");
    }

    BOOL ok = WinHttpSendRequest(
        hRequest,
        allHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : allHeaders.c_str(),
        allHeaders.empty() ? 0 : static_cast<DWORD>(allHeaders.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char *>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0
    );

    if (!ok || !WinHttpReceiveResponse(hRequest, nullptr)) {
        resp.error = "WinHTTP request failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX)) {
        resp.status_code = static_cast<int>(status);
    }

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) {
            break;
        }
        std::string chunk(avail, '\0');
        DWORD readBytes = 0;
        if (!WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) || readBytes == 0) {
            break;
        }
        chunk.resize(readBytes);
        resp.body += chunk;
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
}

static constexpr const char *kTwitchOAuthScopes = "channel:manage:redemptions bits:read";

bool twitch_start_device_flow(const std::string &client_id, DeviceFlowInfo &out, std::string &err) {
    std::string form = "client_id=" + url_encode(client_id) + "&scopes=" + url_encode(kTwitchOAuthScopes);
    auto r = https_request(
        "POST",
        "id.twitch.tv",
        "/oauth2/device",
        {{"Content-Type", "application/x-www-form-urlencoded"}},
        form
    );
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    mini_json::Value j;
    if (r.status_code != 200 || !mini_json::parse(r.body, j)) {
        err = "Twitch device auth failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    out.device_code      = j.get_string("device_code");
    out.user_code        = j.get_string("user_code");
    out.verification_uri = j.get_string("verification_uri");
    out.interval_sec     = static_cast<int>(j.get_int("interval", 5));
    out.expires_in       = static_cast<int>(j.get_int("expires_in", 1800));
    if (out.device_code.empty() || out.user_code.empty()) {
        err = "Unexpected Twitch device response: " + r.body;
        return false;
    }
    return true;
}

bool twitch_poll_device_token(
    const std::string &client_id,
    const std::string &device_code,
    TwitchTokens &out,
    bool &out_pending,
    std::string &err
) {
    out_pending = false;
    std::string form =
        "client_id=" + url_encode(client_id) +
        "&scopes=" + url_encode(kTwitchOAuthScopes) +
        "&device_code=" + url_encode(device_code) +
        "&grant_type=" + url_encode("urn:ietf:params:oauth:grant-type:device_code");

    auto r = https_request(
        "POST",
        "id.twitch.tv",
        "/oauth2/token",
        {{"Content-Type", "application/x-www-form-urlencoded"}},
        form
    );
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }

    mini_json::Value j;
    mini_json::parse(r.body, j);

    if (r.status_code == 200 && j.is_object()) {
        out.access_token  = j.get_string("access_token");
        out.refresh_token = j.get_string("refresh_token");
        out.expires_in    = static_cast<int>(j.get_int("expires_in", 0));
        if (!out.access_token.empty()) {
            return true;
        }
    }

    std::string msg = j.get_string("message");
    if (r.status_code == 400 && (msg == "authorization_pending" || msg == "pending" || msg == "slow_down")) {
        out_pending = true;
        return false;
    }

    err = "Twitch token poll failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
    return false;
}

bool twitch_refresh_token(
    const std::string &client_id,
    const std::string &refresh_token,
    TwitchTokens &out,
    std::string &err
) {
    if (client_id.empty() || refresh_token.empty()) {
        err = "Missing client_id or refresh_token";
        return false;
    }
    std::string form =
        "grant_type=refresh_token"
        "&refresh_token=" + url_encode(refresh_token) +
        "&client_id=" + url_encode(client_id);

    auto r = https_request(
        "POST",
        "id.twitch.tv",
        "/oauth2/token",
        {{"Content-Type", "application/x-www-form-urlencoded"}},
        form
    );
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    mini_json::Value j;
    if (r.status_code != 200 || !mini_json::parse(r.body, j)) {
        err = "Token refresh failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    out.access_token  = j.get_string("access_token");
    out.refresh_token = j.get_string("refresh_token", refresh_token);
    out.expires_in    = static_cast<int>(j.get_int("expires_in", 0));
    return !out.access_token.empty();
}

bool twitch_validate_token(
    const std::string &access_token,
    std::string &out_user_id,
    std::string &out_login,
    int &out_status,
    std::string &err
) {
    out_status = 0;
    auto r = https_request(
        "GET",
        "id.twitch.tv",
        "/oauth2/validate",
        {{"Authorization", "OAuth " + access_token}}
    );
    out_status = r.status_code;
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    mini_json::Value j;
    if (r.status_code != 200 || !mini_json::parse(r.body, j)) {
        err = "Token invalid (HTTP " + std::to_string(r.status_code) + ")";
        return false;
    }
    out_user_id = j.get_string("user_id");
    out_login   = j.get_string("login");
    return !out_user_id.empty();
}

bool twitch_get_custom_rewards(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    std::vector<TwitchRewardInfo> &out_rewards,
    int &out_status,
    std::string &err
) {
    out_rewards.clear();
    out_status = 0;
    auto r = https_request(
        "GET",
        "api.twitch.tv",
        "/helix/channel_points/custom_rewards?broadcaster_id=" + url_encode(broadcaster_id),
        {
            {"Client-Id", client_id},
            {"Authorization", "Bearer " + access_token}
        }
    );
    out_status = r.status_code;
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    mini_json::Value j;
    if (r.status_code != 200 || !mini_json::parse(r.body, j)) {
        err = "Failed to fetch custom rewards (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    const mini_json::Value *data = j.get("data");
    if (data && data->is_array()) {
        for (const auto &item : data->arr) {
            TwitchRewardInfo info;
            info.id                     = item.get_string("id");
            info.title                  = item.get_string("title");
            info.cost                   = static_cast<int>(item.get_int("cost", 0));
            info.is_enabled             = item.get_bool("is_enabled", true);
            info.is_paused              = item.get_bool("is_paused", false);
            info.is_user_input_required = item.get_bool("is_user_input_required", false);
            info.prompt                 = item.get_string("prompt");
            if (!info.title.empty()) {
                out_rewards.push_back(std::move(info));
            }
        }
    }
    return true;
}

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
) {
    out_status = 0;
    if (title.empty()) {
        err = "Reward title cannot be empty";
        return false;
    }

    std::string safe_title = title.substr(0, 45);
    int safe_cost = (cost < 1) ? 1 : cost;

    mini_json::Value body = mini_json::Value::make_object();
    body.set("title", mini_json::Value::make_string(safe_title));
    body.set("cost", mini_json::Value::make_number(static_cast<double>(safe_cost)));
    body.set("is_enabled", mini_json::Value::make_bool(true));
    body.set("is_user_input_required", mini_json::Value::make_bool(require_user_input));
    body.set("should_redemptions_skip_request_queue", mini_json::Value::make_bool(true));
    if (!prompt.empty()) {
        body.set("prompt", mini_json::Value::make_string(prompt.substr(0, 200)));
    } else if (require_user_input) {
        body.set("prompt", mini_json::Value::make_string("Enter custom text for the effect!"));
    }
    if (!background_color.empty()) {
        body.set("background_color", mini_json::Value::make_string(background_color));
    }

    auto r = https_request(
        "POST",
        "api.twitch.tv",
        "/helix/channel_points/custom_rewards?broadcaster_id=" + url_encode(broadcaster_id),
        {
            {"Client-Id", client_id},
            {"Authorization", "Bearer " + access_token},
            {"Content-Type", "application/json"}
        },
        mini_json::dump(body, false)
    );
    out_status = r.status_code;
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    if (r.status_code != 200) {
        err = "Create reward failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    return true;
}

bool twitch_set_custom_reward_paused(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &reward_id,
    bool paused,
    int &out_status,
    std::string &err,
    int timeout_ms
) {
    out_status = 0;
    if (client_id.empty() || access_token.empty() || broadcaster_id.empty() || reward_id.empty()) {
        err = "Missing credentials or reward_id";
        return false;
    }

    mini_json::Value body = mini_json::Value::make_object();
    body.set("is_paused", mini_json::Value::make_bool(paused));

    auto r = https_request(
        "PATCH",
        "api.twitch.tv",
        "/helix/channel_points/custom_rewards?broadcaster_id=" + url_encode(broadcaster_id) +
        "&id=" + url_encode(reward_id),
        {
            {"Client-Id", client_id},
            {"Authorization", "Bearer " + access_token},
            {"Content-Type", "application/json"}
        },
        mini_json::dump(body, false),
        timeout_ms
    );
    out_status = r.status_code;
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    if (r.status_code != 200) {
        err = "Update reward pause failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    return true;
}

static bool twitch_subscribe_eventsub_type(
    const std::string &sub_type,
    const std::string &version,
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &session_id,
    int &out_status,
    std::string &err
) {
    out_status = 0;

    mini_json::Value cond = mini_json::Value::make_object();
    cond.set("broadcaster_user_id", mini_json::Value::make_string(broadcaster_id));

    mini_json::Value transport = mini_json::Value::make_object();
    transport.set("method", mini_json::Value::make_string("websocket"));
    transport.set("session_id", mini_json::Value::make_string(session_id));

    mini_json::Value payload = mini_json::Value::make_object();
    payload.set("type", mini_json::Value::make_string(sub_type));
    payload.set("version", mini_json::Value::make_string(version));
    payload.set("condition", std::move(cond));
    payload.set("transport", std::move(transport));

    auto r = https_request(
        "POST",
        "api.twitch.tv",
        "/helix/eventsub/subscriptions",
        {
            {"Client-Id", client_id},
            {"Authorization", "Bearer " + access_token},
            {"Content-Type", "application/json"}
        },
        mini_json::dump(payload, false)
    );
    out_status = r.status_code;
    if (!r.error.empty()) {
        err = r.error;
        return false;
    }
    if (r.status_code != 202 && r.status_code != 200) {
        err = "EventSub subscribe (" + sub_type + ") failed (HTTP " + std::to_string(r.status_code) + "): " + r.body;
        return false;
    }
    return true;
}

bool twitch_subscribe_redemptions(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &session_id,
    int &out_status,
    std::string &err
) {
    return twitch_subscribe_eventsub_type(
        "channel.channel_points_custom_reward_redemption.add",
        "1",
        client_id,
        access_token,
        broadcaster_id,
        session_id,
        out_status,
        err
    );
}

bool twitch_subscribe_cheers(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &broadcaster_id,
    const std::string &session_id,
    int &out_status,
    std::string &err
) {
    return twitch_subscribe_eventsub_type(
        "channel.cheer",
        "1",
        client_id,
        access_token,
        broadcaster_id,
        session_id,
        out_status,
        err
    );
}

} // namespace trfx
