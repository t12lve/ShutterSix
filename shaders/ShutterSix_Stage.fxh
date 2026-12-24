/*
 * ShutterSix_Stage.fxh
 * ====================
 * ShutterSix Stage: walls and hollow volumes around a subject, ray traced per pixel.
 * Part of ShutterSix (GPL-3.0-or-later). Included by ShutterSix_Optics.fx. Data and axes: src/world/stage.h.
 *
 * The ray of a pixel is dir = away + right * x * tan * aspect + up * y * tan, never normalised: its parameter t is
 * the distance along the view axis in metres, the unit of the depth. Each element is solved in its own axes.
 */

#define S6_STAGE 1

// How far a point of the game must stand off a surface to hide it, in metres.
#define S6_STAGE_SKIN 0.03
#define S6_STAGE_FAR  1e9

#ifndef S6_STAGE_OFFLINE // a run outside ReShade declares them in plain HLSL
// Set by the module at each frame. Camera: right, up, away, w = tan(vertical FOV / 2), near clip, 0.
// Elements, 4 each: place + heading, half size + shape, colour + cove radius, glow.
uniform int S6_StageCount < hidden = true; >;
uniform float4 S6_StageCamera[3] < hidden = true; >;
uniform float4 S6_StageElements[32] < hidden = true; >;
#endif

// What one element gives on one ray.
struct S6_StageFace
{
    float  t;      // exit of the ray, also set on a miss so that the edge can be found
    float3 n;      // unit normal of the face, local, towards the visible side
    float  shade;  // corner softening
    bool   valid;  // the ray shows this element
    bool   edge;   // a border of the element crosses this pixel
};

struct S6_StageHit
{
    float  t;       // S6_STAGE_FAR = nothing
    float3 color;   // linear
    float2 slope;   // change of t over one pixel to the right and one pixel down
    float  facing;  // |dot(normal, dir)|
    int    element; // -1 = nothing
    bool   edge;    // needs sub-samples
};

float3 S6_StageNonZero(float3 v)
{
    return float3(abs(v.x) < 1e-7 ? 1e-7 : v.x, abs(v.y) < 1e-7 ? 1e-7 : v.y, abs(v.z) < 1e-7 ? 1e-7 : v.z);
}

// World vector to the axes of an element: x right, y away, z up.
float3 S6_StageToLocal(float3 v, float heading)
{
    float c = cos(heading);
    float s = sin(heading);
    return float3(v.x * c + v.y * s, v.y * c - v.x * s, v.z);
}

// Metres that one output pixel covers along each local axis, on the plane through the hit.
float3 S6_StageFootprint(float t, float3 n, float3 d, float3 du, float3 dv)
{
    float nd = dot(n, d);
    nd = abs(nd) < 1e-5 ? 1e-5 : nd;
    return t * (abs(du - d * (dot(n, du) / nd)) + abs(dv - d * (dot(n, dv) / nd)));
}

// Corner softening by a surface at this distance.
float S6_StageCorner(float dist)
{
    float k = 1.0 - saturate(dist / 0.6);
    return 1.0 - 0.12 * k * k;
}

// A quadric changes sign over this pixel: its outline. d, du, dv and o are in the space of the unit quadric.
bool S6_StageOutline(float disc, float a, float b, float c, float3 o, float3 d, float3 du, float3 dv)
{
    float gu = 2.0 * b * dot(o, du) - 2.0 * dot(d, du) * c;
    float gv = 2.0 * b * dot(o, dv) - 2.0 * dot(d, dv) * c;
    return abs(disc) <= abs(gu) + abs(gv) && -b / a > 0.0;
}

S6_StageFace S6_StageWall(float3 o, float3 d, float3 du, float3 dv, float3 size, float nearClip)
{
    S6_StageFace f;
    f.t = -o.y / S6_StageNonZero(d).y;
    f.n = float3(0.0, d.y > 0.0 ? -1.0 : 1.0, 0.0);
    f.shade = 1.0;
    float3 p = o + d * f.t;
    float3 w = S6_StageFootprint(f.t, f.n, d, du, dv);
    float2 m = float2(size.x - abs(p.x), min(p.z, size.z - p.z));
    f.valid = f.t > nearClip && all(m >= 0.0);
    f.edge = f.t > nearClip && all(m >= -w.xz) && any(m <= w.xz);
    return f;
}

// Box and Tunnel. A volume shows its inner side only, which is where the ray leaves it, from inside or outside.
S6_StageFace S6_StageBox(float3 o, float3 d, float3 du, float3 dv, float3 size, float nearClip, bool open)
{
    S6_StageFace f;
    float3 extent = float3(size.x, size.y, 0.5 * size.z);
    float3 q = o - float3(0.0, 0.0, extent.z);
    float3 inv = 1.0 / S6_StageNonZero(d);
    float3 a = (-extent - q) * inv;
    float3 b = (extent - q) * inv;
    float3 lo = min(a, b);
    float3 hi = max(a, b);
    float enter = max(lo.x, max(lo.y, lo.z));
    f.t = min(hi.x, min(hi.y, hi.z));
    float3 axis = f.t == hi.z ? float3(0.0, 0.0, 1.0) : (f.t == hi.x ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0));
    f.n = d > 0.0 ? -axis : axis;
    float3 m = extent - abs(q + d * f.t);
    float3 w = S6_StageFootprint(f.t, f.n, d, du, dv);
    float3 others = m + axis * S6_STAGE_FAR; // the face of the exit is not its own border
    f.valid = f.t > max(enter, nearClip) && !(open && axis.y > 0.5);
    f.edge = f.t > nearClip && all(others >= -w) && any(others <= w);
    f.shade = S6_StageCorner(others.x) * S6_StageCorner(others.z) * (open ? 1.0 : S6_StageCorner(others.y));
    return f;
}

S6_StageFace S6_StageCylinder(float3 o, float3 d, float3 du, float3 dv, float3 size, float nearClip)
{
    S6_StageFace f;
    float3 scale = float3(1.0 / size.x, 1.0 / size.y, 0.0);
    float3 os = o * scale;
    float3 ds = d * scale;
    float a = max(dot(ds, ds), 1e-12);
    float b = dot(os, ds);
    float c = dot(os, os) - 1.0;
    float disc = b * b - a * c;
    float root = sqrt(max(disc, 0.0));
    float side = (-b + root) / a;
    float dz = S6_StageNonZero(d).z;
    float z0 = -o.z / dz;
    float z1 = (size.z - o.z) / dz;
    float cap = max(z0, z1);
    float enter = max((-b - root) / a, min(z0, z1));
    bool onCap = cap < side;
    f.t = min(cap, side);
    float3 p = o + d * f.t;
    float3 ps = p * scale;
    float3 radial = ps * scale; // gradient of the side
    f.n = onCap ? float3(0.0, 0.0, d.z > 0.0 ? -1.0 : 1.0) : -radial / max(length(radial), 1e-6);
    float3 w = S6_StageFootprint(f.t, f.n, d, du, dv);
    float m = onCap ? 1.0 - dot(ps, ps) : min(p.z, size.z - p.z);
    float mw = onCap ? 2.0 * dot(abs(radial), w) : w.z;
    f.valid = disc > 0.0 && f.t > max(enter, nearClip);
    f.edge = f.t > nearClip && ((disc > 0.0 && abs(m) <= mw) || S6_StageOutline(disc, a, b, c, os, ds, du * scale, dv * scale));
    f.shade = S6_StageCorner(onCap ? (1.0 - length(ps)) * min(size.x, size.y) : m);
    return f;
}

// Half ellipsoid closed by its floor.
S6_StageFace S6_StageDome(float3 o, float3 d, float3 du, float3 dv, float3 size, float nearClip)
{
    S6_StageFace f;
    float3 scale = 1.0 / size;
    float3 os = o * scale;
    float3 ds = d * scale;
    float a = dot(ds, ds);
    float b = dot(os, ds);
    float c = dot(os, os) - 1.0;
    float disc = b * b - a * c;
    float root = sqrt(max(disc, 0.0));
    float shell = (-b + root) / a;
    float dz = S6_StageNonZero(d).z;
    float ground = -o.z / dz;
    float enter = max((-b - root) / a, dz > 0.0 ? ground : -S6_STAGE_FAR);
    bool onFloor = dz < 0.0 && ground < shell;
    f.t = onFloor ? ground : shell;
    float3 p = o + d * f.t;
    float3 ps = p * scale;
    float3 grad = ps * scale;
    f.n = onFloor ? float3(0.0, 0.0, 1.0) : -grad / max(length(grad), 1e-6);
    float3 w = S6_StageFootprint(f.t, f.n, d, du, dv);
    float m = onFloor ? 1.0 - dot(ps.xy, ps.xy) : p.z;
    float mw = onFloor ? 2.0 * dot(abs(grad.xy), w.xy) : w.z;
    f.valid = disc > 0.0 && f.t > max(enter, nearClip);
    f.edge = f.t > nearClip && ((disc > 0.0 && abs(m) <= mw) || S6_StageOutline(disc, a, b, c, os, ds, du * scale, dv * scale));
    f.shade = S6_StageCorner(onFloor ? (1.0 - length(ps.xy)) * min(size.x, size.y) : m);
    return f;
}

// Floor, quarter circle and back wall: the inside of a convex profile, cut to the width, the front and the height.
S6_StageFace S6_StageCove(float3 o, float3 d, float3 du, float3 dv, float3 size, float radius, float nearClip)
{
    S6_StageFace f;
    float r = max(radius, 1e-3);
    float bend = size.y - r; // y where the floor starts to curve
    float3 safe = S6_StageNonZero(d);
    f.t = S6_STAGE_FAR;
    f.n = float3(0.0, 0.0, 1.0);

    float ground = -o.z / safe.z;
    if (safe.z < 0.0 && ground > nearClip && o.y + d.y * ground <= bend + 1e-3)
        f.t = ground;

    float wall = (size.y - o.y) / safe.y;
    if (safe.y > 0.0 && wall > nearClip && wall < f.t && o.z + d.z * wall >= r - 1e-3)
    {
        f.t = wall;
        f.n = float3(0.0, -1.0, 0.0);
    }

    float2 q = o.yz - float2(bend, r);
    float a = max(dot(d.yz, d.yz), 1e-12);
    float b = dot(q, d.yz);
    float c = dot(q, q) - r * r;
    float disc = b * b - a * c;
    float arc = (-b + sqrt(max(disc, 0.0))) / a;
    float2 k = q + d.yz * arc;
    if (disc > 0.0 && arc > nearClip && arc < f.t && k.x >= -1e-3 && k.y <= 1e-3)
    {
        f.t = arc;
        f.n = float3(0.0, -k.x, -k.y) / r;
    }

    float3 p = o + d * f.t;
    float3 w = S6_StageFootprint(f.t, f.n, d, du, dv);
    float3 m = float3(size.x - abs(p.x), p.y + size.y, size.z - p.z);
    f.valid = f.t < S6_STAGE_FAR && all(m >= 0.0);
    f.edge = f.t < S6_STAGE_FAR && all(m >= -w) && any(m <= w);

    // Outline of the curve seen from behind
    float2 touch = q - d.yz * (b / a);
    f.edge = f.edge || (touch.x >= 0.0 && touch.y <= 0.0
        && S6_StageOutline(disc, a, b, c, float3(0.0, q), float3(0.0, d.yz), float3(0.0, du.yz), float3(0.0, dv.yz)));
    f.shade = 1.0;
    return f;
}

// Nearest surface on the ray of one screen position.
S6_StageHit S6_StageTrace(float2 uv)
{
    float tanHalf = S6_StageCamera[0].w;
    float nearClip = S6_StageCamera[1].w;
    float3 right = S6_StageCamera[0].xyz * (tanHalf * (float(BUFFER_WIDTH) / float(BUFFER_HEIGHT)));
    float3 up = S6_StageCamera[1].xyz * tanHalf;
    float3 dir = S6_StageCamera[2].xyz + right * (uv.x * 2.0 - 1.0) + up * (1.0 - uv.y * 2.0);
    float3 stepRight = right * (2.0 / float(BUFFER_WIDTH));
    float3 stepDown = up * (-2.0 / float(BUFFER_HEIGHT));

    S6_StageHit hit;
    hit.t = S6_STAGE_FAR;
    hit.color = float3(0.0, 0.0, 0.0);
    hit.slope = float2(0.0, 0.0);
    hit.facing = 1.0;
    hit.element = -1;
    hit.edge = false;
    float edgeT = S6_STAGE_FAR; // nearest element with a border in this pixel
    int count = min(S6_StageCount, 8);

    [loop]
    for (int i = 0; i < count; ++i)
    {
        float4 place = S6_StageElements[i * 4];
        float4 size = S6_StageElements[i * 4 + 1];
        float4 colour = S6_StageElements[i * 4 + 2];
        int shape = int(size.w + 0.5);
        float3 o = S6_StageToLocal(-place.xyz, place.w);
        float3 d = S6_StageToLocal(dir, place.w);
        float3 du = S6_StageToLocal(stepRight, place.w);
        float3 dv = S6_StageToLocal(stepDown, place.w);

        S6_StageFace f;
        [branch]
        if (shape == 0)
            f = S6_StageWall(o, d, du, dv, size.xyz, nearClip);
        else if (shape == 1)
            f = S6_StageCove(o, d, du, dv, size.xyz, colour.w, nearClip);
        else if (shape == 4)
            f = S6_StageCylinder(o, d, du, dv, size.xyz, nearClip);
        else if (shape == 5)
            f = S6_StageDome(o, d, du, dv, size.xyz, nearClip);
        else
            f = S6_StageBox(o, d, du, dv, size.xyz, nearClip, shape == 3);

        if (f.edge)
            edgeT = min(edgeT, f.t);
        if (f.valid)
        {
            float nd = dot(f.n, d);
            nd = abs(nd) < 1e-5 ? 1e-5 : nd;
            float2 slope = -f.t * float2(dot(f.n, du), dot(f.n, dv)) / nd;
            // Floor and walls told apart, the ceiling darkest. Black stays black.
            float light = clamp((0.86 + 0.14 * f.n.z - 0.08 * abs(f.n.x)) * f.shade, 0.7, 1.0);
            float3 color = colour.rgb * light + S6_StageElements[i * 4 + 3].rgb;

            // Two surfaces that cross inside the pixel. Coplanar ones have the same slope and do not count.
            if (hit.element >= 0 && abs(f.t - hit.t) < dot(abs(slope - hit.slope), float2(1.0, 1.0)))
                edgeT = min(edgeT, min(f.t, hit.t));
            if (f.t < hit.t * 0.9999) // the first of two coplanar elements wins
            {
                hit.t = f.t;
                hit.color = color;
                hit.slope = slope;
                hit.facing = abs(nd);
                hit.element = i;
            }
        }
    }

    hit.edge = edgeT < S6_STAGE_FAR && edgeT <= hit.t * 1.02;
    return hit;
}

// Depth of the game in metres along the view axis.
float S6_StageMetres(float2 uv)
{
    float lin = ReShade::GetLinearizedDepth(uv);
    return S6_StageCamera[1].w * (1.0 + (RESHADE_DEPTH_LINEARIZATION_FAR_PLANE - 1.0) * lin) / max(1.0 - lin, 1e-7);
}

// A point of the game within the skin of the floor of any element. p is relative to the camera.
bool S6_StageOnFloor(float3 p)
{
    bool found = false;
    int count = min(S6_StageCount, 8);
    [loop]
    for (int i = 0; i < count; ++i)
    {
        float4 place = S6_StageElements[i * 4];
        float4 size = S6_StageElements[i * 4 + 1];
        float3 q = p - place.xyz;
        if (size.w > 0.5 && abs(q.z) <= S6_STAGE_SKIN) // every shape but the wall has a floor
        {
            float3 local = S6_StageToLocal(q, place.w);
            found = found || all(abs(local.xy) <= size.xy + S6_STAGE_SKIN);
        }
    }
    return found;
}

// The skin rule, on the depth z of the game along dir. A point on a floor of the stage hides nothing: without this a
// strip of real ground would show at the foot of every wall that stands on that floor.
bool S6_StageHides(float z, float limit, float3 dir)
{
    bool hides = false;
    [branch]
    if (z < limit)
        hides = !S6_StageOnFloor(dir * z);
    return hides;
}

// Share of the surface that the game leaves visible at this position. The depth of the game has fewer pixels than
// the image: between two surfaces it holds a ramp, so an outline is cut at the middle of the ramp.
float S6_StageSeen(float2 uv, S6_StageHit hit)
{
    static const float2 ring[9] = {
        float2(0.0, 0.0), float2(-1.0, -1.0), float2(1.0, -1.0), float2(-1.0, 1.0), float2(1.0, 1.0),
        float2(-1.4, 0.0), float2(1.4, 0.0), float2(0.0, -1.4), float2(0.0, 1.4)
    };
    // A disc of 1.4 pixels in radius: enough to remove the noise of the ramp and to smooth the stairs
    static const float2 fine[12] = {
        float2(-0.33, -0.10), float2(0.10, -0.33), float2(0.33, 0.10), float2(-0.10, 0.33),
        float2(-0.95, -0.35), float2(-0.35, -0.95), float2(0.35, -0.95), float2(0.95, -0.35),
        float2(0.95, 0.35), float2(0.35, 0.95), float2(-0.35, 0.95), float2(-0.95, 0.35)
    };
    float2 pixel = float2(1.0 / float(BUFFER_WIDTH), 1.0 / float(BUFFER_HEIGHT));
    float radius = max(3.0 * float(BUFFER_HEIGHT) / 2160.0, 1.0);

    float tanHalf = S6_StageCamera[0].w;
    float3 dir = S6_StageCamera[2].xyz
        + S6_StageCamera[0].xyz * (tanHalf * (float(BUFFER_WIDTH) / float(BUFFER_HEIGHT)) * (uv.x * 2.0 - 1.0))
        + S6_StageCamera[1].xyz * (tanHalf * (1.0 - uv.y * 2.0));
    float limit = hit.t - S6_STAGE_SKIN / hit.facing;

    float nearest = S6_STAGE_FAR; // of the points that hide
    float farthest = 0.0;         // of the points that do not
    int hidden = 0;
    [unroll]
    for (int i = 0; i < 5; ++i)
    {
        float2 off = ring[i] * radius;
        float z = S6_StageMetres(uv + off * pixel);
        if (S6_StageHides(z, limit + dot(hit.slope, off), dir))
        {
            nearest = min(nearest, z);
            ++hidden;
        }
        else
        {
            farthest = max(farthest, z);
        }
    }

    float seen = hidden == 0 ? 1.0 : 0.0;
    [branch]
    if (hidden > 0 && hidden < 5)
    {
        [unroll]
        for (int j = 5; j < 9; ++j)
        {
            float2 off = ring[j] * radius;
            float z = S6_StageMetres(uv + off * pixel);
            if (S6_StageHides(z, limit + dot(hit.slope, off), dir))
                nearest = min(nearest, z);
            else
                farthest = max(farthest, z);
        }

        // A steep spot is inside a ramp, a flat one is a real surface between the two
        float centre = S6_StageMetres(uv);
        bool steep = false;
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            float z = S6_StageMetres(uv + ring[k + 1] * pixel);
            steep = steep || abs(z - centre) > 0.03 * min(z, centre);
        }
        // Middle in raw depth, which is what the ramp is linear in. A little towards the near side: the colours of the
        // game mix the old background into the outline, so it is better to cover that pixel.
        float middle = steep && farthest > 0.0 ? 1.0 / (0.6 / nearest + 0.4 / farthest) : S6_STAGE_FAR;
        float open = 0.0;

        [unroll]
        for (int s = 0; s < 12; ++s)
        {
            float2 off = fine[s] * 1.4;
            float z = S6_StageMetres(uv + off * pixel);
            if (!(z < middle && S6_StageHides(z, limit + dot(hit.slope, off), dir)))
                open += 1.0 / 12.0;
        }
        seen = smoothstep(0.2, 0.8, open);
    }
    return seen;
}

// Colour (rgb, linear) and coverage (a) of the stage in one pixel. t = its depth in metres.
float4 S6_StagePixel(float2 uv, out float t)
{
    // Sample positions of the 8x MSAA pattern, in pixels
    static const float2 jitter[8] = {
        float2(0.0625, -0.1875), float2(-0.0625, 0.1875), float2(0.3125, 0.0625), float2(-0.1875, -0.3125),
        float2(-0.3125, 0.3125), float2(-0.4375, -0.0625), float2(0.1875, 0.4375), float2(0.4375, -0.4375)
    };
    S6_StageHit hit = S6_StageTrace(uv);
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    t = hit.t;

    [branch]
    if (hit.edge)
    {
        float2 pixel = float2(1.0 / float(BUFFER_WIDTH), 1.0 / float(BUFFER_HEIGHT));
        float3 sum = float3(0.0, 0.0, 0.0);
        float total = 0.0;
        [loop]
        for (int i = 0; i < 8; ++i)
        {
            float2 at = uv + jitter[i] * pixel;
            S6_StageHit part = S6_StageTrace(at);
            if (part.element >= 0)
            {
                float seen = S6_StageSeen(at, part);
                sum += part.color * seen;
                total += seen;
                if (hit.element < 0)
                    t = min(t, part.t);
            }
        }
        result = float4(sum / max(total, 1e-6), total / 8.0);
    }
    else if (hit.element >= 0)
    {
        result = float4(hit.color, S6_StageSeen(uv, hit));
    }
    return result;
}

// Linear light (BT.709, 1.0 = reference white) to the back buffer.
float3 S6_StageEncode(float3 color)
{
#if BUFFER_COLOR_SPACE == 2 // scRGB: 1.0 = 80 nits
    float3 result = color * (203.0 / 80.0);
#elif BUFFER_COLOR_SPACE == 3 || BUFFER_COLOR_SPACE == 4
    float3 wide = float3(
        dot(color, float3(0.627404, 0.329283, 0.043313)),
        dot(color, float3(0.069097, 0.919540, 0.011362)),
        dot(color, float3(0.016391, 0.088013, 0.895595)));
    #if BUFFER_COLOR_SPACE == 3 // HDR10: PQ, BT.2020
    float3 y = pow(abs(wide) * (203.0 / 10000.0), 0.1593017578125);
    float3 pq = pow(abs((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y)), 78.84375);
    float3 result = wide > 0.0 ? pq : float3(0.0, 0.0, 0.0); // PQ(0) is not exactly 0
    #else // HLG, BT.2020, for a 1000 nit display: 203 nits = 75 % signal
    float3 shown = wide * (203.0 / 1000.0);
    float lum = dot(shown, float3(0.2627, 0.6780, 0.0593));
    float3 scene = saturate(shown * pow(max(lum, 1e-6), -1.0 / 6.0));
    float3 low = sqrt(3.0 * scene);
    float3 high = 0.17883277 * log(max(12.0 * scene - 0.28466892, 1e-6)) + 0.55991073;
    float3 result = scene <= 1.0 / 12.0 ? low : high;
    #endif
#else // sRGB
    float3 sdr = color / max(1.0, max(color.r, max(color.g, color.b))); // keeps the hue above 1
    float3 curve = 1.055 * pow(abs(sdr), 1.0 / 2.4) - 0.055;
    float3 result = sdr <= 0.0031308 ? sdr * 12.92 : curve;
#endif
    return result;
}

// Pass 1: the stage over the image, blended by its coverage. The technique leaves alpha alone.
float4 PS_S6StageColor(float4 vpos : SV_Position, float2 texcoord : TEXCOORD) : SV_Target
{
    if (S6_StageCount <= 0)
        discard;
    float t;
    float4 stage = S6_StagePixel(texcoord, t);
    if (stage.a <= 0.0)
        discard;
    return float4(S6_StageEncode(stage.rgb), stage.a);
}

// Pass 2: the linear depth of the frame with the stage in it.
float PS_S6StageDepth(float4 vpos : SV_Position, float2 texcoord : TEXCOORD) : SV_Target
{
    float lin = ReShade::GetLinearizedDepth(texcoord);
    [branch]
    if (S6_StageCount > 0)
    {
        float t;
        float4 stage = S6_StagePixel(texcoord, t);
        float nearClip = S6_StageCamera[1].w;
        if (stage.a >= 0.5)
            lin = saturate((t - nearClip) / (t + (RESHADE_DEPTH_LINEARIZATION_FAR_PLANE - 1.0) * nearClip));
    }
    return lin;
}
