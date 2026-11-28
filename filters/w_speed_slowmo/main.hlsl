// [CapCut] W Speed Slow-Mo (Shadertastic Filter v2)
// Multi-step pipeline (7 steps):
//   Steps 0..5: 6 x (2x2 quadrant) rolling video frame buffers = 24 real live slow-motion frames.
//               Automatically resets from t = 0 every time the filter is toggled ON via OBS hotkey.
//   Step 6:     Frame-blended slow-motion video, opening vertical motion blur, warm desaturated
//               sepia grade, CapCut flickering/vignette, Apple mending heart with opening echo
//               pulse, editable neon typing text (bundled '*W SPEED*' OR any live OBS Text source),
//               and smooth cinematic outro transition back to live webcam.

uniform float effect_time;

uniform texture2d prev_buf0;
uniform texture2d prev_buf1;
uniform texture2d prev_buf2;
uniform texture2d prev_buf3;
uniform texture2d prev_buf4;
uniform texture2d prev_buf5;

uniform texture2d heart_tex;
uniform float2    heart_tex_size;
uniform texture2d text_tex;
uniform float2    text_tex_size;
uniform texture2d custom_text_source;
uniform float2    custom_text_source_size;

// Slow-Motion & Smooth Outro
uniform float slowmo_speed;
uniform float capture_fps;
uniform float slowmo_blend;
uniform float effect_duration;
uniform float outro_duration;

// CapCut Grade & Flickering
uniform float intro_blur;
uniform float zoom_amount;
uniform float desaturation;
uniform float sepia_tint;
uniform float contrast;
uniform float vignette_strength;
uniform float flicker_intensity;
uniform float flicker_speed;

// Mending Heart Emoji
uniform bool  show_heart;
uniform float heart_size;
uniform float heart_y;
uniform float heart_echo_pulse;
uniform float heart_breathe;

// Typing Text & Neon Glow
uniform bool   show_text;
uniform float4 text_color;
uniform bool   tint_custom_text;
uniform float  text_glow;
uniform float  text_size;
uniform float  text_y;
uniform float  typing_delay;
uniform float  typing_speed;
uniform float  custom_text_chars;
uniform bool   show_cursor;
//----------------------------------------------------------------------------------------------------------------------

#define PI 3.1415926535
#define MAX_SLOTS 24
#define TEXT_SLANT_UV 0.0525
//----------------------------------------------------------------------------------------------------------------------

sampler_state textureSampler {
    Filter    = Linear;
    AddressU  = Clamp;
    AddressV  = Clamp;
};
sampler_state pointsSampler {
    Filter    = Point;
    AddressU  = Clamp;
    AddressV  = Clamp;
};
//----------------------------------------------------------------------------------------------------------------------
// Utilities
//----------------------------------------------------------------------------------------------------------------------

float hash11(float p) {
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

float hash12(float2 p) {
    float3 p3 = fract(float3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Exact character end U coordinates for bundled Google Sans Bold Italic w_speed_text.png (*W SPEED*, 9 chars)
float getBundledTypingCutoff(int typed_chars) {
    if (typed_chars <= 0) return 0.1380;
    if (typed_chars == 1) return 0.2031; // *
    if (typed_chars == 2) return 0.3311; // W
    if (typed_chars == 3) return 0.3730; // space
    if (typed_chars == 4) return 0.4541; // S
    if (typed_chars == 5) return 0.5371; // P
    if (typed_chars == 6) return 0.6182; // E
    if (typed_chars == 7) return 0.6992; // E
    if (typed_chars == 8) return 0.7979; // D
    return 1.0000;                       // * (complete)
}

float getBundledTypingEndVisible(int typed_chars) {
    if (typed_chars <= 0) return 0.1416;
    if (typed_chars == 1) return 0.2031;
    if (typed_chars == 2) return 0.3311;
    if (typed_chars == 3) return 0.3730;
    if (typed_chars == 4) return 0.4541;
    if (typed_chars == 5) return 0.5371;
    if (typed_chars == 6) return 0.6182;
    if (typed_chars == 7) return 0.6992;
    if (typed_chars == 8) return 0.7979;
    return 0.8730;
}

// Smooth envelope: 1.0 during active phase, smoothly eases to 0.0 during outro_duration
float computeEffectStrength(float t) {
    if (effect_duration <= 0.01) {
        return 1.0;
    }
    if (t <= effect_duration) {
        return 1.0;
    }
    if (outro_duration <= 0.01) {
        return 0.0;
    }
    float out_p = clamp((t - effect_duration) / outro_duration, 0.0, 1.0);
    return 1.0 - smoothstep(0.0, 1.0, out_p);
}
//----------------------------------------------------------------------------------------------------------------------
// 24-Frame Live Slow-Motion Ring Buffer (6 x 2x2 Quadrant Atlases)
//----------------------------------------------------------------------------------------------------------------------

float4 updateBufferStep(float2 uv, int buf_idx) {
    int qx = (uv.x >= 0.5) ? 1 : 0;
    int qy = (uv.y >= 0.5) ? 1 : 0;
    int my_slot = buf_idx * 4 + (qy * 2 + qx);

    int write_slot = int(floor(max(effect_time, 0.0) * max(capture_fps, 1.0)));

    float2 q_origin = float2(float(qx) * 0.5, float(qy) * 0.5);
    float2 pad = float2(upixel * 1.5, vpixel * 1.5);
    float2 q_min = q_origin + pad;
    float2 q_max = q_origin + float2(0.5, 0.5) - pad;
    float2 src_uv = clamp((uv - q_min) / max(q_max - q_min, float2(0.0001, 0.0001)), float2(0.0, 0.0), float2(1.0, 1.0));

    float4 live_px = image.Sample(textureSampler, src_uv);
    float4 prev_px = prev_buf5.Sample(pointsSampler, uv);
    if (buf_idx == 0) {
        prev_px = prev_buf0.Sample(pointsSampler, uv);
    }
    else if (buf_idx == 1) {
        prev_px = prev_buf1.Sample(pointsSampler, uv);
    }
    else if (buf_idx == 2) {
        prev_px = prev_buf2.Sample(pointsSampler, uv);
    }
    else if (buf_idx == 3) {
        prev_px = prev_buf3.Sample(pointsSampler, uv);
    }
    else if (buf_idx == 4) {
        prev_px = prev_buf4.Sample(pointsSampler, uv);
    }

    if (frame_index < 2 || write_slot <= my_slot) {
        return live_px;
    }
    return prev_px;
}

float4 sampleBufferSlot(int slot, float2 sample_uv) {
    float s_f = clamp(float(slot), 0.0, float(MAX_SLOTS - 1));
    int buf_idx = int(floor(s_f * 0.25));
    float q_f = s_f - float(buf_idx) * 4.0;
    float qy = floor(q_f * 0.5);
    float qx = q_f - qy * 2.0;

    float2 q_origin = float2(qx * 0.5, qy * 0.5);
    float2 pad = float2(upixel * 1.5, vpixel * 1.5);
    float2 q_min = q_origin + pad;
    float2 q_max = q_origin + float2(0.5, 0.5) - pad;
    float2 atlas_uv = lerp(q_min, q_max, clamp(sample_uv, float2(0.0, 0.0), float2(1.0, 1.0)));

    float4 px = prev_buf5.Sample(textureSampler, atlas_uv);
    if (buf_idx == 0) {
        px = prev_buf0.Sample(textureSampler, atlas_uv);
    }
    else if (buf_idx == 1) {
        px = prev_buf1.Sample(textureSampler, atlas_uv);
    }
    else if (buf_idx == 2) {
        px = prev_buf2.Sample(textureSampler, atlas_uv);
    }
    else if (buf_idx == 3) {
        px = prev_buf3.Sample(textureSampler, atlas_uv);
    }
    else if (buf_idx == 4) {
        px = prev_buf4.Sample(textureSampler, atlas_uv);
    }
    return px;
}

float4 sampleSlowmoVideo(float2 sample_uv, float t, float strength) {
    float4 live_px = image.Sample(textureSampler, sample_uv);
    if (slowmo_speed >= 0.99 || frame_index < 2 || strength <= 0.001) {
        return live_px;
    }
    float read_pos = clamp(t * max(capture_fps, 1.0) * clamp(slowmo_speed, 0.05, 1.0), 0.0, float(MAX_SLOTS - 1));
    int idx0 = int(floor(read_pos));
    int idx1 = min(idx0 + 1, MAX_SLOTS - 1);
    float f = fract(read_pos);
    float w = lerp(step(0.5, f), f, clamp(slowmo_blend, 0.0, 1.0));

    float4 px0 = sampleBufferSlot(idx0, sample_uv);
    float4 px1 = sampleBufferSlot(idx1, sample_uv);
    float4 slowmo_px = lerp(px0, px1, w);

    // Smoothly dissolve from slow-motion buffer back to live webcam during outro
    return lerp(live_px, slowmo_px, strength);
}
//----------------------------------------------------------------------------------------------------------------------
// Overlays: Apple Mending Heart + Editable/Bundled Neon Typing Text
//----------------------------------------------------------------------------------------------------------------------

float4 sampleHeartOverlay(float2 uv, float2 center_uv, float height_frac, float scale_mult, float aspect) {
    float tex_aspect = max(heart_tex_size.x, 1.0) / max(heart_tex_size.y, 1.0);
    float h = max(height_frac * scale_mult, 0.001);
    float w = h * tex_aspect / max(aspect, 0.001);

    float2 local_uv = (uv - center_uv) / float2(w, h) + 0.5;
    float inside = step(0.0, local_uv.x) * step(local_uv.x, 1.0) * step(0.0, local_uv.y) * step(local_uv.y, 1.0);
    float4 s = heart_tex.Sample(textureSampler, clamp(local_uv, float2(0.0, 0.0), float2(1.0, 1.0)));
    return s * inside;
}

float3 compositeHeartOverlay(float3 bg_rgb, float2 uv, float t, float aspect, float strength) {
    if (!show_heart || strength <= 0.001) {
        return bg_rgb;
    }

    float2 heart_center = float2(0.5, heart_y);
    float3 out_rgb = bg_rgb;

    // 1. Opening expanding translucent echo/ghost heart pulse (matches 0:15 in reference clip)
    if (heart_echo_pulse > 0.001 && t < 0.52) {
        float echo_p = clamp((t - 0.02) / 0.48, 0.0, 1.0);
        float echo_ease = 1.0 - pow(max(1.0 - echo_p, 0.0001), 2.4);
        float echo_scale = lerp(1.05, 2.35, echo_ease);
        float echo_alpha = (1.0 - echo_p) * (1.0 - echo_p) * 0.55 * heart_echo_pulse * smoothstep(0.0, 0.06, t) * strength;

        if (echo_alpha > 0.001) {
            float4 echo_px = sampleHeartOverlay(uv, heart_center, heart_size, echo_scale, aspect);
            float2 d_h = (uv - heart_center) * float2(aspect, 1.0);
            float r_h = length(d_h) / max(heart_size * echo_scale * 0.65, 0.01);
            float red_glow = exp(-r_h * r_h * 1.4) * echo_alpha * 0.45;
            out_rgb = clamp(out_rgb + float3(0.95, 0.14, 0.10) * red_glow, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));
            out_rgb = lerp(out_rgb, echo_px.rgb, clamp(echo_px.a * echo_alpha, 0.0, 1.0));
        }
    }

    // 2. Main Apple mending heart (opening vertical streak + pop-in + heartbeat + smooth outro)
    float intro_in = smoothstep(0.0, 0.16, t) * strength;
    float intro_pop = lerp(1.22, 1.0, smoothstep(0.0, 0.22, t));
    float outro_scale = lerp(0.88, 1.0, strength);
    float pulse = 1.0 + heart_breathe * sin(t * 4.2) * smoothstep(0.25, 0.60, t);
    float final_scale = intro_pop * pulse * outro_scale;

    float2 d_s = (uv - (heart_center + float2(0.0, 0.012))) * float2(aspect, 1.0);
    float r_s = length(d_s) / max(heart_size * final_scale * 0.58, 0.01);
    float shadow = exp(-r_s * r_s * 1.8) * 0.42 * intro_in;
    out_rgb *= (1.0 - shadow);

    float blur_t = (1.0 - smoothstep(0.0, 0.14, t)) * intro_blur;
    float4 heart_px;
    if (blur_t > 0.01) {
        float dy = 0.045 * blur_t;
        heart_px  = sampleHeartOverlay(uv + float2(0.0, -2.0 * dy), heart_center, heart_size, final_scale * 1.15, aspect) * 0.12;
        heart_px += sampleHeartOverlay(uv + float2(0.0, -1.0 * dy), heart_center, heart_size, final_scale * 1.15, aspect) * 0.22;
        heart_px += sampleHeartOverlay(uv,                         heart_center, heart_size, final_scale * 1.15, aspect) * 0.32;
        heart_px += sampleHeartOverlay(uv + float2(0.0,  1.0 * dy), heart_center, heart_size, final_scale * 1.15, aspect) * 0.22;
        heart_px += sampleHeartOverlay(uv + float2(0.0,  2.0 * dy), heart_center, heart_size, final_scale * 1.15, aspect) * 0.12;
    }
    else {
        heart_px = sampleHeartOverlay(uv, heart_center, heart_size, final_scale, aspect);
    }

    float h_alpha = clamp(heart_px.a * smoothstep(0.0, 0.09, t) * strength, 0.0, 1.0);
    out_rgb = lerp(out_rgb, heart_px.rgb, h_alpha);
    return out_rgb;
}

float sampleCustomTextAlpha(float2 local_uv) {
    float ins = step(0.0, local_uv.x) * step(local_uv.x, 1.0) * step(0.0, local_uv.y) * step(local_uv.y, 1.0);
    return custom_text_source.Sample(textureSampler, clamp(local_uv, float2(0.0, 0.0), float2(1.0, 1.0))).a * ins;
}

float3 compositeTypingTextOverlay(float3 bg_rgb, float2 uv, float t, float aspect, float flicker_mod, float strength) {
    if (!show_text || strength <= 0.001) {
        return bg_rgb;
    }

    float t_type = t - typing_delay;
    if (t_type < 0.0) {
        return bg_rgb;
    }

    bool use_live_source = (custom_text_source_size.x > 1.0 && custom_text_source_size.y > 1.0);

    float2 active_sz = use_live_source ? custom_text_source_size : text_tex_size;
    float tex_aspect = max(active_sz.x, 1.0) / max(active_sz.y, 1.0);

    float outro_scale = lerp(0.92, 1.0, strength);
    float w = clamp(text_size * outro_scale, 0.10, 1.35);
    float h = (w * max(aspect, 0.001)) / max(tex_aspect, 0.001);
    // Prevent very narrow short custom words from becoming taller than 24% of frame height
    float max_h = 0.24 * outro_scale;
    if (use_live_source && h > max_h) {
        w *= (max_h / h);
        h = max_h;
    }

    float2 text_center = float2(0.5, text_y);
    float2 local_uv = (uv - text_center) / float2(w, h) + 0.5;

    if (local_uv.x < -0.18 || local_uv.x > 1.18 || local_uv.y < -0.55 || local_uv.y > 1.55) {
        return bg_rgb;
    }

    float inside = step(0.0, local_uv.x) * step(local_uv.x, 1.0) * step(0.0, local_uv.y) * step(local_uv.y, 1.0);

    float glyph_mask = 0.0;
    float glow_mask  = 0.0;
    float3 custom_src_rgb = text_color.rgb;

    if (use_live_source) {
        // Sample live editable OBS Text source + compute 12-tap GPU radial neon outer bloom
        float4 src_px = custom_text_source.Sample(textureSampler, clamp(local_uv, float2(0.0, 0.0), float2(1.0, 1.0))) * inside;
        glyph_mask = clamp(src_px.a, 0.0, 1.0);
        custom_src_rgb = src_px.rgb;

        float2 r_in  = float2(0.018 / max(tex_aspect * 0.35, 0.35), 0.085);
        float2 r_out = float2(0.044 / max(tex_aspect * 0.35, 0.35), 0.210);

        float g_sum = glyph_mask * 0.35;
        // Inner ring (4 taps)
        g_sum += sampleCustomTextAlpha(local_uv + float2( r_in.x,  0.0))    * 0.14;
        g_sum += sampleCustomTextAlpha(local_uv + float2(-r_in.x,  0.0))    * 0.14;
        g_sum += sampleCustomTextAlpha(local_uv + float2( 0.0,     r_in.y)) * 0.14;
        g_sum += sampleCustomTextAlpha(local_uv + float2( 0.0,    -r_in.y)) * 0.14;
        // Outer ring (8 taps)
        g_sum += sampleCustomTextAlpha(local_uv + float2( r_out.x,  0.0))            * 0.10;
        g_sum += sampleCustomTextAlpha(local_uv + float2(-r_out.x,  0.0))            * 0.10;
        g_sum += sampleCustomTextAlpha(local_uv + float2( 0.0,      r_out.y))        * 0.10;
        g_sum += sampleCustomTextAlpha(local_uv + float2( 0.0,     -r_out.y))        * 0.10;
        g_sum += sampleCustomTextAlpha(local_uv + float2( r_out.x,  r_out.y) * 0.72) * 0.08;
        g_sum += sampleCustomTextAlpha(local_uv + float2(-r_out.x,  r_out.y) * 0.72) * 0.08;
        g_sum += sampleCustomTextAlpha(local_uv + float2( r_out.x, -r_out.y) * 0.72) * 0.08;
        g_sum += sampleCustomTextAlpha(local_uv + float2(-r_out.x, -r_out.y) * 0.72) * 0.08;

        glow_mask = clamp(g_sum, 0.0, 1.0);
    }
    else {
        // Bundled high-res *W SPEED* sprite (R = crisp glyph, G = pre-baked multi-radius glow)
        float4 txt_sample = text_tex.Sample(textureSampler, clamp(local_uv, float2(0.0, 0.0), float2(1.0, 1.0))) * inside;
        glyph_mask = srgb_linear_to_nonlinear_channel(clamp(txt_sample.r, 0.0, 1.0));
        glow_mask  = srgb_linear_to_nonlinear_channel(clamp(txt_sample.g, 0.0, 1.0));
    }

    // Character-by-character typewriter reveal
    float total_chars = use_live_source ? max(floor(custom_text_chars + 0.5), 1.0) : 9.0;
    float slant_u = use_live_source ? local_uv.x : (local_uv.x + (local_uv.y - 0.5) * TEXT_SLANT_UV);

    float reveal_mask = 1.0;
    float key_flash = 0.0;
    float cursor_mask = 0.0;

    if (typing_speed > 0.05) {
        float char_progress = t_type * typing_speed;
        int typed_chars = int(floor(char_progress)) + 1;
        float char_age = fract(char_progress);

        float cutoff;
        float prev_cutoff;
        float cursor_u;

        if (use_live_source) {
            cutoff      = (float(typed_chars) >= total_chars) ? 1.25 : clamp(float(typed_chars) / total_chars, 0.0, 1.0);
            prev_cutoff = clamp(float(max(typed_chars - 1, 0)) / total_chars, 0.0, 1.0);
            cursor_u    = clamp(float(min(typed_chars, int(total_chars))) / total_chars, 0.0, 1.0) + 0.015;
        }
        else {
            cutoff      = getBundledTypingCutoff(typed_chars);
            prev_cutoff = getBundledTypingCutoff(typed_chars - 1);
            cursor_u    = getBundledTypingEndVisible(min(typed_chars, 9)) + 0.010;
        }

        reveal_mask = smoothstep(cutoff + 0.005, cutoff - 0.005, slant_u);

        if (float(typed_chars) <= total_chars) {
            float in_newest = smoothstep(prev_cutoff - 0.005, prev_cutoff + 0.005, slant_u) * reveal_mask;
            key_flash = in_newest * exp(-char_age * 5.5) * 0.65;
        }

        if (show_cursor) {
            float done_time = total_chars / max(typing_speed, 0.1);
            float cursor_vis = (t_type < done_time + 0.28) ? 1.0 : 0.0;
            float cursor_blink = (t_type < done_time) ? 1.0 : step(0.45, fract(t_type * 3.0));
            float dx_c = abs(slant_u - cursor_u);
            float y_lo = use_live_source ? 0.12 : 0.24;
            float y_hi = use_live_source ? 0.88 : 0.76;
            float in_y = smoothstep(y_lo, y_lo + 0.03, local_uv.y) * smoothstep(y_hi, y_hi - 0.03, local_uv.y);
            cursor_mask = smoothstep(0.008, 0.002, dx_c) * in_y * cursor_vis * cursor_blink;
        }
    }
    else {
        reveal_mask = smoothstep(0.0, 0.08, t_type);
    }

    float g_vis = glyph_mask * reveal_mask * strength;
    float b_vis = glow_mask  * reveal_mask * strength;
    float c_vis = cursor_mask * strength;

    float3 neon_col = (use_live_source && !tint_custom_text) ? custom_src_rgb : text_color.rgb;
    float3 core_col = lerp(neon_col, float3(0.88, 1.0, 0.90), 0.24 + key_flash * 0.65);

    float3 out_rgb = bg_rgb;
    out_rgb *= (1.0 - b_vis * 0.35);

    float glow_energy = (b_vis * text_glow * 0.95 + c_vis * 0.45) * flicker_mod;
    out_rgb = clamp(out_rgb + neon_col * glow_energy, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));

    float fill_alpha = clamp(max(g_vis, c_vis), 0.0, 1.0);
    out_rgb = lerp(out_rgb, clamp(core_col * (1.0 + key_flash * 0.5), float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)), fill_alpha);

    return out_rgb;
}
//----------------------------------------------------------------------------------------------------------------------
// Final Step (Step 6)
//----------------------------------------------------------------------------------------------------------------------

float4 renderFinalStep(float2 uv) {
    float t = max(effect_time, 0.0);
    float4 passthrough_px = image.Sample(textureSampler, uv);

    float strength = computeEffectStrength(t);
    if (strength <= 0.0005) {
        return passthrough_px;
    }

    float aspect = vpixel / upixel;

    // Smooth CapCut slow-mo zoom-in, gracefully easing back to 1.0x during outro
    float zoom_prog = smoothstep(0.0, 2.5, t);
    float current_zoom = zoom_amount * (0.30 + 0.70 * zoom_prog) * strength;
    float2 cam_uv = (uv - 0.5) * (1.0 - current_zoom) + 0.5;

    // Opening 2-4 frame vertical directional motion blur punch (matches 0:15 transition IN)
    float blur_amt = (1.0 - smoothstep(0.0, 0.14, t)) * intro_blur * strength;
    float4 vid_px;
    if (blur_amt > 0.01) {
        float dy = 0.032 * blur_amt;
        vid_px  = sampleSlowmoVideo(cam_uv + float2(0.0, -2.0 * dy), t, strength) * 0.12;
        vid_px += sampleSlowmoVideo(cam_uv + float2(0.0, -1.0 * dy), t, strength) * 0.22;
        vid_px += sampleSlowmoVideo(cam_uv,                         t, strength) * 0.32;
        vid_px += sampleSlowmoVideo(cam_uv + float2(0.0,  1.0 * dy), t, strength) * 0.22;
        vid_px += sampleSlowmoVideo(cam_uv + float2(0.0,  2.0 * dy), t, strength) * 0.12;
    }
    else {
        vid_px = sampleSlowmoVideo(cam_uv, t, strength);
    }

    float3 rgb = vid_px.rgb;

    // Cinematic desaturated warm sepia/taupe color grade in perceptual space (avoids linear-space darkening)
    float3 p = pow(max(rgb, float3(0.0001, 0.0001, 0.0001)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    float luma_p = dot(p, float3(0.299, 0.587, 0.114));
    float3 desat_p = lerp(p, float3(luma_p, luma_p, luma_p), clamp(desaturation * strength, 0.0, 1.0));

    float3 sepia_p = clamp(float3(
        luma_p * 1.07 + 0.02,
        luma_p * 1.00 + 0.01,
        luma_p * 0.90 + 0.005
    ), float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));
    p = lerp(desat_p, sepia_p, clamp(sepia_tint * strength, 0.0, 1.0));

    // Gentle perceptual contrast easing cleanly back to 1.0 during outro (+ subtle brightness lift)
    float cur_contrast = lerp(1.0, lerp(1.0, contrast, 0.55), strength);
    p = clamp((p - 0.5) * cur_contrast + 0.5 + 0.02 * strength, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));

    // Soft light edge vignette
    float active_vig = vignette_strength * strength;
    if (active_vig > 0.001) {
        float2 v_pos = (uv - 0.5) * float2(1.08, 1.08);
        float v_dist = length(v_pos);
        float vig = 1.0 - smoothstep(0.42, 1.02, v_dist) * active_vig * 0.52;
        p *= vig;
    }

    rgb = pow(max(p, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2));

    // CapCut flickering / subtle strobe & exposure pulses (balanced so it never dips too dark)
    float flicker_mod = 1.0;
    float active_flicker = flicker_intensity * strength;
    if (active_flicker > 0.001) {
        float tick = floor(t * flicker_speed);
        float rnd_tick = hash11(tick * 13.7 + rand_seed * 91.3);
        float wave = sin(t * flicker_speed * 2.0 * PI) * 0.5 + 0.5;
        float strobe_dip = (rnd_tick < 0.20) ? -0.14 : ((rnd_tick > 0.80) ? 0.18 : 0.0);
        float exp_mult = 1.0 + active_flicker * ((wave - 0.5) * 0.18 + strobe_dip);
        exp_mult += active_flicker * 0.18 * exp(-t * 14.0);
        rgb = clamp(rgb * exp_mult, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));

        float grain = (hash12(uv * 320.0 + float2(tick * 17.1, tick * 29.3)) - 0.5) * 0.05 * active_flicker;
        rgb = clamp(rgb + grain, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));

        flicker_mod = clamp(0.90 + 0.20 * wave, 0.80, 1.20);
    }

    // Composite Apple Mending Heart + Editable/Bundled Neon Typing Text
    rgb = compositeHeartOverlay(rgb, uv, t, aspect, strength);
    rgb = compositeTypingTextOverlay(rgb, uv, t, aspect, flicker_mod, strength);

    return float4(clamp(rgb, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)), vid_px.a);
}
//----------------------------------------------------------------------------------------------------------------------

float4 EffectLinear(float2 uv) {
    float4 res;
    if (current_step < 6) {
        res = updateBufferStep(uv, current_step);
    }
    else {
        res = renderFinalStep(uv);
    }
    return res;
}
//----------------------------------------------------------------------------------------------------------------------

struct VertData {
    float2 uv  : TEXCOORD0;
    float4 pos : POSITION;
};

struct FragData {
    float2 uv  : TEXCOORD0;
};

VertData VSDefault(VertData v_in) {
    VertData vert_out;
    vert_out.uv  = v_in.uv;
    vert_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
    return vert_out;
}

float4 PSEffect(FragData f_in) : TARGET {
    return EffectLinear(f_in.uv);
}

technique Draw {
    pass {
        vertex_shader = VSDefault(v_in);
        pixel_shader  = PSEffect(f_in);
    }
}
