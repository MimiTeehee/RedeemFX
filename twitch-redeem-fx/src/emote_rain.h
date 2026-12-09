#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace trfx {

constexpr int EMOTE_RAIN_PORT = 47891;

// Resolves emote tokens against Channel/Global 7TV, BTTV, Twitch Helix, and live 7TV search,
// and runs a local 127.0.0.1:47891 HTTP/SSE overlay server for an OBS Browser Source.
class EmoteRainService {
public:
    EmoteRainService() = default;
    ~EmoteRainService();

    void start(std::function<void(const std::string &)> log_cb, int port = EMOTE_RAIN_PORT);
    void stop();
    int bound_port() const { return bound_port_.load(); }

    static std::string overlay_url();
    static std::string boss_overlay_url();

    // Pushes live CapCut-style captions (or hides overlay when active=false) to /boss-edit
    void push_boss_caption(const std::string &text, bool is_final, bool active = true);

    // Pre-warms channel + global emote caches asynchronously when Twitch connects
    void refresh_caches_async(
        const std::string &broadcaster_id,
        const std::string &client_id,
        const std::string &access_token
    );

    // Resolves viewer input text (or fallback emote on test) and broadcasts a rain burst over SSE
    void trigger_rain_async(
        const std::string &viewer_text,
        const std::string &broadcaster_id,
        const std::string &client_id,
        const std::string &access_token,
        int emote_count,
        double duration_sec,
        int emote_size_px
    );

    // Exposed for unit testing token extraction, proxy allowlist, mode picker & live resolution
    static std::vector<std::string> tokenize_emote_input(const std::string &text);
    static bool is_allowed_emote_url(const std::string &url);
    static std::string url_decode(const std::string &s);
    static std::string pick_animation_mode(const std::string &last_mode = "");
    std::vector<std::string> resolve_emote_urls_sync(
        const std::string &viewer_text,
        const std::string &broadcaster_id,
        const std::string &client_id,
        const std::string &access_token,
        std::vector<std::string> *out_matched_names = nullptr
    );

private:
    struct ProxyCacheEntry {
        std::string content_type;
        std::string body;
    };

    void server_loop();
    void handle_http_client(uintptr_t sock_val);
    void serve_emote_proxy_async(uintptr_t sock_val, const std::string &target_url);
    void broadcast_sse_json(const std::string &json_payload);
    void broadcast_boss_sse_json(const std::string &json_payload);
    void ensure_caches_loaded(
        const std::string &broadcaster_id,
        const std::string &client_id,
        const std::string &access_token
    );
    bool search_7tv_gql_emote(const std::string &token, std::string &out_url, std::string &out_name);

    std::atomic<bool> running_{false};
    std::atomic<int>  active_jobs_{0};
    bool              wsa_started_{false};
    std::atomic<int>  bound_port_{0};
    uintptr_t listen_sock_{static_cast<uintptr_t>(~0ULL)};
    std::thread server_thread_;

    std::mutex log_mu_;
    std::function<void(const std::string &)> on_log_;

    std::mutex sse_mu_;
    std::vector<uintptr_t> sse_clients_;
    std::vector<uintptr_t> boss_sse_clients_;

    std::mutex proxy_mu_;
    std::unordered_map<std::string, ProxyCacheEntry> proxy_cache_;
    std::vector<std::string> proxy_order_;

    std::mutex cache_mu_;
    std::mutex fetch_mu_;
    std::atomic<bool> refresh_in_flight_{false};
    bool global_loaded_{false};
    std::string cached_broadcaster_id_;
    std::chrono::steady_clock::time_point last_refresh_{};
    // Exact name -> URL and lowercase name -> URL (higher priority providers inserted first)
    std::unordered_map<std::string, std::string> exact_map_;
    std::unordered_map<std::string, std::string> lower_map_;
    std::vector<std::string> sample_pool_;

    std::mutex mode_mu_;
    std::string last_rain_mode_;
};

} // namespace trfx
