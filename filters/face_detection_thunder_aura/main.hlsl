// [Face Tracking] Thunder Aura (Over-the-Top Agartha / Storm God Edit v3)
// Zero halo around the person, heavy crushed contrast, violent forked background lightning,
// blazing overdrive laser eyes, and unhinged face-locked random zoom slams, Dutch tilts,
// radial zoom-blur transitions, and chromatic aberration punches!

uniform bool      fd_face_found;
uniform texture2d fd_points_tex;
uniform float     effect_time;

uniform float4 aura_color;
uniform float  bg_replace;
uniform float  contrast_boost;
uniform float  bolt_intensity;
uniform float  bolt_speed;
uniform float  rain_intensity;
uniform float  shoulder_width;

uniform float  eye_laser_intensity;
uniform float  beam_spread;
uniform float  beam_down_angle;
uniform float  zoom_chaos;
uniform float  flash_intensity;
uniform float  shake_strength;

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

// -----------------------------------------------------------------------------
// Noise, Jagged Lightning & Math Utilities
// -----------------------------------------------------------------------------

float hash11(float p) {
    p = frac(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return frac(p);
}

float hash21(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float noise1d(float x) {
    float i = floor(x);
    float f = frac(x);
    float u = f * f * (3.0 - 2.0 * f);
    return lerp(hash11(i), hash11(i + 1.0), u);
}

float noise2d(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float fbmClouds(float2 p) {
    float v = 0.0;
    float a = 0.52;
    [unroll]
    for (int i = 0; i < 5; ++i) {
        v += a * noise2d(p);
        p = float2(p.x * 1.98 - p.y * 0.36, p.x * 0.36 + p.y * 1.98) + float2(11.7, 5.3);
        a *= 0.5;
    }
    return v;
}

float jagged1d(float x) {
    float i = floor(x);
    float f = frac(x);
    return lerp(hash11(i) * 2.0 - 1.0, hash11(i + 1.0) * 2.0 - 1.0, f);
}

float boltPathOffset(float y, float seed) {
    return jagged1d(y * 4.5 + seed) * 0.125
         + jagged1d(y * 11.2 + seed * 1.7 + 17.3) * 0.052
         + jagged1d(y * 27.0 + seed * 2.3 + 43.1) * 0.019
         + jagged1d(y * 58.0 + seed * 3.1 + 91.7) * 0.007;
}

float smin(float a, float b, float k) {
    float h = saturate(0.5 + 0.5 * (b - a) / max(k, 0.0001));
    return lerp(b, a, h) - k * h * (1.0 - h);
}

float sdSegment(float2 p, float2 a, float2 b) {
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate(dot(pa, ba) / max(dot(ba, ba), 0.00001));
    return length(pa - ba * h);
}

float2 safeNormalize(float2 v) {
    float l = length(v);
    if (l < 0.0001) return float2(0.0, 1.0);
    return v / l;
}

float2 getLandmarkUV(int idx) {
    return fd_points_tex.Sample(pointClamp, float2((float(idx) + 0.5) / FACE_POINTS_COUNT, 0.0)).xy;
}

// -----------------------------------------------------------------------------
// Over-the-Top Random Zoom Slams, Dutch Tilts, Impact Punch & Shake!
// Returns mapped source UV + outputs transition impact (for radial blur & RGB split)
// -----------------------------------------------------------------------------

void computeChaosCamera(
    float2 uv,
    float2 ortho,
    float t,
    float flash,
    out float2 uv_cam,
    out float2 uv_bg,
    out float2 zoom_anchor,
    out float  slam_impact
) {
    float zc = max(zoom_chaos, 0.0);

    // Anchor zoom right onto the person's eyes so crazy close-ups always slam straight into the face!
    zoom_anchor = float2(0.5, 0.44);
    if (fd_face_found) {
        float2 eL = getLandmarkUV(468);
        float2 eR = getLandmarkUV(473);
        zoom_anchor = clamp(0.5 * (eL + eR), float2(0.22, 0.20), float2(0.78, 0.78));
    }

    // Fast chaotic cut rhythm (~1.65 cuts/sec scaled with storm speed)
    float cut_rate = 1.65 * clamp(bolt_speed, 0.5, 2.0);
    float cut_id   = floor(t * cut_rate);
    float cut_sub  = frac(t * cut_rate);

    // Snappy impact envelope on every cut (slams hard at t=0 of each cut, then settles/breathes)
    float slam_env = exp(-cut_sub * 9.5);
    float ease_in  = 1.0 - exp(-cut_sub * 14.0);
    slam_impact    = slam_env * saturate(zc);

    // Pick previous & current random shot parameters (zoom + Dutch tilt + slight framing offset)
    float r_zoom_prev = hash11(cut_id * 17.31 + 2.1);
    float r_zoom_curr = hash11((cut_id + 1.0) * 17.31 + 2.1);

    // Wild zoom range: 1.05x up to 2.25x close-up slams!
    float z_prev = 1.0 + (0.08 + r_zoom_prev * r_zoom_prev * 1.15) * zc;
    float z_curr = 1.0 + (0.08 + r_zoom_curr * r_zoom_curr * 1.15) * zc;
    // Extra overshoot punch right on the cut transition!
    float zoom = lerp(z_prev, z_curr, ease_in) + slam_env * 0.42 * zc + flash * 0.16 * zc;
    zoom = clamp(zoom, 1.0, 2.85);

    // Random Dutch-angle camera tilt (-14 deg to +14 deg) snapping on each cut
    float tilt_prev = (hash11(cut_id * 29.7 + 9.3) * 2.0 - 1.0) * 0.22 * zc;
    float tilt_curr = (hash11((cut_id + 1.0) * 29.7 + 9.3) * 2.0 - 1.0) * 0.22 * zc;
    float angle = lerp(tilt_prev, tilt_curr, ease_in) + (hash11(cut_id * 7.1) > 0.5 ? 1.0 : -1.0) * slam_env * 0.08 * zc;

    // Slight dramatic off-center framing shift per cut
    float2 pan = float2(
        (hash11((cut_id + 1.0) * 41.9 + 3.7) * 2.0 - 1.0) * 0.045,
        (hash11((cut_id + 1.0) * 53.3 + 8.1) * 2.0 - 1.0) * 0.035
    ) * zc * ease_in;

    // Violent camera shake driven by both lightning strikes AND zoom slams
    float shake_amp = (0.0025 + 0.015 * flash + 0.014 * slam_impact) * shake_strength;
    float fid = floor(t * 58.0);
    float2 shake = float2(
        (hash11(fid * 1.73 + 5.1) * 2.0 - 1.0) * shake_amp,
        (hash11(fid * 2.41 + 19.7) * 2.0 - 1.0) * shake_amp
    );

    // Transform screen UV -> rotated/zoomed source UV anchored to the eyes
    float2 d = (uv - float2(0.5, 0.5)) * ortho;
    float cs = cos(angle);
    float sn = sin(angle);
    float2 d_rot = float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs) / ortho;

    // Blend anchor toward eyes as zoom increases so borders never clip awkwardly at 1.0x
    float anchor_mix = saturate((zoom - 1.05) * 1.6);
    float2 center = lerp(float2(0.5, 0.5), zoom_anchor, anchor_mix);

    // Slight protective zoom so rotation/shake never pulls black borders
    float safe_zoom = max(zoom, 1.0 + abs(angle) * 0.85 + shake_amp * 2.8);
    uv_cam = clamp(center + d_rot / safe_zoom + pan + shake, float2(0.0, 0.0), float2(1.0, 1.0));

    // Parallax storm background moves slightly slower than foreground for huge 3D depth!
    float bg_zoom = 1.0 + (safe_zoom - 1.0) * 0.45;
    uv_bg = clamp(float2(0.5, 0.5) + d_rot / bg_zoom + pan * 0.4 + shake * 0.65, float2(0.0, 0.0), float2(1.0, 1.0));
}

// -----------------------------------------------------------------------------
// Clean Person Silhouette Mask (ZERO milky halo!)
// -----------------------------------------------------------------------------

float computePersonMask(float2 uv, float2 ortho, float cam_alpha) {
    float2 uv_o = uv * ortho;

    // Detect if source already has alpha transparency (OBS Background Removal / chroma key)
    float step_a = 0.012;
    float a_min = cam_alpha;
    float a_max = cam_alpha;
    a_min = min(a_min, image.Sample(linearClamp, clamp(uv + float2( step_a, 0.0), 0.0, 1.0)).a);
    a_max = max(a_max, image.Sample(linearClamp, clamp(uv + float2( step_a, 0.0), 0.0, 1.0)).a);
    a_min = min(a_min, image.Sample(linearClamp, clamp(uv + float2(-step_a, 0.0), 0.0, 1.0)).a);
    a_max = max(a_max, image.Sample(linearClamp, clamp(uv + float2(-step_a, 0.0), 0.0, 1.0)).a);
    a_min = min(a_min, image.Sample(linearClamp, clamp(uv + float2(0.0,  step_a), 0.0, 1.0)).a);
    a_max = max(a_max, image.Sample(linearClamp, clamp(uv + float2(0.0,  step_a), 0.0, 1.0)).a);
    a_min = min(a_min, image.Sample(linearClamp, clamp(uv + float2(0.0, -step_a), 0.0, 1.0)).a);
    a_max = max(a_max, image.Sample(linearClamp, clamp(uv + float2(0.0, -step_a), 0.0, 1.0)).a);

    if (cam_alpha < 0.96 || (a_max - a_min) > 0.12) {
        return smoothstep(0.18, 0.80, cam_alpha);
    }

    // Face-tracked head + hair + neck + shoulders + torso mask (tighter, cleaner feather)
    float2 head_c     = float2(0.5, 0.44) * ortho;
    float  head_r     = 0.13;
    float2 face_right = float2(1.0, 0.0);
    float2 face_down  = float2(0.0, 1.0);

    if (fd_face_found) {
        float2 forehead = getLandmarkUV(10)  * ortho;
        float2 chin     = getLandmarkUV(152) * ortho;
        float2 cheekL   = getLandmarkUV(234) * ortho;
        float2 cheekR   = getLandmarkUV(454) * ortho;

        float2 cheek_vec = cheekR - cheekL;
        float  face_w = max(length(cheek_vec), 0.04);
        float  face_h = max(length(chin - forehead), 0.05);

        face_right = cheek_vec / face_w;
        face_down  = float2(-face_right.y, face_right.x);
        if (dot(chin - forehead, face_down) < 0.0) {
            face_down = -face_down;
        }
        head_c = 0.5 * (forehead + chin) - face_down * (face_h * 0.10);
        head_r = max(face_w * 0.68, face_h * 0.58);
    }

    float2 rel = (uv_o - head_c) / max(head_r, 0.01);
    float2 p = float2(dot(rel, face_right), dot(rel, face_down));

    float d_head  = length(float2(p.x / 1.08, (p.y + 0.10) / 1.28)) - 1.0;
    float d_neck  = sdSegment(p, float2(0.0, 0.72), float2(0.0, 1.62)) - 0.54;
    float sw      = max(shoulder_width, 0.6);
    float d_shL   = sdSegment(p, float2(-0.22, 1.52), float2(-2.20 * sw, 2.25)) - 0.76;
    float d_shR   = sdSegment(p, float2( 0.22, 1.52), float2( 2.20 * sw, 2.25)) - 0.76;
    float d_torso = length(float2(p.x / (2.50 * sw), max(0.0, (2.35 - p.y)) / 1.15)) - 1.0;
    float d_lower = (p.y >= 2.35) ? (abs(p.x) - 2.50 * sw) : d_torso;

    float d_body = smin(d_head, d_neck, 0.32);
    d_body = smin(d_body, d_shL, 0.38);
    d_body = smin(d_body, d_shR, 0.38);
    d_body = smin(d_body, d_lower, 0.40);

    return 1.0 - smoothstep(-0.08, 0.28, d_body);
}

// -----------------------------------------------------------------------------
// Violent Forked Sky-to-Ground Lightning Strikes (8 Staggered Bolts — Always Active!)
// -----------------------------------------------------------------------------

float3 evaluateStormBolts(float2 uv, float t, out float2 flash_hotspot_uv) {
    float spd = max(bolt_speed, 0.2);
    float total_core = 0.0;
    float total_halo = 0.0;
    float total_flash = 0.0;
    flash_hotspot_uv = float2(0.5, 0.2);
    float best_flash = 0.0;

    [unroll]
    for (int i = 0; i < 8; ++i) {
        float fi = float(i);
        float cycle_rate = (0.95 + fi * 0.23) * spd;
        float phase_off  = fi * 1.37 + 0.15;
        float slot = floor(t * cycle_rate + phase_off);
        float sub  = frac(t * cycle_rate + phase_off);
        float seed = slot * 37.3 + fi * 61.7;

        // Almost constant violent storm (~80% of cycles fire huge forked bolts!)
        float active = step(0.20, hash11(seed + 1.1));
        if (active > 0.5) {
            float strike1 = exp(-sub * 9.5);
            float strike2 = 0.85 * exp(-abs(sub - 0.16) * 22.0);
            float strike3 = 0.55 * exp(-abs(sub - 0.30) * 28.0);
            float env = saturate(strike1 + strike2 + strike3) * step(sub, 0.62);

            if (env > 0.015) {
                float side = (i % 2 == 0) ? -1.0 : 1.0;
                float base_x = 0.5 + side * (0.10 + hash11(seed + 3.7) * 0.39);
                float slant  = (hash11(seed + 7.1) * 2.0 - 1.0) * 0.24;

                float twitch = floor(sub * 26.0) * 0.11;
                float cx = base_x + uv.y * slant + boltPathOffset(uv.y, seed + twitch);

                float top_fade = smoothstep(-0.02, 0.06, uv.y);
                float bot_reach = 0.65 + hash11(seed + 11.3) * 0.45;
                float bot_fade = smoothstep(bot_reach + 0.10, bot_reach - 0.05, uv.y);
                float y_mask = top_fade * bot_fade;

                // Thicker, punchier, super dramatic lightning trunks
                float width_scale = lerp(1.55, 0.80, uv.y);
                float d_main = abs(uv.x - cx) / max(width_scale, 0.3);

                float core = exp(-d_main * d_main * 6800.0) * 3.8;
                float halo = 0.24 / (1.0 + d_main * d_main * 220.0);

                // Branch 1
                float br1_y = 0.14 + hash11(seed + 15.9) * 0.28;
                float br1_dir = (hash11(seed + 19.3) > 0.5) ? 1.0 : -1.0;
                float br1_dy = uv.y - br1_y;
                if (br1_dy > 0.0 && br1_dy < 0.40) {
                    float trunk_at_b1 = base_x + br1_y * slant + boltPathOffset(br1_y, seed + twitch);
                    float b1_x = trunk_at_b1 + br1_dir * br1_dy * (0.45 + hash11(seed + 23.1) * 0.28)
                               + boltPathOffset(uv.y * 1.4, seed + 101.3) * 0.55;
                    float d_b1 = abs(uv.x - b1_x);
                    float b1_fade = smoothstep(0.0, 0.03, br1_dy) * smoothstep(0.40, 0.08, br1_dy);
                    core += exp(-d_b1 * d_b1 * 15000.0) * 2.3 * b1_fade;
                    halo += (0.12 / (1.0 + d_b1 * d_b1 * 450.0)) * b1_fade;
                }

                // Branch 2
                float br2_y = 0.30 + hash11(seed + 27.7) * 0.30;
                float br2_dy = uv.y - br2_y;
                if (br2_dy > 0.0 && br2_dy < 0.32) {
                    float trunk_at_b2 = base_x + br2_y * slant + boltPathOffset(br2_y, seed + twitch);
                    float b2_x = trunk_at_b2 - br1_dir * br2_dy * (0.40 + hash11(seed + 31.3) * 0.25)
                               + boltPathOffset(uv.y * 1.6, seed + 203.7) * 0.45;
                    float d_b2 = abs(uv.x - b2_x);
                    float b2_fade = smoothstep(0.0, 0.03, br2_dy) * smoothstep(0.32, 0.08, br2_dy);
                    core += exp(-d_b2 * d_b2 * 18000.0) * 1.8 * b2_fade;
                    halo += (0.09 / (1.0 + d_b2 * d_b2 * 520.0)) * b2_fade;
                }

                total_core  += core * env * y_mask;
                total_halo  += halo * env * y_mask;
                total_flash += env * 0.48;

                if (env > best_flash) {
                    best_flash = env;
                    flash_hotspot_uv = float2(base_x, 0.16 + hash11(seed + 41.0) * 0.24);
                }
            }
        }
    }

    return float3(total_core * bolt_intensity, total_halo * bolt_intensity, saturate(total_flash));
}

// -----------------------------------------------------------------------------
// Crushed High-Contrast Pitch-Black & Electric Storm Clouds + Sharp Rain
// -----------------------------------------------------------------------------

float3 renderStormBackground(float2 uv, float t, float3 bolt_data, float2 flash_uv, float3 storm_col) {
    float spd = max(bolt_speed, 0.2);

    float2 c_uv1 = uv * float2(3.4, 2.6) + float2(t * 0.18 * spd, -t * 0.05 * spd);
    float2 c_uv2 = uv * float2(7.0, 5.2) + float2(-t * 0.28 * spd, t * 0.08 * spd);
    float c1 = fbmClouds(c_uv1);
    float c2 = fbmClouds(c_uv2 + c1 * 0.95);
    // High-contrast crushed thunderhead cloud billow (deep pitch-black gaps!)
    float cloud = smoothstep(0.28, 0.86, c1 * 0.62 + c2 * 0.50);

    float3 sky_void   = float3(0.004, 0.007, 0.018);
    float3 cloud_dark = lerp(float3(0.012, 0.025, 0.065), storm_col * 0.14, 0.48);
    float3 cloud_edge = lerp(float3(0.055, 0.125, 0.280), storm_col * 0.58, 0.65);

    float3 bg = lerp(sky_void, cloud_dark, cloud);
    bg = lerp(bg, cloud_edge, pow(cloud, 2.6) * 0.85);

    // High-contrast internal sheet lightning illuminating only the dramatic cloud ridges
    float d_hot = length((uv - flash_uv) * float2(1.0, 1.35));
    float sheet_spot = exp(-d_hot * d_hot * 5.2);
    float3 flash_tint = lerp(storm_col, float3(0.92, 0.98, 1.0), 0.45);
    float flash_drive = saturate(bolt_data.z * (0.90 + 0.65 * flash_intensity));

    bg += flash_tint * sheet_spot * pow(cloud, 1.6) * flash_drive * (0.85 + 0.75 * flash_intensity);

    // Blazing high-contrast forked lightning bolts
    float total_b = bolt_data.x + bolt_data.y;
    float white_hot = smoothstep(0.45, 2.0, bolt_data.x * 1.45 + bolt_data.y * 0.25);
    float3 bolt_rgb = lerp(storm_col, float3(0.98, 0.99, 1.0), white_hot * 0.96);
    bg += bolt_rgb * (1.0 - exp(-total_b * 1.05)) * (1.25 + 0.65 * white_hot);

    // Sharp, sparse wind-whipped diagonal rain streaks (not milky!)
    if (rain_intensity > 0.01) {
        float2 r_uv = float2(uv.x * 46.0 + uv.y * 14.0, uv.y * 3.8 - t * 8.2 * spd);
        float2 rc = floor(r_uv);
        float2 rf = frac(r_uv);
        float streak = exp(-pow((rf.x - 0.5) * 16.0, 2.0))
                     * smoothstep(0.0, 0.20, rf.y) * smoothstep(0.85, 0.45, rf.y)
                     * step(0.84, hash21(rc));
        bg += lerp(storm_col, float3(0.95, 0.99, 1.0), 0.60) * streak * rain_intensity * (0.28 + 1.05 * flash_drive);
    }

    return bg;
}

// -----------------------------------------------------------------------------
// Foreground Overdrive Shooting Electric Laser Eyes
// -----------------------------------------------------------------------------

float2 singleEyeLaser(float2 uv_ortho, float2 eye_ortho, float2 dir, float eyes_dist, float t, float seed) {
    float2 p_local = (uv_ortho - eye_ortho) / max(eyes_dist, 0.01);
    float r = length(p_local);

    // Blinding incandescent eye core + intense lens flare
    float orb_core = exp(-(r * r) / 0.024) * 3.8;
    float orb_halo = 0.62 / (1.0 + pow(max(r / 0.24, 0.0001), 2.5));

    float ax = abs(p_local.x);
    float ay = abs(p_local.y);
    float horiz_fall = 1.0 / (1.0 + pow(max(ax / 2.8, 0.0001), 1.35));
    float flare_core = exp(-(ay * ay) / 0.00055) * 1.75 * horiz_fall;
    float flare_halo = (0.30 / (1.0 + pow(max(ay / 0.075, 0.0001), 2.1))) * horiz_fall;

    // Perspective-widening shooting electric laser beam + violent crackling arcs
    float2 perp = float2(-dir.y, dir.x);
    float s = dot(p_local, dir);
    float d = dot(p_local, perp);

    float beam_core = 0.0;
    float beam_halo = 0.0;

    float fwd = smoothstep(-0.12, 0.16, s);
    if (fwd > 0.001) {
        float sp = max(s, 0.0);
        float half_w = 0.075 + 0.058 * sp;
        float nd = abs(d) / max(half_w, 0.001);
        float surge = 0.86 + 0.14 * sin(sp * 9.5 - t * 40.0 + seed * 5.0);
        float atten = 1.0 / (1.0 + 0.055 * sp);

        beam_core = exp(-nd * nd * 3.0) * 2.95 * surge * fwd * atten;
        beam_halo = (0.64 / (1.0 + pow(max(nd * 0.85, 0.0001), 2.25))) * surge * fwd * atten;

        float start_arc = smoothstep(0.10, 0.50, sp);
        float t1 = t * 28.0 + seed * 19.3;
        float wave1 = sin(sp * 6.8 - t1) * 1.45 + jagged1d(sp * 12.0 - t1 * 0.5) * 0.85;
        float d_arc1 = abs(d - wave1 * half_w * 1.40) / max(half_w * 0.16, 0.015);
        float arc1 = exp(-d_arc1 * d_arc1 * 2.2) * 1.55 + 0.20 / (1.0 + d_arc1 * d_arc1 * 0.55);

        float t2 = t * 35.0 + seed * 41.7;
        float wave2 = -sin(sp * 8.5 - t2 * 0.9 + 1.4) * 1.60 + jagged1d(sp * 16.0 - t2 * 0.6) * 0.90;
        float d_arc2 = abs(d - wave2 * half_w * 1.55) / max(half_w * 0.14, 0.012);
        float arc2 = exp(-d_arc2 * d_arc2 * 2.4) * 1.25 + 0.16 / (1.0 + d_arc2 * d_arc2 * 0.55);

        beam_core += (arc1 + arc2) * 0.85 * start_arc * atten;
        beam_halo += (arc1 + arc2) * 0.28 * start_arc * atten;
    }

    return float2(orb_core + flare_core + beam_core, orb_halo + flare_halo + beam_halo);
}

float2 evaluateEyeLasers(float2 uv, float2 ortho, float t) {
    if (!fd_face_found || eye_laser_intensity <= 0.001) {
        return float2(0.0, 0.0);
    }

    float2 uv_o     = uv * ortho;
    float2 posL     = getLandmarkUV(468) * ortho;
    float2 posR     = getLandmarkUV(473) * ortho;
    float2 noseTip  = getLandmarkUV(1)   * ortho;
    float2 forehead = getLandmarkUV(10)  * ortho;
    float2 chin     = getLandmarkUV(152) * ortho;
    float2 cheekL   = getLandmarkUV(234) * ortho;
    float2 cheekR   = getLandmarkUV(454) * ortho;

    float2 eye_vec   = posR - posL;
    float  eyes_dist = max(length(eye_vec), 0.012);

    float2 face_right = eye_vec / eyes_dist;
    float2 face_down  = float2(-face_right.y, face_right.x);
    if (dot(chin - forehead, face_down) < 0.0) {
        face_down = -face_down;
    }

    float2 cheek_mid = 0.5 * (cheekL + cheekR);
    float  face_w    = max(length(cheekR - cheekL), eyes_dist * 1.5);
    float  yaw       = clamp(dot(noseTip - cheek_mid, face_right) / (0.5 * face_w), -1.0, 1.0);

    float2 vert_mid  = 0.5 * (forehead + chin);
    float  face_h    = max(length(chin - forehead), eyes_dist * 1.5);
    float  pitch     = clamp(dot(noseTip - vert_mid, face_down) / (0.5 * face_h) - 0.05, -1.0, 1.0);

    float yaw_shift = yaw * 1.85;
    float down_comp = clamp(beam_down_angle + pitch * 0.65, -0.35, 1.65);

    float2 dirL = safeNormalize(face_right * (yaw_shift - beam_spread) + face_down * down_comp);
    float2 dirR = safeNormalize(face_right * (yaw_shift + beam_spread) + face_down * down_comp);

    float2 eL = singleEyeLaser(uv_o, posL, dirL, eyes_dist, t, 1.37);
    float2 eR = singleEyeLaser(uv_o, posR, dirR, eyes_dist, t, 4.91);

    return (eL + eR) * eye_laser_intensity;
}

float3 electricEmission(float core_e, float glow_e, float3 base_col) {
    float total = core_e + glow_e;
    if (total <= 0.0001) return float3(0.0, 0.0, 0.0);
    float white_hot = saturate(smoothstep(0.55, 2.25, core_e * 1.40 + glow_e * 0.28));
    float3 col = lerp(base_col, float3(0.97, 0.99, 1.0), white_hot * 0.96);
    float mapped = 1.0 - exp(-total * 0.90);
    return col * mapped * (1.0 + 0.50 * white_hot);
}

// Punchy S-curve + crushed blacks contrast grade (deep-fried dramatic Agartha look!)
float3 applyHighContrastGrade(float3 rgb, float boost, float3 tint_col, float flash) {
    float c = max(boost, 0.5);
    // Crush darks & punch highlights via contrast curve
    float3 x = saturate(rgb);
    float3 s = saturate((x - 0.5) * c + 0.5);
    s = pow(max(s, float3(0.0001, 0.0001, 0.0001)), float3(1.18, 1.18, 1.18));
    // Boost color saturation slightly so skin/storm tones pop instead of going grey
    float luma = dot(s, float3(0.299, 0.587, 0.114));
    s = saturate(lerp(float3(luma, luma, luma), s, 1.25));
    // Moody cool storm tint + punchy lightning highlight flash
    float3 cool = lerp(float3(1.0, 1.0, 1.0), lerp(float3(0.72, 0.88, 1.0), tint_col, 0.35), 0.38);
    return saturate(s * cool * (0.94 + 0.34 * flash));
}

// -----------------------------------------------------------------------------
// Pipeline Steps
// -----------------------------------------------------------------------------

float4 Step0_EmissiveField(float2 uv) {
    float aspect = vpixel / max(upixel, 0.000001);
    float2 ortho = float2(aspect, 1.0);
    float t = max(effect_time, 0.0);

    float2 flash_uv_p;
    float3 probe = evaluateStormBolts(float2(0.5, 0.5), t, flash_uv_p);
    float flash = probe.z * flash_intensity;

    float2 uv_cam, uv_bg, anchor;
    float slam_impact;
    computeChaosCamera(uv, ortho, t, flash, uv_cam, uv_bg, anchor, slam_impact);

    float4 cam = image.Sample(linearClamp, uv_cam);
    float person_mask = computePersonMask(uv_cam, ortho, cam.a);

    float2 flash_uv;
    float3 bolts = evaluateStormBolts(uv_bg, t, flash_uv);
    float bg_vis = saturate(1.0 - person_mask * 0.90);
    float3 bg_em = electricEmission(bolts.x * bg_vis, bolts.y * bg_vis, aura_color.rgb);

    float2 eyes = evaluateEyeLasers(uv_cam, ortho, t);
    float3 eye_em = electricEmission(eyes.x, eyes.y, aura_color.rgb);

    return float4(saturate(bg_em * 0.90 + eye_em * 0.95), 1.0);
}

float4 Step1_BloomH(float2 uv) {
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);
    float wsum = 0.0;
    [unroll]
    for (int i = -6; i <= 6; ++i) {
        float fi = float(i);
        float w = exp(-(fi * fi) / 14.0);
        float2 suv = clamp(uv + float2(fi * upixel * 2.2, 0.0), float2(0.0, 0.0), float2(1.0, 1.0));
        acc += tex_interm.Sample(linearClamp, suv) * w;
        wsum += w;
    }
    return acc / wsum;
}

float4 Step2_Composite(float2 uv) {
    float aspect = vpixel / max(upixel, 0.000001);
    float2 ortho = float2(aspect, 1.0);
    float t = max(effect_time, 0.0);

    float2 flash_uv_p;
    float3 probe = evaluateStormBolts(float2(0.5, 0.5), t, flash_uv_p);
    float flash = probe.z * flash_intensity;

    // 1. Over-the-top face-locked random zoom slams, Dutch tilts, and thunder shake!
    float2 uv_cam, uv_bg, anchor;
    float slam_impact;
    computeChaosCamera(uv, ortho, t, flash, uv_cam, uv_bg, anchor, slam_impact);

    // 2. Sample webcam with radial zoom-blur + chromatic aberration split on zoom slams & strikes!
    float2 rad_dir = uv_cam - anchor;
    float blur_amt = (slam_impact * 0.065 + flash * 0.018) * saturate(zoom_chaos + 0.25);
    float ca_amt   = (0.0025 + slam_impact * 0.016 + flash * 0.008) * saturate(zoom_chaos + 0.35);

    float4 cam_base = image.Sample(linearClamp, uv_cam);
    float3 cam_rgb = float3(0.0, 0.0, 0.0);

    if (blur_amt > 0.002) {
        // 6-tap radial zoom-slam speed blur with RGB split
        [unroll]
        for (int s = 0; s < 6; ++s) {
            float k = (float(s) / 5.0) * blur_amt;
            float2 u_r = clamp(uv_cam - rad_dir * (k + ca_amt), float2(0.0, 0.0), float2(1.0, 1.0));
            float2 u_g = clamp(uv_cam - rad_dir * k,            float2(0.0, 0.0), float2(1.0, 1.0));
            float2 u_b = clamp(uv_cam - rad_dir * (k - ca_amt), float2(0.0, 0.0), float2(1.0, 1.0));
            cam_rgb.r += image.Sample(linearClamp, u_r).r;
            cam_rgb.g += image.Sample(linearClamp, u_g).g;
            cam_rgb.b += image.Sample(linearClamp, u_b).b;
        }
        cam_rgb /= 6.0;
    } else {
        float2 ca_vec = safeNormalize(rad_dir) * ca_amt;
        cam_rgb.r = image.Sample(linearClamp, clamp(uv_cam + ca_vec, float2(0.0, 0.0), float2(1.0, 1.0))).r;
        cam_rgb.g = cam_base.g;
        cam_rgb.b = image.Sample(linearClamp, clamp(uv_cam - ca_vec, float2(0.0, 0.0), float2(1.0, 1.0))).b;
    }

    // 3. Clean person mask (NO milky halo!) + heavy high-contrast storm grade
    float person_mask = computePersonMask(uv_cam, ortho, cam_base.a);
    float3 person_rgb = applyHighContrastGrade(cam_rgb, contrast_boost, aura_color.rgb, flash);

    // 4. Pitch-dark high-contrast raging thunderstorm sky + violent forked bolts BEHIND the person
    float2 flash_uv;
    float3 bolts = evaluateStormBolts(uv_bg, t, flash_uv);
    float3 storm_bg = renderStormBackground(uv_bg, t, bolts, flash_uv, aura_color.rgb);
    float3 dark_room = applyHighContrastGrade(cam_rgb * 0.14, contrast_boost, aura_color.rgb, flash);
    float3 final_bg  = lerp(dark_room + storm_bg * 0.90, storm_bg, bg_replace);

    // Composite crisp high-contrast person cleanly OVER the raging storm (zero halo!)
    float3 scene_rgb = lerp(final_bg, person_rgb, person_mask);

    // 5. Vertical Gaussian bloom (confined to bolts & laser eyes — zero body fog!)
    float3 bloom = float3(0.0, 0.0, 0.0);
    float wsum = 0.0;
    [unroll]
    for (int i = -6; i <= 6; ++i) {
        float fi = float(i);
        float w = exp(-(fi * fi) / 14.0);
        float2 suv = clamp(uv + float2(0.0, fi * vpixel * 2.2), float2(0.0, 0.0), float2(1.0, 1.0));
        bloom += tex_interm.Sample(linearClamp, suv).rgb * w;
        wsum += w;
    }
    bloom /= wsum;

    // 6. Blazing overdrive foreground laser eyes + crackling twin beams ON TOP!
    float2 eyes = evaluateEyeLasers(uv_cam, ortho, t);
    float3 eye_rgb = electricEmission(eyes.x, eyes.y * 0.65, aura_color.rgb);

    // Dramatic dark edge vignette + impact flash punch on zoom cuts
    float2 vig_p = (uv - 0.5) * 2.0;
    float vig = 1.0 - saturate(dot(vig_p, vig_p) * 0.34);
    float3 impact_flash = lerp(aura_color.rgb, float3(1.0, 1.0, 1.0), 0.70) * slam_impact * 0.22;

    float3 out_rgb = saturate(scene_rgb * (0.78 + 0.22 * vig) + bloom * (0.65 + 0.35 * flash) + eye_rgb + impact_flash);
    float out_alpha = lerp(cam_base.a, 1.0, bg_replace);
    return float4(out_rgb, out_alpha);
}

float4 EffectLinear(float2 uv) {
    if (current_step == 0) {
        return Step0_EmissiveField(uv);
    } else if (current_step == 1) {
        return Step1_BloomH(uv);
    } else {
        return Step2_Composite(uv);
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
