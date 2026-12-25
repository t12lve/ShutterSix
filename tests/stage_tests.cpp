// SPDX-License-Identifier: GPL-3.0-or-later
#include "shuttersix_unit_tests.h"

#include "world/stage.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace s6::stage;
using s6::lights::SpotCascadeNode;

int g_passed = 0;
int g_failed = 0;

void Expect(bool cond, const char* name, const std::string& detail = {}) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "[FAIL] " << name;
        if (!detail.empty()) std::cout << " -- " << detail;
        std::cout << std::endl; // a later crash must not lose it
    }
}

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

bool Near3(const float* a, float x, float y, float z, float eps = 1e-3f) {
    return Near(a[0], x, eps) && Near(a[1], y, eps) && Near(a[2], z, eps);
}

float Rad(float deg) {
    return deg * 3.14159265358979f / 180.0f;
}

// World offset from `origin` in the local axes of a heading, as stage.h defines them.
void ToLocal(const float pos[3], const float origin[3], float headingDeg, float out[3]) {
    const float c = std::cos(Rad(headingDeg));
    const float s = std::sin(Rad(headingDeg));
    const float dx = pos[0] - origin[0];
    const float dy = pos[1] - origin[1];
    out[0] = c * dx + s * dy;
    out[1] = -s * dx + c * dy;
    out[2] = pos[2] - origin[2];
}

Element PresetElement(const char* id) {
    return Presets()[static_cast<std::size_t>(PresetFromId(id))].element;
}

Stage StageOf(std::initializer_list<const char*> ids) {
    Stage stage;
    for (const char* id : ids) stage.elements[static_cast<std::size_t>(stage.count++)] = PresetElement(id);
    return stage;
}

Request Req(Op op, int index = 0, int value = 0) {
    Request r;
    r.op = op;
    r.index = index;
    r.value = value;
    return r;
}

void TestPresetsAndValues() {
    const char* ids[] = { "plain_wall", "led_wall", "studio_cove", "black_box", "colour_box", "tunnel", "cylinder", "dome",
                          "real_box", "obsidian_box", "light_wall", "backlight", "led_rectangle", "led_square", "led_ring",
                          "shadow_blinds", "shadow_window", "shadow_leaves", "light_tubes" };
    const Shape shapes[] = { Shape::LightWall, Shape::LedWall, Shape::Cove, Shape::ObsidianBox, Shape::Box, Shape::Tunnel, Shape::Cylinder,
                             Shape::Dome, Shape::RealBox, Shape::ObsidianBox, Shape::LightWall, Shape::Backlight,
                             Shape::LedRectangle, Shape::LedSquare, Shape::LedRing, Shape::ShadowBlinds,
                             Shape::ShadowWindow, Shape::ShadowLeaves, Shape::LightTubes };
    Expect(Presets().size() == 19, "stage.presets.count");
    for (int i = 0; i < 19 && i < static_cast<int>(Presets().size()); ++i) {
        const Preset& p = Presets()[static_cast<std::size_t>(i)];
        Expect(std::string(p.id) == ids[i] && PresetFromId(ids[i]) == i, "stage.presets.order", ids[i]);
        Expect(p.shape == shapes[i] && ShapeOf(p.element) == shapes[i] && p.element.preset == i, "stage.presets.shape", ids[i]);
        Expect(Sanitize(p.element) == p.element && p.element.enabled, "stage.presets.in_range", ids[i]);
    }
    Expect(PresetFromId("pyramid") == -1, "stage.presets.unknown");
    Expect(PresetElement("led_wall").lightOn && PresetElement("led_wall").saturation > 0.5f, "stage.presets.led_wall");
    Expect(!PresetElement("studio_cove").lightOn && PresetElement("studio_cove").saturation == 0.0f, "stage.presets.cove");
    Expect(!PresetElement("black_box").lightOn && PresetElement("black_box").brightness == 0.0f, "stage.presets.black_box");
    Expect(!PresetElement("plain_wall").lightOn && PresetElement("plain_wall").saturation == 0.0f, "stage.presets.plain");
    Expect(IsBackground(Shape::Cove) && IsBackground(Shape::LedWall) && IsBackground(Shape::LightWall) &&
               !IsBackground(Shape::Box) && !IsBackground(Shape::Dome),
           "stage.presets.background");

    Element e = PresetElement("dome");
    e.size[0] = 0.01f;
    e.size[1] = 999.0f;
    Expect(CoveRadius(PresetElement("studio_cove")) == 1.5f, "stage.cove_radius.cap");
    Element low = PresetElement("studio_cove");
    low.size[1] = 1.0f;
    low.size[2] = 4.0f;
    Expect(Near(CoveRadius(low), 0.5f), "stage.cove_radius.depth");
    low.size[1] = 6.0f;
    low.size[2] = 0.6f;
    Expect(Near(CoveRadius(low), 0.3f), "stage.cove_radius.height");

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    Element s = Sanitize(e);
    Expect(s.size[0] == kMinSizeM && s.size[1] == kMaxSizeM, "stage.sanitize.size_range");
    e = PresetElement("colour_box");
    e.preset = 200;
    e.pos[0] = nan;
    e.pos[2] = inf;
    e.headingDeg = -inf;
    e.size[2] = nan;
    e.hue = -30.0f;
    e.saturation = 4.0f;
    e.brightness = -1.0f;
    e.intensity = 1e9f;
    e.range = nan;
    s = Sanitize(e);
    Expect(s.preset == 0, "stage.sanitize.preset");
    Expect(s.pos[0] == 0.0f && s.pos[2] == 0.0f && s.headingDeg == 0.0f, "stage.sanitize.place");
    Expect(std::isfinite(s.size[2]) && s.size[2] >= kMinSizeM, "stage.sanitize.size_nan");
    Expect(Near(s.hue, 330.0f), "stage.sanitize.negative_hue");
    Expect(s.saturation == 1.0f && s.brightness == 0.0f && s.intensity == kMaxIntensity, "stage.sanitize.colour_range");
    Expect(std::isfinite(s.range) && s.range >= 1.0f && s.range <= 50.0f, "stage.sanitize.range");
    Element low2 = PresetElement("dome");
    low2.range = 0.0f;
    low2.saturation = -1.0f;
    low2.brightness = 2.0f;
    low2.intensity = -3.0f;
    s = Sanitize(low2);
    Expect(s.range == 1.0f && s.saturation == 0.0f && s.brightness == 1.0f && s.intensity == 0.0f, "stage.sanitize.other_ends");
    low2.range = 999.0f;
    Expect(Sanitize(low2).range == 50.0f, "stage.sanitize.range_top");
    e.hue = -1e-7f;
    Expect(Sanitize(e).hue < 360.0f, "stage.sanitize.hue_below_360");
    e.hue = inf;
    Expect(std::isfinite(Sanitize(e).hue), "stage.sanitize.hue_inf");

    float rgb[3]{};
    HueToLinearRgb(0.0f, 1.0f, rgb);
    Expect(Near3(rgb, 1.0f, 0.0f, 0.0f), "stage.hue.red");
    HueToLinearRgb(120.0f, 1.0f, rgb);
    Expect(Near3(rgb, 0.0f, 1.0f, 0.0f), "stage.hue.green");
    HueToLinearRgb(240.0f, 1.0f, rgb);
    Expect(Near3(rgb, 0.0f, 0.0f, 1.0f), "stage.hue.blue");
    HueToLinearRgb(200.0f, 0.0f, rgb);
    Expect(Near3(rgb, 1.0f, 1.0f, 1.0f), "stage.hue.neutral");
    HueToLinearRgb(0.0f, 0.5f, rgb);
    Expect(Near3(rgb, 1.0f, 0.214041f, 0.214041f), "stage.hue.linear");
}

// The axes of an object that the game rolls, then pitches, then turns
struct PanelAxes {
    float right[3], face[3], up[3]; // its own X, Y and Z
    explicit PanelAxes(const Panel& p) {
        const float cr = std::cos(p.rollRad), sr = std::sin(p.rollRad);
        const float cp = std::cos(p.pitchRad), sp = std::sin(p.pitchRad);
        const float cy = std::cos(p.yawRad), sy = std::sin(p.yawRad);
        const float x[3] = { cy, sy, 0.0f }, y[3] = { -sy * cp, cy * cp, sp }, z[3] = { sy * sp, -cy * sp, cp };
        for (int i = 0; i < 3; ++i) {
            right[i] = cr * x[i] - sr * z[i];
            face[i] = y[i];
            up[i] = sr * x[i] + cr * z[i];
        }
    }
};

float Dot(const float* a, const float* b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The lit side of a panel. A sheet of light shines along its Z, from just under its origin. A wall of a room shows its +Y.
struct Face {
    float mid[3]{}, normal[3]{};
    explicit Face(const Panel& p) {
        const PanelAxes a(p);
        const bool sheet = p.model == kLightModel;
        for (int i = 0; i < 3; ++i) {
            normal[i] = sheet ? a.up[i] : a.face[i];
            mid[i] = p.pos[i] - (sheet ? kLightFaceM * p.scale * a.up[i] : 0.0f);
        }
    }
    float Front(const float point[3]) const { // > 0 = on the lit side
        const float d[3] = { point[0] - mid[0], point[1] - mid[1], point[2] - mid[2] };
        return Dot(d, normal);
    }
};

void ToWorld(const Element& e, const float p[3], float out[3]) {
    const float c = std::cos(Rad(e.headingDeg));
    const float s = std::sin(Rad(e.headingDeg));
    out[0] = e.pos[0] + c * p[0] - s * p[1];
    out[1] = e.pos[1] + s * p[0] + c * p[1];
    out[2] = e.pos[2] + p[2];
}

// One element away from the origin and turned. Without a size it keeps the one of its preset.
Stage Turned(const char* id, const float* size = nullptr) {
    Stage stage = StageOf({ id });
    Element& e = stage.elements[0];
    if (size) std::copy(size, size + 3, e.size);
    e.pos[0] = 100.0f;
    e.pos[1] = -40.0f;
    e.pos[2] = 12.0f;
    e.headingDeg = 37.0f;
    return stage;
}

constexpr float kFloorM = 0.08f; // the sheet of the floor of a volume, over the ground

// The inside of a volume of light in the axes of its element, above its floor. Every one of them is convex.
bool Inside(const Element& e, const float p[3]) {
    const float a = 0.5f * e.size[0];
    const float b = 0.5f * e.size[1];
    const float h = e.size[2];
    if (p[2] < kFloorM || p[2] > h) return false;
    const float u = p[0] / a;
    const float v = p[1] / b;
    if (ShapeOf(e) == Shape::Cylinder) return u * u + v * v <= 1.0f;
    if (ShapeOf(e) == Shape::Dome) return u * u + v * v + (p[2] / h) * (p[2] / h) <= 1.0f;
    if (std::fabs(u) > 1.0f || std::fabs(v) > 1.0f) return false;
    if (ShapeOf(e) != Shape::Cove) return true;
    const float r = CoveRadius(e);
    const float dy = p[1] - (b - r);
    const float dz = p[2] - kFloorM - r;
    return dy <= 0.0f || dz >= 0.0f || dy * dy + dz * dz <= r * r;
}

// Where a view may leave: the ends of a tunnel, the front, the sides and the top of a cove. 3 % is spared at their edges.
bool Open(const Element& e, const float p[3]) {
    if (ShapeOf(e) == Shape::Tunnel) return std::fabs(p[1]) > 0.485f * e.size[1];
    return ShapeOf(e) == Shape::Cove &&
           (std::fabs(p[0]) > 0.485f * e.size[0] || p[1] < -0.485f * e.size[1] || p[2] > 0.97f * e.size[2]);
}

// From inside a volume, every line of sight must end on the lit side of a sheet, and no sheet may stand inside.
void TestVolumes() {
    const float kSmall[3] = { 1.0f, 1.2f, 1.1f };
    const float kLarge[3] = { 40.0f, 50.0f, 25.0f };
    const float kUneven[3] = { 3.0f, 9.0f, 2.2f };
    constexpr int kRays = 600;
    for (const char* id : { "colour_box", "tunnel", "cylinder", "dome", "studio_cove" }) {
        for (const float* size : { static_cast<const float*>(nullptr), kSmall, kLarge, kUneven }) {
            const Stage stage = Turned(id, size);
            const Element& e = stage.elements[0];
            const std::vector<Panel> panels = GamePanels(stage);
            int missed = 0;
            float behind = 0.0f; // how far the inside reaches behind a face
            std::string first;
            for (int from = 0; from < 5 * 5 * 3; ++from) {
                constexpr float kAcross[5] = { -0.9f, -0.6f, 0.0f, 0.6f, 0.9f };
                constexpr float kUp[3] = { 0.05f, 0.5f, 0.9f };
                const float eye[3] = { kAcross[from % 5] * 0.5f * e.size[0], kAcross[from / 5 % 5] * 0.5f * e.size[1],
                                       kFloorM + kUp[from / 25] * (e.size[2] - kFloorM) };
                if (!Inside(e, eye)) continue;
                float eyeAt[3];
                ToWorld(e, eye, eyeAt);
                for (int i = 0; i < kRays; ++i) {
                    // A Fibonacci sphere
                    const float z = 1.0f - (2.0f * static_cast<float>(i) + 1.0f) / static_cast<float>(kRays);
                    const float turn = 2.39996323f * static_cast<float>(i);
                    const float ray[3] = { std::sqrt(1.0f - z * z) * std::cos(turn), std::sqrt(1.0f - z * z) * std::sin(turn), z };
                    float lo = 0.0f;
                    float hi = 200.0f; // where the view leaves the volume
                    for (int step = 0; step < 30; ++step) {
                        const float t = 0.5f * (lo + hi);
                        const float p[3] = { eye[0] + t * ray[0], eye[1] + t * ray[1], eye[2] + t * ray[2] };
                        (Inside(e, p) ? lo : hi) = t;
                    }
                    const float out[3] = { eye[0] + lo * ray[0], eye[1] + lo * ray[1], eye[2] + lo * ray[2] };
                    float outAt[3];
                    ToWorld(e, out, outAt);
                    const float aim[3] = { (outAt[0] - eyeAt[0]) / lo, (outAt[1] - eyeAt[1]) / lo, (outAt[2] - eyeAt[2]) / lo };
                    float nearest = 1e9f;
                    bool lit = false;
                    for (const Panel& p : panels) {
                        const Face face(p);
                        behind = (std::max)(behind, -face.Front(outAt));
                        const float toward = Dot(aim, face.normal);
                        if (std::fabs(toward) < 1e-6f) continue;
                        const float t = -face.Front(eyeAt) / toward;
                        if (t <= 0.0f || t >= nearest) continue;
                        const PanelAxes a(p);
                        const float hit[3] = { eyeAt[0] + t * aim[0] - face.mid[0], eyeAt[1] + t * aim[1] - face.mid[1],
                                               eyeAt[2] + t * aim[2] - face.mid[2] };
                        if (std::fabs(Dot(hit, a.right)) > 0.5f * p.scale * kLightWideM ||
                            std::fabs(Dot(hit, a.face)) > 0.5f * p.scale * kLightHighM) continue;
                        nearest = t;
                        lit = toward < 0.0f;
                    }
                    if (!Open(e, out) && !lit) {
                        if (missed++ == 0) {
                            first = " first towards " + std::to_string(out[0]) + ", " + std::to_string(out[1]) + ", " + std::to_string(out[2]);
                        }
                    }
                }
            }
            const std::string what = std::string(id) + " " + std::to_string(e.size[0]) + "x" + std::to_string(e.size[1]) + "x" +
                                     std::to_string(e.size[2]);
            Expect(!panels.empty() && missed == 0, "stage.volume.closed", what + ": " + std::to_string(missed) + " views get out," + first);
            Expect(behind < 2e-3f, "stage.volume.nothing_inside", what + ": " + std::to_string(behind) + " m");
        }
    }
}

// Without the faces that the camera is behind, one sees the inside of a volume from outside.
void TestHidden() {
    for (const char* id : { "colour_box", "tunnel", "cylinder", "dome", "studio_cove", "real_box", "black_box" }) {
        const Stage stage = Turned(id);
        const Element& e = stage.elements[0];
        const float a = 0.5f * e.size[0] + 1.0f;
        const float b = 0.5f * e.size[1] + 1.0f;
        const float mid = 0.5f * e.size[2];
        const float top = e.size[2] + 1.0f;
        const float eyes[][3] = { { 0.0f, 0.0f, mid }, { -a, 0.0f, mid }, { a, 0.0f, mid }, { 0.0f, -b, mid },
                                  { 0.0f, b, mid },    { 0.0f, 0.0f, top }, { a, -b, top },  { -a, b, top },
                                  { 0.0f, 0.0f, -1.0f } };
        for (int i = 0; i < 9; ++i) {
            float eye[3];
            ToWorld(e, eyes[i], eye);
            int hidden = 0;
            bool turned = true;
            const std::vector<Panel> one = GamePanels(stage, eye);
            for (const Panel& p : one) {
                const float front = Face(p).Front(eye);
                if (std::fabs(front) > 0.05f) turned = turned && p.hidden == (front < 0.0f);
                hidden += p.hidden ? 1 : 0;
            }
            const std::string what = std::string(id) + " eye " + std::to_string(i);
            Expect(turned, "stage.hidden.faces_turned_away", what);
            if (i == 0) Expect(hidden == 0, "stage.hidden.nothing_from_inside", what);
            Stage two = StageOf({ "colour_box", id });
            two.elements[1] = e;
            const std::vector<Panel> both = GamePanels(two, eye);
            Expect(both.size() > one.size() && std::equal(one.rbegin(), one.rend(), both.rbegin()), "stage.hidden.second_element", what);
        }
        const std::vector<Panel> blind = GamePanels(stage);
        Expect(!blind.empty() && std::none_of(blind.begin(), blind.end(), [](const Panel& p) { return p.hidden; }),
               "stage.hidden.no_camera", id);
    }
    // Under the 8 cm raised floor of a Black Box: the floor panel must hide even when above z = 0.
    const Stage black = Turned("black_box");
    const float underLocal[3] = { 0.0f, 0.0f, 0.04f };
    float underWorld[3]{};
    ToWorld(black.elements[0], underLocal, underWorld);
    const std::vector<Panel> underPanels = GamePanels(black, underWorld);
    Expect(underPanels.size() == 6 && underPanels[5].hidden && !underPanels[4].hidden, "stage.hidden.under_raised_floor");
}

// Every sheet carries the colour and the power of its element, with the lamps off too.
void TestSheets() {
    for (const char* id : { "colour_box", "tunnel", "cylinder", "dome", "studio_cove" }) {
        Stage stage = StageOf({ id });
        Element& e = stage.elements[0];
        e.lightOn = false;
        e.hue = 30.0f;
        e.saturation = 0.8f;
        e.brightness = 0.5f;
        float rgb[3];
        HueToLinearRgb(e.hue, e.saturation, rgb);
        std::vector<Panel> panels = GamePanels(stage);
        Expect(!panels.empty() && std::all_of(panels.begin(), panels.end(), [&](const Panel& p) {
                   return p.model == kLightModel && Near3(p.glow, rgb[0], rgb[1], rgb[2]) && Near(p.power, PanelPower(0.5f), 0.01f);
               }),
               "stage.sheets.colour", id);
        e.brightness = 0.0f;
        panels = GamePanels(stage);
        Expect(std::all_of(panels.begin(), panels.end(), [](const Panel& p) { return p.power > 0.0f; }),
               "stage.sheets.black_is_written", id); // 0 = keep what the game had
    }
    // In the order of the list, without what is off
    Stage stage = StageOf({ "dome", "black_box", "tunnel" });
    stage.elements[1].enabled = false;
    std::vector<Panel> both = GamePanels(StageOf({ "dome" }));
    const std::vector<Panel> tunnel = GamePanels(StageOf({ "tunnel" }));
    both.insert(both.end(), tunnel.begin(), tunnel.end());
    Expect(GamePanels(stage) == both, "stage.panels.order_without_off");
    stage.visible = false;
    Expect(GamePanels(stage).empty(), "stage.panels.hidden");
}

// A node must be in its room, behind the body of a lit wall or a panel, or behind a sheet of its volume.
bool NodeInPlace(const Element& e, const float p[3], const float world[3], const std::vector<Panel>& panels) {
    const float a = 0.5f * e.size[0];
    const float b = 0.5f * e.size[1];
    const float h = e.size[2];
    constexpr float k = 1e-3f;
    // Behind the sheets, and not far behind them
    const bool behind = std::fabs(p[0]) < a + 2.0f && std::fabs(p[1]) < b + 2.0f && p[2] < h + 2.0f &&
                        std::any_of(panels.begin(), panels.end(), [&](const Panel& s) { return Face(s).Front(world) < 0.0f; });
    if (p[2] < -k) return false;
    switch (ShapeOf(e)) {
        case Shape::LedWall:
        case Shape::LightWall: return p[1] > 0.012f * e.size[0] / kLightWideM && p[1] < 2.0f && std::fabs(p[0]) <= a && p[2] > 0.0f && p[2] < h; // behind its body
        case Shape::LedRectangle:
        case Shape::LedSquare:
        case Shape::LedRing: // the deepest of these models ends 15.5 mm behind its middle, before its scale
            return p[1] > 0.0155f * e.size[0] / LedPanelOf(ShapeOf(e)).wide && p[1] < 2.0f && Near(p[0], 0.0f) && Near(p[2], h);
        case Shape::Cove: return behind && std::fabs(p[0]) <= a + k && p[1] > b && p[2] >= CoveRadius(e) - k && p[2] <= h + k;
        case Shape::Backlight: return Near(p[1], 0.0f) && Near(std::fabs(p[0]), a) && Near(p[2], h);
        case Shape::RealBox:
        case Shape::ObsidianBox: return std::fabs(p[0]) < a && std::fabs(p[1]) < b && p[2] < h;
        case Shape::Box:
        case Shape::Cylinder:
        case Shape::Dome: return behind;
        case Shape::Tunnel: return behind && std::fabs(p[1]) < b; // not through the open ends
    }
    return false;
}

void TestLightNodes() {
    const float sizes[][3] = { { 0.2f, 0.2f, 0.2f }, { 4.0f, 5.0f, 3.0f }, { 60.0f, 60.0f, 60.0f }, { 60.0f, 0.2f, 0.2f },
                               { 0.2f, 60.0f, 3.0f }, { 3.0f, 0.2f, 60.0f }, { 60.0f, 60.0f, 0.2f },
                               { 2.0f, 6.0f, 5.0f }, { 8.0f, 30.0f, 5.0f } };
    for (const Preset& preset : Presets()) {
        if (IsMask(preset.shape) || preset.shape == Shape::LightTubes) continue; // no such lamp: see TestMasks, TestLedPanels
        for (const auto& size : sizes) {
            for (float heading : { 0.0f, 90.0f, 137.0f, -45.0f }) {
                Element e = preset.element;
                std::copy(size, size + 3, e.size);
                e = Sanitize(e); // a Real Box has a smaller range
                e.pos[0] = 100.0f;
                e.pos[1] = -40.0f;
                e.pos[2] = 12.0f;
                e.headingDeg = heading;
                e.lightOn = true;
                e.intensity = 7.0f;
                e.range = 23.0f;
                std::vector<SpotCascadeNode> nodes;
                LightNodes(e, nodes);
                Stage one;
                one.count = 1;
                one.elements[0] = e;
                const std::vector<Panel> panels = GamePanels(one);
                float sum = 0.0f;
                bool inPlace = true;
                bool ranged = true;
                for (const SpotCascadeNode& n : nodes) {
                    float p[3];
                    ToLocal(n.pos, e.pos, heading, p);
                    inPlace = inPlace && NodeInPlace(e, p, n.pos, panels);
                    ranged = ranged && n.range == 23.0f;
                    sum += n.intensity;
                }
                const std::string what = std::string(preset.id) + " " + std::to_string(size[0]) + "x" + std::to_string(size[1]) +
                                         "x" + std::to_string(size[2]) + " heading " + std::to_string(heading);
                Expect(!nodes.empty() && nodes.size() <= 6, "stage.lights.count", what);
                Expect(inPlace, "stage.lights.in_place", what);
                Expect(Near(sum, 7.0f) && ranged, "stage.lights.sum_and_range", what);
            }
        }
    }

    Element e = PresetElement("colour_box");
    std::vector<SpotCascadeNode> nodes(1);
    LightNodes(e, nodes);
    Expect(nodes.size() > 1 && nodes[0].intensity == 0.0f, "stage.lights.appends");
    Element room = PresetElement("real_box");
    room.lightOn = true;
    std::vector<SpotCascadeNode> inside;
    LightNodes(room, inside);
    Expect(!inside.empty(), "stage.lights.room");
    for (const SpotCascadeNode& n : inside) {
        // In a room: 0.15 m off the nearest face
        const float face = (std::min)({ room.size[0] * 0.5f - std::fabs(n.pos[0]), room.size[1] * 0.5f - std::fabs(n.pos[1]),
                                        room.size[2] - n.pos[2] });
        Expect(Near(face, 0.15f), "stage.lights.gap");
    }
    float rgb[3];
    HueToLinearRgb(e.hue, e.saturation, rgb);
    Expect(nodes.size() > 1 && Near3(nodes[1].rgb, rgb[0], rgb[1], rgb[2]), "stage.lights.colour");

    const auto count = [](const Element& element) {
        std::vector<SpotCascadeNode> out;
        LightNodes(element, out);
        return out.size();
    };
    e.enabled = false;
    Expect(count(e) == 0, "stage.lights.off");
    e.enabled = true;
    e.lightOn = false;
    Expect(count(e) == 0, "stage.lights.light_off");
    e.lightOn = true;
    e.intensity = 0.0f;
    Expect(count(e) == 0, "stage.lights.intensity_0");

    for (const char* id : { "colour_box", "cylinder", "dome" }) {
        for (float width : { 5.0f, 40.0f }) {
            Element v = PresetElement(id);
            v.size[0] = width;
            std::vector<SpotCascadeNode> out;
            LightNodes(v, out);
            Expect(std::any_of(out.begin(), out.end(), [&](const SpotCascadeNode& n) { return n.pos[2] > 0.7f * v.size[2]; }),
                   "stage.lights.from_above", id);
        }
    }
    Element wall = PresetElement("led_wall");
    wall.size[0] = 30.0f;
    nodes.clear();
    LightNodes(wall, nodes);
    float left = 0.0f;
    float right = 0.0f;
    for (const SpotCascadeNode& n : nodes) {
        left = (std::min)(left, n.pos[0]);
        right = (std::max)(right, n.pos[0]);
    }
    Expect(left < -10.0f && right > 10.0f, "stage.lights.spread");
    Expect(Near(left, -right), "stage.lights.balanced_wall");
    const auto spreadOf = [](const Element& element, int axis, float& lo, float& hi) {
        std::vector<SpotCascadeNode> out;
        LightNodes(element, out);
        lo = 1e9f;
        hi = -1e9f;
        for (const SpotCascadeNode& n : out) {
            lo = (std::min)(lo, n.pos[axis]);
            hi = (std::max)(hi, n.pos[axis]);
        }
    };
    float lo = 0.0f;
    float hi = 0.0f;
    Element tower = PresetElement("led_wall");
    tower.size[0] = 2.0f;
    tower.size[2] = 30.0f;
    spreadOf(tower, 2, lo, hi);
    Expect(lo < 8.0f && hi > 22.0f, "stage.lights.spread_height");
    Element tunnel = PresetElement("tunnel");
    tunnel.size[1] = 30.0f;
    spreadOf(tunnel, 1, lo, hi);
    Expect(lo < -8.0f && hi > 8.0f && Near(lo, -hi), "stage.lights.spread_tunnel");
    for (const char* id : { "colour_box", "cylinder", "dome", "tunnel" }) {
        for (float width : { 5.0f, 40.0f }) {
            Element v = PresetElement(id);
            v.size[0] = width;
            for (int axis = 0; axis < 2; ++axis) {
                spreadOf(v, axis, lo, hi);
                Expect(lo < 0.0f && hi > 0.0f ? Near(lo, -hi) : axis == 1, "stage.lights.balanced", id);
                Expect(axis == 1 || (hi > 0.3f * width), "stage.lights.reaches_the_sides", id);
            }
        }
    }
    const Element cove = PresetElement("studio_cove");
    Element litCove = cove;
    litCove.lightOn = true;
    spreadOf(litCove, 1, lo, hi);
    Expect(lo > 0.5f * cove.size[1] && Near(hi, lo), "stage.lights.cove_behind_the_wall");
    wall.size[0] = 2.0f;
    wall.size[2] = 2.0f;
    Expect(count(wall) == 1, "stage.lights.small_wall");
    Element box = PresetElement("colour_box");
    box.size[0] = box.size[1] = box.size[2] = 2.0f;
    Expect(count(box) == 1, "stage.lights.small_box");
}

void TestFitAround() {
    const float sizes[][3] = { { 0.6f, 0.6f, 1.9f }, { 2.1f, 5.0f, 1.6f } };
    for (const Preset& preset : Presets()) {
        if (IsMask(preset.shape)) continue; // see TestMasks
        for (const auto& size : sizes) {
            for (float turn : { 0.0f, 45.0f, 90.0f, 250.0f }) {
                const float yaw = 30.0f;
                Camera camera{ { 4.0f, -6.0f, 2.0f }, -10.0f, yaw };
                Subject subject{ { 1.0f, 2.0f, 0.5f }, yaw + turn, {} };
                std::copy(size, size + 3, subject.size);
                Element e = preset.element;
                FitAround(e, camera, subject);
                const std::string what = std::string(preset.id) + " width " + std::to_string(size[0]) + " turn " +
                                         std::to_string(turn);
                Expect(Near(e.headingDeg, yaw) && Near(e.pos[2], 0.5f), "stage.fit.heading_and_ground", what);

                // The four corners of the turned footprint, in the axes of the element
                float fx = 0.0f;
                float fy = 0.0f;
                bool margin = true;
                for (float sx : { -0.5f, 0.5f }) {
                    for (float sy : { -0.5f, 0.5f }) {
                        const float c = std::cos(Rad(subject.headingDeg));
                        const float s = std::sin(Rad(subject.headingDeg));
                        const float corner[3] = { subject.pos[0] + c * sx * size[0] - s * sy * size[1],
                                                  subject.pos[1] + s * sx * size[0] + c * sy * size[1], subject.pos[2] };
                        float p[3];
                        ToLocal(corner, e.pos, e.headingDeg, p);
                        fx = (std::max)(fx, 2.0f * std::fabs(sx * size[0] * std::cos(Rad(turn)) -
                                                             sy * size[1] * std::sin(Rad(turn))));
                        fy = (std::max)(fy, 2.0f * std::fabs(sx * size[0] * std::sin(Rad(turn)) +
                                                             sy * size[1] * std::cos(Rad(turn))));
                        // 1.5 m beside the corner, on both axes
                        const float x = std::fabs(p[0]) + 1.5f - 1e-3f;
                        const float y = std::fabs(p[1]) + 1.5f - 1e-3f;
                        const float z = size[2] + 1.0f - 1e-3f;
                        const float a = 0.5f * e.size[0];
                        const float b = 0.5f * e.size[1];
                        switch (preset.shape) {
                            case Shape::Box:
                            case Shape::RealBox:
                            case Shape::ObsidianBox:
                            case Shape::Tunnel: margin = margin && x <= a && y <= b && z <= e.size[2]; break;
                            case Shape::Cylinder:
                                margin = margin && (x / a) * (x / a) + (y / b) * (y / b) <= 1.0f && z <= e.size[2];
                                break;
                            case Shape::Dome:
                                margin = margin && (x / a) * (x / a) + (y / b) * (y / b) +
                                             (z / e.size[2]) * (z / e.size[2]) <= 1.0f;
                                break;
                            // 1 m at least between the subject and the lit surface
                            case Shape::Backlight: margin = margin && p[1] <= -1.0f + 1e-3f && e.size[2] > size[2]; break;
                            case Shape::LedRectangle:
                            case Shape::LedSquare:
                            case Shape::LightTubes:
                            case Shape::LedRing: // its middle behind the head
                                margin = margin && p[1] <= -1.0f + 1e-3f && Near(e.size[2], size[2] - 0.15f) &&
                                         e.size[0] == preset.element.size[0];
                                break;
                            case Shape::LedWall:
                            case Shape::LightWall: margin = margin && p[1] <= -1.0f + 1e-3f; break;
                            case Shape::Cove:
                                margin = margin && p[1] <= b - (std::max)(1.0f, CoveRadius(e)) + 1e-3f &&
                                         p[1] >= -b + 1.0f - 1e-3f;
                                break;
                        }
                    }
                }
                Expect(margin, "stage.fit.margin", what);
                if (preset.shape == Shape::Box || preset.shape == Shape::Tunnel) {
                    Expect(Near3(e.size, fx + 3.0f, fy + 3.0f, size[2] + 1.0f), "stage.fit.box_is_tight", what);
                }
                if (IsRoom(preset.shape)) {
                    float p[3];
                    ToLocal(camera.pos, e.pos, e.headingDeg, p);
                    Expect(std::fabs(p[0]) <= 0.5f * e.size[0] - 0.69f && std::fabs(p[1]) <= 0.5f * e.size[1] - 0.69f &&
                               p[2] <= e.size[2] - 0.69f,
                           "stage.fit.real_box_holds_the_camera", what);
                }
                if (preset.shape == Shape::Cylinder) {
                    Expect(Near3(e.size, 1.414214f * (fx + 3.0f), 1.414214f * (fy + 3.0f), size[2] + 1.0f),
                           "stage.fit.cylinder_size", what);
                }
                if (preset.shape == Shape::Dome) {
                    Expect(Near3(e.size, 1.732051f * (fx + 3.0f), 1.732051f * (fy + 3.0f), 1.732051f * (size[2] + 1.0f)),
                           "stage.fit.dome_size", what);
                }
                if (preset.shape == Shape::Cove) {
                    Expect(Near(e.size[1], 1.0f + fy + 1.5f), "stage.fit.cove_depth", what);
                }
                if (IsLitWall(preset.shape)) {
                    float p[3];
                    ToLocal(subject.pos, e.pos, e.headingDeg, p);
                    Expect(Near(p[0], 0.0f) && Near(p[1], -(0.5f * fy + 1.0f)), "stage.fit.wall_distance", what);
                }
            }
        }
    }

    // By hand: camera 5 m in front of a character, 50 degrees. The wall stands 6.3 m from the camera.
    const Camera front{ { 0.0f, -5.0f, 1.7f } };
    Element wall = PresetElement("plain_wall");
    FitAround(wall, front, Subject{});
    Expect(Near(wall.size[0], 11.4894f, 0.01f) && Near(wall.size[2], 6.4628f, 0.01f), "stage.fit.wall_frame");
    Camera narrow = front;
    narrow.vFovDeg = 5.0f;
    FitAround(wall, narrow, Subject{});
    Expect(Near(wall.size[0], 2.6f) && Near(wall.size[2], 2.9f), "stage.fit.wall_minimum");
    const Camera distant{ { 0.0f, -200.0f, 1.7f } };
    FitAround(wall, distant, Subject{});
    Expect(Near(wall.size[0], 20.0f) && wall.size[2] <= 20.0f && Near(wall.size[2], 11.25f), "stage.fit.wall_cap");
    Subject tall{};
    tall.size[2] = 40.0f;
    FitAround(wall, front, tall);
    Expect(Near(wall.size[2], 20.0f), "stage.fit.height_cap");

    // A camera that looks straight down and stands on the subject
    const Camera above{ { 0.0f, 0.0f, 9.0f }, -90.0f, 45.0f };
    for (int preset = 0; preset < static_cast<int>(Presets().size()); ++preset) {
        Stage one;
        Expect(Apply(one, Req(Op::Add, 0, preset), above, Subject{}), "stage.fit.above_add");
        Expect(Apply(one, Req(Op::LineUp), above, Subject{}), "stage.fit.above_line_up");
        const Element& e = one.elements[0];
        const float away = IsMask(ShapeOf(e)) ? 0.9f + 0.5f * Subject{}.size[1] : 0.0f; // it stands beside the subject
        Expect(std::isfinite(e.pos[0]) && std::isfinite(e.pos[1]) && std::hypot(e.pos[0], e.pos[1]) <= 1.5f * away + 1e-3f &&
                   Sanitize(e) == e,
               "stage.fit.above_finite");
    }
}

// Every line of sight from inside a room must end on a wall, and no wall may stand inside.
void TestRooms(const char* id) {
    const bool door = ShapeOf(PresetElement(id)) == Shape::ObsidianBox;
    const float sizes[][3] = { { 6.0f, 6.0f, 4.0f }, { 2.0f, 15.0f, 2.0f }, { 14.0f, 8.0f, 6.0f }, { 3.0f, 2.0f, 15.0f } };
    for (const auto& size : sizes) {
        for (float heading : { 0.0f, 30.0f, -100.0f }) {
            Stage stage = StageOf({ id });
            Element& e = stage.elements[0];
            std::copy(size, size + 3, e.size);
            e.pos[0] = -2337.0f;
            e.pos[1] = 128.0f;
            e.pos[2] = 2.0f;
            e.headingDeg = heading;
            const std::vector<Panel> panels = GamePanels(stage);
            const std::string what = std::string(id) + " " + std::to_string(size[0]) + "x" + std::to_string(size[1]) + " heading " + std::to_string(heading);
            Expect(panels.size() == 6, "stage.real_box.six_walls", what);

            const float half[3] = { 0.5f * size[0] - 0.05f, 0.5f * size[1] - 0.05f, size[2] };
            bool closed = true;
            bool clear = true;
            for (int from = 0; from < 9; ++from) {
                // The middle, then the eight corners
                const float side[3] = { from == 0 ? 0.0f : (from & 1) ? 1.0f : -1.0f, from == 0 ? 0.0f : (from & 2) ? 1.0f : -1.0f,
                                        from == 0 ? 0.5f : (from & 4) ? 0.95f : 0.05f };
                const float c = std::cos(Rad(heading));
                const float s = std::sin(Rad(heading));
                const float x = side[0] * half[0];
                const float y = side[1] * half[1];
                const float eye[3] = { e.pos[0] + c * x - s * y, e.pos[1] + s * x + c * y, e.pos[2] + side[2] * half[2] };
                for (int step = 0; step < 24 * 13; ++step) {
                    const float yaw = Rad(15.0f * static_cast<float>(step % 24) + 3.0f);
                    const float pitch = Rad(15.0f * static_cast<float>(step / 24) - 90.0f);
                    const float ray[3] = { std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch) };
                    bool stopped = false;
                    for (const Panel& p : panels) {
                        const auto [right, face, up] = PanelAxes(p);
                        const float to[3] = { eye[0] - p.pos[0], eye[1] - p.pos[1], eye[2] - p.pos[2] };
                        const float front = Dot(to, face);
                        clear = clear && front > 0.0f;
                        const float toward = -Dot(ray, face);
                        if (toward <= 1e-4f) continue;
                        const float t = front / toward;
                        const float hit[3] = { to[0] + t * ray[0], to[1] + t * ray[1], to[2] + t * ray[2] };
                        if (door) {
                            const float dx = (Dot(hit, right) / p.scale - kDoorX - kDoorHalfM) / kDoorHalfM;
                            const float dz = (Dot(hit, up) / p.scale - kDoorZ) / kDoorHighM;
                            stopped = stopped || (dz >= 0.0f && dx * dx + dz * dz < 1.0f);
                            continue;
                        }
                        const float reach = p.scale * kPanelM;
                        stopped = stopped || (std::fabs(Dot(hit, right)) < 0.5f * reach && Dot(hit, up) > 0.0f && Dot(hit, up) < reach);
                    }
                    closed = closed && stopped;
                }
            }
            Expect(clear, "stage.real_box.nothing_inside", what);
            Expect(closed, "stage.real_box.closed", what);
        }
    }
    Stage stage = StageOf({ id });
    int solid = 0;
    for (const Panel& p : GamePanels(stage)) {
        if (!p.solid) continue;
        ++solid; // the black floor: its face looks up, just over the ground
        const float face = p.pos[2] - stage.elements[0].pos[2];
        Expect(Near(PanelAxes(p).face[2], 1.0f) && face > 0.05f && face < 0.1f, "stage.real_box.floor", std::to_string(face));
    }
    Expect(solid == (door ? 1 : 0), "stage.real_box.only_the_black_floor_is_solid", id);
    stage.elements[0].enabled = false;
    Expect(GamePanels(stage).empty(), "stage.real_box.off");
    stage.elements[0].enabled = true;
    stage.visible = false;
    Expect(GamePanels(stage).empty(), "stage.real_box.hidden");

    // By day the game leaves a patch of sun in a closed box
    Stage added;
    Expect(Apply(added, Req(Op::Add, 0, PresetFromId(id)), Camera{}, Subject{}) && added.darkWorld, "stage.real_box.dark_world");
    // The day comes back with the last closed volume, not with a wall and not before
    (void)Apply(added, Req(Op::Add, 0, PresetFromId("led_wall")), Camera{}, Subject{});
    (void)Apply(added, Req(Op::Add, 0, PresetFromId("colour_box")), Camera{}, Subject{});
    Expect(Apply(added, Req(Op::Remove, 1), Camera{}, Subject{}) && added.darkWorld, "stage.dark_world.wall_removed");
    Expect(Apply(added, Req(Op::Remove, 0), Camera{}, Subject{}) && added.darkWorld, "stage.dark_world.one_volume_left");
    Expect(Apply(added, Req(Op::Remove, 0), Camera{}, Subject{}) && !added.darkWorld, "stage.dark_world.last_volume_removed");
    // A camera out of reach does not stretch the box
    Element far = PresetElement(id);
    FitAround(far, Camera{ { 0.0f, -40.0f, 2.0f } }, Subject{});
    Expect(Near3(far.size, 6.0f, 6.0f, 4.1f) && Near(far.pos[1], 0.0f), "stage.real_box.far_camera");
}

// A wall of light must cover its rectangle, face the camera and carry the colour of the element.
void TestLitWalls() {
    const float sizes[][2] = { { 6.0f, 3.5f }, { 2.0f, 2.0f }, { 20.0f, 11.25f }, { 0.5f, 6.0f }, { 20.0f, 0.5f } };
    for (const char* id : { "led_wall", "light_wall" }) {
        const bool led = std::string(id) == "led_wall";
        for (const auto& size : sizes) {
            Stage stage = StageOf({ id });
            Element& e = stage.elements[0];
            e.size[0] = size[0];
            e.size[2] = size[1];
            e.pos[0] = 100.0f;
            e.pos[2] = 7.0f;
            e.headingDeg = 30.0f;
            e.lightOn = false; // the lamps are off, the panel is not
            const std::vector<Panel> panels = GamePanels(stage);
            const std::string what = std::string(id) + " " + std::to_string(size[0]) + "x" + std::to_string(size[1]);
            Expect(!panels.empty() && panels.size() <= 25, "stage.lit_wall.count", what);
            float rgb[3];
            HueToLinearRgb(e.hue, e.saturation, rgb);
            bool upright = true, coloured = true, covered = true;
            for (const Panel& p : panels) {
                const PanelAxes a(p);
                // The light goes along its Z, to the viewer: the opposite of `away` = (-sin h, cos h)
                upright = upright && Near3(a.up, std::sin(Rad(30.0f)), -std::cos(Rad(30.0f)), 0.0f) && Near3(a.face, 0.0f, 0.0f, 1.0f);
                coloured = coloured && Near3(p.glow, rgb[0], rgb[1], rgb[2]) && Near(p.power, PanelPower(e.brightness)) &&
                           p.model == (led ? kLedModel : kLightModel);
            }
            for (int i = 0; i <= 20; ++i) {
                for (int j = 0; j <= 20; ++j) {
                    const float x = (static_cast<float>(i) / 20.0f - 0.5f) * 0.999f * size[0];
                    const float z = static_cast<float>(j) / 20.0f * 0.999f * size[1];
                    covered = covered && std::any_of(panels.begin(), panels.end(), [&](const Panel& p) {
                        float at[3];
                        ToLocal(p.pos, e.pos, 30.0f, at);
                        const float wide = p.scale * (led ? kLedM : kLightWideM), high = p.scale * (led ? kLedM : kLightHighM);
                        return Near(at[1], 0.0f, 0.02f) && std::fabs(x - at[0]) <= 0.501f * wide && std::fabs(z - at[2]) <= 0.501f * high;
                    });
                }
            }
            Expect(upright, "stage.lit_wall.faces_the_camera", what);
            Expect(coloured, "stage.lit_wall.colour", what);
            Expect(covered, "stage.lit_wall.covers", what);
        }
    }
    Expect(PanelPower(0.0f) == 0.0f && Near(PanelPower(0.5f), 100.0f, 0.01f) && Near(PanelPower(1.0f), 10000.0f, 1.0f),
           "stage.lit_wall.power");
    Stage black = StageOf({ "led_wall" });
    black.elements[0].brightness = 0.0f;
    Expect(GamePanels(black)[0].power > 0.0f, "stage.lit_wall.black_is_written"); // 0 = keep what the game had
}

// One object with one even scale: as wide as asked, its middle at the height of the element, its light to the viewer.
void TestLedPanels() {
    struct Case { const char* id; std::uint64_t model; float modelWide; };
    const Case cases[] = { { "led_rectangle", 0x8BBAF9B7996FA139ull, 0.10f },
                           { "led_square", 0xC3988EA4D334E1D9ull, 0.05f },
                           { "led_ring", 0x3F41007FAC927B39ull, 0.221f },
                           { "light_tubes", 0xB87DE32824DFBBB5ull, 1.331f } };
    for (const Case& c : cases) {
        Stage stage = StageOf({ c.id });
        Element& e = stage.elements[0];
        e.size[0] = 3.0f;
        e.size[2] = 1.6f;
        e.pos[0] = 100.0f;
        e.pos[2] = 7.0f;
        e.headingDeg = 30.0f;
        e.hue = 30.0f; // a colour between two of the lamps of the game
        e.saturation = 0.8f;
        e.lightOn = false; // the lamp is off, the panel is not
        const std::vector<Panel> panels = GamePanels(stage);
        Expect(panels.size() == 1, "stage.led_panel.one_object", c.id);
        if (panels.size() != 1) continue;
        const Panel& p = panels[0];
        const PanelAxes a(p);
        float rgb[3];
        HueToLinearRgb(e.hue, e.saturation, rgb);
        Expect(p.model == c.model && Near(p.scale * c.modelWide, p.lamps ? 1.331f : 3.0f), "stage.led_panel.width", c.id);
        Expect(Near3(p.pos, 100.0f, 0.0f, 8.6f), "stage.led_panel.middle", c.id);
        Expect(Near3(a.up, std::sin(Rad(30.0f)), -std::cos(Rad(30.0f)), 0.0f) && Near3(a.face, 0.0f, 0.0f, 1.0f),
               "stage.led_panel.faces_the_camera", c.id);
        Expect(Near3(p.glow, rgb[0], rgb[1], rgb[2]), "stage.led_panel.colour", c.id);
        if (p.lamps) { // the tubes shine by their own light, and no lamp of ours stands behind them
            Expect(p.power == 0.0f, "stage.tubes.off", c.id);
            e.lightOn = true;
            e.intensity = 3000.0f;
            std::vector<SpotCascadeNode> nodes;
            LightNodes(e, nodes);
            Expect(Near(GamePanels(stage)[0].power, 3.0f) && nodes.empty(), "stage.tubes.on", c.id);
        } else {
            Expect(Near(p.power, PanelPower(e.brightness)), "stage.led_panel.power", c.id);
            e.brightness = 0.0f;
            Expect(GamePanels(stage)[0].power > 0.0f, "stage.led_panel.black_is_written", c.id); // 0 = keep what the game had
        }
        Expect(p.lamps == (std::string(c.id) == "light_tubes"), "stage.led_panel.lamps", c.id);
        e.size[0] = 60.0f;
        Expect(Sanitize(e).size[0] == (p.lamps ? 1.331f : kMaxLedPanelM), "stage.led_panel.width_cap", c.id);
    }
}

// An object between the subject and its lamp, which lights nothing beside it.
void TestMasks() {
    struct Case { const char* id; std::uint64_t model; float wide, high, middle[3]; };
    const Case cases[] = { { "shadow_blinds", 0x6A10E07EB0CAFBECull, 2.394f, 1.390f, { 0.0f, -0.068f, -0.686f } },
                           { "shadow_window", 0x98B85D2649C3B3B9ull, 2.641f, 1.325f, { 1.3205f, 0.0f, 0.6625f } },
                           { "shadow_leaves", 0xDF02AF3D2C6408D3ull, 5.312f, 2.709f, { 1.949f, -0.0155f, 1.2225f } } };
    const Camera camera{ { 1.0f, -3.0f, 1.6f }, 0.0f, 0.0f }; // looks along Y
    const Subject subject{ { 1.0f, 2.0f, 0.5f }, 0.0f, { 0.6f, 0.6f, 1.75f } };
    for (const Case& c : cases) {
        Stage stage = StageOf({ c.id });
        Element& e = stage.elements[0];
        const float width = e.size[0];
        FitAround(e, camera, subject);
        // On the right of the camera and on its side, 0.9 m from the subject. The light goes on to the head.
        float where[3];
        ToLocal(e.pos, subject.pos, 0.0f, where);
        s6::lights::StudioLight lamp;
        Expect(MaskLight(e, lamp) && lamp.castShadows && lamp.type == s6::lights::LightType::Spot, "stage.mask.lamp", c.id);
        const auto at = s6::lights::ResolveLightTransform(lamp, nullptr, nullptr, nullptr, 0.0f);
        const float head[3] = { subject.pos[0], subject.pos[1], subject.pos[2] + 1.6f };
        const auto offBeam = [&at](const float p[3]) { // from the line of the light
            const float d[3] = { p[0] - at.pos[0], p[1] - at.pos[1], p[2] - at.pos[2] };
            const float along = d[0] * at.dir[0] + d[1] * at.dir[1] + d[2] * at.dir[2];
            return along <= 0.0f ? 1e9f : std::sqrt((std::max)(0.0f, d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - along * along));
        };
        const float away = std::hypot(where[0], where[1]); // 0.9 m from the turned footprint
        Expect(away > 1.2f && away < 0.9f + 0.6f * std::sqrt(0.5f) + 1e-3f && Near(where[0], away * std::sin(Rad(55.0f))) &&
                   Near(where[1], -away * std::cos(Rad(55.0f))) && e.size[0] == width,
               "stage.mask.place", c.id);
        // The bars of a window cross in its middle: the head is in the lower half, still in the light.
        const float down = std::string(c.id) == "shadow_window" ? 0.25f * width * c.high / c.wide : 0.0f;
        Expect(Near(offBeam(head), down * std::cos(std::atan(0.15f)), 0.01f) &&
                   offBeam(head) < 0.4f * 3.0f * std::tan(Rad(lamp.outerConeDeg)),
               "stage.mask.lights_the_head", c.id);

        // Its middle stays in the beam at each width and each tilt. The ring of light is no larger than the object.
        for (float wide : { 0.5f, 2.0f, 8.0f }) {
            for (float tilt : { 0.0f, 18.0f, -90.0f }) {
                e.size[0] = wide;
                e.tiltDeg = tilt;
                const std::vector<Panel> panels = GamePanels(stage);
                const std::string what = std::string(c.id) + " " + std::to_string(wide) + " m " + std::to_string(tilt);
                Expect(panels.size() == 1 && panels[0].model == c.model && Near(panels[0].scale * c.wide, wide), "stage.mask.object", what);
                if (panels.size() != 1) continue;
                const Panel& p = panels[0];
                // The game rolls the object around its own Y, then turns it.
                const float t = p.rollRad, x = p.scale * (std::cos(t) * c.middle[0] + std::sin(t) * c.middle[2]);
                const float y = p.scale * c.middle[1], z = p.scale * (std::cos(t) * c.middle[2] - std::sin(t) * c.middle[0]);
                const float middle[3] = { p.pos[0] + std::cos(p.yawRad) * x - std::sin(p.yawRad) * y,
                                          p.pos[1] + std::sin(p.yawRad) * x + std::cos(p.yawRad) * y, p.pos[2] + z };
                Expect(Near(t, Rad(tilt)) && p.pitchRad == 0.0f && !p.solid, "stage.mask.tilt", what);
                Expect(Near3(middle, e.pos[0], e.pos[1], e.pos[2] + e.size[2]) && offBeam(middle) < 0.01f, "stage.mask.middle", what);
                Expect(MaskLight(e, lamp), "stage.mask.lamp", what);
                Expect(e.size[1] * std::tan(Rad(lamp.outerConeDeg)) <= 0.5f * wide * (std::min)(1.0f, c.high / c.wide) + 1e-3f &&
                           lamp.innerConeDeg < lamp.outerConeDeg,
                       "stage.mask.no_light_beside", what);
            }
        }

        // The light comes from where the camera is
        Expect(Apply(stage, Req(Op::LineUp), camera, subject), "stage.mask.line_up", c.id);
        Expect(Near3(e.pos, 1.0f, 0.8f, 0.5f) && Near(std::fabs(e.headingDeg), 180.0f), "stage.mask.line_up_place", c.id);

        // Without its lamp the object stays, and it is no light without shadows.
        std::vector<SpotCascadeNode> nodes;
        LightNodes(e, nodes);
        Expect(nodes.empty(), "stage.mask.nothing_else", c.id);
        e.lightOn = false;
        Expect(!MaskLight(e, lamp) && GamePanels(stage).size() == 1, "stage.mask.light_off", c.id);
        e.lightOn = true;
        e.enabled = false;
        Expect(!MaskLight(e, lamp) && GamePanels(stage).empty(), "stage.mask.off", c.id);
        e.size[0] = 60.0f;
        e.tiltDeg = 500.0f;
        Expect(Sanitize(e).size[0] == kMaxMaskM && Sanitize(e).tiltDeg == 90.0f, "stage.mask.limits", c.id);
    }
    s6::lights::StudioLight lamp;
    Expect(!MaskLight(PresetElement("led_ring"), lamp), "stage.mask.only_masks");
}

void TestApply() {
    const Camera camera{ { 10.0f, 20.0f, 8.0f }, -30.0f, 90.0f };
    const Subject subject{ { 7.0f, 24.0f, 2.0f }, 10.0f, { 0.6f, 0.6f, 1.9f } };

    Stage stage;
    Expect(Apply(stage, Req(Op::Add, 99, PresetFromId("tunnel")), camera, subject) && stage.count == 1, "stage.apply.add");
    Element expected = PresetElement("tunnel");
    FitAround(expected, camera, subject);
    Expect(stage.elements[0] == expected, "stage.apply.add_is_fitted");

    Element& e = stage.elements[0];
    e.size[0] = 9.0f;
    e.pos[0] = 0.0f;
    Expect(Apply(stage, Req(Op::LineUp), camera, subject), "stage.apply.line_up");
    // 5 m away from the camera, which looks toward -X
    Expect(Near3(e.pos, 5.0f, 20.0f, 2.0f) && Near(e.headingDeg, 90.0f) && e.size[0] == 9.0f, "stage.apply.line_up_place");

    Request nudge = Req(Op::Nudge);
    nudge.move[0] = 1.0f;
    nudge.move[1] = 2.0f;
    nudge.move[2] = 3.0f;
    nudge.move[3] = 15.0f;
    Expect(Apply(stage, nudge, camera, subject), "stage.apply.nudge");
    Expect(Near3(e.pos, 3.0f, 21.0f, 5.0f) && Near(e.headingDeg, 105.0f), "stage.apply.nudge_as_camera_sees");
    nudge.move[0] = std::numeric_limits<float>::quiet_NaN();
    nudge.move[1] = nudge.move[2] = nudge.move[3] = 0.0f;
    Apply(stage, nudge, camera, subject);
    Expect(Near3(e.pos, 3.0f, 21.0f, 5.0f), "stage.apply.nudge_nan");

    Expect(Apply(stage, Req(Op::Around), camera, subject) && stage.elements[0].size[0] != 9.0f &&
               Near(stage.elements[0].pos[0], 7.0f) && Near(stage.elements[0].pos[1], 24.0f),
           "stage.apply.around");

    e.enabled = false;
    e.lightOn = false;
    e.pos[0] = 33.0f;
    e.pos[1] = -44.0f;
    e.pos[2] = 55.0f;
    e.headingDeg = 12.0f;
    e.hue = 1.0f;
    e.intensity = 19.0f;
    Expect(Apply(stage, Req(Op::Restore), camera, subject), "stage.apply.restore");
    Element restored = PresetElement("tunnel");
    Expect(Near3(e.pos, 33.0f, -44.0f, 55.0f, 0.0f) && e.headingDeg == 12.0f && !e.enabled, "stage.apply.restore_keeps_place");
    restored.enabled = false;
    std::copy(e.pos, e.pos + 3, restored.pos);
    restored.headingDeg = e.headingDeg;
    Expect(e == restored, "stage.apply.restore_values");

    e.size[0] = 1000.0f;
    Apply(stage, Req(Op::Nudge), camera, subject);
    Expect(e.size[0] == kMaxSizeM, "stage.apply.sanitised");

    // Right after the last element, on a list that is not full
    Stage pair = StageOf({ "dome", "tunnel" });
    Expect(!Apply(pair, Req(Op::Restore, 2), camera, subject), "stage.apply.index_after_last");

    Stage full;
    for (int i = 0; i < kMaxElements; ++i) Apply(full, Req(Op::Add, 0, i), camera, subject);
    const Stage before = full;
    const Request refused[] = { Req(Op::Add, 0, 0), Req(Op::Remove, -1), Req(Op::Remove, 8), Req(Op::Nudge, 8),
                                Req(Op::Restore, -1), Req(Op::LineUp, 100), Req(Op::Around, 8) };
    for (const Request& r : refused) Expect(!Apply(full, r, camera, subject) && full == before, "stage.apply.refused");
    Stage two = StageOf({ "dome", "tunnel" });
    const Stage kept = two;
    Expect(!Apply(two, Req(Op::Add, 0, -1), camera, subject) && !Apply(two, Req(Op::Add, 0, static_cast<int>(Presets().size())), camera, subject) &&
               !Apply(two, Req(Op::Remove, 2), camera, subject) && two == kept,
           "stage.apply.bad_preset_and_index");

    Expect(Apply(full, Req(Op::Remove, 2), camera, subject) && full.count == 7, "stage.apply.remove");
    Expect(full.elements[1] == before.elements[1] && full.elements[2] == before.elements[3] &&
               full.elements[6] == before.elements[7] && full.elements[7] == Element{},
           "stage.apply.remove_shifts");

    full.visible = false;
    full.darkWorld = true;
    Expect(Apply(full, Req(Op::Clear, 55), camera, subject) && full == Stage{}, "stage.apply.clear");
}

void TestMove() {
    Stage stage = StageOf({ "led_wall", "dome", "tunnel" });
    const float from[3] = { 10.0f, 20.0f, 3.0f };
    const float to[3] = { -500.0f, 800.0f, 40.0f };
    const float fromHeading = 0.3f;
    const float toHeading = 2.9f;
    for (int i = 0; i < 3; ++i) {
        Element& e = stage.elements[static_cast<std::size_t>(i)];
        e.pos[0] = 12.0f + 3.0f * static_cast<float>(i);
        e.pos[1] = 17.0f;
        e.pos[2] = 3.5f;
        e.headingDeg = 80.0f * static_cast<float>(i);
    }
    stage.elements[1].enabled = false;
    const Stage before = stage;
    MoveStage(stage, from, fromHeading, to, toHeading);
    for (int i = 0; i < 3; ++i) {
        const Element& was = before.elements[static_cast<std::size_t>(i)];
        const Element& now = stage.elements[static_cast<std::size_t>(i)];
        float a[3];
        float b[3];
        ToLocal(was.pos, from, fromHeading * 57.29578f, a);
        ToLocal(now.pos, to, toHeading * 57.29578f, b);
        Expect(Near3(b, a[0], a[1], a[2], 0.002f), "stage.move.place");
        const float turned = now.headingDeg - was.headingDeg - (toHeading - fromHeading) * 57.29578f;
        Expect(Near(std::remainder(turned, 360.0f), 0.0f, 0.01f), "stage.move.heading");
    }
}

bool Same(const Element& a, const Element& b) {
    return a.preset == b.preset && a.enabled == b.enabled && a.lightOn == b.lightOn &&
           Near3(a.pos, b.pos[0], b.pos[1], b.pos[2], 1e-4f) && Near3(a.size, b.size[0], b.size[1], b.size[2], 1e-4f) &&
           Near(a.headingDeg, b.headingDeg, 1e-4f) && Near(a.hue, b.hue, 1e-4f) && Near(a.saturation, b.saturation, 1e-4f) &&
           Near(a.brightness, b.brightness, 1e-4f) && Near(a.intensity, b.intensity, 1e-4f) && Near(a.range, b.range, 1e-4f) &&
           Near(a.tiltDeg, b.tiltDeg, 1e-4f);
}

bool Throws(const char* text) {
    try {
        (void)FromJsonText(text);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void TestJson() {
    Stage stage;
    stage.visible = false;
    stage.darkWorld = true;
    for (int i = 0; i < kMaxElements; ++i) {
        const float k = static_cast<float>(i);
        Element e = Presets()[static_cast<std::size_t>(i)].element;
        e.enabled = i % 2 == 0;
        e.lightOn = i % 3 == 0;
        e.pos[0] = 1234.567f + k;
        e.pos[1] = -0.125f * k;
        e.pos[2] = 7.3f;
        e.headingDeg = 11.1f * k;
        e.size[0] = 1.1f + k;
        e.size[1] = 2.2f + k;
        e.size[2] = 3.3f + k;
        e.hue = 40.5f * k;
        e.saturation = 0.11f * k;
        e.brightness = 0.07f * k;
        e.intensity = 1.3f * k;
        e.range = 4.4f + k;
        e.tiltDeg = 7.0f * k - 20.0f;
        stage.elements[static_cast<std::size_t>(stage.count++)] = e;
    }
    const Stage loaded = FromJsonText(ToJsonText(stage));
    Expect(!loaded.visible && loaded.darkWorld && loaded.count == 8, "stage.json.flags");
    for (std::size_t i = 0; i < kMaxElements; ++i) Expect(Same(loaded.elements[i], stage.elements[i]), "stage.json.round_trip");
    Expect(ToJsonText(stage).find("\"led_wall\"") != std::string::npos, "stage.json.preset_as_text");

    Expect(FromJsonText("{}") == Stage{}, "stage.json.empty");
    const Stage one = FromJsonText(R"({"elements":[{"preset":"dome"}]})");
    Expect(one.count == 1 && one.elements[0] == PresetElement("dome"), "stage.json.missing_keys");

    std::string text = R"({"elements":[{"preset":"pyramid","width":"odd"})";
    for (int i = 0; i < 10; ++i) text += R"(,{"preset":"tunnel","heading":)" + std::to_string(i) + "}";
    text += "]}";
    const Stage cut = FromJsonText(text);
    Expect(cut.count == 8 && cut.elements[0].headingDeg == 0.0f && cut.elements[7].headingDeg == 7.0f,
           "stage.json.unknown_skipped_and_cut");

    const Stage wild = FromJsonText(R"({"elements":[{"preset":"tunnel","width":999,"hue":-30}]})");
    Expect(wild.elements[0].size[0] == kMaxSizeM && Near(wild.elements[0].hue, 330.0f), "stage.json.sanitised");
    Stage broken = StageOf({ "dome" });
    broken.elements[0].pos[0] = std::numeric_limits<float>::quiet_NaN();
    Expect(!Throws(ToJsonText(broken).c_str()), "stage.json.nan_saved");

    const char* wrong[] = { "not json", "[]", R"({"visible":"yes"})", R"({"darkWorld":1})", R"({"elements":{}})",
                            R"({"elements":[5]})", R"({"elements":[{"preset":3}]})", R"({"elements":[{"enabled":1}]})",
                            R"({"elements":[{"lightOn":"on"}]})", R"({"elements":[{"pos":"here"}]})",
                            R"({"elements":[{"pos":[1,2]}]})", R"({"elements":[{"pos":[1,true,3]}]})",
                            R"({"elements":[{"width":true}]})", R"({"elements":[{"hue":"red"}]})" };
    for (const char* bad : wrong) Expect(Throws(bad), "stage.json.wrong_type_throws", bad);
}

} // namespace

namespace shuttersix::tests {

int RunStageTests() {
    g_passed = 0;
    g_failed = 0;
    TestPresetsAndValues();
    TestVolumes();
    TestHidden();
    TestSheets();
    TestLightNodes();
    TestFitAround();
    TestRooms("real_box");
    TestRooms("obsidian_box");
    TestRooms("black_box");
    TestLitWalls();
    TestLedPanels();
    TestMasks();
    TestApply();
    TestMove();
    try {
        TestJson();
    } catch (const std::exception& ex) {
        Expect(false, "stage.json.unexpected_throw", ex.what());
    }
    std::cout << (g_failed == 0 ? "[PASS] " : "[FAIL] ") << "ShutterSix Stage: " << g_passed << " passed, " << g_failed
              << " failed\n";
    return g_failed;
}

} // namespace shuttersix::tests
