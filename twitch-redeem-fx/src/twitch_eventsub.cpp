#include "twitch_eventsub.h"
#include "mini_json.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <chrono>

namespace trfx {

static std::wstring utf8_to_wide_es(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool parse_eventsub_message(const std::string &json_text, ParsedEventSubMessage &out) {
    out = ParsedEventSubMessage{};
    mini_json::Value root;
    if (!mini_json::parse(json_text, root) || !root.is_object()) {
        return false;
    }

    const mini_json::Value *meta    = root.get("metadata");
    const mini_json::Value *payload = root.get("payload");
    if (!meta || !meta->is_object()) {
        return false;
    }

    out.message_id = meta->get_string("message_id");
    std::string mtype = meta->get_string("message_type");

    if (mtype == "session_welcome") {
        out.type = EventSubMsgType::SessionWelcome;
        if (payload && payload->is_object()) {
            const mini_json::Value *sess = payload->get("session");
            if (sess && sess->is_object()) {
                out.session_id = sess->get_string("id");
                out.keepalive_timeout_sec = static_cast<int>(sess->get_int("keepalive_timeout_seconds", 30));
            }
        }
        return true;
    }
    if (mtype == "session_keepalive") {
        out.type = EventSubMsgType::SessionKeepalive;
        return true;
    }
    if (mtype == "session_reconnect") {
        out.type = EventSubMsgType::SessionReconnect;
        if (payload && payload->is_object()) {
            const mini_json::Value *sess = payload->get("session");
            if (sess && sess->is_object()) {
                out.reconnect_url = sess->get_string("reconnect_url");
            }
        }
        return true;
    }
    if (mtype == "revocation") {
        out.type = EventSubMsgType::Revocation;
        if (payload && payload->is_object()) {
            const mini_json::Value *sub = payload->get("subscription");
            if (sub && sub->is_object()) {
                out.subscription_type = sub->get_string("type");
                out.revocation_status = sub->get_string("status");
            }
        }
        return true;
    }
    if (mtype == "notification") {
        out.type = EventSubMsgType::Notification;
        out.subscription_type = meta->get_string("subscription_type");
        if (payload && payload->is_object()) {
            const mini_json::Value *ev = payload->get("event");
            if (ev && ev->is_object()) {
                if (out.subscription_type == "channel.cheer") {
                    out.cheer.message_id   = out.message_id;
                    out.cheer.is_anonymous = ev->get_bool("is_anonymous", false);
                    out.cheer.user_id      = ev->get_string("user_id");
                    out.cheer.user_name    = ev->get_string("user_name");
                    out.cheer.user_login   = ev->get_string("user_login");
                    out.cheer.message      = ev->get_string("message");
                    out.cheer.bits         = ev->get_int("bits", 0);
                    if (out.cheer.is_anonymous && out.cheer.user_name.empty()) {
                        out.cheer.user_name = "Anonymous";
                    }
                } else {
                    out.redemption.message_id    = out.message_id;
                    out.redemption.redemption_id = ev->get_string("id");
                    out.redemption.user_name     = ev->get_string("user_name");
                    out.redemption.user_login    = ev->get_string("user_login");
                    out.redemption.user_input    = ev->get_string("user_input");
                    const mini_json::Value *rew = ev->get("reward");
                    if (rew && rew->is_object()) {
                        out.redemption.reward_id    = rew->get_string("id");
                        out.redemption.reward_title = rew->get_string("title");
                        out.redemption.cost         = rew->get_int("cost", 0);
                    }
                }
            }
        }
        return true;
    }
    return false;
}

bool MessageDeduplicator::mark_if_new(const std::string &message_id) {
    if (message_id.empty()) return true;
    if (seen_.find(message_id) != seen_.end()) {
        return false;
    }
    seen_.insert(message_id);
    order_.push_back(message_id);
    while (order_.size() > max_entries_) {
        seen_.erase(order_.front());
        order_.pop_front();
    }
    return true;
}

void MessageDeduplicator::clear() {
    order_.clear();
    seen_.clear();
}

static bool parse_wss_url(const std::string &url, std::wstring &out_host, INTERNET_PORT &out_port, std::wstring &out_path) {
    std::string https_url = url;
    if (https_url.rfind("wss://", 0) == 0) {
        https_url.replace(0, 6, "https://");
    } else if (https_url.rfind("ws://", 0) == 0) {
        https_url.replace(0, 5, "http://");
    }
    std::wstring wurl = utf8_to_wide_es(https_url);
    URL_COMPONENTS uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    out_host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out_port = uc.nPort ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT;
    out_path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
        out_path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (out_path.empty()) out_path = L"/";
    return true;
}

TwitchEventSubClient::~TwitchEventSubClient() {
    stop();
}

void TwitchEventSubClient::set_callbacks(EventSubCallbacks cb) {
    std::lock_guard<std::mutex> lk(state_mu_);
    callbacks_ = std::move(cb);
}

void TwitchEventSubClient::emit_status(const std::string &s, bool connected) {
    std::function<void(const std::string &, bool)> fn;
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        fn = callbacks_.on_status;
    }
    if (fn) fn(s, connected);
}

void TwitchEventSubClient::emit_log(const std::string &line) {
    std::function<void(const std::string &)> fn;
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        fn = callbacks_.on_log;
    }
    if (fn) fn(line);
}

void TwitchEventSubClient::close_active_ws() {
    HINTERNET ws = nullptr;
    {
        std::lock_guard<std::mutex> lk(ws_mu_);
        ws = static_cast<HINTERNET>(active_ws_);
        active_ws_ = nullptr;
    }
    if (ws) {
        WinHttpWebSocketClose(ws, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
        WinHttpCloseHandle(ws);
    }
}

void TwitchEventSubClient::start(
    const std::string &client_id,
    const std::string &access_token,
    const std::string &refresh_token,
    const std::string &broadcaster_id,
    const std::string &broadcaster_login
) {
    stop();
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        client_id_         = client_id;
        access_token_      = access_token;
        refresh_token_     = refresh_token;
        broadcaster_id_    = broadcaster_id;
        broadcaster_login_ = broadcaster_login;
    }
    stop_requested_.store(false);
    running_.store(true);
    worker_ = std::thread(&TwitchEventSubClient::run_loop, this);
}

void TwitchEventSubClient::stop() {
    stop_requested_.store(true);
    close_active_ws();
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);
}

bool TwitchEventSubClient::ensure_valid_token(
    std::string &cid,
    std::string &tok,
    std::string &rtok,
    std::string &uid,
    std::string &login
) {
    int status = 0;
    std::string err;
    if (!tok.empty() && twitch_validate_token(tok, uid, login, status, err)) {
        return true;
    }
    if (!rtok.empty()) {
        emit_log("Access token expired/invalid, refreshing automatically...");
        TwitchTokens nt;
        if (twitch_refresh_token(cid, rtok, nt, err)) {
            tok  = nt.access_token;
            rtok = nt.refresh_token;
            if (twitch_validate_token(tok, uid, login, status, err)) {
                std::function<void(const TwitchTokens &, const std::string &, const std::string &)> fn;
                {
                    std::lock_guard<std::mutex> lk(state_mu_);
                    access_token_      = tok;
                    refresh_token_     = rtok;
                    broadcaster_id_    = uid;
                    broadcaster_login_ = login;
                    fn = callbacks_.on_tokens_updated;
                }
                if (fn) fn(nt, uid, login);
                emit_log("Token refreshed for @" + login);
                return true;
            }
        }
        emit_log("Token refresh failed: " + err);
        return false;
    }
    emit_log("Auth invalid: " + err);
    return false;
}

void TwitchEventSubClient::run_loop() {
    std::string cid, tok, rtok, uid, login;
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        cid   = client_id_;
        tok   = access_token_;
        rtok  = refresh_token_;
        uid   = broadcaster_id_;
        login = broadcaster_login_;
    }

    if (cid.empty() || (tok.empty() && rtok.empty())) {
        emit_status("Disconnected (not linked)", false);
        running_.store(false);
        return;
    }

    int backoff_sec = 2;
    std::string next_ws_url = "wss://eventsub.wss.twitch.tv/ws?keepalive_timeout_seconds=30";
    bool is_reconnect_handoff = false;

    while (!stop_requested_.load()) {
        emit_status("Connecting to Twitch EventSub...", false);

        if (!ensure_valid_token(cid, tok, rtok, uid, login)) {
            emit_status("Auth expired — click Connect Twitch", false);
            break;
        }

        std::wstring host, path;
        INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
        if (!parse_wss_url(next_ws_url, host, port, path)) {
            next_ws_url = "wss://eventsub.wss.twitch.tv/ws?keepalive_timeout_seconds=30";
            parse_wss_url(next_ws_url, host, port, path);
        }

        HINTERNET hSession = WinHttpOpen(
            L"TwitchRedeemFX-OBS/1.0",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        );
        if (!hSession) {
            emit_log("WinHttpOpen failed for EventSub");
            goto sleep_retry;
        }
        // Receive timeout 45s (> 30s keepalive) so dead connections are detected cleanly
        WinHttpSetTimeouts(hSession, 15000, 15000, 15000, 45000);

        {
            HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
            if (!hConnect) {
                emit_log("EventSub WinHttpConnect failed (" + std::to_string(GetLastError()) + ")");
                WinHttpCloseHandle(hSession);
                goto sleep_retry;
            }

            HINTERNET hRequest = WinHttpOpenRequest(
                hConnect,
                L"GET",
                path.c_str(),
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE
            );
            if (!hRequest) {
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                goto sleep_retry;
            }

            BOOL upgraded = WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
            if (!upgraded || !WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
                !WinHttpReceiveResponse(hRequest, nullptr)) {
                emit_log("EventSub WebSocket handshake failed (" + std::to_string(GetLastError()) + ")");
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                goto sleep_retry;
            }

            HINTERNET hWs = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
            WinHttpCloseHandle(hRequest);
            if (!hWs) {
                emit_log("WinHttpWebSocketCompleteUpgrade failed (" + std::to_string(GetLastError()) + ")");
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                goto sleep_retry;
            }

            {
                std::lock_guard<std::mutex> lk(ws_mu_);
                active_ws_ = hWs;
            }

            backoff_sec = 2;
            std::string frame_accum;
            char buf[8192];
            bool requested_reconnect = false;

            while (!stop_requested_.load()) {
                DWORD bytes_read = 0;
                WINHTTP_WEB_SOCKET_BUFFER_TYPE buf_type{};
                DWORD err = WinHttpWebSocketReceive(hWs, buf, sizeof(buf), &bytes_read, &buf_type);
                if (err != ERROR_SUCCESS) {
                    if (!stop_requested_.load()) {
                        emit_log("EventSub socket closed/timeout (err=" + std::to_string(err) + "), reconnecting...");
                    }
                    break;
                }

                if (buf_type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
                    emit_log("EventSub server closed connection");
                    break;
                }

                if (buf_type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ||
                    buf_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                    frame_accum.append(buf, bytes_read);
                }

                if (buf_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                    ParsedEventSubMessage msg;
                    if (parse_eventsub_message(frame_accum, msg)) {
                        if (msg.type == EventSubMsgType::SessionWelcome) {
                            // Adjust receive timeout to keepalive + 15s grace
                            int rcv_ms = (std::max)(msg.keepalive_timeout_sec + 15, 25) * 1000;
                            WinHttpSetTimeouts(hSession, 15000, 15000, 15000, rcv_ms);

                            if (!is_reconnect_handoff) {
                                int sub_status = 0;
                                std::string sub_err;
                                bool sub_ok = twitch_subscribe_redemptions(cid, tok, uid, msg.session_id, sub_status, sub_err);
                                if (!sub_ok && sub_status == 401 && ensure_valid_token(cid, tok, rtok, uid, login)) {
                                    sub_ok = twitch_subscribe_redemptions(cid, tok, uid, msg.session_id, sub_status, sub_err);
                                }

                                int cheer_status = 0;
                                std::string cheer_err;
                                bool cheer_ok = twitch_subscribe_cheers(cid, tok, uid, msg.session_id, cheer_status, cheer_err);
                                if (!cheer_ok && cheer_status == 401 && ensure_valid_token(cid, tok, rtok, uid, login)) {
                                    cheer_ok = twitch_subscribe_cheers(cid, tok, uid, msg.session_id, cheer_status, cheer_err);
                                }

                                if (sub_ok && cheer_ok) {
                                    emit_status("Connected as @" + login + " (Redeems & Bits)", true);
                                    emit_log("Subscribed to Channel Points & Bits (Cheers) for @" + login);
                                } else if (sub_ok) {
                                    emit_status("Connected as @" + login + " (Redeems — reconnect for Bits)", true);
                                    emit_log("Subscribed to Channel Points for @" + login);
                                    if (cheer_status == 403) {
                                        emit_log("Bits triggers need one-time re-auth: click Connect Twitch in Setup to grant bits:read.");
                                    } else {
                                        emit_log("Bits subscribe skipped: " + cheer_err);
                                    }
                                } else if (cheer_ok) {
                                    emit_status("Connected as @" + login + " (Bits only)", true);
                                    emit_log("Subscribed to Bits (Cheers) for @" + login + " (Channel Points failed: " + sub_err + ")");
                                } else {
                                    emit_status("Connected, subscribe error (HTTP " + std::to_string(sub_status) + ")", false);
                                    emit_log(sub_err);
                                    break;
                                }
                            } else {
                                is_reconnect_handoff = false;
                                emit_status("Connected as @" + login + " (Redeems & Bits)", true);
                                emit_log("Reconnected smoothly to new EventSub session.");
                            }
                        } else if (msg.type == EventSubMsgType::SessionReconnect && !msg.reconnect_url.empty()) {
                            emit_log("Twitch requested EventSub reconnect -> migrating...");
                            next_ws_url = msg.reconnect_url;
                            is_reconnect_handoff = true;
                            requested_reconnect = true;
                            break;
                        } else if (msg.type == EventSubMsgType::Revocation) {
                            emit_log("EventSub subscription revoked (" + msg.subscription_type + "): " + msg.revocation_status);
                            if (msg.subscription_type != "channel.cheer" || msg.revocation_status == "authorization_revoked") {
                                break;
                            }
                        } else if (msg.type == EventSubMsgType::Notification) {
                            if (msg.subscription_type == "channel.channel_points_custom_reward_redemption.add") {
                                if (dedup_.mark_if_new(msg.message_id)) {
                                    std::function<void(const RedemptionEvent &)> fn;
                                    {
                                        std::lock_guard<std::mutex> lk(state_mu_);
                                        fn = callbacks_.on_redemption;
                                    }
                                    if (fn) fn(msg.redemption);
                                }
                            } else if (msg.subscription_type == "channel.cheer") {
                                if (dedup_.mark_if_new(msg.message_id)) {
                                    std::function<void(const CheerEvent &)> fn;
                                    {
                                        std::lock_guard<std::mutex> lk(state_mu_);
                                        fn = callbacks_.on_cheer;
                                    }
                                    if (fn) fn(msg.cheer);
                                }
                            }
                        }
                    }
                    frame_accum.clear();
                }
            }

            close_active_ws();
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);

            if (requested_reconnect && !stop_requested_.load()) {
                continue;
            }
            next_ws_url = "wss://eventsub.wss.twitch.tv/ws?keepalive_timeout_seconds=30";
            is_reconnect_handoff = false;
        }

    sleep_retry:
        if (stop_requested_.load()) break;
        emit_status("Reconnecting in " + std::to_string(backoff_sec) + "s...", false);
        for (int i = 0; i < backoff_sec * 10 && !stop_requested_.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        backoff_sec = (std::min)(backoff_sec * 2, 30);
    }

    emit_status("Disconnected", false);
    running_.store(false);
}

} // namespace trfx
