// [TikTok] Boss Edit — Sigma / Boss TikTok Cinema Filter
// Beat-synced smooth push-in zoom pulses, cinematic crushed teal/gold color grade,
// animated widescreen cinema bars, subtle chromatic beat split, film grain & flash intro.

uniform float effect_time;
uniform float bpm;
uniform bool  cinema_bars;
uniform float zoom_intensity;
uniform float contrast_grade;
uniform float grain_strength;

sampler_state linearClamp {
    Filter   = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float hash11(float p) {
    p = frac(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return frac(p);
}

float4 EffectLinear(float2 uv) {
    float t = max(effect_time, 0.0);
    float bps = max(bpm, 60.0) / 60.0;
    float beat_pos = t * bps;
    float beat_id  = floor(beat_pos);
    float beat_sub = frac(beat_pos);

    // Punchy beat impact envelope (every 2 beats hits extra hard like a CapCut velocity edit)
    float is_heavy = (fmod(beat_id, 2.0) < 0.5) ? 1.0 : 0.45;
    float beat_hit = exp(-beat_sub * 9.0) * is_heavy;
    float intro_hit = exp(-t * 6.5);

    // Smooth slow cinematic push-in + beat zoom kicks + subtle sway
    float slow_push = 1.04 + 0.09 * (0.5 - 0.5 * cos(t * 0.65));
    float zoom = slow_push + (beat_hit * 0.11 + intro_hit * 0.18) * zoom_intensity;
    float tilt = sin(t * 1.15) * 0.018 * zoom_intensity + (hash11(beat_id * 7.3) * 2.0 - 1.0) * beat_hit * 0.016 * zoom_intensity;

    float aspect = vpixel / max(upixel, 0.000001);
    float2 ortho = float2(aspect, 1.0);
    float2 d = (uv - float2(0.5, 0.5)) * ortho;
    float cs = cos(tilt);
    float sn = sin(tilt);
    float2 d_rot = float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs) / ortho;

    // Subtle vertical kick on heavy beats
    float2 shake = float2(
        (hash11(floor(t * 48.0) * 1.7 + 3.1) * 2.0 - 1.0),
        (hash11(floor(t * 48.0) * 2.3 + 9.7) * 2.0 - 1.0)
    ) * (beat_hit * 0.0045 + intro_hit * 0.009) * zoom_intensity;

    float safe_zoom = max(zoom, 1.0 + abs(tilt) * 0.8 + 0.02);
    float2 uv_cam = clamp(float2(0.5, 0.5) + d_rot / safe_zoom + shake, float2(0.0, 0.0), float2(1.0, 1.0));

    // Radial beat motion-blur + crisp chromatic split on drops
    float2 rad = uv_cam - float2(0.5, 0.5);
    float ca = (0.0018 + beat_hit * 0.0075 + intro_hit * 0.012) * saturate(zoom_intensity + 0.25);
    float blur = (beat_hit * 0.022 + intro_hit * 0.035) * zoom_intensity;

    float4 base_px = image.Sample(linearClamp, uv_cam);
    float3 rgb = float3(0.0, 0.0, 0.0);
    if (blur > 0.0015) {
        [unroll]
        for (int i = 0; i < 4; ++i) {
            float k = (float(i) / 3.0) * blur;
            rgb.r += image.Sample(linearClamp, clamp(uv_cam - rad * (k + ca), 0.0, 1.0)).r;
            rgb.g += image.Sample(linearClamp, clamp(uv_cam - rad * k,        0.0, 1.0)).g;
            rgb.b += image.Sample(linearClamp, clamp(uv_cam - rad * (k - ca), 0.0, 1.0)).b;
        }
        rgb *= 0.25;
    } else {
        rgb.r = image.Sample(linearClamp, clamp(uv_cam + rad * ca, 0.0, 1.0)).r;
        rgb.g = base_px.g;
        rgb.b = image.Sample(linearClamp, clamp(uv_cam - rad * ca, 0.0, 1.0)).b;
    }

    // Sigma / Boss cinema LUT in perceptual (sRGB) space so shadows never crush in linear light
    float3 p = pow(max(rgb, float3(0.0001, 0.0001, 0.0001)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    float luma_p = dot(p, float3(0.299, 0.587, 0.114));
    p = lerp(float3(luma_p, luma_p, luma_p), p, 0.82); // subtle film desat

    // Gentle punchy contrast around true perceptual midtone (0.5) + subtle shadow lift
    float c = lerp(1.0, max(contrast_grade, 0.5), 0.50);
    p = saturate((p - 0.5) * c + 0.5 + 0.025);

    // Subtle cool shadows / warm golden highlights without darkening the image
    float3 shadow_tint = float3(0.94, 0.98, 1.05);
    float3 hi_tint     = float3(1.06, 1.02, 0.93);
    p = saturate(p * lerp(shadow_tint, hi_tint, smoothstep(0.25, 0.80, luma_p)));

    // Light edge vignette (keeps edges bright and clearly visible)
    float2 vp = (uv - 0.5) * 2.0;
    float vig = 1.0 - saturate(dot(vp, vp) * 0.22);
    p *= (0.88 + 0.12 * vig);

    // Return to linear light + subtle beat flash + animated film grain
    rgb = pow(max(p, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2));
    rgb += float3(0.95, 0.90, 0.78) * (intro_hit * 0.24 + beat_hit * 0.07);

    float grain = (hash12(uv * float2(960.0, 540.0) + floor(t * 24.0) * 17.3) - 0.5) * grain_strength;
    rgb = saturate(rgb + grain);

    // Smooth sliding cinematic widescreen 2.39:1 letterbox bars
    if (cinema_bars) {
        float bar_anim = smoothstep(0.0, 0.35, t);
        float bar_h = 0.105 * bar_anim;
        if (uv.y < bar_h || uv.y > (1.0 - bar_h)) {
            rgb = float3(0.0, 0.0, 0.0);
        }
    }

    return float4(rgb, base_px.a);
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
