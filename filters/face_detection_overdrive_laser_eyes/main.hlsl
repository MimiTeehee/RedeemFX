// [Face Tracking] Overdrive Laser Eyes (Audio Gain)
// Inspired by xurei/shadertastic's face_detection_laser_eyes filter.
// Multi-step pipeline:
//   Step 0: Face-tracked eye iris/sclera coloration (via fd_preraster_tex)
//   Step 1: Horizontal Gaussian blur of eye glow
//   Step 2: Vertical Gaussian blur of eye glow
//   Step 3: Synchronized camera shake/zoom, dramatic exposure darkening,
//           head-pose-tracked 3D perspective twin laser beams, crackling
//           electric plasma arcs, anamorphic horizontal lens flare,
//           radial starburst rays, and merged white-gold eye bloom.

// Face tracking parameters
uniform bool fd_face_found;
uniform texture2d fd_points_tex;
uniform texture2d fd_preraster_tex;

// Audio Gain & Trigger
uniform float audio_level;
uniform float audio_threshold_low;
uniform float audio_threshold_high;
uniform float output_gain;
uniform float gain_curve;
uniform float beam_threshold;
uniform float audio_impact;
uniform bool no_effect_if_no_sound;
uniform float manual_gain;

// Color & Eye Glow
uniform float4 laser_color;
uniform float eye_intensity;
uniform float halo_intensity;
uniform float flare_width;
uniform float starburst_intensity;

// Laser Beams & Electric Arcs
uniform float beam_intensity;
uniform float beam_width;
uniform float beam_spread;
uniform float beam_down_angle;
uniform float head_pose_tracking;
uniform float arc_intensity;

// Camera Shake & Atmosphere
uniform float scene_darken;
uniform float shake_strength;
uniform float zoom_strength;
//----------------------------------------------------------------------------------------------------------------------

#define PI 3.1415926535
#define FACE_TRIANGLES_COUNT 898
#define FACE_POINTS_COUNT 478.0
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
// Math & Noise Utilities
//----------------------------------------------------------------------------------------------------------------------

float hash11(float p) {
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

float noise1d(float x) {
    float i = floor(x);
    float f = fract(x);
    float u = f * f * (3.0 - 2.0 * f);
    return lerp(hash11(i), hash11(i + 1.0), u);
}

float rand2(float2 co) {
    float v = sin(dot(co, float2(12.9898, 78.233))) * 43758.5453;
    return fract(v);
}

float cosplus1(float v) {
    return (1.0 + cos(v)) * 0.5;
}

float sinplus1(float v) {
    return (1.0 + sin(v)) * 0.5;
}

float2 safeNormalize(float2 v) {
    float len = length(v);
    if (len < 0.0001) {
        return float2(0.0, 1.0);
    }
    return v / len;
}

float3 rgb2yuv(float3 rgb) {
    return float3(
        ( 0.299 * rgb.r + 0.587 * rgb.g + 0.114 * rgb.b),
        (-0.148 * rgb.r - 0.291 * rgb.g + 0.439 * rgb.b),
        ( 0.439 * rgb.r - 0.368 * rgb.g - 0.071 * rgb.b)
    );
}
//----------------------------------------------------------------------------------------------------------------------
// Face Tracking Eye Mask Helpers
//----------------------------------------------------------------------------------------------------------------------

float2 getLandmarkUV(int idx) {
    return fd_points_tex.Sample(pointsSampler, float2((float(idx) + 0.5) / FACE_POINTS_COUNT, 0.0)).xy;
}

bool isInsideEyeTriangle(float2 uv) {
    float4 preraster_px = fd_preraster_tex.Sample(pointsSampler, uv);
    int best_triangle_idx = max(-1, int(preraster_px.r * FACE_TRIANGLES_COUNT));

    bool is_inside_leye = (
        best_triangle_idx == 38 ||
        best_triangle_idx == 39 ||
        best_triangle_idx == 406 ||
        (best_triangle_idx >= 427 && best_triangle_idx <= 431) ||
        (best_triangle_idx >= 443 && best_triangle_idx <= 447) ||
        best_triangle_idx == 449
    );
    bool is_inside_reye = (
        best_triangle_idx == 506 ||
        best_triangle_idx == 509 ||
        best_triangle_idx == 821 ||
        best_triangle_idx == 822 ||
        best_triangle_idx == 857 ||
        (best_triangle_idx >= 842 && best_triangle_idx <= 846) ||
        (best_triangle_idx >= 853 && best_triangle_idx <= 856) ||
        best_triangle_idx == 859
    );

    return is_inside_leye || is_inside_reye;
}
//----------------------------------------------------------------------------------------------------------------------
// Gaussian Blur (Steps 1 & 2)
//----------------------------------------------------------------------------------------------------------------------

float gaussian(float x) {
    return exp(-x * x);
}

float4 getGaussianU(float2 uv, int nb_samples) {
    float gaussian_sum = gaussian(0.0);
    float4 px_out = tex_interm.Sample(textureSampler, uv) * gaussian_sum;
    float nb_samples_f = float(nb_samples);
    for (int i = 1; i < nb_samples; ++i) {
        float du = float(i) * upixel;
        float4 px_right = tex_interm.Sample(textureSampler, float2(uv.x + du, uv.y));
        float4 px_left  = tex_interm.Sample(textureSampler, float2(uv.x - du, uv.y));

        float k = gaussian(float(i) / nb_samples_f);
        px_right.rgb *= px_right.a;
        px_left.rgb  *= px_left.a;
        px_out += (px_right + px_left) * k;
        gaussian_sum += 2.0 * k;
    }
    return px_out / gaussian_sum;
}

float4 getGaussianV(float2 uv, int nb_samples) {
    float gaussian_sum = gaussian(0.0);
    float4 px_out = tex_interm.Sample(textureSampler, uv) * gaussian_sum;
    float nb_samples_f = float(nb_samples);
    for (int i = 1; i < nb_samples; ++i) {
        float dv = float(i) * vpixel;
        float4 px_right = tex_interm.Sample(textureSampler, float2(uv.x, uv.y + dv));
        float4 px_left  = tex_interm.Sample(textureSampler, float2(uv.x, uv.y - dv));

        float k = gaussian(float(i) / nb_samples_f);
        px_out += (px_right + px_left) * k;
        gaussian_sum += 2.0 * k;
    }
    return px_out / gaussian_sum;
}
//----------------------------------------------------------------------------------------------------------------------
// Audio Gain & Stage Curves
//----------------------------------------------------------------------------------------------------------------------

float computeRawAudioLevel() {
    float clamped_db = clamp(audio_level, -100.0, 0.0);
    float span = max(0.5, audio_threshold_high - audio_threshold_low);
    return clamp((clamped_db - audio_threshold_low) / span, 0.0, 1.0);
}

float computeEffectiveGain() {
    float raw = computeRawAudioLevel();
    float audio_driven = (1.0 - audio_impact) + raw * audio_impact;
    if (no_effect_if_no_sound && raw <= 0.0001) {
        audio_driven = 0.0;
    }
    float combined = max(audio_driven, manual_gain);
    if (combined <= 0.0001 || output_gain <= 0.0001) {
        return 0.0;
    }
    float shaped = pow(clamp(combined, 0.0, 1.0), max(gain_curve, 0.1)) * output_gain;
    return clamp(shaped, 0.0, 2.5);
}

float3 emissionToColor(float energy, float3 base_col) {
    if (energy <= 0.00001) {
        return float3(0.0, 0.0, 0.0);
    }
    // Smoothly shift from rich saturated golden-yellow outer glow to blazing incandescent white core
    float white_hot = smoothstep(0.95, 3.2, energy);
    float3 hot_col = lerp(base_col, float3(1.0, 0.99, 0.93), white_hot * 0.92);
    float mapped = 1.0 - exp(-energy * 0.78);
    return hot_col * mapped * (1.0 + 0.35 * white_hot);
}
//----------------------------------------------------------------------------------------------------------------------
// Synchronized Camera Shake & Zoom (Applied in Step 3 to Both Image & Overlays)
//----------------------------------------------------------------------------------------------------------------------

float2 applyCameraShakeZoom(float2 uv, float beam_level) {
    float shake_drive = beam_level * beam_level;
    if (shake_drive <= 0.0001) {
        return uv;
    }
    float max_amp = shake_strength * 0.022 * shake_drive;
    // Slight protective zoom guarantees jitter never exposes frame borders
    float total_zoom = clamp(zoom_strength * 0.12 * shake_drive + max_amp * 2.1, 0.0, 0.35);
    float2 uv_z = (uv - 0.5) * (1.0 - total_zoom) + 0.5;

    float sx = sin(time * 97.3) * 0.55 + sin(time * 173.7 + 1.3) * 0.45;
    float sy = cos(time * 113.1 + 0.7) * 0.55 + sin(time * 191.9 + 2.4) * 0.45;
    return clamp(uv_z + float2(sx, sy) * max_amp, float2(0.0, 0.0), float2(1.0, 1.0));
}
//----------------------------------------------------------------------------------------------------------------------
// Step 0: Detailed Iris & Eye Socket Glow (Blurred in Steps 1-2)
//----------------------------------------------------------------------------------------------------------------------

float eyesColoration(float2 uv, float2 fd_eye_center, float fd_eye_radius, float gain, float eye_seed) {
    float aspectRatio = vpixel / upixel;
    float2 orthoCorrection = float2(aspectRatio, 1.0);

    float2 position = fd_eye_center * orthoCorrection;
    float2 uvOrthonormal = uv * orthoCorrection;
    float2 uvLocal = uvOrthonormal - position;

    float minValue = 0.0;
    float safe_radius = max(fd_eye_radius, 0.002);

    if (isInsideEyeTriangle(uv)) {
        float iris_dist = distance(uvOrthonormal, position);
        float pupil_radius = safe_radius * 0.55;
        float norm_dist = clamp(iris_dist / safe_radius, 0.0, 1.0);

        float angle = atan2(uvLocal.y, uvLocal.x);
        float tex_flicker = (
            1.2 * cosplus1(PI * 0.5 + uvLocal.x * 4.0) * cosplus1(uvLocal.y * 4.0) * rand2(uvLocal)
            + cosplus1(eye_seed + (7.0 - 0.1 * rand2(uv) + eye_seed * 0.2) * angle + time * 4.0)
            + 0.45 * sinplus1((eye_seed + 8.2) * (angle + 0.5 * rand2(uv)) - time * 3.0)
        );
        minValue = 0.35 + smoothstep(0.0, 0.5, 1.0 - norm_dist) * 0.85 * (
            5.8 * smoothstep(0.15, 1.0, 1.0 - norm_dist)
            + 2.0 * sinplus1(norm_dist) * pow(max(tex_flicker, 0.0001), 0.7)
        );

        float pupil_scale = clamp(0.35 + 0.75 * gain, 0.0, 1.4);
        if (iris_dist < pupil_radius * pupil_scale) {
            float p_ratio = clamp(iris_dist / max(pupil_radius * pupil_scale, 0.0005), 0.0, 1.0);
            minValue = max(minValue, 0.5 + 8.0 * clamp(1.0 - pow(max(p_ratio, 0.0001), 0.8), 0.0, 1.0));
        }
        else if (iris_dist >= safe_radius) {
            minValue = 0.25;
        }
    }

    return eye_intensity * minValue * clamp(gain * 1.4, 0.0, 1.6);
}
//----------------------------------------------------------------------------------------------------------------------
// Step 3: Beams, Electric Arcs, Anamorphic Flare, Starburst & Eye Bloom
//----------------------------------------------------------------------------------------------------------------------

float beamElectricArcs(float s, float d, float half_w, float seed, float beam_level) {
    if (s < 0.06 || beam_level <= 0.005 || arc_intensity <= 0.001) {
        return 0.0;
    }

    float start_fade = smoothstep(0.10, 0.55, s);
    float dist_fade  = 1.0 / (1.0 + 0.08 * s);
    float arc_env    = max(half_w, 0.045);

    float t1 = time * 24.0 + seed * 17.3;
    float t2 = time * 31.0 + seed * 31.7;
    float t3 = time * 18.0 + seed * 53.1;

    // Arc 1: bold undulating energy wave wrapping tightly around both sides of the beam
    float n1 = (noise1d(s * 7.5 - t1 * 0.55) - 0.5) * 0.95 + (noise1d(s * 18.0 - t1 * 1.05) - 0.5) * 0.40;
    float wave1 = sin(s * 5.8 - t1) * (1.35 + 0.30 * sin(s * 2.3 + t3 * 0.3)) + n1;
    float y1 = wave1 * arc_env * 1.45;
    float dist1 = abs(d - y1) / max(arc_env * 0.21, 0.024);
    float arc1 = exp(-dist1 * dist1 * 1.7) * 0.92 + 0.20 / (1.0 + dist1 * dist1 * 0.42);

    // Arc 2: counter-phase crisp lightning filament
    float n2 = (noise1d(s * 11.0 - t2 * 0.75 + 11.4) - 0.5) * 1.15;
    float wave2 = -sin(s * 7.4 - t2 * 0.85 + 1.7) * 1.55 + n2;
    float y2 = wave2 * arc_env * 1.65;
    float dist2 = abs(d - y2) / max(arc_env * 0.17, 0.020);
    float arc2 = exp(-dist2 * dist2 * 1.9) * 0.72 + 0.14 / (1.0 + dist2 * dist2 * 0.45);

    // Arc 3: wider outer plasma tendrils crackling along the beam edges
    float n3 = (noise1d(s * 6.5 - t3 * 0.85 + 29.1) - 0.5) * 1.45 + (noise1d(s * 16.0 - t2) - 0.5) * 0.55;
    float wave3 = sin(s * 4.2 - t3 + 3.1) * 1.95 + n3;
    float y3 = wave3 * arc_env * 1.85;
    float dist3 = abs(d - y3) / max(arc_env * 0.14, 0.017);
    float arc3 = exp(-dist3 * dist3 * 2.1) * 0.52 + 0.09 / (1.0 + dist3 * dist3 * 0.50);

    float flicker = 0.76 + 0.24 * noise1d(time * 28.0 + seed * 9.0);
    return (arc1 + arc2 + arc3) * start_fade * dist_fade * flicker * beam_level * arc_intensity;
}

float perspectiveLaserBeam(float2 uv_ortho, float2 eye_ortho, float2 beam_dir, float eyes_dist, float beam_level, float seed) {
    if (beam_level <= 0.001 || (beam_intensity <= 0.001 && arc_intensity <= 0.001)) {
        return 0.0;
    }

    float2 p_local = (uv_ortho - eye_ortho) / eyes_dist;
    float2 beam_perp = float2(-beam_dir.y, beam_dir.x);

    float s = dot(p_local, beam_dir);
    float d = dot(p_local, beam_perp);

    // Smooth emission start right at the eye center
    float forward_mask = smoothstep(-0.14, 0.18, s);
    if (forward_mask <= 0.0001) {
        return 0.0;
    }

    float s_pos = max(s, 0.0);

    // Beam extends swiftly across the screen as gain climbs
    float max_len = 0.50 + 24.0 * beam_level;
    float len_fade = smoothstep(max_len, max_len * 0.25, s_pos);

    // Tight, crisp perspective cone widening cleanly toward the viewer
    float half_w = beam_width * (0.075 + 0.068 * s_pos) * (0.60 + 0.45 * beam_level);
    float nd = abs(d) / max(half_w, 0.001);

    // Subtle high-speed plasma surge along the beam
    float surge = 0.90 + 0.10 * sin(s_pos * 7.5 - time * 38.0 + seed * 6.28);

    // Blazing incandescent white core + tight saturated golden plasma sheath
    float core   = exp(-nd * nd * 2.6) * 2.40;
    float sheath = 0.58 / (1.0 + pow(max(nd * 0.85, 0.0001), 2.35));
    float dist_atten = 1.0 / (1.0 + 0.06 * s_pos);

    float beam_energy = (core + sheath) * surge * beam_intensity;
    float arc_energy  = beamElectricArcs(s_pos, d, half_w, seed, beam_level);

    return (beam_energy + arc_energy) * forward_mask * len_fade * dist_atten * beam_level;
}

float anamorphicFlare(float2 uv_ortho, float2 eye_ortho, float eyes_dist, float glow_level, float beam_level) {
    if (flare_width <= 0.001 || glow_level <= 0.001) {
        return 0.0;
    }
    float2 p = (uv_ortho - eye_ortho) / eyes_dist;
    float ax = abs(p.x);
    float ay = abs(p.y);

    float reach = max(0.30 + flare_width * (1.2 * glow_level + 4.2 * beam_level), 0.05);
    float horiz_falloff = 1.0 / (1.0 + pow(max(ax / reach, 0.0001), 1.35));

    // Razor-sharp horizontal anamorphic streak + soft thin golden glow
    float core_h = max(0.018 + 0.022 * beam_level, 0.005);
    float halo_h = max(0.055 + 0.065 * beam_level, 0.01);

    float streak_core = exp(-(ay * ay) / (core_h * core_h)) * (0.65 + 0.95 * beam_level);
    float streak_halo = (0.16 + 0.22 * beam_level) / (1.0 + pow(max(ay / halo_h, 0.0001), 2.1));

    return (streak_core + streak_halo) * horiz_falloff * min(glow_level, 1.15);
}

float radialStarburst(float2 uv_ortho, float2 origin_ortho, float eyes_dist, float beam_level) {
    if (starburst_intensity <= 0.001 || beam_level <= 0.001) {
        return 0.0;
    }
    float2 p = (uv_ortho - origin_ortho) / eyes_dist;
    float r = length(p);
    float theta = atan2(p.y, p.x);

    // Distinct diagonal starburst rays + fine irregular volumetric sunburst streaks
    float rays_diag  = pow(max(0.5 + 0.5 * cos(4.0 * (theta - 0.785398) + 0.06 * sin(time * 4.5)), 0.0001), 10.0);
    float rays_fine1 = pow(max(0.5 + 0.5 * cos(11.0 * theta + 0.4 + time * 0.40), 0.0001), 9.0);
    float rays_fine2 = pow(max(0.5 + 0.5 * cos(17.0 * theta - 1.1 - time * 0.28), 0.0001), 12.0);
    float pattern = 0.48 * rays_diag + 0.34 * rays_fine1 + 0.24 * rays_fine2;

    float radial_atten = 1.0 / (1.0 + pow(max(r / max(0.65 + 1.55 * beam_level, 0.1), 0.0001), 1.65));
    float center_blend = smoothstep(0.15, 0.55, r);

    return pattern * radial_atten * center_blend * beam_level * starburst_intensity * 0.65;
}

float eyeOrbBloom(float2 uv_ortho, float2 eye_ortho, float eyes_dist, float glow_level, float beam_level) {
    float2 p = (uv_ortho - eye_ortho) / eyes_dist;
    float r = length(p);

    // Distinct bright orbs at low gain; swell & merge cleanly across nose bridge at peak gain
    float core_r = 0.12 + 0.10 * min(glow_level, 1.0) + 0.14 * beam_level;
    float halo_r = 0.28 + 0.18 * min(glow_level, 1.0) + 0.28 * beam_level;

    float core = exp(-(r * r) / max(core_r * core_r, 0.001)) * (0.95 + 1.25 * beam_level);
    float halo = (0.32 + 0.38 * beam_level) / (1.0 + pow(max(r / max(halo_r, 0.01), 0.0001), 2.65));

    return (core + halo) * min(glow_level, 1.2);
}
//----------------------------------------------------------------------------------------------------------------------
// Pipeline Steps
//----------------------------------------------------------------------------------------------------------------------

float4 EffectLinear__step0(float2 uv) {
    if (!fd_face_found) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float gain = computeEffectiveGain();
    if (gain <= 0.0001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float2 positionL   = getLandmarkUV(468);
    float2 positionR   = getLandmarkUV(473);
    float2 fd_leye_top = getLandmarkUV(470);
    float2 fd_reye_top = getLandmarkUV(475);

    float fd_leye_radius = abs(positionL.y - fd_leye_top.y);
    float fd_reye_radius = abs(positionR.y - fd_reye_top.y);

    float intensityOfEyes = (
        eyesColoration(uv, positionL, fd_leye_radius, gain, 1.344)
        + eyesColoration(uv, positionR, fd_reye_radius, gain, 2.040)
    );

    if (intensityOfEyes <= 0.0001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float4 px = image.Sample(textureSampler, uv);
    float3 eye_col = emissionToColor(intensityOfEyes, laser_color.rgb);
    px.rgb = clamp(px.rgb + eye_col, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));
    px.a = clamp(intensityOfEyes, 0.0, 1.0);
    return px;
}

float4 EffectLinear__step1(float2 uv) {
    return getGaussianU(uv, 4);
}

float4 EffectLinear__step2(float2 uv) {
    return getGaussianV(uv, 4);
}

float4 EffectLinear__step3(float2 uv) {
    float gain = computeEffectiveGain();

    // Two-stage audio escalation:
    //   glow_level -> immediate eye glow + subtle horizontal flare on normal speech
    //   beam_level -> full twin laser beams, electric arcs, starburst, darkening & shake on loud peaks
    float glow_level = clamp(gain * 1.30, 0.0, 1.5);
    float beam_hi    = max(beam_threshold + 0.05, 1.0);
    float beam_level = smoothstep(beam_threshold, beam_hi, gain) * clamp(gain / beam_hi, 0.0, 1.45);

    // Apply synchronized camera shake & micro-zoom to UV before sampling image, blurred eyes & overlays
    bool effect_active = fd_face_found && (gain > 0.0001);
    float2 uv_cam = effect_active ? applyCameraShakeZoom(uv, clamp(beam_level, 0.0, 1.25)) : uv;

    float4 px        = image.Sample(textureSampler, uv_cam);
    float4 px_interm = tex_interm.Sample(textureSampler, uv_cam);

    if (!effect_active) {
        return px;
    }

    // Aspect-corrected orthonormal coordinates
    float aspectRatio = vpixel / upixel;
    float2 ortho = float2(aspectRatio, 1.0);

    float2 uv_ortho = uv_cam * ortho;

    // Face landmarks in orthonormal space
    float2 posL     = getLandmarkUV(468) * ortho;
    float2 posR     = getLandmarkUV(473) * ortho;
    float2 noseTip  = getLandmarkUV(1)   * ortho;
    float2 forehead = getLandmarkUV(10)  * ortho;
    float2 chin     = getLandmarkUV(152) * ortho;
    float2 cheekL   = getLandmarkUV(234) * ortho;
    float2 cheekR   = getLandmarkUV(454) * ortho;

    float2 eyes_mid  = 0.5 * (posL + posR);
    float2 eye_vec   = posR - posL;
    float  eyes_dist = max(length(eye_vec), 0.01);

    // Local face frame (robust to head roll & horizontal mirroring)
    float2 face_right = eye_vec / eyes_dist;
    float2 face_down  = float2(-face_right.y, face_right.x);
    if (dot(chin - forehead, face_down) < 0.0) {
        face_down = -face_down;
    }

    // Estimate head yaw & pitch from nose position relative to cheeks & forehead-chin axis
    float2 cheek_mid = 0.5 * (cheekL + cheekR);
    float  face_w    = max(length(cheekR - cheekL), eyes_dist * 1.5);
    float  yaw       = clamp(dot(noseTip - cheek_mid, face_right) / (0.5 * face_w), -1.0, 1.0);

    float2 vert_mid  = 0.5 * (forehead + chin);
    float  face_h    = max(length(chin - forehead), eyes_dist * 1.5);
    float  pitch     = clamp(dot(noseTip - vert_mid, face_down) / (0.5 * face_h) - 0.05, -1.0, 1.0);

    // 3D perspective-projected laser beam directions from left & right eyes
    float yaw_shift = yaw * 2.15 * head_pose_tracking;
    float down_comp = clamp(beam_down_angle + pitch * 0.75 * head_pose_tracking, -0.35, 1.85);

    float2 dirL = safeNormalize(face_right * (yaw_shift - beam_spread) + face_down * down_comp);
    float2 dirR = safeNormalize(face_right * (yaw_shift + beam_spread) + face_down * down_comp);

    // Dramatic background darkening + warm amber contrast + radial vignette at peak gain
    float atm_level = clamp(beam_level, 0.0, 1.0);
    if (atm_level > 0.001 && scene_darken > 0.001) {
        float dist_from_eyes = length((uv_ortho - eyes_mid) / eyes_dist);
        float vignette = smoothstep(0.6, 4.5, dist_from_eyes);
        float darken = clamp(scene_darken * atm_level * (0.72 + 0.38 * vignette), 0.0, 0.88);

        // Cinema-like exposure drop + warm golden-amber backdrop tint so the beams pop
        float3 graded = pow(max(px.rgb, float3(0.0001, 0.0001, 0.0001)), float3(1.0 + 0.25 * atm_level, 1.0 + 0.25 * atm_level, 1.0 + 0.25 * atm_level));
        float3 warm_tint = lerp(float3(1.0, 1.0, 1.0), lerp(float3(1.0, 0.90, 0.72), laser_color.rgb, 0.25), atm_level * 0.55);
        px.rgb = graded * (1.0 - darken) * warm_tint;
    }

    // Subtle flicker across the whole flare/beam energy at high gain
    float global_flicker = 1.0 - 0.08 * atm_level * noise1d(time * 42.0);

    // Accumulate optical energy from all layers
    float eye_bloom = (
        eyeOrbBloom(uv_ortho, posL, eyes_dist, glow_level, beam_level)
        + eyeOrbBloom(uv_ortho, posR, eyes_dist, glow_level, beam_level)
    ) * halo_intensity;

    float flare = (
        anamorphicFlare(uv_ortho, posL, eyes_dist, glow_level, beam_level)
        + anamorphicFlare(uv_ortho, posR, eyes_dist, glow_level, beam_level)
    ) * 0.55 * halo_intensity;

    float starburst = radialStarburst(uv_ortho, eyes_mid, eyes_dist, beam_level) * halo_intensity;

    float beams = (
        perspectiveLaserBeam(uv_ortho, posL, dirL, eyes_dist, beam_level, 1.17)
        + perspectiveLaserBeam(uv_ortho, posR, dirR, eyes_dist, beam_level, 2.83)
    );

    // Subtle warm ambient scatter around the head/eyes at peak gain
    float ambient_r = length((uv_ortho - eyes_mid) / eyes_dist);
    float ambient_glow = (0.14 * beam_level * halo_intensity) / (1.0 + ambient_r * ambient_r * 0.85);

    float total_energy = (eye_bloom + flare + starburst + beams + ambient_glow) * global_flicker;

    if (total_energy > 0.00001) {
        float3 laser_rgb = emissionToColor(total_energy, laser_color.rgb);
        px.rgb = clamp(px.rgb + laser_rgb, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0));
    }

    // Composite blurred prerastered eye coloration (Steps 0-2) on top for crisp eye socket detail
    float3 px_interm_yuv = rgb2yuv(px_interm.rgb);
    float3 px_dest = lerp(
        px.rgb,
        clamp(px_interm.rgb * 0.72 + px.rgb * 0.72, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)),
        clamp(px_interm.a * px_interm_yuv.x, 0.0, 1.0)
    );

    return float4(clamp(px_dest, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)), px.a);
}
//----------------------------------------------------------------------------------------------------------------------

float4 EffectLinear(float2 uv) {
    if (current_step == 0) {
        return EffectLinear__step0(uv);
    }
    else if (current_step == 1) {
        return EffectLinear__step1(uv);
    }
    else if (current_step == 2) {
        return EffectLinear__step2(uv);
    }
    else {
        return EffectLinear__step3(uv);
    }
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
