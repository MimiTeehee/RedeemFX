#include "../src/config.h"
#include "../src/emote_rain.h"
#include "../src/mini_json.h"
#include "../src/twitch_eventsub.h"
#include "../src/twitch_http.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <iostream>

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
        CHECK(loaded.rules.size() == 11);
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
        CHECK(loaded.rules[5].reward_title == "Pitch Down");
        CHECK(loaded.rules[5].octave_down == true);
        CHECK(loaded.rules[6].reward_title == "Webcam Bounce");
        CHECK(loaded.rules[6].bounce_speed == 6.0);
        CHECK(loaded.rules[7].reward_title == "HASAN");
        CHECK(loaded.rules[8].reward_title == "Emote Rain");
        CHECK(loaded.rules[8].bits_amount == 250);
        CHECK(loaded.rules[8].require_viewer_text == true);
        CHECK(loaded.rules[9].reward_title == "Boss Edit");
        CHECK(loaded.rules[10].reward_title == "Musor Drop");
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

    // 7. Live Emote Rain 7TV / BTTV resolution test
    {
        auto toks = EmoteRainService::tokenize_emote_input("  KEKW   :tf:  ");
        CHECK(toks.size() == 2 && toks[0] == "KEKW" && toks[1] == ":tf:");

        EmoteRainService svc;
        std::vector<std::string> matched;
        auto urls = svc.resolve_emote_urls_sync("KEKW :tf:", "", "", "", &matched);
        CHECK(urls.size() == 2);
        std::cout << "[PASS] Live 7TV/BTTV Emote Rain resolver (" << urls.size() << " emotes: " << urls[0] << " + " << urls[1] << ")\n";
    }

    std::cout << "\nALL TESTS PASSED!\n";
    return 0;
}
