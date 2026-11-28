#include "emote_rain.h"
#include "config.h"
#include "mini_json.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <random>
#include <sstream>

namespace trfx {

namespace {

static std::wstring utf8_to_wide_er(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static bool winhttp_request_simple(
    const wchar_t *method,
    const wchar_t *host,
    const std::wstring &path,
    const std::wstring &extra_headers,
    const std::string &body,
    int &out_status,
    std::string &out_resp
) {
    out_status = 0;
    out_resp.clear();

    HINTERNET hSession = WinHttpOpen(L"RedeemFX/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 5000, 5000, 6000, 6000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hReq = WinHttpOpenRequest(hConnect, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    if (!extra_headers.empty()) {
        WinHttpAddRequestHeaders(hReq, extra_headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    LPVOID send_ptr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char *>(body.data());
    DWORD  send_len = static_cast<DWORD>(body.size());
    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, send_ptr, send_len, send_len, 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);

    if (ok) {
        DWORD status = 0;
        DWORD st_sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX);
        out_status = static_cast<int>(status);

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hReq, chunk.data(), avail, &read) || read == 0) break;
            chunk.resize(read);
            out_resp += chunk;
            if (out_resp.size() > 4 * 1024 * 1024) break;
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok && out_status >= 200 && out_status < 300;
}

static bool is_allowed_emote_url(const std::string &s) {
    return s.rfind("https://cdn.7tv.app/", 0) == 0 ||
           s.rfind("https://cdn.betterttv.net/", 0) == 0 ||
           s.rfind("https://static-cdn.jtvnw.net/", 0) == 0 ||
           s.rfind("https://cdn.frankerfacez.com/", 0) == 0;
}

static const char *kOverlayHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>RedeemFX Emote Rain</title>
<style>
  html, body {
    margin: 0;
    padding: 0;
    width: 1920px;
    height: 1080px;
    overflow: hidden;
    background: transparent !important;
    pointer-events: none;
  }
  #stage {
    position: fixed;
    inset: 0;
    width: 1920px;
    height: 1080px;
    overflow: hidden;
  }
  .emote-drop {
    position: absolute;
    left: 0;
    top: 0;
    will-change: transform, opacity;
    object-fit: contain;
    user-select: none;
    filter: drop-shadow(0 6px 14px rgba(0, 0, 0, 0.45));
  }
</style>
</head>
<body>
<div id="stage"></div>
<script>
(function() {
  const stage = document.getElementById('stage');
  const drops = [];
  let rafId = 0;
  let lastTs = 0;

  function spawnBurst(payload) {
    const urls = Array.isArray(payload.urls) ? payload.urls.filter(Boolean) : [];
    if (!urls.length) return;
    const count = Math.max(8, Math.min(180, payload.count || 65));
    const durMs = Math.max(1500, Math.min(25000, payload.duration_ms || 6000));
    const baseSize = Math.max(36, Math.min(220, payload.size || 96));
    const spawnSpan = Math.min(durMs * 0.52, 4200);
    const now = Date.now();

    for (let i = 0; i < count; i++) {
      const url = urls[i % urls.length];
      const img = document.createElement('img');
      img.className = 'emote-drop';
      const scale = 0.65 + Math.random() * 0.72;
      const sz = Math.round(baseSize * scale);
      img.style.width = sz + 'px';
      img.style.height = sz + 'px';
      img.style.opacity = '0';
      img.style.transform = 'translate3d(-9999px,-9999px,0)';
      img.decoding = 'async';

      const x0 = Math.random() * (1920 - sz);
      const y0 = -sz - 24 - Math.random() * 180;
      const vy0 = 280 + Math.random() * 340;
      const grav = 420 + Math.random() * 380;
      const swayAmp = 28 + Math.random() * 68;
      const swayFreq = 1.2 + Math.random() * 2.4;
      const swayPhase = Math.random() * Math.PI * 2;
      const rot0 = (Math.random() - 0.5) * 40;
      const rotSpd = (Math.random() - 0.5) * 190;
      const delay = Math.random() * spawnSpan;
      const startAt = now + delay;
      // Hard wall-clock deadline so no drop can ever stay stuck even if OBS pauses rAF
      const killAt = startAt + 6500;

      const drop = {
        el: img, dead: false,
        startAt, killAt,
        x0, y0, vy0, grav,
        swayAmp, swayFreq, swayPhase,
        rot0, rotSpd, sz
      };
      img.onerror = function() {
        drop.dead = true;
        if (img.parentNode) img.parentNode.removeChild(img);
      };
      img.src = url;
      stage.appendChild(img);
      drops.push(drop);
    }

    if (!rafId) {
      rafId = requestAnimationFrame(tick);
    }
  }

  function sweepExpired(now) {
    for (let i = drops.length - 1; i >= 0; i--) {
      const d = drops[i];
      if (d.dead || now >= d.killAt) {
        if (d.el && d.el.parentNode) d.el.parentNode.removeChild(d.el);
        drops.splice(i, 1);
      }
    }
    if (drops.length === 0 && stage.childNodes.length > 0) {
      stage.textContent = '';
    }
  }

  function tick() {
    rafId = 0;
    try {
      const now = Date.now();
      for (let i = drops.length - 1; i >= 0; i--) {
        const d = drops[i];
        if (d.dead || now >= d.killAt) {
          if (d.el && d.el.parentNode) d.el.parentNode.removeChild(d.el);
          drops.splice(i, 1);
          continue;
        }
        if (now < d.startAt) continue;

        // Closed-form wall-clock kinematics: immune to rAF throttling or scene switches!
        const age = (now - d.startAt) / 1000;
        const y = d.y0 + d.vy0 * age + 0.5 * d.grav * age * age;
        if (y > 1140 + d.sz) {
          if (d.el && d.el.parentNode) d.el.parentNode.removeChild(d.el);
          drops.splice(i, 1);
          continue;
        }

        const x = d.x0 + Math.sin(age * d.swayFreq + d.swayPhase) * d.swayAmp;
        const rot = d.rot0 + d.rotSpd * age;

        let alpha = 1.0;
        if (age < 0.16) alpha = age / 0.16;
        if (y > 960) alpha = Math.max(0, 1.0 - (y - 960) / 160);

        d.el.style.opacity = alpha.toFixed(3);
        d.el.style.transform = 'translate3d(' + x.toFixed(1) + 'px,' + y.toFixed(1) + 'px,0) rotate(' + rot.toFixed(1) + 'deg)';
      }

      if (drops.length === 0 && stage.childNodes.length > 0) {
        stage.textContent = '';
      }
    } catch (e) {}

    if (drops.length > 0) {
      rafId = requestAnimationFrame(tick);
    }
  }

  // Watchdog sweeps any expired drops even when OBS suspends requestAnimationFrame
  setInterval(function() {
    sweepExpired(Date.now());
  }, 500);

  function connect() {
    const es = new EventSource('/events');
    es.onmessage = function(ev) {
      try {
        const data = JSON.parse(ev.data);
        spawnBurst(data);
      } catch (e) {}
    };
    es.onerror = function() {
      es.close();
      setTimeout(connect, 1500);
    };
  }
  connect();
})();
</script>
</body>
</html>
)HTML";

static const char *kBossOverlayHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>RedeemFX Boss Edit Captions</title>
<style>
  html, body {
    margin: 0;
    padding: 0;
    width: 1920px;
    height: 1080px;
    overflow: hidden;
    background: transparent !important;
    pointer-events: none;
  }
  #wrap {
    position: fixed;
    left: 0;
    right: 0;
    bottom: 165px;
    display: flex;
    justify-content: center;
    align-items: center;
    padding: 0 120px;
    opacity: 0;
    transition: opacity 0.22s ease;
  }
  #wrap.visible {
    opacity: 1;
  }
  #line {
    display: flex;
    flex-wrap: wrap;
    justify-content: center;
    align-items: baseline;
    gap: 18px 24px;
    text-align: center;
    font-family: "Google Sans", "Montserrat", "Segoe UI Black", "Arial Black", sans-serif;
    font-weight: 900;
    font-style: italic;
    text-transform: uppercase;
    letter-spacing: 0.02em;
  }
  .word {
    display: inline-block;
    font-size: 92px;
    line-height: 1.05;
    color: #FFFFFF;
    -webkit-text-stroke: 5px #000000;
    paint-order: stroke fill;
    text-shadow:
      0 8px 0 #000000,
      0 14px 28px rgba(0, 0, 0, 0.85);
    transform-origin: center bottom;
  }
  .word.active {
    color: #FFE600;
    text-shadow:
      0 8px 0 #000000,
      0 0 28px rgba(255, 230, 0, 0.72),
      0 14px 32px rgba(0, 0, 0, 0.90);
    animation: capcutPop 0.22s cubic-bezier(0.22, 1.45, 0.36, 1) forwards;
  }
  @keyframes capcutPop {
    0%   { transform: scale(0.58) translateY(18px) rotate(var(--tilt)); }
    65%  { transform: scale(1.20) translateY(-6px) rotate(var(--tilt)); }
    100% { transform: scale(1.06) translateY(0px) rotate(var(--tilt)); }
  }
</style>
</head>
<body>
<div id="wrap"><div id="line"></div></div>
<script>
(function() {
  const wrap = document.getElementById('wrap');
  const line = document.getElementById('line');
  let lastWordKey = '';
  let tiltToggle = 1;

  function renderCaption(payload) {
    if (!payload || payload.active === false) {
      wrap.classList.remove('visible');
      line.innerHTML = '';
      lastWordKey = '';
      return;
    }
    const raw = (payload.text || '').trim();
    if (!raw) return;
    const allWords = raw.split(/\s+/).filter(Boolean);
    // CapCut viral style: show the latest 4 words max so text stays huge and punchy!
    const words = allWords.slice(-4);
    const key = words.join(' ').toUpperCase();
    if (key === lastWordKey) return;
    lastWordKey = key;
    tiltToggle = -tiltToggle;

    line.innerHTML = '';
    words.forEach((w, idx) => {
      const span = document.createElement('span');
      const isLast = (idx === words.length - 1);
      span.className = 'word' + (isLast ? ' active' : '');
      span.style.setProperty('--tilt', (tiltToggle * (2.2 + (idx % 2) * 1.4)) + 'deg');
      span.textContent = w;
      line.appendChild(span);
    });
    wrap.classList.add('visible');
  }

  function connect() {
    const es = new EventSource('/boss-events');
    es.onmessage = function(ev) {
      try {
        renderCaption(JSON.parse(ev.data));
      } catch (e) {}
    };
    es.onerror = function() {
      es.close();
      setTimeout(connect, 1500);
    };
  }
  connect();
})();
</script>
</body>
</html>
)HTML";

static bool send_all(SOCKET s, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, data + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

EmoteRainService::~EmoteRainService() {
    stop();
}

std::string EmoteRainService::overlay_url() {
    return "http://127.0.0.1:" + std::to_string(EMOTE_RAIN_PORT) + "/emote-rain";
}

std::string EmoteRainService::boss_overlay_url() {
    return "http://127.0.0.1:" + std::to_string(EMOTE_RAIN_PORT) + "/boss-edit";
}

void EmoteRainService::push_boss_caption(const std::string &text, bool is_final, bool active) {
    mini_json::Value obj = mini_json::Value::make_object();
    obj.set("active", mini_json::Value::make_bool(active));
    obj.set("text", mini_json::Value::make_string(text));
    obj.set("final", mini_json::Value::make_bool(is_final));
    broadcast_boss_sse_json(mini_json::dump(obj, false));
}

void EmoteRainService::start(std::function<void(const std::string &)> log_cb) {
    stop();
    {
        std::lock_guard<std::mutex> lk(log_mu_);
        on_log_ = std::move(log_cb);
    }

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) return;

    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(static_cast<u_short>(EMOTE_RAIN_PORT));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(ls, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
        listen(ls, 16) != 0) {
        closesocket(ls);
        return;
    }

    listen_sock_ = static_cast<uintptr_t>(ls);
    running_.store(true);
    server_thread_ = std::thread(&EmoteRainService::server_loop, this);
}

void EmoteRainService::stop() {
    running_.store(false);

    SOCKET ls = static_cast<SOCKET>(listen_sock_);
    if (ls != INVALID_SOCKET) {
        closesocket(ls);
        listen_sock_ = static_cast<uintptr_t>(INVALID_SOCKET);
    }

    {
        std::lock_guard<std::mutex> lk(sse_mu_);
        for (uintptr_t sv : sse_clients_) {
            closesocket(static_cast<SOCKET>(sv));
        }
        sse_clients_.clear();
        for (uintptr_t sv : boss_sse_clients_) {
            closesocket(static_cast<SOCKET>(sv));
        }
        boss_sse_clients_.clear();
    }

    if (server_thread_.joinable()) {
        server_thread_.join();
    }

    for (int i = 0; i < 300 && active_jobs_.load(std::memory_order_acquire) > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void EmoteRainService::server_loop() {
    auto last_ping = std::chrono::steady_clock::now();

    while (running_.load()) {
        SOCKET ls = static_cast<SOCKET>(listen_sock_);
        if (ls == INVALID_SOCKET) break;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(ls, &rfds);
        timeval tv{};
        tv.tv_sec  = 0;
        tv.tv_usec = 100000; // 100ms

        int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready > 0 && FD_ISSET(ls, &rfds)) {
            SOCKET cs = accept(ls, nullptr, nullptr);
            if (cs != INVALID_SOCKET) {
                handle_http_client(static_cast<uintptr_t>(cs));
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (now - last_ping >= std::chrono::seconds(15)) {
            last_ping = now;
            std::lock_guard<std::mutex> lk(sse_mu_);
            const char *ping = ": ping\n\n";
            size_t plen = std::strlen(ping);
            auto ping_vec = [&](std::vector<uintptr_t> &vec) {
                for (auto it = vec.begin(); it != vec.end();) {
                    SOCKET s = static_cast<SOCKET>(*it);
                    if (!send_all(s, ping, plen)) {
                        closesocket(s);
                        it = vec.erase(it);
                    } else {
                        ++it;
                    }
                }
            };
            ping_vec(sse_clients_);
            ping_vec(boss_sse_clients_);
        }
    }
}

void EmoteRainService::handle_http_client(uintptr_t sock_val) {
    SOCKET cs = static_cast<SOCKET>(sock_val);
    DWORD timeout_ms = 2000;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout_ms), sizeof(timeout_ms));

    char buf[2048]{};
    int n = recv(cs, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        closesocket(cs);
        return;
    }

    std::string req(buf, static_cast<size_t>(n));
    size_t line_end = req.find("\r\n");
    std::string first_line = (line_end != std::string::npos) ? req.substr(0, line_end) : req;

    if (first_line.find("GET /events") == 0 || first_line.find("GET /boss-events") == 0) {
        bool is_boss = (first_line.find("GET /boss-events") == 0);
        const char *hdr =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/event-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "Connection: keep-alive\r\n"
            "Access-Control-Allow-Origin: *\r\n\r\n"
            ": connected\n\n";
        if (send_all(cs, hdr, std::strlen(hdr))) {
            std::lock_guard<std::mutex> lk(sse_mu_);
            if (is_boss) boss_sse_clients_.push_back(sock_val);
            else sse_clients_.push_back(sock_val);
            return; // Keep socket open for SSE pushes
        }
        closesocket(cs);
        return;
    }

    // Serve HTML overlay for /boss-edit or /emote-rain
    std::string body = (first_line.find("GET /boss-edit") == 0) ? std::string(kBossOverlayHtml) : std::string(kOverlayHtml);
    std::ostringstream oss;
    oss << "HTTP/1.1 200 OK\r\n"
        << "Content-Type: text/html; charset=utf-8\r\n"
        << "Cache-Control: no-store\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    std::string resp = oss.str();
    send_all(cs, resp.data(), resp.size());
    closesocket(cs);
}

void EmoteRainService::broadcast_sse_json(const std::string &json_payload) {
    std::string frame = "data: " + json_payload + "\n\n";
    std::lock_guard<std::mutex> lk(sse_mu_);
    for (auto it = sse_clients_.begin(); it != sse_clients_.end();) {
        SOCKET s = static_cast<SOCKET>(*it);
        if (!send_all(s, frame.data(), frame.size())) {
            closesocket(s);
            it = sse_clients_.erase(it);
        } else {
            ++it;
        }
    }
}

void EmoteRainService::broadcast_boss_sse_json(const std::string &json_payload) {
    std::string frame = "data: " + json_payload + "\n\n";
    std::lock_guard<std::mutex> lk(sse_mu_);
    for (auto it = boss_sse_clients_.begin(); it != boss_sse_clients_.end();) {
        SOCKET s = static_cast<SOCKET>(*it);
        if (!send_all(s, frame.data(), frame.size())) {
            closesocket(s);
            it = boss_sse_clients_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<std::string> EmoteRainService::tokenize_emote_input(const std::string &text) {
    std::vector<std::string> tokens;
    std::istringstream iss(text);
    std::string tok;
    while (iss >> tok) {
        // Trim wrapping quotes/commas while preserving emote characters like :tf:
        while (!tok.empty() && (tok.front() == '"' || tok.front() == '\'' || tok.front() == ',')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == '"' || tok.back() == '\'' || tok.back() == ',')) tok.pop_back();
        if (!tok.empty()) tokens.push_back(tok);
        if (tokens.size() >= 12) break;
    }
    return tokens;
}

void EmoteRainService::ensure_caches_loaded(
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token
) {
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        bool same_channel = (broadcaster_id == cached_broadcaster_id_);
        bool fresh = global_loaded_ && same_channel && (now - last_refresh_ < std::chrono::minutes(15));
        if (fresh) return;
    }

    std::unordered_map<std::string, std::string> exact;
    std::unordered_map<std::string, std::string> lower;
    std::vector<std::string> samples;

    auto add_emote = [&](const std::string &name, const std::string &url, bool to_sample) {
        if (name.empty() || url.empty()) return;
        if (exact.find(name) == exact.end()) {
            exact[name] = url;
            if (to_sample && samples.size() < 40) samples.push_back(url);
        }
        std::string lo = to_lower_ascii(name);
        if (lower.find(lo) == lower.end()) {
            lower[lo] = url;
        }
    };

    int st = 0;
    std::string resp;

    // 1. 7TV Channel Active Emotes (highest priority!)
    if (!broadcaster_id.empty()) {
        if (winhttp_request_simple(L"GET", L"7tv.io", L"/v3/users/twitch/" + utf8_to_wide_er(broadcaster_id), L"", "", st, resp)) {
            mini_json::Value root;
            if (mini_json::parse(resp, root) && root.is_object()) {
                const mini_json::Value *eset = root.get("emote_set");
                const mini_json::Value *arr  = (eset && eset->is_object()) ? eset->get("emotes") : nullptr;
                if (arr && arr->is_array()) {
                    for (const auto &e : arr->arr) {
                        std::string name = e.get_string("name");
                        std::string id   = e.get_string("id");
                        if (!name.empty() && !id.empty()) {
                            add_emote(name, "https://cdn.7tv.app/emote/" + id + "/4x.webp", true);
                        }
                    }
                }
            }
        }

        // 2. BTTV Channel & Shared Emotes
        if (winhttp_request_simple(L"GET", L"api.betterttv.net", L"/3/cached/users/twitch/" + utf8_to_wide_er(broadcaster_id), L"", "", st, resp)) {
            mini_json::Value root;
            if (mini_json::parse(resp, root) && root.is_object()) {
                const char *keys[] = {"channelEmotes", "sharedEmotes"};
                for (const char *k : keys) {
                    const mini_json::Value *arr = root.get(k);
                    if (arr && arr->is_array()) {
                        for (const auto &e : arr->arr) {
                            std::string code = e.get_string("code");
                            std::string id   = e.get_string("id");
                            if (!code.empty() && !id.empty()) {
                                add_emote(code, "https://cdn.betterttv.net/emote/" + id + "/3x.webp", true);
                            }
                        }
                    }
                }
            }
        }

        // 3. Twitch Channel Emotes (via Helix when connected)
        if (!client_id.empty() && !access_token.empty()) {
            std::wstring hdr = L"Authorization: Bearer " + utf8_to_wide_er(access_token) +
                               L"\r\nClient-Id: " + utf8_to_wide_er(client_id);
            if (winhttp_request_simple(L"GET", L"api.twitch.tv", L"/helix/chat/emotes?broadcaster_id=" + utf8_to_wide_er(broadcaster_id), hdr, "", st, resp)) {
                mini_json::Value root;
                if (mini_json::parse(resp, root) && root.is_object()) {
                    const mini_json::Value *arr = root.get("data");
                    if (arr && arr->is_array()) {
                        for (const auto &e : arr->arr) {
                            std::string name = e.get_string("name");
                            std::string id   = e.get_string("id");
                            if (!name.empty() && !id.empty()) {
                                add_emote(name, "https://static-cdn.jtvnw.net/emoticons/v2/" + id + "/default/dark/3.0", true);
                            }
                        }
                    }
                }
            }
        }
    }

    // 4. 7TV Global Emotes
    if (winhttp_request_simple(L"GET", L"7tv.io", L"/v3/emote-sets/global", L"", "", st, resp)) {
        mini_json::Value root;
        if (mini_json::parse(resp, root) && root.is_object()) {
            const mini_json::Value *arr = root.get("emotes");
            if (arr && arr->is_array()) {
                for (const auto &e : arr->arr) {
                    std::string name = e.get_string("name");
                    std::string id   = e.get_string("id");
                    if (!name.empty() && !id.empty()) {
                        add_emote(name, "https://cdn.7tv.app/emote/" + id + "/4x.webp", samples.size() < 10);
                    }
                }
            }
        }
    }

    // 5. BTTV Global Emotes
    if (winhttp_request_simple(L"GET", L"api.betterttv.net", L"/3/cached/emotes/global", L"", "", st, resp)) {
        mini_json::Value arr;
        if (mini_json::parse(resp, arr) && arr.is_array()) {
            for (const auto &e : arr.arr) {
                std::string code = e.get_string("code");
                std::string id   = e.get_string("id");
                if (!code.empty() && !id.empty()) {
                    add_emote(code, "https://cdn.betterttv.net/emote/" + id + "/3x.webp", samples.size() < 15);
                }
            }
        }
    }

    // 6. Twitch Global Emotes (via Helix when connected)
    if (!client_id.empty() && !access_token.empty()) {
        std::wstring hdr = L"Authorization: Bearer " + utf8_to_wide_er(access_token) +
                           L"\r\nClient-Id: " + utf8_to_wide_er(client_id);
        if (winhttp_request_simple(L"GET", L"api.twitch.tv", L"/helix/chat/emotes/global", hdr, "", st, resp)) {
            mini_json::Value root;
            if (mini_json::parse(resp, root) && root.is_object()) {
                const mini_json::Value *arr = root.get("data");
                if (arr && arr->is_array()) {
                    for (const auto &e : arr->arr) {
                        std::string name = e.get_string("name");
                        std::string id   = e.get_string("id");
                        if (!name.empty() && !id.empty()) {
                            add_emote(name, "https://static-cdn.jtvnw.net/emoticons/v2/" + id + "/default/dark/3.0", false);
                        }
                    }
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        exact_map_             = std::move(exact);
        lower_map_             = std::move(lower);
        sample_pool_           = std::move(samples);
        cached_broadcaster_id_ = broadcaster_id;
        global_loaded_         = true;
        last_refresh_          = now;
    }
}

bool EmoteRainService::search_7tv_gql_emote(const std::string &token, std::string &out_url, std::string &out_name) {
    if (token.size() < 2 || token.size() > 48) return false;

    mini_json::Value sort_obj = mini_json::Value::make_object();
    sort_obj.set("value", mini_json::Value::make_string("popularity"));
    sort_obj.set("order", mini_json::Value::make_string("DESCENDING"));

    mini_json::Value vars = mini_json::Value::make_object();
    vars.set("query", mini_json::Value::make_string(token));
    vars.set("limit", mini_json::Value::make_number(8));
    vars.set("page", mini_json::Value::make_number(1));
    vars.set("sort", std::move(sort_obj));
    vars.set("filter", mini_json::Value::make_object());

    mini_json::Value body_obj = mini_json::Value::make_object();
    body_obj.set("operationName", mini_json::Value::make_string("SearchEmotes"));
    body_obj.set("variables", std::move(vars));
    body_obj.set("query", mini_json::Value::make_string(
        "query SearchEmotes($query: String!, $page: Int, $sort: Sort, $limit: Int, $filter: EmoteSearchFilter) "
        "{ emotes(query: $query, page: $page, sort: $sort, limit: $limit, filter: $filter) { items { id name } } }"
    ));

    int st = 0;
    std::string resp;
    if (!winhttp_request_simple(L"POST", L"7tv.io", L"/v3/gql", L"Content-Type: application/json", mini_json::dump(body_obj, false), st, resp)) {
        return false;
    }

    mini_json::Value root;
    if (!mini_json::parse(resp, root) || !root.is_object()) return false;
    const mini_json::Value *data   = root.get("data");
    const mini_json::Value *emotes = (data && data->is_object()) ? data->get("emotes") : nullptr;
    const mini_json::Value *items  = (emotes && emotes->is_object()) ? emotes->get("items") : nullptr;
    if (!items || !items->is_array() || items->arr.empty()) return false;

    std::string want_lo = to_lower_ascii(token);
    std::string best_id, best_name;
    // Prefer exact case-insensitive name match; otherwise take #1 most popular 7TV hit
    for (const auto &it : items->arr) {
        std::string id   = it.get_string("id");
        std::string name = it.get_string("name");
        if (id.empty()) continue;
        if (best_id.empty()) {
            best_id   = id;
            best_name = name;
        }
        if (to_lower_ascii(name) == want_lo) {
            best_id   = id;
            best_name = name;
            break;
        }
    }
    if (best_id.empty()) return false;

    out_url  = "https://cdn.7tv.app/emote/" + best_id + "/4x.webp";
    out_name = best_name;

    // Cache the live 7TV hit for instant future redeems
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        exact_map_[best_name] = out_url;
        lower_map_[to_lower_ascii(best_name)] = out_url;
    }
    return true;
}

std::vector<std::string> EmoteRainService::resolve_emote_urls_sync(
    const std::string &viewer_text,
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token,
    std::vector<std::string> *out_matched_names
) {
    ensure_caches_loaded(broadcaster_id, client_id, access_token);

    std::vector<std::string> tokens = tokenize_emote_input(viewer_text);
    std::vector<std::string> urls;
    auto push_unique = [&](const std::string &u, const std::string &label) {
        if (u.empty()) return;
        if (std::find(urls.begin(), urls.end(), u) == urls.end()) {
            urls.push_back(u);
            if (out_matched_names) out_matched_names->push_back(label);
        }
    };

    // Pass 1: Match against cached Channel + Global (7TV -> BTTV -> Twitch)
    std::vector<std::string> unmatched;
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        for (const auto &tok : tokens) {
            if (is_allowed_emote_url(tok)) {
                push_unique(tok, "URL");
                continue;
            }
            auto it = exact_map_.find(tok);
            if (it != exact_map_.end()) {
                push_unique(it->second, tok);
                continue;
            }
            auto it2 = lower_map_.find(to_lower_ascii(tok));
            if (it2 != lower_map_.end()) {
                push_unique(it2->second, tok);
                continue;
            }
            unmatched.push_back(tok);
            if (urls.size() >= 6) break;
        }
    }

    // Pass 2: Live-search 7TV popularity catalog for up to 2 unmatched tokens (so e.g. "KEKW :tf:" rains BOTH!)
    if (!unmatched.empty() && urls.size() < 6) {
        int tries = 0;
        for (const auto &tok : unmatched) {
            if (tok.size() < 2) continue;
            std::string u, name;
            if (search_7tv_gql_emote(tok, u, name)) {
                push_unique(u, name);
                if (urls.size() >= 6) break;
            }
            if (++tries >= 2) break;
        }
    }

    // Fallback: if viewer text was empty or had no valid emote, pick from channel/global pool or 7TV KEKW
    if (urls.empty()) {
        std::string fallback_u;
        {
            std::lock_guard<std::mutex> lk(cache_mu_);
            if (!sample_pool_.empty()) {
                static thread_local std::mt19937 rng{ std::random_device{}() };
                std::uniform_int_distribution<size_t> dist(0, sample_pool_.size() - 1);
                fallback_u = sample_pool_[dist(rng)];
            }
        }
        if (!fallback_u.empty()) {
            push_unique(fallback_u, "random emote");
        } else {
            std::string u, name;
            if (search_7tv_gql_emote("KEKW", u, name)) {
                push_unique(u, name);
            }
        }
    }

    return urls;
}

void EmoteRainService::refresh_caches_async(
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token
) {
    active_jobs_.fetch_add(1, std::memory_order_acq_rel);
    std::thread([this, broadcaster_id, client_id, access_token]() {
        struct Guard {
            std::atomic<int> &c;
            ~Guard() { c.fetch_sub(1, std::memory_order_acq_rel); }
        } g{ active_jobs_ };
        if (!running_.load()) return;
        ensure_caches_loaded(broadcaster_id, client_id, access_token);
    }).detach();
}

void EmoteRainService::trigger_rain_async(
    const std::string &viewer_text,
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token,
    int emote_count,
    double duration_sec,
    int emote_size_px
) {
    active_jobs_.fetch_add(1, std::memory_order_acq_rel);
    std::thread([this, viewer_text, broadcaster_id, client_id, access_token, emote_count, duration_sec, emote_size_px]() {
        struct Guard {
            std::atomic<int> &c;
            ~Guard() { c.fetch_sub(1, std::memory_order_acq_rel); }
        } g{ active_jobs_ };
        if (!running_.load()) return;

        std::vector<std::string> matched;
        std::vector<std::string> urls = resolve_emote_urls_sync(viewer_text, broadcaster_id, client_id, access_token, &matched);
        if (!running_.load() || urls.empty()) return;

        mini_json::Value arr = mini_json::Value::make_array();
        for (const auto &u : urls) arr.push_back(mini_json::Value::make_string(u));

        mini_json::Value payload = mini_json::Value::make_object();
        payload.set("urls", std::move(arr));
        payload.set("count", mini_json::Value::make_number((std::clamp)(emote_count, 10, 180)));
        payload.set("duration_ms", mini_json::Value::make_number((std::clamp)(duration_sec, 1.5, 25.0) * 1000.0));
        payload.set("size", mini_json::Value::make_number((std::clamp)(emote_size_px, 40, 200)));

        broadcast_sse_json(mini_json::dump(payload, false));

        std::function<void(const std::string &)> cb;
        {
            std::lock_guard<std::mutex> lk(log_mu_);
            cb = on_log_;
        }
        if (cb) {
            std::string names;
            for (size_t i = 0; i < matched.size(); ++i) {
                if (i > 0) names += ", ";
                names += matched[i];
            }
            cb("Emote Rain: raining " + std::to_string(emote_count) + "x [" + names + "]!");
        }
    }).detach();
}

} // namespace trfx
