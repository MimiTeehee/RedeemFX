# RedeemFX — OBS Studio Plugin

Native C++20 OBS Studio plugin (`twitch-redeem-fx.dll` + hot-reloadable `redeemfx-core.dll`) that connects directly to **Twitch EventSub WebSocket** (no external bots or Client Secret required) and triggers visual shaders, native audio pitch filters, webcam physics, Whisper live captions, and animated Canvas Emote Rain on **Channel Point** redemptions and **Bits (Cheers)**.

## Highlights
- **Zero-Restart Hot Reload:** Updating `redeemfx-core.dll` via `RedeemFX-Setup.exe` reloads the plugin live inside running OBS Studio and refreshes active Shadertastic filters automatically when Shadertastic Developer Mode is enabled.
- **Twitch Channel Points + Exact Bits Matching:** Uses Twitch OAuth Device Code Grant (`channel:manage:redemptions bits:read`) with automatic token validation/refresh and EventSub `session_reconnect` handling. Automatically strips cheer prefixes (`Cheer100`, etc.) from viewer text.
- **Built-in Local Servers & AI:**
  - `http://127.0.0.1:47891/emote-rain` — Same-origin proxied HTML5 `<canvas>` + WebCodecs `ImageDecoder` renderer for smooth static and animated 7TV/BTTV/Twitch emote rain.
  - `http://127.0.0.1:47891/boss-edit` — CapCut word-pop caption overlay powered locally by `whisper-server.exe` (`ggml-base.en-q5_1.bin`) and configurable `waveIn` mic capture.
- **FIFO Per-Effect Queueing:** Back-to-back viewer triggers on the same effect queue cleanly without overlapping.

## Quick Setup
1. Build or run **`RedeemFX-Setup.exe`**.
2. Open OBS Studio -> **Tools -> RedeemFX**.
3. Under **Setup**, click **Get ID** to register a free **Public** Twitch app (`OAuth Redirect URL: http://localhost`), paste the Client ID, and click **Connect Twitch**.
4. Select any effect in the sidebar, pick your Webcam / Audio Source / Mic, and click **Generate Assets** to create the required OBS sources and filters automatically.
5. Set optional **Bits** amounts (or use **All Rewards -> Auto-Create Missing**) and click **Save**.

## Building
```powershell
pwsh -ExecutionPolicy Bypass -File .\build.ps1
```
Config is saved automatically at `%APPDATA%\obs-studio\plugin_config\twitch-redeem-fx\config.json`.
