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
                          "real_box" };
    const Shape shapes[] = { Shape::Wall, Shape::Wall, Shape::Cove, Shape::Box, Shape::Box, Shape::Tunnel, Shape::Cylinder,
                             Shape::Dome, Shape::RealBox };
    Expect(Presets().size() == 9, "stage.presets.count");
    for (int i = 0; i < 9 && i < static_cast<int>(Presets().size()); ++i) {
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
    Expect(IsBackground(Shape::Wall) && IsBackground(Shape::Cove) && !IsBackground(Shape::Box) && !IsBackground(Shape::Dome),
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
    e.intensity = 100.0f;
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

void TestFrame() {
    Stage stage = StageOf({ "colour_box" });
    for (float pitch : { -89.0f, -35.0f, 0.0f, 50.0f }) {
        for (float yaw : { -170.0f, -45.0f, 0.0f, 100.0f }) {
            for (float roll : { -92.0f, 0.0f, 8.0f, 180.0f }) {
                const Frame f = BuildFrame(stage, Camera{ {}, pitch, yaw, roll });
                const float* r = f.camera[0];
                const float* u = f.camera[1];
                const float* a = f.camera[2];
                const auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
                Expect(Near(dot(r, r), 1.0f) && Near(dot(u, u), 1.0f) && Near(dot(a, a), 1.0f) && Near(dot(r, u), 0.0f) &&
                           Near(dot(r, a), 0.0f) && Near(dot(u, a), 0.0f),
                       "stage.frame.orthonormal");
                Expect(Near3(u, r[1] * a[2] - r[2] * a[1], r[2] * a[0] - r[0] * a[2], r[0] * a[1] - r[1] * a[0]),
                       "stage.frame.right_handed");
            }
        }
    }
    // By hand: yaw 90 looks toward -X with +Y on the right. A roll of 90 then turns right to the ground.
    Frame f = BuildFrame(stage, Camera{ {}, 0.0f, 90.0f, 90.0f, 60.0f, 0.1f });
    Expect(Near3(f.camera[0], 0.0f, 0.0f, -1.0f) && Near3(f.camera[1], 0.0f, 1.0f, 0.0f) &&
               Near3(f.camera[2], -1.0f, 0.0f, 0.0f),
           "stage.frame.yaw_roll_by_hand");
    Expect(Near(f.camera[0][3], 0.57735f) && Near(f.camera[1][3], 0.1f) && f.camera[2][3] == 0.0f, "stage.frame.fov_near");
    f = BuildFrame(stage, Camera{ {}, 30.0f, 0.0f, 0.0f });
    Expect(Near3(f.camera[2], 0.0f, 0.866025f, 0.5f) && Near3(f.camera[1], 0.0f, -0.5f, 0.866025f), "stage.frame.pitch_by_hand");

    Camera far{ { 8000.25f, -8000.5f, 40.0f } };
    Element& e = stage.elements[0];
    e.pos[0] = 8002.75f;
    e.pos[1] = -7997.25f;
    e.pos[2] = 39.0f;
    e.headingDeg = 90.0f;
    e.hue = 120.0f;
    e.saturation = 1.0f;
    e.brightness = 0.5f;
    e.intensity = 4.0f;
    f = BuildFrame(stage, far);
    const GpuElement& g = f.elements[0];
    Expect(f.size == sizeof(Frame) && f.count == 1, "stage.frame.header");
    Expect(Near3(g.place, 2.5f, 3.25f, -1.0f, 1e-3f) && Near(g.place[3], 1.570796f), "stage.frame.relative_far_from_origin");
    Expect(Near3(g.size, 2.5f, 2.5f, 3.5f) && g.size[3] == 2.0f, "stage.frame.size_and_shape");
    Expect(Near3(g.colour, 0.0f, 0.217638f, 0.0f) && Near(g.colour[3], 1.5f), "stage.frame.colour");
    Expect(Near3(g.glow, 0.0f, 0.5f, 0.0f), "stage.frame.glow");
    e.lightOn = false;
    Expect(Near3(BuildFrame(stage, far).elements[0].glow, 0.0f, 0.0f, 0.0f), "stage.frame.glow_light_off");
    e.lightOn = true;
    e.intensity = 0.0f;
    Expect(Near3(BuildFrame(stage, far).elements[0].glow, 0.0f, 0.0f, 0.0f), "stage.frame.glow_intensity_0");

    stage = StageOf({ "dome", "black_box", "tunnel" });
    stage.elements[1].enabled = false;
    f = BuildFrame(stage, Camera{});
    Expect(f.count == 2 && f.elements[0].size[3] == 5.0f && f.elements[1].size[3] == 3.0f, "stage.frame.order_without_off");
    stage.visible = false;
    Expect(BuildFrame(stage, Camera{}).count == 0, "stage.frame.hidden");
    stage.visible = true;
    Camera broken{};
    broken.yawDeg = std::numeric_limits<float>::quiet_NaN();
    Expect(BuildFrame(stage, broken).count == 0, "stage.frame.broken_camera");
}

// A node in the local axes of its element must be inside the volume, or in front of the lit wall.
bool NodeInPlace(const Element& e, const float p[3]) {
    const float a = 0.5f * e.size[0];
    const float b = 0.5f * e.size[1];
    const float h = e.size[2];
    constexpr float k = 1e-3f;
    if (p[2] < -k || p[2] > h + k) return false;
    switch (ShapeOf(e)) {
        case Shape::Wall: return Near(p[1], -0.15f) && std::fabs(p[0]) <= a + k;
        case Shape::Cove: return std::fabs(p[0]) <= a + k && std::fabs(p[1]) <= b + k && p[1] < b && p[2] >= CoveRadius(e) - k;
        case Shape::Box:
        case Shape::RealBox:
        case Shape::Tunnel: return std::fabs(p[0]) < a && std::fabs(p[1]) < b && p[2] < h;
        case Shape::Cylinder: return (p[0] / a) * (p[0] / a) + (p[1] / b) * (p[1] / b) < 1.0f && p[2] < h;
        case Shape::Dome: return (p[0] / a) * (p[0] / a) + (p[1] / b) * (p[1] / b) + (p[2] / h) * (p[2] / h) < 1.0f;
    }
    return false;
}

void TestLightNodes() {
    const float sizes[][3] = { { 0.2f, 0.2f, 0.2f }, { 4.0f, 5.0f, 3.0f }, { 60.0f, 60.0f, 60.0f }, { 60.0f, 0.2f, 0.2f },
                               { 0.2f, 60.0f, 3.0f }, { 3.0f, 0.2f, 60.0f }, { 60.0f, 60.0f, 0.2f },
                               { 2.0f, 6.0f, 5.0f } };
    for (const Preset& preset : Presets()) {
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
                float sum = 0.0f;
                bool inPlace = true;
                bool ranged = true;
                for (const SpotCascadeNode& n : nodes) {
                    float p[3];
                    ToLocal(n.pos, e.pos, heading, p);
                    inPlace = inPlace && NodeInPlace(e, p);
                    ranged = ranged && n.range == 23.0f;
                    sum += n.intensity;
                }
                const std::string what = std::string(preset.id) + " " + std::to_string(size[0]) + "x" + std::to_string(size[1]) +
                                         "x" + std::to_string(size[2]) + " heading " + std::to_string(heading);
                Expect(!nodes.empty() && nodes.size() <= 6, "stage.lights.count", what);
                Expect(inPlace, "stage.lights.inside", what);
                Expect(Near(sum, 7.0f) && ranged, "stage.lights.sum_and_range", what);
            }
        }
    }

    // The ends of a tunnel are open: a node stands off a side, the floor or the ceiling
    const float tunnels[][3] = { { 4.0f, 10.0f, 3.5f }, { 3.0f, 2.0f, 3.0f }, { 8.0f, 30.0f, 5.0f }, { 60.0f, 60.0f, 60.0f } };
    for (const auto& size : tunnels) {
        Element tunnel = PresetElement("tunnel");
        std::copy(size, size + 3, tunnel.size);
        std::vector<SpotCascadeNode> out;
        LightNodes(tunnel, out);
        for (const SpotCascadeNode& n : out) {
            Expect(Near(0.5f * size[0] - std::fabs(n.pos[0]), 0.15f) || Near(n.pos[2], 0.15f) || Near(size[2] - n.pos[2], 0.15f),
                   "stage.lights.tunnel_faces", std::to_string(size[0]) + "x" + std::to_string(size[1]));
        }
    }

    Element e = PresetElement("colour_box");
    std::vector<SpotCascadeNode> nodes(1);
    LightNodes(e, nodes);
    Expect(nodes.size() > 1 && nodes[0].intensity == 0.0f, "stage.lights.appends");
    for (const SpotCascadeNode& n : std::vector<SpotCascadeNode>(nodes.begin() + 1, nodes.end())) {
        // 0.15 m off the nearest face of the box
        const float face = (std::min)({ e.size[0] * 0.5f - std::fabs(n.pos[0]), e.size[1] * 0.5f - std::fabs(n.pos[1]),
                                        e.size[2] - n.pos[2] });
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
    Expect(Near(lo, 0.5f * cove.size[1] - 0.15f) && Near(hi, lo), "stage.lights.cove_gap");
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
                            case Shape::Tunnel: margin = margin && x <= a && y <= b && z <= e.size[2]; break;
                            case Shape::Cylinder:
                                margin = margin && (x / a) * (x / a) + (y / b) * (y / b) <= 1.0f && z <= e.size[2];
                                break;
                            case Shape::Dome:
                                margin = margin && (x / a) * (x / a) + (y / b) * (y / b) +
                                             (z / e.size[2]) * (z / e.size[2]) <= 1.0f;
                                break;
                            // 1 m at least between the subject and the lit surface
                            case Shape::Wall: margin = margin && p[1] <= -1.0f + 1e-3f; break;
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
                if (preset.shape == Shape::RealBox) {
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
                if (preset.shape == Shape::Wall) {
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
    for (int preset = 0; preset < 9; ++preset) {
        Stage one;
        Expect(Apply(one, Req(Op::Add, 0, preset), above, Subject{}), "stage.fit.above_add");
        Expect(Apply(one, Req(Op::LineUp), above, Subject{}), "stage.fit.above_line_up");
        const Element& e = one.elements[0];
        Expect(std::isfinite(e.pos[0]) && std::isfinite(e.pos[1]) && Near(e.pos[0], 0.0f) && Near(e.pos[1], 0.0f) &&
                   Sanitize(e) == e,
               "stage.fit.above_finite");
    }
}

// Every line of sight from inside a Real Box must end on a wall, and no wall may stand inside.
void TestRealBox() {
    const float sizes[][3] = { { 6.0f, 6.0f, 4.0f }, { 2.0f, 15.0f, 2.0f }, { 14.0f, 8.0f, 6.0f }, { 3.0f, 2.0f, 15.0f } };
    for (const auto& size : sizes) {
        for (float heading : { 0.0f, 30.0f, -100.0f }) {
            Stage stage = StageOf({ "dome", "real_box" });
            Element& e = stage.elements[1];
            std::copy(size, size + 3, e.size);
            e.pos[0] = -2337.0f;
            e.pos[1] = 128.0f;
            e.pos[2] = 2.0f;
            e.headingDeg = heading;
            const std::vector<Panel> panels = RealBoxPanels(stage);
            const std::string what = std::to_string(size[0]) + "x" + std::to_string(size[1]) + " heading " + std::to_string(heading);
            Expect(panels.size() == 6 && BuildFrame(stage, Camera{}).count == 1, "stage.real_box.six_walls_not_drawn", what);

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
                        // The axes of an object that the game pitches, then turns
                        const float cp = std::cos(p.pitchRad), sp = std::sin(p.pitchRad);
                        const float cy = std::cos(p.yawRad), sy = std::sin(p.yawRad);
                        const float right[3] = { cy, sy, 0.0f };
                        const float face[3] = { -sy * cp, cy * cp, sp };
                        const float up[3] = { sy * sp, -cy * sp, cp };
                        const auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
                        const float to[3] = { eye[0] - p.pos[0], eye[1] - p.pos[1], eye[2] - p.pos[2] };
                        clear = clear && dot(to, face) > 0.0f;
                        const float toward = -dot(ray, face);
                        if (toward <= 1e-4f) continue;
                        const float t = dot(to, face) / toward;
                        const float hit[3] = { to[0] + t * ray[0], to[1] + t * ray[1], to[2] + t * ray[2] };
                        const float reach = p.scale * kPanelM;
                        stopped = stopped || (std::fabs(dot(hit, right)) < 0.5f * reach && dot(hit, up) > 0.0f && dot(hit, up) < reach);
                    }
                    closed = closed && stopped;
                }
            }
            Expect(clear, "stage.real_box.nothing_inside", what);
            Expect(closed, "stage.real_box.closed", what);
        }
    }
    Stage stage = StageOf({ "real_box" });
    stage.elements[0].enabled = false;
    Expect(RealBoxPanels(stage).empty(), "stage.real_box.off");
    stage.elements[0].enabled = true;
    stage.visible = false;
    Expect(RealBoxPanels(stage).empty(), "stage.real_box.hidden");

    // By day the game leaves a patch of sun in a closed box
    Stage added;
    Expect(Apply(added, Req(Op::Add, 0, PresetFromId("real_box")), Camera{}, Subject{}) && added.darkWorld, "stage.real_box.dark_world");
    // A camera out of reach does not stretch the box
    Element far = PresetElement("real_box");
    FitAround(far, Camera{ { 0.0f, -40.0f, 2.0f } }, Subject{});
    Expect(Near3(far.size, 6.0f, 6.0f, 4.1f) && Near(far.pos[1], 0.0f), "stage.real_box.far_camera");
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
    Expect(!Apply(two, Req(Op::Add, 0, -1), camera, subject) && !Apply(two, Req(Op::Add, 0, 9), camera, subject) &&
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
           Near(a.brightness, b.brightness, 1e-4f) && Near(a.intensity, b.intensity, 1e-4f) && Near(a.range, b.range, 1e-4f);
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
    TestFrame();
    TestLightNodes();
    TestFitAround();
    TestRealBox();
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
