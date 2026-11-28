#pragma once

#include "twitch_http.h"

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>

namespace trfx {

struct RedemptionEvent {
    std::string message_id;
    std::string redemption_id;
    std::string reward_id;
    std::string reward_title;
    std::string user_name;
    std::string user_login;
    std::string user_input;
    int64_t     cost = 0;
};

struct CheerEvent {
    std::string message_id;
    std::string user_id;
    std::string user_name;
    std::string user_login;
    std::string message;
    int64_t     bits = 0;
    bool        is_anonymous = false;
};

enum class EventSubMsgType {
    Unknown,
    SessionWelcome,
    SessionKeepalive,
    SessionReconnect,
    Notification,
    Revocation
};

struct ParsedEventSubMessage {
    EventSubMsgType type = EventSubMsgType::Unknown;
    std::string     message_id;
    std::string     session_id;
    int             keepalive_timeout_sec = 30;
    std::string     reconnect_url;
    std::string     subscription_type;
    std::string     revocation_status;
    RedemptionEvent redemption;
    CheerEvent      cheer;
};

bool parse_eventsub_message(const std::string &json_text, ParsedEventSubMessage &out);

class MessageDeduplicator {
    size_t max_entries_;
    std::deque<std::string> order_;
    std::unordered_set<std::string> seen_;

public:
    explicit MessageDeduplicator(size_t max_entries = 256) : max_entries_(max_entries) {}
    // Returns true if message_id is NEW (not seen before), false if duplicate
    bool mark_if_new(const std::string &message_id);
    void clear();
};

struct EventSubCallbacks {
    std::function<void(const std::string &status_text, bool connected)> on_status;
    std::function<void(const std::string &log_line)> on_log;
    std::function<void(const RedemptionEvent &ev)> on_redemption;
    std::function<void(const CheerEvent &ev)> on_cheer;
    std::function<void(const TwitchTokens &tokens, const std::string &user_id, const std::string &login)> on_tokens_updated;
};

class TwitchEventSubClient {
    std::mutex state_mu_;
    std::string client_id_;
    std::string access_token_;
    std::string refresh_token_;
    std::string broadcaster_id_;
    std::string broadcaster_login_;
    EventSubCallbacks callbacks_;

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::thread worker_;

    std::mutex ws_mu_;
    void *active_ws_ = nullptr; // HINTERNET

    MessageDeduplicator dedup_{256};

    void run_loop();
    bool ensure_valid_token(std::string &cid, std::string &tok, std::string &rtok, std::string &uid, std::string &login);
    void close_active_ws();
    void emit_status(const std::string &s, bool connected);
    void emit_log(const std::string &line);

public:
    TwitchEventSubClient() = default;
    ~TwitchEventSubClient();

    void set_callbacks(EventSubCallbacks cb);
    void start(
        const std::string &client_id,
        const std::string &access_token,
        const std::string &refresh_token,
        const std::string &broadcaster_id,
        const std::string &broadcaster_login
    );
    void stop();
    bool is_running() const { return running_.load(); }
};

} // namespace trfx
