// [Face Tracking] Face Punch v3 — Face-Tracked Gloves Overlay & Face Deformation (synced to face_punch.mp4)
// Samples live 'Face Punch Video' source and anchors punches dynamically onto the tracked face landmarks.

uniform bool      fd_face_found;
uniform texture2d fd_points_tex;
uniform float     effect_time;

uniform texture2d punch_video_source;
uniform float2    punch_video_source_size;
uniform float     gloves_scale;
uniform float     gloves_y_offset;

uniform float deform_strength;
uniform float swell_strength;
uniform float blush_intensity;
uniform float shake_strength;

#define PI 3.1415926535
#define FACE_POINTS_COUNT 478.0

sampler_state linearClamp {
    Filter   = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

sampler_state pointClamp {
    Filter   = Point;
    AddressU = Clamp;
    AddressV = Clamp;
};

float hash11(float p) {
    p = frac(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return frac(p);
}

float2 getLandmarkUV(int idx) {
    return fd_points_tex.Sample(pointClamp, float2((float(idx) + 0.5) / FACE_POINTS_COUNT, 0.0)).xy;
}

// Radial outward bulge (k > 0 inflates, k < 0 pinches) in aspect-corrected space
float2 applyRadialBulge(float2 uv, float2 center, float2 ortho, float radius, float k) {
    float2 d = (uv - center) * ortho;
    float r = length(d);
    if (r < radius && r > 0.00001) {
        float w = 1.0 - r / radius;
        float smooth_w = w * w * (3.0 - 2.0 * w);
        return d * (-k * smooth_w);
    }
    return float2(0.0, 0.0);
}

// Directional pinch along an axis (squints eyes / flattens struck side)
float2 applyVerticalSquint(float2 uv, float2 center, float2 ortho, float radius, float k) {
    float2 d = (uv - center) * ortho;
    float r = length(d);
    if (r < radius && r > 0.00001) {
        float w = 1.0 - r / radius;
        float smooth_w = w * w * (3.0 - 2.0 * w);
        // k > 0 pulls sample Y farther from center -> squashes rendered eye vertically!
        return float2(d.x * (-0.12 * k * smooth_w), d.y * (k * smooth_w));
    }
    return float2(0.0, 0.0);
}

// Exact punch timestamps (s) & sides (+1.0 = Left Red glove hit, -1.0 = Right Blue glove hit) synced to face_punch.mp4 (5.37s)
void getPunchHit(int idx, out float ht, out float hside) {
    if      (idx == 0) { ht = 0.36; hside = -1.0; }
    else if (idx == 1) { ht = 0.99; hside =  1.0; }
    else if (idx == 2) { ht = 2.03; hside = -1.0; }
    else if (idx == 3) { ht = 2.97; hside = -1.0; }
    else if (idx == 4) { ht = 3.50; hside = -1.0; }
    else if (idx == 5) { ht = 4.03; hside =  1.0; }
    else               { ht = 5.23; hside =  1.0; }
}

float4 EffectLinear(float2 uv) {
    float t = fmod(max(effect_time, 0.0), 5.37);
    float aspect = vpixel / max(upixel, 0.000001);
    float2 ortho = float2(aspect, 1.0);

    // 1. Face landmark anchor points (fallback to portrait center when face not locked yet)
    float2 face_center = float2(0.50, 0.50);
    float2 nose_tip    = float2(0.50, 0.48);
    float2 eye_L       = float2(0.42, 0.42);
    float2 eye_R       = float2(0.58, 0.42);
    float2 cheek_L     = float2(0.41, 0.54);
    float2 cheek_R     = float2(0.59, 0.54);
    float  face_r      = 0.22;

    if (fd_face_found) {
        float2 fh    = getLandmarkUV(10);
        float2 chin  = getLandmarkUV(152);
        float2 lc    = getLandmarkUV(234);
        float2 rc    = getLandmarkUV(454);
        float2 mid_l = getLandmarkUV(50);
        float2 mid_r = getLandmarkUV(280);
        eye_L        = getLandmarkUV(468);
        eye_R        = getLandmarkUV(473);
        nose_tip     = getLandmarkUV(1);
        face_center  = 0.5 * (fh + chin);
        float fw     = length((rc - lc) * ortho);
        float fht    = length((chin - fh) * ortho);
        face_r       = clamp(max(fw, fht) * 0.56, 0.09, 0.44);
        cheek_L      = lerp(mid_l, lc, 0.28);
        cheek_R      = lerp(mid_r, rc, 0.28);
    }

    // 2. Accumulate exact punch impacts & cumulative face swell across all 7 punches
    float l_hits = 0.0;
    float r_hits = 0.0;
    float snap_env = 0.0;
    float impact_env = 0.0;
    float last_side = -1.0;
    float best_dt = 999.0;
    float2 total_push_ortho = float2(0.0, 0.0);
    float total_dent_l = 0.0;
    float total_dent_r = 0.0;
    float head_twist = 0.0;

    [unroll]
    for (int i = 0; i < 7; ++i) {
        float ht, hside;
        getPunchHit(i, ht, hside);
        if (t >= ht) {
            float dt = t - ht;
            float rise = saturate(dt / 0.045);
            if (hside > 0.0) l_hits += rise;
            else             r_hits += rise;

            float e_imp  = rise * exp(-dt * 4.8);
            float e_snap = rise * exp(-dt * 12.0);
            float osc    = rise * exp(-dt * 4.5) * cos(dt * 26.0);

            snap_env   = max(snap_env, e_snap);
            impact_env = max(impact_env, e_imp);
            if (dt < best_dt) {
                best_dt = dt;
                last_side = hside;
            }

            // Whip-push face away from glove on impact + elastic spring wobble
            total_push_ortho += float2(hside * 0.92, -0.35) * (0.095 * e_imp + 0.036 * osc) * deform_strength;
            if (hside > 0.0) total_dent_l += (0.28 * e_snap + 0.10 * max(osc, 0.0)) * deform_strength;
            else             total_dent_r += (0.28 * e_snap + 0.10 * max(osc, 0.0)) * deform_strength;
            head_twist += hside * (0.17 * e_imp + 0.06 * osc) * deform_strength;
        }
    }

    float l_swell = saturate(l_hits / 2.2);
    float r_swell = saturate(r_hits / 2.2);
    float any_hit = saturate(l_hits + r_hits);

    // 3. Camera Impact Shake + Subtle Punch Zoom
    float shake_tick = floor(t * 50.0);
    float2 shake_dir = float2(
        hash11(shake_tick * 13.7 + 1.9) * 2.0 - 1.0,
        hash11(shake_tick * 29.1 + 4.3) * 2.0 - 1.0
    );
    float2 cam_shake = shake_dir * snap_env * 0.015 * shake_strength
                     + float2(last_side * 0.014, -0.010) * impact_env * deform_strength * 0.45;
    float cam_zoom = 1.0 + snap_env * 0.065 * deform_strength;
    float2 uv_cam = face_center + (uv - face_center) / cam_zoom + cam_shake;

    // 4. Face Warp Field (swollen cheeks, squinty beaten eye vs wide shocked eye, impact dent & head twist)
    float2 warp_ortho = float2(0.0, 0.0);

    // Persistent puffed cheeks + slightly droopy jaw swell (matches reference video)
    float k_swell = 0.27 * swell_strength;
    warp_ortho += applyRadialBulge(uv_cam, cheek_L, ortho, face_r * 0.66, k_swell * l_swell);
    warp_ortho += applyRadialBulge(uv_cam, cheek_R, ortho, face_r * 0.66, k_swell * r_swell);
    float2 jaw_mid = 0.5 * (cheek_L + cheek_R) + float2(0.0, face_r * 0.16);
    warp_ortho += applyRadialBulge(uv_cam, jaw_mid, ortho, face_r * 0.52, k_swell * 0.50 * saturate((l_hits + r_hits) / 4.0));

    // Asymmetric eye squint / bulge (matches frames 00:01..00:05!)
    float asym_l = l_swell * 0.55 - r_swell * 0.22 + total_dent_l * 0.65;
    float asym_r = r_swell * 0.55 - l_swell * 0.22 + total_dent_r * 0.65;
    warp_ortho += applyVerticalSquint(uv_cam, eye_L, ortho, face_r * 0.40, clamp(asym_l, -0.35, 0.95) * swell_strength);
    warp_ortho += applyVerticalSquint(uv_cam, eye_R, ortho, face_r * 0.40, clamp(asym_r, -0.35, 0.95) * swell_strength);

    // Active sideways slap push + localized impact dent
    float2 push_d = (uv_cam - face_center) * ortho;
    float push_w = saturate(1.0 - length(push_d) / (face_r * 1.35));
    push_w = push_w * push_w;
    warp_ortho -= total_push_ortho * push_w;

    if (total_dent_l > 0.001) {
        float2 dlv = (uv_cam - cheek_L) * ortho;
        float w = saturate(1.0 - length(dlv) / (face_r * 0.72));
        warp_ortho += dlv * (total_dent_l * w * w);
    }
    if (total_dent_r > 0.001) {
        float2 drv = (uv_cam - cheek_R) * ortho;
        float w = saturate(1.0 - length(drv) / (face_r * 0.72));
        warp_ortho += drv * (total_dent_r * w * w);
    }

    // Whole-head whip twist around nose tip on impact
    float2 head_d = (uv_cam - nose_tip) * ortho;
    float head_w = saturate(1.0 - length(head_d) / (face_r * 1.45));
    head_w = head_w * head_w;
    float twist_ang = head_twist * head_w;
    float cs_t = cos(twist_ang);
    float sn_t = sin(twist_ang);
    float2 twisted_head = float2(head_d.x * cs_t - head_d.y * sn_t, head_d.x * sn_t + head_d.y * cs_t);
    warp_ortho += (twisted_head - head_d) * 0.70;

    float2 final_uv = clamp(uv_cam + warp_ortho / ortho, float2(0.0, 0.0), float2(1.0, 1.0));

    // Sample warped camera with brief RGB punch split on impact
    float ca = snap_env * 0.009 * deform_strength;
    float2 rad = final_uv - face_center;
    float4 base_px = image.Sample(linearClamp, final_uv);
    float3 cam_rgb = base_px.rgb;
    if (ca > 0.0005) {
        cam_rgb.r = image.Sample(linearClamp, clamp(final_uv + rad * ca, 0.0, 1.0)).r;
        cam_rgb.b = image.Sample(linearClamp, clamp(final_uv - rad * ca, 0.0, 1.0)).b;
    }

    // 5. Warm Pink / Rosy Bruised Blush on Swollen Cheeks (progressive with hits)
    float dl = length((uv - cheek_L) * ortho) / max(face_r * 0.44, 0.02);
    float dr = length((uv - cheek_R) * ortho) / max(face_r * 0.44, 0.02);
    float blush_l = exp(-dl * dl * 2.5) * (0.65 * l_swell + total_dent_l * 0.65);
    float blush_r = exp(-dr * dr * 2.5) * (0.65 * r_swell + total_dent_r * 0.65);
    float blush_mask = saturate((blush_l + blush_r) * blush_intensity * any_hit);
    float3 blush_tint = float3(1.0, 0.16, 0.24);
    float3 out_rgb = lerp(cam_rgb, cam_rgb * float3(1.16, 0.54, 0.58) + blush_tint * 0.22, blush_mask * 0.58);

    // 6. Face-Tracked Real Greenscreen Gloves Composite
    if (punch_video_source_size.x > 1.0 && punch_video_source_size.y > 1.0) {
        float vid_h = clamp(face_r * 4.0 * max(gloves_scale, 0.25), 0.50, 1.60);
        float vid_aspect = punch_video_source_size.x / punch_video_source_size.y;
        float vid_w = vid_h * vid_aspect;
        float2 target_pt = lerp(face_center, nose_tip, 0.45) + float2(0.0, gloves_y_offset);
        float2 delta_ortho = (uv - target_pt) * ortho;
        float2 v_uv = float2(0.48, 0.34) + float2(delta_ortho.x / vid_w, delta_ortho.y / vid_h);

        if (v_uv.x >= 0.002 && v_uv.x <= 0.998 && v_uv.y >= 0.002 && v_uv.y <= 0.998) {
            float4 pv = punch_video_source.Sample(linearClamp, v_uv);
            float rb_max = max(pv.r, pv.b);
            float g_excess = pv.g - rb_max;
            float key_a = pv.a * (1.0 - smoothstep(0.08, 0.24, g_excess));
            if (key_a > 0.005) {
                float3 g_rgb = pv.rgb;
                g_rgb.g = min(g_rgb.g, rb_max + 0.03);
                out_rgb = lerp(out_rgb, g_rgb, saturate(key_a));
            }
        }
    }

    return float4(saturate(out_rgb), base_px.a);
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
