#include "../src/config.h"
#include "../src/emote_rain.h"
#include "../src/mini_json.h"
#include "../src/punch_sfx_mixer.h"
#include "../src/twitch_eventsub.h"
#include "../src/twitch_http.h"
#include "../src/win_util.h"

#include <winhttp.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <thread>

using namespace trfx;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAILED: " #cond " at line " << __LINE__ << "\n"; \
        return 1; \
    } \
} while (0)

int main() {
    // 1. JSON parse & serialize tests
    {
        mini_json::Value v;
        CHECK(mini_json::parse(R"({"a":1,"b":true,"c":"hello\n\"world\"","d":[1,2.5,null],"u":"\u0041"})", v));
        CHECK(v.get_int("a") == 1);
        CHECK(v.get_bool("b") == true);
        CHECK(v.get_string("c") == "hello\n\"world\"");
        CHECK(v.get_string("u") == "A");
        CHECK(v.get("d")->is_array() && v.get("d")->arr.size() == 3);

        std::string dumped = mini_json::dump(v, false);
        mini_json::Value v2;
        CHECK(mini_json::parse(dumped, v2));
        CHECK(v2.get_string("c") == "hello\n\"world\"");

        mini_json::Value bad;
        CHECK(!mini_json::parse("{bad json", bad));
    }
    std::cout << "[PASS] mini_json parse/serialize/error handling\n";

    // 2. Config persistence, reward matching, and template rendering
    {
        std::string tmp_path = (std::filesystem::temp_directory_path() / "trfx_test_cfg.json").string();
        PluginConfig cfg = make_default_config();
        cfg.client_id = "abc123client";
        cfg.broadcaster_login = "crownie_lol";
        cfg.rules[0].target_source = "Main Scene";
        cfg.rules[0].apply_all_scenes = true;
        cfg.rules[0].text_template = "*{input}*";
        cfg.rules[0].bits_amount = 100;
        cfg.rules[1].target_source = "Webcam";
        cfg.rules[1].laser_audio_source = "Mic/Aux";
        cfg.rules[1].laser_full_gain = true;
        cfg.rules[8].bits_amount = 250;
        CHECK(save_config_file(tmp_path, cfg));

        PluginConfig loaded;
        CHECK(load_config_file(tmp_path, loaded));
        CHECK(loaded.client_id == "abc123client");
        CHECK(loaded.broadcaster_login == "crownie_lol");
        CHECK(loaded.rules.size() == 16);
        CHECK(loaded.rules[0].reward_title == "W Speed");
        CHECK(loaded.rules[0].bits_amount == 100);
        CHECK(loaded.rules[0].target_source == "Main Scene");
        CHECK(loaded.rules[0].apply_all_scenes == true);
        CHECK(loaded.rules[1].reward_title == "Laser Eyes");
        CHECK(loaded.rules[1].bits_amount == 0);
        CHECK(loaded.rules[1].target_source == "Webcam");
        CHECK(loaded.rules[1].laser_audio_source == "Mic/Aux");
        CHECK(loaded.rules[1].laser_full_gain == true);
        CHECK(loaded.rules[2].reward_title == "Phonk Edit");
        CHECK(loaded.rules[2].phonk_mobile_bars == true);
        CHECK(loaded.rules[3].reward_title == "Audio Wobble");
        CHECK(loaded.rules[3].wobble_rate == 3.5);
        CHECK(loaded.rules[3].wobble_depth == 3.5);
        CHECK(loaded.rules[4].reward_title == "Pitch Up");
        CHECK(loaded.rules[4].octave_down == false);
        CHECK(loaded.rules[4].pitch_semitones == 5.0);
        CHECK(loaded.rules[5].reward_title == "Pitch Down");
        CHECK(loaded.rules[5].octave_down == true);
        CHECK(loaded.rules[5].pitch_semitones == 5.0);
        CHECK(loaded.rules[6].reward_title == "Webcam Bounce");
        CHECK(loaded.rules[6].bounce_speed == 6.0);
        CHECK(loaded.rules[7].reward_title == "HASAN");
        CHECK(loaded.rules[8].reward_title == "Emote Rain");
        CHECK(loaded.rules[8].bits_amount == 250);
        CHECK(loaded.rules[8].require_viewer_text == true);
        CHECK(loaded.rules[9].reward_title == "Boss Edit");
        CHECK(loaded.rules[10].reward_title == "Musor Drop");
        CHECK(loaded.rules[11].reward_title == "Tomato Splat");
        CHECK(loaded.rules[12].reward_title == "Face Punch");
        CHECK(loaded.rules[12].duration_sec == 5.4);
        CHECK(loaded.rules[13].reward_title == "All Effects");
        CHECK(loaded.rules[14].reward_title == "Random Effect");
        CHECK(loaded.rules[15].reward_title == "8kbps Mic");
        CHECK(loaded.rules[15].bitrate_kbps == 8.0);
        CHECK(loaded.rules[0].max_queue_size == 5);
        CHECK(loaded.rules[0].cooldown_sec == 210);
        CHECK(loaded.rules[3].max_queue_size == 5);
        CHECK(loaded.rules[4].max_queue_size == 5);
        CHECK(loaded.rules[6].max_queue_size == 0);
        CHECK(loaded.rules[8].max_queue_size == 0);
        CHECK(loaded.rules[10].max_queue_size == 5);
        CHECK(loaded.rules[11].max_queue_size == 0);
        CHECK(loaded.rules[12].max_queue_size == 5);
        CHECK(loaded.rules[15].max_queue_size == 5);
        CHECK(detect_effect_kind(loaded.rules[0]) == EffectKind::WSpeed);
        CHECK(detect_effect_kind(loaded.rules[1]) == EffectKind::LaserEyes);
        CHECK(detect_effect_kind(loaded.rules[2]) == EffectKind::PhonkEdit);
        CHECK(detect_effect_kind(loaded.rules[3]) == EffectKind::AudioWobble);
        CHECK(detect_effect_kind(loaded.rules[4]) == EffectKind::OctavePitch);
        CHECK(detect_effect_kind(loaded.rules[5]) == EffectKind::OctavePitch);
        CHECK(detect_effect_kind(loaded.rules[6]) == EffectKind::Bounce);
        CHECK(detect_effect_kind(loaded.rules[7]) == EffectKind::Hasan);
        CHECK(detect_effect_kind(loaded.rules[8]) == EffectKind::EmoteRain);
        CHECK(detect_effect_kind(loaded.rules[9]) == EffectKind::BossEdit);
        CHECK(detect_effect_kind(loaded.rules[10]) == EffectKind::MusorDrop);
        CHECK(detect_effect_kind(loaded.rules[11]) == EffectKind::TomatoSplat);
        CHECK(detect_effect_kind(loaded.rules[12]) == EffectKind::FacePunch);
        CHECK(detect_effect_kind(loaded.rules[13]) == EffectKind::ToggleAll);
        CHECK(detect_effect_kind(loaded.rules[14]) == EffectKind::RandomEffect);
        CHECK(detect_effect_kind(loaded.rules[15]) == EffectKind::LowBitrate);
        {
            RedeemRule chaos;
            chaos.reward_title = "Chaos Mode";
            CHECK(detect_effect_kind(chaos) == EffectKind::ToggleAll);
            RedeemRule roul;
            roul.reward_title = "Wheel Roulette";
            CHECK(detect_effect_kind(roul) == EffectKind::RandomEffect);
            RedeemRule lbr;
            lbr.reward_title = "8kb/s Mic";
            CHECK(detect_effect_kind(lbr) == EffectKind::LowBitrate);
        }
        {
            PluginConfig custom = make_default_config();
            custom.rules[4].pitch_semitones = 7.5;
            custom.rules[15].bitrate_kbps = 6.0;
            custom.rules[3].max_queue_size = 0; // explicitly disabled queue cap should remain 0
            custom.rules[10].max_queue_size = 7;
            custom.rules[10].cooldown_sec = 240;
            CHECK(save_config_file(tmp_path, custom));
            PluginConfig custom_loaded;
            CHECK(load_config_file(tmp_path, custom_loaded));
            CHECK(custom_loaded.rules[4].pitch_semitones == 7.5);
            CHECK(custom_loaded.rules[15].bitrate_kbps == 6.0);
            CHECK(custom_loaded.rules[3].max_queue_size == 0);
            CHECK(custom_loaded.rules[10].max_queue_size == 7);
            CHECK(custom_loaded.rules[10].cooldown_sec == 240);

            // Legacy JSON without max_queue_size / cooldown_sec auto-migrates defaults
            const char *legacy_json = R"JSON({"rules":[{"reward_title":"Audio Wobble","filter_name":"[RedeemFX] Audio Wobble (Pitch LFO)","duration_sec":15.0},{"reward_title":"Tomato Splat","filter_name":"Tomato Splat Video","duration_sec":7.8}]})JSON";
            std::FILE *fp = nullptr;
            CHECK(fopen_s(&fp, tmp_path.c_str(), "wb") == 0 && fp != nullptr);
            std::fwrite(legacy_json, 1, std::strlen(legacy_json), fp);
            std::fclose(fp);
            PluginConfig legacy_loaded;
            CHECK(load_config_file(tmp_path, legacy_loaded));
            CHECK(legacy_loaded.rules.size() == 2);
            CHECK(legacy_loaded.rules[0].max_queue_size == 5);
            CHECK(legacy_loaded.rules[0].cooldown_sec == 210);
            CHECK(legacy_loaded.rules[1].max_queue_size == 0);
        }
        CHECK(!render_text_template(loaded.rules[2], "SpeedFan", "").empty());

        CHECK(reward_matches(loaded.rules[0], "w speed"));
        CHECK(reward_matches(loaded.rules[0], "  W SPEED  "));
        CHECK(!reward_matches(loaded.rules[0], "Hydrate"));

        CHECK(bits_matches(loaded.rules[0], 100));
        CHECK(!bits_matches(loaded.rules[0], 200));
        CHECK(!bits_matches(loaded.rules[1], 100)); // bits_amount == 0 -> disabled
        CHECK(bits_matches(loaded.rules[8], 250));
        loaded.rules[0].enabled = false;
        CHECK(!bits_matches(loaded.rules[0], 100));
        loaded.rules[0].enabled = true;

        CHECK(strip_cheer_tokens("Cheer100 KEKW") == "KEKW");
        CHECK(strip_cheer_tokens("cheer50 Cheer50 PogChamp 5Head") == "PogChamp 5Head");
        CHECK(strip_cheer_tokens("BibleThump500") == "");
        CHECK(strip_cheer_tokens("mycustomcheer250 emote2") == "emote2");

        CHECK(render_text_template(loaded.rules[0], "SpeedFan", "clutch play") == "*CLUTCH PLAY*");
        CHECK(render_text_template(loaded.rules[0], "SpeedFan", "   ") == "*W SPEED*");
        loaded.rules[0].text_template = "*W {user}*";
        CHECK(render_text_template(loaded.rules[0], "SpeedFan", "") == "*W SPEEDFAN*");

        std::filesystem::remove(tmp_path);
    }
    std::cout << "[PASS] config round-trip, rule matching & text template rendering\n";

    // 3. EventSub message parsing (welcome, keepalive, reconnect, notification, revocation)
    {
        ParsedEventSubMessage msg;
        std::string welcome = R"({
            "metadata": {"message_id":"m1","message_type":"session_welcome"},
            "payload": {"session":{"id":"sess_xyz","keepalive_timeout_seconds":30}}
        })";
        CHECK(parse_eventsub_message(welcome, msg));
        CHECK(msg.type == EventSubMsgType::SessionWelcome);
        CHECK(msg.session_id == "sess_xyz");
        CHECK(msg.keepalive_timeout_sec == 30);

        std::string keepalive = R"({"metadata":{"message_id":"m2","message_type":"session_keepalive"},"payload":{}})";
        CHECK(parse_eventsub_message(keepalive, msg));
        CHECK(msg.type == EventSubMsgType::SessionKeepalive);

        std::string reconnect = R"({
            "metadata":{"message_id":"m3","message_type":"session_reconnect"},
            "payload":{"session":{"id":"sess_xyz","reconnect_url":"wss://eventsub.wss.twitch.tv/ws?token=abc"}}
        })";
        CHECK(parse_eventsub_message(reconnect, msg));
        CHECK(msg.type == EventSubMsgType::SessionReconnect);
        CHECK(msg.reconnect_url == "wss://eventsub.wss.twitch.tv/ws?token=abc");

        std::string notif = R"({
            "metadata":{
                "message_id":"msg-999",
                "message_type":"notification",
                "subscription_type":"channel.channel_points_custom_reward_redemption.add"
            },
            "payload":{
                "event":{
                    "id":"red-1",
                    "user_name":"ChatEnjoyer",
                    "user_login":"chatenjoyer",
                    "user_input":"W STREAMER",
                    "reward":{"id":"rew-1","title":"W Speed","cost":500}
                }
            }
        })";
        CHECK(parse_eventsub_message(notif, msg));
        CHECK(msg.type == EventSubMsgType::Notification);
        CHECK(msg.redemption.reward_title == "W Speed");
        CHECK(msg.redemption.user_name == "ChatEnjoyer");
        CHECK(msg.redemption.user_input == "W STREAMER");
        CHECK(msg.redemption.cost == 500);

        std::string cheer_notif = R"({
            "metadata":{
                "message_id":"msg-cheer-1",
                "message_type":"notification",
                "subscription_type":"channel.cheer"
            },
            "payload":{
                "event":{
                    "is_anonymous":false,
                    "user_id":"1234",
                    "user_login":"bitenjoyer",
                    "user_name":"BitEnjoyer",
                    "broadcaster_user_id":"9999",
                    "message":"Cheer250 KEKW",
                    "bits":250
                }
            }
        })";
        CHECK(parse_eventsub_message(cheer_notif, msg));
        CHECK(msg.type == EventSubMsgType::Notification);
        CHECK(msg.subscription_type == "channel.cheer");
        CHECK(msg.cheer.user_name == "BitEnjoyer");
        CHECK(msg.cheer.bits == 250);
        CHECK(msg.cheer.message == "Cheer250 KEKW");
        CHECK(!msg.cheer.is_anonymous);

        std::string anon_cheer = R"({
            "metadata":{"message_id":"msg-cheer-2","message_type":"notification","subscription_type":"channel.cheer"},
            "payload":{"event":{"is_anonymous":true,"message":"Anon100","bits":100}}
        })";
        CHECK(parse_eventsub_message(anon_cheer, msg));
        CHECK(msg.cheer.is_anonymous);
        CHECK(msg.cheer.user_name == "Anonymous");
        CHECK(msg.cheer.bits == 100);
    }
    std::cout << "[PASS] EventSub WebSocket message parsing\n";

    // 4. Deduplicator
    {
        MessageDeduplicator dedup(3);
        CHECK(dedup.mark_if_new("a"));
        CHECK(!dedup.mark_if_new("a"));
        CHECK(dedup.mark_if_new("b"));
        CHECK(dedup.mark_if_new("c"));
        CHECK(dedup.mark_if_new("d")); // evicts "a"
        CHECK(dedup.mark_if_new("a"));
    }
    std::cout << "[PASS] MessageDeduplicator\n";

    // 5. URL encoding
    {
        CHECK(url_encode("channel:read:redemptions") == "channel%3Aread%3Aredemptions");
        CHECK(url_encode("urn:ietf:params:oauth:grant-type:device_code") == "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code");
    }
    std::cout << "[PASS] url_encode\n";

    // 6. Live TLS handshake test against id.twitch.tv/oauth2/validate
    {
        std::string uid, login, err;
        int status = 0;
        bool ok = twitch_validate_token("invalid_test_token_12345", uid, login, status, err);
        CHECK(!ok);
        CHECK(status == 401);
        std::cout << "[PASS] Live WinHTTP TLS check to id.twitch.tv/oauth2/validate (expected HTTP 401 received)\n";
    }

    // 7. Live Emote Rain 7TV / BTTV resolution + proxy allowlist + local HTTP canvas test
    {
        CHECK(EmoteRainService::is_allowed_emote_url("https://cdn.7tv.app/emote/abc/2x.webp"));
        CHECK(EmoteRainService::is_allowed_emote_url("https://cdn.betterttv.net/emote/def/2x.webp"));
        CHECK(EmoteRainService::is_allowed_emote_url("https://static-cdn.jtvnw.net/emoticons/v2/25/default/dark/2.0"));
        CHECK(EmoteRainService::is_allowed_emote_url("https://cdn.frankerfacez.com/emote/123/2"));
        CHECK(!EmoteRainService::is_allowed_emote_url("http://cdn.7tv.app/emote/abc/2x.webp"));
        CHECK(!EmoteRainService::is_allowed_emote_url("https://127.0.0.1/emote.webp"));
        CHECK(!EmoteRainService::is_allowed_emote_url("https://evil.example/emote.webp"));
        CHECK(!EmoteRainService::is_allowed_emote_url("https://cdn.7tv.app/a\r\nb"));

        CHECK(EmoteRainService::url_decode("https%3A%2F%2Fcdn.7tv.app%2Femote%2F1%2F2x.webp") ==
              "https://cdn.7tv.app/emote/1/2x.webp");

        auto toks = EmoteRainService::tokenize_emote_input("  KEKW   :tf:  ");
        CHECK(toks.size() == 2 && toks[0] == "KEKW" && toks[1] == ":tf:");

        EmoteRainService svc;
        std::vector<std::string> matched;
        auto urls = svc.resolve_emote_urls_sync("KEKW :tf:", "", "", "", &matched);
        CHECK(urls.size() == 2);
        CHECK(urls[0].find("/2x.webp") != std::string::npos);
        CHECK(urls[1].find("/2x.webp") != std::string::npos);
        std::cout << "[PASS] Live 7TV/BTTV Emote Rain resolver (" << urls.size() << " emotes: " << urls[0] << " + " << urls[1] << ")\n";

        int test_port = 0;
        auto local_get = [&test_port](const std::string &path, int &out_status, std::string &out_ctype, std::string &out_acao, std::string &out_body) -> bool {
            out_status = 0;
            out_ctype.clear();
            out_acao.clear();
            out_body.clear();
            HINTERNET hS = WinHttpOpen(L"RedeemFXTest/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!hS) return false;
            WinHttpSetTimeouts(hS, 4000, 4000, 8000, 15000);
            HINTERNET hC = WinHttpConnect(hS, L"127.0.0.1", static_cast<INTERNET_PORT>(test_port), 0);
            if (!hC) { WinHttpCloseHandle(hS); return false; }
            std::wstring wp = utf8_to_wide(path);
            HINTERNET hR = WinHttpOpenRequest(hC, L"GET", wp.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
            if (!hR) { WinHttpCloseHandle(hC); WinHttpCloseHandle(hS); return false; }
            BOOL ok = WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
            if (ok) ok = WinHttpReceiveResponse(hR, nullptr);
            if (ok) {
                DWORD st = 0, st_sz = sizeof(st);
                WinHttpQueryHeaders(hR, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &st_sz, WINHTTP_NO_HEADER_INDEX);
                out_status = static_cast<int>(st);

                wchar_t ct[128]{};
                DWORD ct_sz = sizeof(ct);
                if (WinHttpQueryHeaders(hR, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, ct, &ct_sz, WINHTTP_NO_HEADER_INDEX)) {
                    out_ctype = wide_cstr_to_utf8(ct);
                }
                wchar_t hdrs[1024]{};
                DWORD hdrs_sz = sizeof(hdrs);
                if (WinHttpQueryHeaders(hR, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, hdrs, &hdrs_sz, WINHTTP_NO_HEADER_INDEX)) {
                    std::string rawh = to_lower_ascii(wide_cstr_to_utf8(hdrs));
                    if (rawh.find("access-control-allow-origin: *") != std::string::npos) {
                        out_acao = "*";
                    }
                }
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hR, &avail) && avail > 0) {
                    std::string chunk(avail, '\0');
                    DWORD rd = 0;
                    if (!WinHttpReadData(hR, chunk.data(), avail, &rd) || rd == 0) break;
                    out_body.append(chunk.data(), rd);
                }
            }
            WinHttpCloseHandle(hR);
            WinHttpCloseHandle(hC);
            WinHttpCloseHandle(hS);
            return ok != FALSE;
        };

        // Default Emote Rain test image resolution & mode randomization checks
        {
            std::vector<std::string> dm;
            auto durls = svc.resolve_emote_urls_sync("/default-emote.png", "", "", "", &dm);
            CHECK(durls.size() == 1 && durls[0] == "/default-emote.png");

            std::string prev = "rain";
            for (int i = 0; i < 12; ++i) {
                std::string m = EmoteRainService::pick_animation_mode(prev);
                CHECK(m == "rain" || m == "burst" || m == "fountain" || m == "cannon" || m == "bounce");
                CHECK(m != prev);
                prev = m;
            }
        }

        svc.start([](const std::string &) {}, 0);
        test_port = svc.bound_port();
        CHECK(test_port > 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        int st = 0;
        std::string ctype, acao, body;
        CHECK(local_get("/emote-rain", st, ctype, acao, body));
        CHECK(st == 200);
        CHECK(body.find("<canvas id=\"stage\"") != std::string::npos);
        CHECK(body.find("PAGE_VERSION = 5") != std::string::npos);
        CHECK(body.find("ImageDecoder") != std::string::npos);
        CHECK(body.find("createElement('canvas')") != std::string::npos);
        CHECK(body.find("decoder.completed") != std::string::npos);
        CHECK(body.find("mode === 'burst'") != std::string::npos);
        CHECK(body.find("mode === 'fountain'") != std::string::npos);
        CHECK(body.find("mode === 'cannon'") != std::string::npos);
        CHECK(body.find("mode === 'bounce'") != std::string::npos);
        CHECK(body.find("isContextLost") != std::string::npos);
        CHECK(body.find("contextlost") != std::string::npos);
        CHECK(body.find("setTransform") != std::string::npos);
        CHECK(body.find("createImageBitmap") == std::string::npos);
        CHECK(body.find("drop-shadow") == std::string::npos);
        CHECK(body.find("will-change") == std::string::npos);

        // Animated 7TV catJAM & BTTV SourPls (3MB+) proxy fetch tests
        std::string anim_7tv = "https://cdn.7tv.app/emote/01F6MQ33FG000FFJ97ZB8MWV52/2x.webp";
        CHECK(local_get("/emote-proxy?u=" + url_encode(anim_7tv), st, ctype, acao, body));
        CHECK(st == 200);
        CHECK(to_lower_ascii(ctype).find("image/webp") != std::string::npos);
        CHECK(acao == "*");
        CHECK(body.size() > 10000);

        std::string anim_bttv = "https://cdn.betterttv.net/emote/566ca38765dbbdab32ec0560/2x.webp";
        CHECK(local_get("/emote-proxy?u=" + url_encode(anim_bttv), st, ctype, acao, body));
        CHECK(st == 200);
        CHECK(to_lower_ascii(ctype).find("image/webp") != std::string::npos);
        CHECK(acao == "*");
        CHECK(body.size() > 2000000); // > 2 MB (492-frame animated SourPls)

        // Cache hit second fetch
        std::string body2;
        int st2 = 0;
        CHECK(local_get("/emote-proxy?u=" + url_encode(anim_bttv), st2, ctype, acao, body2));
        CHECK(st2 == 200 && body2.size() == body.size());

        // Disallowed host rejected cleanly
        CHECK(local_get("/emote-proxy?u=" + url_encode("https://evil.example/x.webp"), st, ctype, acao, body));
        CHECK(st == 400);

        CHECK(local_get("/favicon.ico", st, ctype, acao, body));
        CHECK(st == 204);

        CHECK(local_get("/default-emote.png", st, ctype, acao, body));
        CHECK(st == 200);
        CHECK(to_lower_ascii(ctype).find("image/png") != std::string::npos);
        CHECK(acao == "*");
        CHECK(body.size() == 14534);
        CHECK(body.size() >= 4 && static_cast<unsigned char>(body[0]) == 0x89 && body[1] == 'P' && body[2] == 'N' && body[3] == 'G');

        CHECK(local_get("/boss-edit", st, ctype, acao, body));
        CHECK(st == 200);
        CHECK(body.find("wrap.classList.remove('visible')") != std::string::npos);

        svc.stop();
        std::cout << "[PASS] Live Emote Rain canvas HTML & same-origin WebP proxy\n";
    }

    // 9. Randomized + pitch-shifted punch SFX WAV mixer
    {
        auto find_sfx = [](const char *name) -> std::string {
            for (std::string cand : { std::string("z:/wuh/") + name, std::string(name), std::string("../../") + name }) {
                if (std::filesystem::exists(cand)) return cand;
            }
            return {};
        };
        std::string sfx1 = find_sfx("punch_sfx_1.wav");
        std::string sfx2 = find_sfx("punch_sfx_2.wav");
        CHECK(!sfx1.empty() && !sfx2.empty());

        auto tmp_dir = std::filesystem::temp_directory_path();
        std::string mix_a = (tmp_dir / "test_punch_mix_a.wav").string();
        std::string mix_b = (tmp_dir / "test_punch_mix_b.wav").string();
        CHECK(build_randomized_punch_mix_wav({ sfx1, sfx2 }, mix_a));
        CHECK(build_randomized_punch_mix_wav({ sfx1, sfx2 }, mix_b));

        std::vector<float> lr_a, lr_b;
        int sr_a = 0, sr_b = 0;
        CHECK(load_pcm16_wav_stereo(mix_a, lr_a, sr_a));
        CHECK(load_pcm16_wav_stereo(mix_b, lr_b, sr_b));
        CHECK(sr_a == 44100 && sr_b == 44100);
        CHECK(lr_a.size() >= 44100u * 5u * 2u);
        CHECK(lr_a.size() == lr_b.size());

        float peak_a = 0.0f;
        bool differs = false;
        for (size_t i = 0; i < lr_a.size(); ++i) {
            float av = std::fabs(lr_a[i]);
            if (av > peak_a) peak_a = av;
            if (std::fabs(lr_a[i] - lr_b[i]) > 1e-3f) differs = true;
        }
        CHECK(peak_a > 0.25f);
        CHECK(differs);

        std::error_code ec;
        std::filesystem::remove(mix_a, ec);
        std::filesystem::remove(mix_b, ec);
        std::cout << "[PASS] Randomized & pitch-shifted punch SFX WAV mixer (peak=" << peak_a << ")\n";
    }

    std::cout << "\nALL TESTS PASSED!\n";
    return 0;
}
