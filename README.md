# RedeemFX

All-in-one native C++ OBS Studio plugin + custom Shadertastic shader suite for **Twitch Channel Points** and **Bits (Cheers)** redemptions, packaged into a single hot-reloadable installer (`RedeemFX-Setup.exe`).

---

## Included Effects (11 Built-In)

| Effect | Description |
| :--- | :--- |
| **W Speed** | Live buffered slow-motion webcam filter, Apple mending heart echo pulse, neon typewriter text (`*W SPEED*` or custom OBS Text GDI+), and synced chorus audio. |
| **Laser Eyes** | Audio-reactive (or Full Gain) 3D face-tracked eye beams with electric arcs, radial flare, randomized Blue/Red/Yellow beam colors, and automatic startup/exit reset. |
| **Phonk Edit** | Instant freeze-frame high-contrast B&W edit, beat-synced zoom/radial blur/shake, random 16:9 -> 9:16 mobile bar transition, 10 color skulls, `{random}` meme phrases, and 9 auto-shuffling phonk tracks. |
| **Audio Wobble** | Native OBS DSP audio filter (`redeemfx_pitch_filter`) with Smooth Tape LFO and Goofy Dual-LFO + Vintage Exciter modes. |
| **Pitch Up / Pitch Down** | Native OBS DSP audio filter (`redeemfx_octave_filter`) for clean `+1 Octave (+12 st)` and `-1 Octave (-12 st)` voice/audio shifts. |
| **Webcam Bounce** | Native OBS transform bounce engine in 1920x1080 canvas space (`DVD Bounce` and `Throw & Bounce`) that glides smoothly back to the webcam's exact original position. |
| **HASAN** | High-contrast thunderstorm sky backdrop replacement, forked lightning bolts, laser eyes, chaotic random zoom slams, and `-12 dB` default thunder audio. |
| **Emote Rain** | Built-in `127.0.0.1:47891/emote-rain` Canvas + WebCodecs animated overlay supporting Twitch, BTTV, and 7TV emotes (including 7TV live search). |
| **Boss Edit** | Cinematic teal/gold beat-synced zoom edit (`boss_edit_audio.mp3` at `0:16`) + local **OpenAI Whisper (`base.en-q5_1`)** live CapCut word-pop captions (`127.0.0.1:47891/boss-edit`) with Windows microphone selector. |
| **Musor Drop** | Automatically ducks all other OBS audio sources, dims the canvas with a 10% black overlay, plays the centered `660x346` chroma-keyed green-screen clip, and restores all volumes cleanly. |

---

## Features
- **Live Hot-Reload Updates:** Splits into a thin OBS proxy loader (`twitch-redeem-fx.dll`) and hot-reloadable core (`redeemfx-core.dll`). Future updates apply live without closing OBS, and automatically click `reload_btn` on Shadertastic filters when Developer Mode is enabled.
- **Twitch Channel Points & Bits:** Uses Twitch OAuth Device Code Grant (`channel:manage:redemptions bits:read`) + native WinHTTP EventSub WebSocket (`channel.channel_points_custom_reward_redemption.add` and `channel.cheer`).
- **One-Click OBS Asset Generator:** Automatically creates hidden Text/Media/Chroma-Key/Browser sources and attaches filters inside OBS.
- **Apple iOS Dark Mode UI & Smart Installer:** Skips already-installed Shadertastic and Google Sans fonts automatically without crashing OBS.

---

## Repository Layout
- `filters/` — Custom HLSL/JSON Shadertastic shader sources (`w_speed_slowmo`, `face_detection_overdrive_laser_eyes`, `phonk_edit`, `face_detection_thunder_aura`, `boss_tiktok_edit`).
- `twitch-redeem-fx/src/` — C++20 plugin loader, hot-reload core, Twitch EventSub/HTTP client, Emote Rain HTTP/SSE/proxy server, local Whisper captioner, OBS executor, and Win32/GDI+ UI.
- `twitch-redeem-fx/installer/` — Single-file self-extracting installer (`RedeemFX-Setup.exe`).
- `twitch-redeem-fx/tests/` — Automated unit & live integration tests.

---

## Building from Source
Requires Windows 10/11, Visual Studio Build Tools (MSVC x64 C++20), and Windows SDK:
```powershell
pwsh -ExecutionPolicy Bypass -File .\twitch-redeem-fx\build.ps1
```
This repacks all `.filter.shadertastic` bundles from `filters/`, compiles both DLLs, runs the full test suite, and outputs `RedeemFX-Setup.exe`.
