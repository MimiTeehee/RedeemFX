// [Phonk] Phonk Edit (Freeze-Frame + B&W + Beat-Synced Radial Blur/Zoom/Shake + 9:16 Bars + 10 Color Skulls + Top Text)
// Inspired by LuigiLoeck/Phonk-Edit-Mod.
//
// 2-Step Pipeline:
//   Step 0: Freeze-frame latch in prev_frame (holds the exact frame from effect_time == 0 while active).
//   Step 1: Beat-synced zoom, 16-tap radial zoom blur, B&W high-contrast phonk grade,
//           violent escalating screen shake, top editable meme text, full-color pulsing skull overlay,
//           and crisp 9:16 vertical Shorts black pillarbox bars.

uniform float effect_time;
uniform texture2d prev_frame;
uniform texture2d skulls_tex;
uniform texture2d custom_text_source;
uniform float2 custom_text_source_size;

// Freeze & Beat Sync
uniform bool  freeze_frame;
uniform float effect_duration;
uniform float beat_bpm;

// Visual Effects
uniform float grayscale_intensity;
uniform float contrast_punch;
uniform float zoom_strength;
uniform float blur_strength;
uniform float shake_strength;
uniform bool  mobile_bars;

// Skull & Text Overlays
uniform bool  show_skull;
uniform int   skull_index;
uniform float skull_size;
uniform float skull_y;
uniform bool  show_text;
uniform float text_scale;
uniform float text_y;

sampler_state linearClamp {
    Filter   = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

float hash11(float p) {
    p = frac(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return frac(p);
}

// Step 0: Capture and hold the exact trigger frame in prev_frame
float4 Step0_FreezeLatch(float2 uv) {
    float4 live_px = image.Sample(linearClamp, uv);
    if (!freeze_frame || effect_time < 0.045) {
        return live_px;
    }
    float4 held_px = prev_frame.Sample(linearClamp, uv);
    if (held_px.a < 0.001) {
        return live_px;
    }
    return held_px;
}

// Step 1: Full Phonk Edit composite
float4 Step1_PhonkComposite(float2 uv) {
    float t = max(effect_time, 0.0);
    float dur = max(effect_duration, 0.5);
    float progress = saturate(t / dur);

    // Beat engine (matches PhonkEditModClient: cubic decay punch on every beat)
    float bps = max(beat_bpm, 30.0) / 60.0;
    float beat_phase = frac(t * bps);
    float beat_intensity = pow(1.0 - beat_phase, 3.0);

    // Subtle flash on the very first impact frame (0..120ms)
    float intro_flash = exp(-t * 28.0) * 0.45;

    // Beat-synced zoom (1.0 -> 1.30x)
    float zoom = 1.0 + beat_intensity * 0.28 * zoom_strength;

    // Violent camera shake (constant base + beat punch + final 15% climax escalation)
    float base_shake = 0.15;
    float beat_shake = beat_intensity * 0.25;
    if (progress > 0.85) {
        float climax = saturate((progress - 0.85) / 0.15);
        base_shake += climax * 0.35;
        beat_shake += climax * 0.25;
    }
    float shake_amp = (base_shake + beat_shake) * shake_strength * 0.022;

    // High-frequency stepped jitter (~60Hz pseudo-random per frame)
    float frame_id = floor(t * 60.0);
    float sx = (hash11(frame_id * 1.37 + 11.7) * 2.0 - 1.0) * shake_amp;
    float sy = (hash11(frame_id * 2.91 + 47.3) * 2.0 - 1.0) * shake_amp;
    float2 shake_off = float2(sx, sy);

    // Apply shake + zoom to scene UV
    float2 uv_shaken = uv + shake_off;
    float2 uv_zoomed = (uv_shaken - 0.5) / zoom + 0.5;

    // Beat-synced radial zoom blur (matches radial_blur.fsh, 16-tap unrolled loop)
    float blur_amt = saturate(beat_intensity * 0.75 * blur_strength);
    float4 scene_col = float4(0.0, 0.0, 0.0, 1.0);
    if (blur_amt > 0.01) {
        float2 dir = uv_zoomed - 0.5;
        float4 accum = float4(0.0, 0.0, 0.0, 0.0);
        const int SAMPLES = 14;
        [unroll]
        for (int i = 0; i < SAMPLES; ++i) {
            float frac_i = float(i) / float(SAMPLES);
            float sc = 1.0 - blur_amt * frac_i * 0.42;
            float2 suv = clamp(float2(0.5, 0.5) + dir * sc, float2(0.0, 0.0), float2(1.0, 1.0));
            accum += tex_interm.Sample(linearClamp, suv);
        }
        scene_col = accum / float(SAMPLES);
    } else {
        scene_col = tex_interm.Sample(linearClamp, clamp(uv_zoomed, float2(0.0, 0.0), float2(1.0, 1.0)));
    }

    // ITU-R BT.709 Grayscale + dramatic phonk contrast punch + subtle beat vignette
    float luma = dot(scene_col.rgb, float3(0.299, 0.587, 0.114));
    float3 bw = float3(luma, luma, luma);
    float3 graded = lerp(scene_col.rgb, bw, saturate(grayscale_intensity));

    // S-curve contrast punch so darks crush and highlights pop like TikTok phonk edits
    float3 contrasted = saturate((graded - 0.5) * (1.0 + contrast_punch * 0.85) + 0.5);
    contrasted = pow(max(contrasted, float3(0.0001, 0.0001, 0.0001)), float3(1.0 + contrast_punch * 0.18, 1.0 + contrast_punch * 0.18, 1.0 + contrast_punch * 0.18));

    // Dramatic dark edge vignette pulsing slightly with the beat
    float2 vpos = (uv - 0.5) * float2(1.6, 1.15);
    float vig = 1.0 - saturate(dot(vpos, vpos) * (0.48 + 0.20 * beat_intensity));
    float3 out_rgb = saturate(contrasted * vig + intro_flash);

    // Aspect ratio helper (width / height)
    float aspect = vpixel / max(upixel, 0.000001);

    // Animated 16:9 -> 9:16 pillarbox transition (holds 16:9 briefly on freeze, then glides smoothly into 9:16)
    float bar_anim = 0.0;
    if (mobile_bars) {
        float p_bar = saturate((t - 0.06) / 0.44);
        bar_anim = 1.0 - pow(1.0 - p_bar, 3.0);
    }

    // Top Meme Text overlay (from OBS Text GDI+ source, shaking with screen)
    if (show_text && custom_text_source_size.x > 2.0 && custom_text_source_size.y > 2.0) {
        float src_aspect = custom_text_source_size.x / max(custom_text_source_size.y, 1.0);
        float box_h = 0.095 * text_scale;
        float max_text_w = lerp(0.85, 0.30, bar_anim);
        float box_w = min((box_h * src_aspect) / max(aspect, 0.1), max_text_w);
        box_h = (box_w * max(aspect, 0.1)) / max(src_aspect, 0.1);

        float2 txt_center = float2(0.5, text_y) - shake_off * 0.85;
        float2 tuv = (uv - txt_center) / max(float2(box_w, box_h), float2(0.001, 0.001)) + 0.5;
        if (tuv.x >= 0.0 && tuv.x <= 1.0 && tuv.y >= 0.0 && tuv.y <= 1.0) {
            float4 tpx = custom_text_source.Sample(linearClamp, tuv);
            float2 sh_uv = clamp(tuv - float2(0.008, 0.025), float2(0.0, 0.0), float2(1.0, 1.0));
            float sh_a = custom_text_source.Sample(linearClamp, sh_uv).a * 0.85;
            out_rgb = lerp(out_rgb, float3(0.0, 0.0, 0.0), sh_a * (1.0 - tpx.a));
            out_rgb = lerp(out_rgb, tpx.rgb, saturate(tpx.a));
        }
    }

    // Full-Color Skull Overlay ON TOP of grayscale (5x2 atlas, beat-pulsing scale)
    if (show_skull) {
        float cell_f = float(skull_index - 1);
        if (skull_index <= 0) {
            float seed_bucket = floor(max(time - t, 0.0) * 0.75);
            cell_f = floor(hash11(seed_bucket * 7.31 + 3.19) * 10.0);
        }
        cell_f = clamp(floor(cell_f), 0.0, 9.0);
        float row_f = step(5.0, cell_f);
        float col_f = cell_f - row_f * 5.0;

        float skull_pop = 1.0 + beat_intensity * 0.16;
        float sh = skull_size * skull_pop;
        float sw = sh / max(aspect, 0.1);

        float2 scenter = float2(0.5, skull_y) - shake_off * 1.1;
        float2 luv = (uv - scenter) / max(float2(sw, sh), float2(0.001, 0.001)) + 0.5;

        if (luv.x >= 0.0 && luv.x <= 1.0 && luv.y >= 0.0 && luv.y <= 1.0) {
            // Inset slightly within each atlas cell to prevent bilinear bleed across neighbors
            float2 cell_uv = clamp(luv, float2(0.01, 0.01), float2(0.99, 0.99));
            float2 atlas_uv = float2((col_f + cell_uv.x) / 5.0, (row_f + cell_uv.y) / 2.0);
            float4 sk = skulls_tex.Sample(linearClamp, atlas_uv);

            // Soft drop shadow behind skull so it pops crisply off B&W background
            float2 sh_luv = luv - float2(0.025, 0.035);
            if (sh_luv.x >= 0.0 && sh_luv.x <= 1.0 && sh_luv.y >= 0.0 && sh_luv.y <= 1.0) {
                float2 sh_atlas = float2((col_f + clamp(sh_luv.x, 0.01, 0.99)) / 5.0, (row_f + clamp(sh_luv.y, 0.01, 0.99)) / 2.0);
                float sh_a = skulls_tex.Sample(linearClamp, sh_atlas).a * 0.60;
                out_rgb = lerp(out_rgb, float3(0.0, 0.0, 0.0), sh_a * (1.0 - sk.a));
            }
            out_rgb = lerp(out_rgb, sk.rgb, saturate(sk.a));
        }
    }

    // Animated 16:9 -> 9:16 Mobile Vertical Black Bars drawn LAST over everything
    if (bar_anim > 0.001) {
        // Target 9:16 normalized width = (9/16) / aspect
        float target_norm_w = (9.0 / 16.0) / max(aspect, 0.1);
        if (target_norm_w < 0.999) {
            float target_bar = (1.0 - target_norm_w) * 0.5;
            float bar = target_bar * bar_anim;
            float aa = max(upixel * 1.5, 0.0008);
            float left_vis  = smoothstep(bar - aa, bar + aa, uv.x);
            float right_vis = smoothstep(bar - aa, bar + aa, 1.0 - uv.x);
            out_rgb *= (left_vis * right_vis);
        }
    }

    return float4(out_rgb, 1.0);
}

float4 EffectLinear(float2 uv) {
    if (current_step == 0) {
        return Step0_FreezeLatch(uv);
    } else {
        return Step1_PhonkComposite(uv);
    }
}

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
