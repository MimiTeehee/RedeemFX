# Custom Shadertastic Filters for OBS Studio

Custom filter effects built for **[Shadertastic](https://github.com/xurei/shadertastic)** (OBS Studio).

---

## 1. `[Face Tracking] Overdrive Laser Eyes`
Audio-gain-driven face-tracking laser eyes filter with two-stage escalation, head-pose-tracked 3D perspective twin beams, crackling electric plasma arcs, anamorphic lens flare, radial starburst rays, dramatic backdrop darkening, and synchronized camera shake.

- **Single-file Shadertastic bundle:** `face_detection_overdrive_laser_eyes.filter.shadertastic`
- **Source folder:** `filters/face_detection_overdrive_laser_eyes/`

---

## 2. `[CapCut] W Speed Slow-Mo` (v2)
A keybind-triggered CapCut-style **`*W SPEED*` ❤️‍🩹** meme filter for a single OBS source (e.g. your webcam):
- **Single-file shader bundle (`w_speed_slowmo.filter.shadertastic`):** Bundles `meta.json`, `main.hlsl`, `mending_heart.png`, and `w_speed_text.png` together in **one** `.filter.shadertastic` file.
- **Real live slow-motion buffer:** Captures 24 frames (`6 × 2×2` quadrant `prev_frame` buffers) from `t = 0` every time the filter is enabled (`reset_on_show: true`), playing back in frame-blended slow motion (`0.30×` default).
- **Smooth cinematic transition back to normal:** Active for `3.4s` (`Active Duration`), then smoothly eases slow-mo, zoom, sepia grade, flickering, heart, and text back into 100% live webcam over `0.80s` (`Smooth Return Duration`) — synced with the audio fade-out! *(Set `Active Duration` to `0.0` for manual toggle mode.)*
- **Live editable text:** Works out of the box with the bundled `*W SPEED*` graphic, **or** select any OBS **Text (GDI+ / FreeType 2)** source in **`Editable Text Source`** to type and edit any custom text live in OBS — the shader automatically applies the GPU radial neon outer glow, color tint, slanted/stepped typewriter reveal, keystroke flash, and blinking caret cursor!
- **Synced song + keyboard typing audio (`w_speed_meme_audio.mp3`):** Pre-mixed `blue (slowed down)` chorus drop (~53s onward) + mechanical keyboard typing clacks + smooth `0.80s` fade-out at `3.4s–4.2s`.
- **One-keypress OBS controller (`w_speed_controller.lua`):** Triggers the webcam filter + plays `w_speed_meme_audio.mp3` on a single keypress and automatically resets the filter to OFF after the smooth return finishes (`4.35s`) so every press fires cleanly.

> **Why audio is a separate file:** Shadertastic's C++ filter plugin only registers `OBS_SOURCE_VIDEO` (video shaders have no OBS audio output stream), so a `.filter.shadertastic` archive can bundle all visual assets (shader + heart PNG + fallback text PNG) in one file, while audio must play through an OBS Media Source.

---

## Installation & Setup (`W Speed Slow-Mo`)

### 1. Install the single-file shader
Copy `w_speed_slowmo.filter.shadertastic` directly into your Shadertastic custom **Effects directory** and restart OBS.

### 2. Apply to your Webcam only
- Right-click your **Webcam** source -> **Filters** -> `+` -> **Shadertastic** -> select **`[CapCut] W Speed Slow-Mo`**.
- Hide (eye icon) the filter initially.

### 3. *(Optional)* Make the text live-editable
1. Add a **Text (GDI+)** (Windows) or **Text (FreeType 2)** source to your scene, type whatever you want (e.g. `*W SPEED*`, `*W CHAT*`, `*CLUTCH*`), pick a bold italic font, and **hide it** (eye icon) so it doesn't show directly on the scene.
2. In your Webcam's `[CapCut] W Speed Slow-Mo` filter settings, select that Text source under **`Editable Text Source (Optional OBS Text)`** and set **`Editable Text Character Count`** to match its length.
3. Edit the OBS Text source anytime — the shader automatically adds the neon glow and typewriter animation!

### 4. Sync the `blue (slowed down)` + Typing Audio on ONE Keybind
1. Add a **Media Source** to your scene (e.g. `W Speed Audio`) pointing to `w_speed_meme_audio.mp3`.
   - Uncheck **Loop**, check **Restart playback when source becomes active**.
   - *(Optional)* In OBS **Advanced Audio Properties**, set Audio Monitoring to **Monitor and Output** to hear it in your headphones.
2. Load `w_speed_controller.lua` in OBS: **Tools -> Scripts -> `+` -> `w_speed_controller.lua`**.
   - Select your **Webcam / Target Source**, confirm the **Shadertastic Filter Name** (`[CapCut] W Speed Slow-Mo (Shadertastic)`), and select **`W Speed Audio`**.
3. Open **OBS Settings -> Hotkeys**, find **`Trigger W Speed Meme`**, and assign your keybind (e.g. `F8`).
4. Press `F8` once: your webcam drops into slow-mo with the mending heart, flickering, neon typing text, `blue (slowed down)` chorus drop + typing clacks, smoothly eases back to live webcam as the music fades out, and auto-resets ready for the next press!
