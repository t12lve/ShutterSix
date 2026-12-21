/*
 * ShutterSix_Optics.fx
 * ====================
 * Single-pass optical & color grading shader for ReShade 6.8+.
 * Part of ShutterSix (GPL-3.0-or-later).
 *
 * Uniforms are editable in the ReShade overlay and driven programmatically
 * by ShutterSix_Pipe.addon64 over Local\ShutterSix_IPC_v1.
 *
 * 2D-Unwrapped 3D LUT Texture Layout (matches src/lut/cube_lut.h):
 *   - Fixed GPU allocation: Width = 65 * 65 (4225), Height = 65, Format = RGBA16F.
 *   - Dynamic active size N = clamp(S6_LutSize, 2, 65) (typically 17, 33, or 65).
 *   - Stored in the top-left (N * N) x N region:
 *       texel_x = b * N + r   (r, b in [0, N-1])
 *       texel_y = g           (g    in [0, N-1])
 *   - Normalized UV sampling with exact half-texel inset per slice prevents
 *     cross-slice bleeding regardless of N:
 *       u(b_i, r) = (b_i * N + 0.5 + r * (N - 1)) / (65.0 * 65.0)
 *       v(g)      = (0.5 + g * (N - 1)) / 65.0
 *     with manual linear interpolation between slice b0 and b1.
 */

#include "ReShade.fxh"

#ifndef S6_LUT_MAX_DIM
    #define S6_LUT_MAX_DIM 65
#endif

#define S6_LUT_TEX_WIDTH  (S6_LUT_MAX_DIM * S6_LUT_MAX_DIM)
#define S6_LUT_TEX_HEIGHT S6_LUT_MAX_DIM
#define S6_PI             3.14159265358979323846

// ============================================================================
// Uniforms
// ============================================================================

uniform bool S6_BypassAll <
    ui_category = "Master";
    ui_label = "Bypass All Effects";
    ui_tooltip = "Passes raw frame through unchanged (for clean beauty captures).";
> = false;

// --- Fisheye / Wide-Angle Optics ---
uniform int S6_FisheyeMode <
    ui_category = "Optics — Fisheye";
    ui_label = "Projection Mode";
    ui_type = "combo";
    ui_items = "Off\0Stereographic\0Equidistant\0Equisolid\0";
    ui_tooltip = "Optical projection model matching full-frame fisheye lenses.";
> = 0;

uniform float S6_FisheyeStrength <
    ui_category = "Optics — Fisheye";
    ui_label = "Strength";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 1.5;
    ui_step = 0.005;
> = 0.0;

uniform bool S6_FisheyeCircular <
    ui_category = "Optics — Fisheye";
    ui_label = "Circular Image Circle";
    ui_tooltip = "When off, auto-crops to fill the frame. When on, renders full optical circle.";
> = false;

uniform float S6_FisheyeChromatic <
    ui_category = "Optics — Fisheye";
    ui_label = "Lateral Chromatic Aberration";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 0.05;
    ui_step = 0.0005;
> = 0.0;

// --- Depth of Field (6-blade Hexagonal Iris) ---
uniform bool S6_DofEnabled <
    ui_category = "Optics — Depth of Field";
    ui_label = "Enable Optical DoF";
    ui_tooltip = "6-blade hexagonal ShutterSix iris bokeh driven by linearized depth.";
> = false;

uniform float S6_DofFocusDist <
    ui_category = "Optics — Depth of Field";
    ui_label = "Focus Distance (Linear Depth)";
    ui_type = "slider";
    ui_min = 0.001;
    ui_max = 1.0;
    ui_step = 0.001;
> = 0.08;

uniform float S6_DofAperture <
    ui_category = "Optics — Depth of Field";
    ui_label = "Aperture (f-stop)";
    ui_type = "slider";
    ui_min = 1.2;
    ui_max = 22.0;
    ui_step = 0.1;
> = 2.8;

uniform float2 S6_DofFocusPoint <
    ui_category = "Optics — Depth of Field";
    ui_label = "Click-Focus UV";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 1.0;
    ui_step = 0.001;
> = float2(0.5, 0.5);

uniform bool S6_DofUseClickFocus <
    ui_category = "Optics — Depth of Field";
    ui_label = "Use Click-Focus Point";
    ui_tooltip = "When enabled, samples focus distance from linearized depth at S6_DofFocusPoint.";
> = false;

uniform float S6_DofMaxBlur <
    ui_category = "Optics — Depth of Field";
    ui_label = "Max Bokeh Radius (px)";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 16.0;
    ui_step = 0.1;
> = 6.0;

// --- 3D .cube LUT Color Grading ---
uniform bool S6_LutEnabled <
    ui_category = "Color — 3D LUT";
    ui_label = "Enable 3D LUT";
> = false;

uniform float S6_LutIntensity <
    ui_category = "Color — 3D LUT";
    ui_label = "LUT Intensity";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 1.0;
    ui_step = 0.005;
> = 1.0;

uniform int S6_LutSize <
    ui_category = "Color — 3D LUT";
    ui_label = "LUT Grid Size";
    ui_type = "slider";
    ui_min = 17;
    ui_max = 65;
    ui_step = 1;
    ui_tooltip = "Active LUT dimension (17, 33, or 65) uploaded into S6_LutTex.";
> = 33;

// --- Film Grain & Optical Vignette ---
uniform float S6_GrainIntensity <
    ui_category = "Film & Lens Finish";
    ui_label = "Film Grain";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 0.25;
    ui_step = 0.002;
> = 0.0;

uniform float S6_VignetteIntensity <
    ui_category = "Film & Lens Finish";
    ui_label = "Optical Vignette (cos^4)";
    ui_type = "slider";
    ui_min = 0.0;
    ui_max = 1.0;
    ui_step = 0.005;
> = 0.0;

// --- Built-in ReShade Sources ---
uniform float S6_Timer < source = "timer"; >;

// ============================================================================
// Textures & Samplers
// ============================================================================

texture S6_LutTex < pooled = false; >
{
    Width  = S6_LUT_TEX_WIDTH;
    Height = S6_LUT_TEX_HEIGHT;
    Format = RGBA16F;
};

sampler S6_LutSampler
{
    Texture   = S6_LutTex;
    AddressU  = CLAMP;
    AddressV  = CLAMP;
    MinFilter = LINEAR;
    MagFilter = LINEAR;
    MipFilter = POINT;
};

sampler S6_BackBufferLinear
{
    Texture   = ReShade::BackBufferTex;
    AddressU  = CLAMP;
    AddressV  = CLAMP;
    MinFilter = LINEAR;
    MagFilter = LINEAR;
    MipFilter = POINT;
};

// ============================================================================
// Helper Functions
// ============================================================================

float S6_Luma(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Fast deterministic hash (no sin banding across resolutions)
float S6_Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

// Remap normalized screen UV through selected optical fisheye projection.
// Returns false if pixel lies outside the circular image mask.
bool S6_DistortFisheyeUV(float2 uv, int mode, float strength, bool circular, out float2 outUV)
{
    outUV = uv;
    if (mode <= 0 || strength <= 1e-4)
        return true;

    float aspect = ReShade::AspectRatio;
    float2 centered = (uv - 0.5) * 2.0;
    centered.x *= aspect;

    // Normalize radius relative to corner (auto-crop) or inscribed circle (circular)
    float maxCornerR = sqrt(aspect * aspect + 1.0);
    float normBase = circular ? 1.0 : maxCornerR;
    float2 p = centered / normBase;
    float r = length(p);

    if (circular && r > 1.0)
        return false;

    // Map strength (0..1.5) to angular distortion coefficient k
    float k = strength * 1.15;
    float theta = r * k;
    float srcR = r;

    if (mode == 1)
    {
        // Stereographic: r_d = 2 * tan(theta / 2)
        float denom = max(2.0 * tan(0.5 * k), 1e-4);
        srcR = (2.0 * tan(0.5 * theta)) / denom;
    }
    else if (mode == 2)
    {
        // Equidistant: r_d = theta
        srcR = theta / max(k, 1e-4);
    }
    else // mode == 3
    {
        // Equisolid: r_d = 2 * sin(theta / 2)
        float halfTheta = clamp(0.5 * theta, 0.0, 0.49 * S6_PI);
        float denom = max(2.0 * sin(clamp(0.5 * k, 0.0, 0.49 * S6_PI)), 1e-4);
        srcR = (2.0 * sin(halfTheta)) / denom;
    }

    float scale = (r > 1e-5) ? (srcR / r) : 1.0;

    // Subtle auto-zoom in non-circular mode so edges stay comfortably inside [0, 1]
    if (!circular)
    {
        float zoom = 1.0 / (1.0 + 0.06 * saturate(strength));
        scale *= zoom;
    }

    float2 mapped = p * scale * normBase;
    mapped.x /= aspect;
    outUV = mapped * 0.5 + 0.5;
    return true;
}

float3 S6_SampleFisheyeChromatic(float2 uv, int mode, float strength, bool circular, float caAmount)
{
    float2 centerUV;
    if (!S6_DistortFisheyeUV(uv, mode, strength, circular, centerUV))
        return float3(0.0, 0.0, 0.0);

    if (mode <= 0 || strength <= 1e-4 || caAmount <= 1e-5)
        return tex2D(S6_BackBufferLinear, centerUV).rgb;

    float2 dir = centerUV - 0.5;
    float r2 = dot(dir, dir);
    float2 offset = dir * (caAmount * r2 * 2.0);

    float r = tex2D(S6_BackBufferLinear, saturate(centerUV + offset)).r;
    float g = tex2D(S6_BackBufferLinear, saturate(centerUV)).g;
    float b = tex2D(S6_BackBufferLinear, saturate(centerUV - offset)).b;
    return float3(r, g, b);
}

// Compute signed Circle of Confusion radius in pixels.
float S6_ComputeCoC(float depth, float focusDist, float aperture, float maxBlur)
{
    if (maxBlur <= 1e-4)
        return 0.0;

    float delta = depth - focusDist;
    // Normalize aperture so f/1.2 yields wide bokeh and f/22 yields near-infinite DoF
    float fScale = clamp(2.8 / max(aperture, 1.2), 0.05, 2.5);
    float denom = max(depth, 0.002) * max(focusDist, 0.002);
    float coc = (abs(delta) / (sqrt(denom) + 0.02)) * fScale * maxBlur;
    return clamp(coc, 0.0, maxBlur);
}

// 6-blade hexagonal ShutterSix iris gather filter
float3 S6_ApplyHexDof(float2 uv, float3 centerColor)
{
    float depth = ReShade::GetLinearizedDepth(uv);
    float focusDist = S6_DofUseClickFocus
        ? ReShade::GetLinearizedDepth(saturate(S6_DofFocusPoint))
        : S6_DofFocusDist;
    focusDist = max(focusDist, 0.001);

    float centerCoC = S6_ComputeCoC(depth, focusDist, S6_DofAperture, S6_DofMaxBlur);
    if (centerCoC < 0.25)
        return centerColor;

    float2 texel = ReShade::PixelSize;
    float3 accum = centerColor;
    float weightSum = 1.0;

    // 6 iris vertices aligned with ShutterSix 6-blade aperture motif
    static const int kBlades = 6;
    static const int kRings = 3;

    float2 verts[kBlades];
    [unroll]
    for (int i = 0; i < kBlades; ++i)
    {
        float ang = (float(i) / float(kBlades)) * (2.0 * S6_PI) + (S6_PI / 6.0);
        verts[i] = float2(cos(ang), sin(ang));
    }

    // Ring sampling along hexagonal perimeter + midpoint edges
    [unroll]
    for (int ring = 1; ring <= kRings; ++ring)
    {
        float ringT = float(ring) / float(kRings);
        float radiusPx = centerCoC * ringT;
        int stepsPerEdge = ring;

        [unroll]
        for (int b = 0; b < kBlades; ++b)
        {
            float2 v0 = verts[b];
            float2 v1 = verts[(b + 1) % kBlades];

            for (int s = 0; s < stepsPerEdge; ++s)
            {
                float t = float(s) / float(stepsPerEdge);
                float2 dir = lerp(v0, v1, t);
                float2 sampleUV = saturate(uv + dir * texel * radiusPx);

                float sampleDepth = ReShade::GetLinearizedDepth(sampleUV);
                float sampleCoC = S6_ComputeCoC(sampleDepth, focusDist, S6_DofAperture, S6_DofMaxBlur);

                // Prevent sharp foreground from bleeding onto blurred background incorrectly
                float w = (sampleDepth > depth)
                    ? 1.0
                    : smoothstep(0.0, max(radiusPx, 0.5), sampleCoC + 0.5);

                float3 sampleCol = tex2Dlod(S6_BackBufferLinear, float4(sampleUV, 0.0, 0.0)).rgb;

                // Subtle specular bokeh highlight energy preservation
                float lumaWeight = 1.0 + max(0.0, S6_Luma(sampleCol) - 0.75) * 0.6;
                float finalW = w * lumaWeight;

                accum += sampleCol * finalW;
                weightSum += finalW;
            }
        }
    }

    return accum / max(weightSum, 1e-4);
}

// Trilinear sample from the 2D-unwrapped 3D LUT texture S6_LutTex
float3 S6_SampleLut3D(float3 color, int lutSize)
{
    int N = clamp(lutSize, 2, S6_LUT_MAX_DIM);
    float nF = float(N);
    float nMinus1 = nF - 1.0;

    float3 c = saturate(color);
    float bCoord = c.b * nMinus1;
    float b0 = floor(bCoord);
    float b1 = min(b0 + 1.0, nMinus1);
    float bf = bCoord - b0;

    const float invW = 1.0 / float(S6_LUT_TEX_WIDTH);
    const float invH = 1.0 / float(S6_LUT_TEX_HEIGHT);

    float u0 = (b0 * nF + 0.5 + c.r * nMinus1) * invW;
    float u1 = (b1 * nF + 0.5 + c.r * nMinus1) * invW;
    float v  = (0.5 + c.g * nMinus1) * invH;

    float3 s0 = tex2Dlod(S6_LutSampler, float4(u0, v, 0.0, 0.0)).rgb;
    float3 s1 = tex2Dlod(S6_LutSampler, float4(u1, v, 0.0, 0.0)).rgb;
    return lerp(s0, s1, bf);
}

// Organic shadow/midtone weighted fine film grain
float3 S6_ApplyGrain(float3 color, float2 vpos, float intensity)
{
    if (intensity <= 1e-4)
        return color;

    float frameSeed = frac(S6_Timer * 0.001731);
    float2 grainPos = vpos + float2(frameSeed * 197.3, frameSeed * 311.7);

    // Triangular PDF from two uniform hashes for smoother analog grain response
    float n1 = S6_Hash12(grainPos);
    float n2 = S6_Hash12(grainPos + float2(17.13, 41.79));
    float grain = (n1 + n2 - 1.0);

    // Shadow/midtone envelope: rolls off gently in deep blacks and pure highlights
    float luma = saturate(S6_Luma(color));
    float envelope = lerp(0.45, 1.0, smoothstep(0.0, 0.18, luma)) * (1.0 - smoothstep(0.55, 1.0, luma) * 0.75);

    return max(0.0, color + grain * intensity * envelope * 0.35);
}

// Natural optical cos^4 lens vignette
float3 S6_ApplyVignette(float3 color, float2 uv, float intensity)
{
    if (intensity <= 1e-4)
        return color;

    float2 d = (uv - 0.5) * 2.0;
    d.x *= (ReShade::AspectRatio / 1.7777778);
    float r2 = dot(d, d);

    // Approximate cos(theta)^4 = 1 / (1 + k * r^2)^2
    float falloff = 1.0 / pow(1.0 + r2 * 0.38 * intensity, 2.0);
    return color * lerp(1.0, falloff, saturate(intensity));
}

// ============================================================================
// Pixel Shader
// ============================================================================

float4 PS_ShutterSixOptics(float4 vpos : SV_Position, float2 texcoord : TexCoord) : SV_Target
{
    if (S6_BypassAll)
        return tex2D(S6_BackBufferLinear, texcoord);

    float2 workUV = texcoord;
    float3 color;

    // 1. Optical fisheye distortion + lateral chromatic aberration
    if (S6_FisheyeMode > 0 && S6_FisheyeStrength > 1e-4)
    {
        if (!S6_DistortFisheyeUV(texcoord, S6_FisheyeMode, S6_FisheyeStrength, S6_FisheyeCircular, workUV))
            return float4(0.0, 0.0, 0.0, 1.0);

        color = S6_SampleFisheyeChromatic(
            texcoord,
            S6_FisheyeMode,
            S6_FisheyeStrength,
            S6_FisheyeCircular,
            S6_FisheyeChromatic);
    }
    else
    {
        color = tex2D(S6_BackBufferLinear, texcoord).rgb;
    }

    // 2. 6-blade hexagonal optical Depth of Field
    if (S6_DofEnabled && S6_DofMaxBlur > 0.05)
    {
        color = S6_ApplyHexDof(workUV, color);
    }

    // 3. 3D .cube LUT grading
    if (S6_LutEnabled && S6_LutIntensity > 1e-4)
    {
        float3 graded = S6_SampleLut3D(color, S6_LutSize);
        color = lerp(color, graded, saturate(S6_LutIntensity));
    }

    // 4. Natural optical cos^4 vignette
    color = S6_ApplyVignette(color, texcoord, S6_VignetteIntensity);

    // 5. Organic shadow/midtone fine film grain
    color = S6_ApplyGrain(color, vpos.xy, S6_GrainIntensity);

    return float4(color, 1.0);
}

// ============================================================================
// Technique
// ============================================================================

technique ShutterSix_Optics <
    ui_label = "ShutterSix Optics";
    ui_tooltip = "Optical fisheye, 6-blade hexagonal DoF, dynamic 3D .cube LUT, film grain, and cos^4 vignette.";
>
{
    pass
    {
        VertexShader = PostProcessVS;
        PixelShader  = PS_ShutterSixOptics;
    }
}
