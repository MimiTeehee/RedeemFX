# Twitch Redeem FX — Native OBS Studio Plugin

A lightweight, **zero-dependency native C++ OBS Studio plugin** (`twitch-redeem-fx.dll`) that launches automatically alongside OBS, connects directly to **Twitch EventSub WebSocket** (no Streamer.bot, no external app, no backend server, no Client Secret required), and triggers your OBS filters (`W Speed Slow-Mo`, `Overdrive Laser Eyes`, or any other filter) when viewers redeem Channel Point Rewards.

## Features
- **Launches automatically with OBS:** Native x64 OBS plugin DLL (`Tools -> Twitch Redeem FX`) that auto-connects to Twitch EventSub in the background whenever OBS starts.
- **Zero third-party tools or Client Secret:** Uses Twitch's official **OAuth Device Code Grant** (`channel:read:redemptions`) with automatic token validation and silent refresh token rotation.
- **Built-in Twitch EventSub WebSocket:** Native Windows WinHTTP TLS WebSocket (`wss://eventsub.wss.twitch.tv/ws`), automatic `session_reconnect` migration, `message_id` deduplication, and exponential backoff reconnect.
- **Pre-configured rules for both Shadertastic effects:**
  - **`W Speed`** (`Timed Burst`, `4.35s`) -> triggers `[CapCut] W Speed Slow-Mo (Shadertastic)` + optional `W Speed Audio` (`w_speed_meme_audio.mp3`) + optional live editable OBS Text source with `{input}` / `{user}` templates!
  - **`Laser Eyes`** (`Timed Burst`, `15.0s`, or switch to `Toggle On/Off`) -> triggers `[Face Tracking] Overdrive Laser Eyes (Shadertastic)`!
- **FIFO Redemption Queue:** Multiple back-to-back viewer redemptions queue cleanly instead of colliding.
- **In-plugin Test Trigger & Live Log:** Test any rule immediately without spending Channel Points.

---

## Quick Install (Double-Click `.exe`)

Double-click **`TwitchRedeemFX-Setup.exe`** (located in `z:\wuh\TwitchRedeemFX-Setup.exe` and `dist\TwitchRedeemFX-Setup.exe`) and click **Install Plugin**.

It embeds `twitch-redeem-fx.dll` inside the executable, prompts for Windows admin elevation, and installs cleanly into OBS Studio's official Windows plugin directory:
```
C:\ProgramData\obs-studio\plugins\twitch-redeem-fx\bin\64bit\twitch-redeem-fx.dll
```
*(You can also run `TwitchRedeemFX-Setup.exe` anytime later to **Uninstall** cleanly.)*

---

## 2-Minute Twitch Setup

1. **Create a free Twitch Public Client ID (one-time):**
   - Go to [dev.twitch.tv/console/apps](https://dev.twitch.tv/console/apps) and click **Register Your Application**.
   - **Name:** anything unique (e.g. `MyOBSTwitchRedeemFX`).
   - **OAuth Redirect URLs:** `http://localhost` (required by the form, not used by Device Flow).
   - **Category:** `Broadcaster Suite`.
   - **Client Type:** **`Public`** *(important — Device Code Grant works without any Client Secret!)*.
   - Click **Create**, then **Manage**, and copy your **Client ID**.

2. **Connect inside OBS:**
   - Restart OBS Studio and open **Tools -> Twitch Redeem FX**.
   - Paste your **Twitch Client ID** and click **Connect Twitch**.
   - Your browser opens `twitch.tv/activate` and the 8-character code is automatically copied to your clipboard — paste/approve it in your browser.
   - Status switches to **`Connected as @yourname (Listening for Redeems)`**, and OBS will auto-connect silently every time you launch OBS from now on!

3. **Map your Channel Point Rewards:**
   - Click **Refresh OBS Sources & Twitch Rewards**.
   - Select the **`W Speed`** rule:
     - **Reward Title:** pick or type your Twitch Channel Point Reward title (e.g. `W Speed`).
     - **OBS Source:** pick your **Webcam**.
     - **Filter Name:** pick `[CapCut] W Speed Slow-Mo (Shadertastic)`.
     - **Audio Source:** pick `W Speed Audio` (pointing to `w_speed_meme_audio.mp3`).
     - *(Optional)* **Text Source:** pick your hidden OBS Text source (`Text Template: *{input}*`, `Fallback Text: *W {user}*`) so viewer text or their username dynamically types onto the screen!
     - Click **Save Rule** -> click **Test Trigger** to preview immediately.
   - Select the **`Laser Eyes`** rule:
     - **Reward Title:** pick or type your Twitch reward title (e.g. `Laser Eyes`).
     - **OBS Source:** pick your **Webcam**.
     - **Filter Name:** pick `[Face Tracking] Overdrive Laser Eyes (Shadertastic)`.
     - **Action Mode:** `Timed Burst` (e.g. `15.0` sec) or `Toggle On/Off`.
     - Click **Save Rule** -> click **Test Trigger**.

---

## Building from Source
Requires Visual Studio (MSVC x64) and OBS Studio installed:
```powershell
pwsh -ExecutionPolicy Bypass -File .\build.ps1
```
Config is saved automatically at `%APPDATA%\obs-studio\plugin_config\twitch-redeem-fx\config.json`.
