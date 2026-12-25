// SPDX-License-Identifier: GPL-3.0-or-later
#include "stage.h"

#include "../optics/focal_math.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::stage {

namespace {

using json = nlohmann::json;
using s6::optics::DegToRad;
using s6::optics::RadToDeg;

constexpr float kLightGapM = 0.15f;      // a node stands this far off its surface
constexpr float kSmallVolumeM = 2.5f;    // one node is enough below this size
constexpr float kLargeVolumeM = 12.0f;   // two nodes above from this size on
constexpr float kWallCellM = 3.0f;       // surface that one node of a wall covers
constexpr int kMaxNodes = 6;
constexpr float kSideFreeM = 1.5f;       // around the subject in a volume
constexpr float kTopFreeM = 1.0f;        // above the subject in a volume
constexpr float kBehindM = 1.0f;         // from the subject to a background
constexpr float kFrontFreeM = 1.0f;      // floor of a cove in front of the subject
constexpr float kMaxBackgroundM = 20.0f;
constexpr float kCoveRadiusM = 1.5f; // largest curve of a cove
constexpr float kRealSideFreeM = 2.7f;   // around the subject in a Real Box: room for lights and the camera
constexpr float kRealTopFreeM = 2.2f;
constexpr float kCameraFreeM = 0.7f;     // from the camera to a wall of a room
constexpr float kBacklightUpM = 0.3f;    // above the head of the subject
constexpr float kHeadDownM = 0.15f;      // from the top of the subject to the middle of its head
constexpr float kMaskFreeM = 0.9f;       // from the subject to a mask
constexpr float kMaskSideDeg = 55.0f;    // from the camera to the light of a mask: its edge stays out of a portrait
constexpr float kBeamSlope = 0.15f;      // the beam of a mask goes down

constexpr Element Make(std::uint8_t preset, bool lightOn, float width, float depth, float height, float hue,
                       float saturation, float brightness, float intensity) {
    Element e{};
    e.preset = preset;
    e.lightOn = lightOn;
    e.size[0] = width;
    e.size[1] = depth;
    e.size[2] = height;
    e.hue = hue;
    e.saturation = saturation;
    e.brightness = brightness;
    e.intensity = intensity;
    return e;
}

constexpr Preset kPresets[] = {
    { "Plain Wall", "plain_wall", Shape::Wall, Make(0, false, 6.0f, 0.2f, 3.5f, 0.0f, 0.0f, 0.5f, kFullGlow) },
    { "LED Wall", "led_wall", Shape::LedWall, Make(1, true, 6.0f, 0.2f, 3.5f, 285.0f, 0.9f, 0.55f, 2000.0f) },
    { "Studio Cove", "studio_cove", Shape::Cove, Make(2, false, 8.0f, 6.0f, 4.0f, 0.0f, 0.0f, 0.75f, kFullGlow) },
    { "Black Box", "black_box", Shape::Box, Make(3, false, 5.0f, 5.0f, 3.5f, 0.0f, 0.0f, 0.0f, kFullGlow) },
    { "Colour Box", "colour_box", Shape::Box, Make(4, true, 5.0f, 5.0f, 3.5f, 335.0f, 0.75f, 0.6f, 5.0f) },
    { "Tunnel", "tunnel", Shape::Tunnel, Make(5, true, 4.0f, 10.0f, 3.5f, 190.0f, 0.85f, 0.55f, 6.0f) },
    { "Cylinder", "cylinder", Shape::Cylinder, Make(6, true, 6.0f, 6.0f, 4.0f, 28.0f, 0.85f, 0.6f, 6.0f) },
    { "Dome", "dome", Shape::Dome, Make(7, true, 8.0f, 8.0f, 4.5f, 230.0f, 0.7f, 0.55f, 6.0f) },
    { "Real Box", "real_box", Shape::RealBox, Make(8, false, 6.0f, 6.0f, 4.0f, 0.0f, 0.0f, 0.5f, kFullGlow) },
    { "Obsidian Box", "obsidian_box", Shape::ObsidianBox, Make(9, false, 6.0f, 6.0f, 4.0f, 0.0f, 0.0f, 0.0f, 2000.0f) },
    { "Light Wall", "light_wall", Shape::LightWall, Make(10, true, 6.0f, 0.2f, 3.5f, 0.0f, 0.0f, 0.65f, 10000.0f) },
    { "Backlight", "backlight", Shape::Backlight, Make(11, true, 1.2f, 0.2f, 2.2f, 30.0f, 0.15f, 1.0f, 20000.0f) },
    { "LED Rectangle", "led_rectangle", Shape::LedRectangle, Make(12, true, 2.0f, 0.2f, 1.75f, 0.0f, 0.0f, 0.45f, 5000.0f) },
    { "LED Square", "led_square", Shape::LedSquare, Make(13, true, 1.5f, 0.2f, 1.75f, 0.0f, 0.0f, 0.45f, 5000.0f) },
    { "LED Ring", "led_ring", Shape::LedRing, Make(14, true, 2.0f, 0.2f, 1.75f, 0.0f, 0.0f, 0.45f, 5000.0f) },
    { "Shadow Blinds", "shadow_blinds", Shape::ShadowBlinds, Make(15, true, 1.8f, 1.8f, 1.9f, 30.0f, 0.3f, 0.5f, 3000.0f) },
    { "Shadow Window", "shadow_window", Shape::ShadowWindow, Make(16, true, 1.2f, 1.8f, 1.9f, 30.0f, 0.3f, 0.5f, 3000.0f) },
    { "Shadow Leaves", "shadow_leaves", Shape::ShadowLeaves, Make(17, true, 2.4f, 1.8f, 1.9f, 30.0f, 0.3f, 0.5f, 3000.0f) },
    { "Light Tubes", "light_tubes", Shape::LightTubes, Make(18, true, 1.331f, 0.2f, 1.75f, 0.0f, 0.0f, 0.45f, 5000.0f) },
};
constexpr int kPresetCount = static_cast<int>(std::size(kPresets));

float Finite(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

float InRange(float value, float lo, float hi, float fallback) noexcept {
    return std::clamp(Finite(value, fallback), lo, hi);
}

int Count(const Stage& stage) noexcept {
    return std::clamp(stage.count, 0, kMaxElements);
}

// The horizontal axes of a heading or of a camera yaw. World Z is up.
struct Axes {
    float right[2];
    float away[2];
};

Axes AxesOf(float headingDeg) noexcept {
    const float h = DegToRad(Finite(headingDeg, 0.0f));
    const float c = std::cos(h);
    const float s = std::sin(h);
    return { { c, s }, { -s, c } };
}

// Width and depth that the subject takes along the axes of an element with this heading.
void Footprint(const Subject& subject, float headingDeg, float& width, float& depth) noexcept {
    const Subject fallback{};
    const float w = InRange(subject.size[0], 0.0f, kMaxSizeM, fallback.size[0]);
    const float d = InRange(subject.size[1], 0.0f, kMaxSizeM, fallback.size[1]);
    const float turn = DegToRad(Finite(subject.headingDeg, 0.0f) - headingDeg);
    const float c = std::fabs(std::cos(turn));
    const float s = std::fabs(std::sin(turn));
    width = c * w + s * d;
    depth = s * w + c * d;
}

// A mask between the subject and its lamp. `headingDeg` = from the subject to the lamp. Returns how far it stands.
float PlaceMask(Element& e, float headingDeg, const Subject& subject) noexcept {
    float width = 0.0f;
    float depth = 0.0f;
    Footprint(subject, headingDeg, width, depth);
    const float away = 0.5f * depth + kMaskFreeM;
    const Axes axes = AxesOf(headingDeg);
    e.headingDeg = std::remainder(headingDeg, 360.0f);
    e.pos[0] = Finite(subject.pos[0], 0.0f) + away * axes.away[0];
    e.pos[1] = Finite(subject.pos[1], 0.0f) + away * axes.away[1];
    e.pos[2] = Finite(subject.pos[2], 0.0f);
    return away;
}

struct Point {
    float x, y, z; // local axes of the element
};

struct Nodes {
    std::array<Point, kMaxNodes> at{};
    int count = 0;
    void Add(float x, float y, float z) noexcept {
        if (count < kMaxNodes) at[static_cast<std::size_t>(count++)] = { x, y, z };
    }
};

// A grid on a wall at local y, over the width and from `bottom` to `top`.
void WallNodes(Nodes& nodes, float width, float y, float bottom, float top) noexcept {
    const float height = top - bottom;
    int columns = std::clamp(static_cast<int>(std::ceil(width / kWallCellM)), 1, kMaxNodes);
    int rows = std::clamp(static_cast<int>(std::ceil(height / kWallCellM)), 1, kMaxNodes);
    while (columns * rows > kMaxNodes) {
        // Drop on the side where the nodes are the closest.
        if (rows == 1 || (columns > 1 && width / static_cast<float>(columns) <= height / static_cast<float>(rows))) {
            --columns;
        } else {
            --rows;
        }
    }
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            nodes.Add(width * ((static_cast<float>(column) + 0.5f) / static_cast<float>(columns) - 0.5f), y,
                      bottom + height * (static_cast<float>(row) + 0.5f) / static_cast<float>(rows));
        }
    }
}

void VolumeNodes(Nodes& nodes, Shape shape, const float size[3]) noexcept {
    const float a = 0.5f * size[0];
    const float b = 0.5f * size[1];
    const float h = size[2];
    // A very thin volume has less room than the gap.
    const float gapX = (std::min)(kLightGapM, 0.5f * a);
    const float gapY = (std::min)(kLightGapM, 0.5f * b);
    const float gapZ = (std::min)(kLightGapM, 0.5f * h);
    const float longest = (std::max)({ size[0], size[1], h });
    if (longest <= kSmallVolumeM) {
        nodes.Add(0.0f, 0.0f, h - gapZ);
        return;
    }
    if (shape == Shape::Tunnel) {
        const int rows = std::clamp(static_cast<int>(std::ceil(size[1] / 4.0f)), 1, kMaxNodes / 2);
        for (int i = 0; i < rows; ++i) {
            const float y = size[1] * ((static_cast<float>(i) + 0.5f) / static_cast<float>(rows) - 0.5f);
            nodes.Add(-(a - gapX), y, 0.5f * h);
            nodes.Add(a - gapX, y, 0.5f * h);
        }
        return;
    }
    // A dome closes in with the height: its side nodes stand lower and inside that curve.
    const bool dome = shape == Shape::Dome;
    const float sideZ = dome ? 0.4f * h : 0.5f * h;
    const float reach = dome ? std::sqrt(1.0f - 0.4f * 0.4f) : 1.0f;
    nodes.Add(-(a * reach - gapX), 0.0f, sideZ);
    nodes.Add(a * reach - gapX, 0.0f, sideZ);
    nodes.Add(0.0f, -(b * reach - gapY), sideZ);
    nodes.Add(0.0f, b * reach - gapY, sideZ);
    if ((std::max)(size[0], size[1]) < kLargeVolumeM) {
        nodes.Add(0.0f, 0.0f, h - gapZ);
        return;
    }
    const bool alongX = size[0] >= size[1];
    const float offset = 0.5f * (alongX ? a : b);
    const float topZ = (dome ? std::sqrt(1.0f - 0.5f * 0.5f) * h : h) - gapZ;
    nodes.Add(alongX ? -offset : 0.0f, alongX ? 0.0f : -offset, topZ);
    nodes.Add(alongX ? offset : 0.0f, alongX ? 0.0f : offset, topZ);
}

float Number(const json& j, const char* key, float fallback) {
    const auto it = j.find(key);
    if (it == j.end()) return fallback;
    // get<float>() alone would take true as 1.
    if (!it->is_number()) throw std::invalid_argument(std::string("stage: not a number: ") + key);
    return it->get<float>();
}

} // namespace

std::span<const Preset> Presets() noexcept {
    return kPresets;
}

int PresetFromId(const std::string& id) noexcept {
    for (int i = 0; i < kPresetCount; ++i) {
        if (id == kPresets[i].id) return i;
    }
    return -1;
}

Shape ShapeOf(const Element& e) noexcept {
    return kPresets[e.preset < kPresetCount ? e.preset : 0].shape;
}

bool IsBackground(Shape shape) noexcept {
    return shape == Shape::Wall || shape == Shape::Cove || IsLitWall(shape);
}

float CoveRadius(const Element& e) noexcept {
    return (std::min)({ kCoveRadiusM, 0.5f * e.size[1], 0.5f * e.size[2] });
}

Element Sanitize(Element e) noexcept {
    if (e.preset >= kPresetCount) e.preset = 0;
    const Element& def = kPresets[e.preset].element;
    const bool real = IsRoom(ShapeOf(e));
    for (int i = 0; i < 3; ++i) {
        e.pos[i] = Finite(e.pos[i], 0.0f);
        e.size[i] = InRange(e.size[i], real ? kMinRealBoxM : kMinSizeM, real ? kMaxRealBoxM : kMaxSizeM, def.size[i]);
    }
    if (IsLedPanel(ShapeOf(e))) e.size[0] = (std::min)(e.size[0], kMaxLedPanelM);
    if (ShapeOf(e) == Shape::LightTubes) e.size[0] = LedPanelOf(Shape::LightTubes).wide; // its tubes do not grow with it
    if (IsMask(ShapeOf(e))) e.size[0] = (std::min)(e.size[0], kMaxMaskM);
    e.headingDeg = Finite(e.headingDeg, 0.0f);
    e.hue = std::fmod(Finite(e.hue, def.hue), 360.0f);
    if (e.hue < 0.0f) e.hue += 360.0f;
    if (e.hue >= 360.0f) e.hue = 0.0f; // a tiny negative hue rounds up to 360
    e.saturation = InRange(e.saturation, 0.0f, 1.0f, def.saturation);
    e.brightness = InRange(e.brightness, 0.0f, 1.0f, def.brightness);
    e.intensity = InRange(e.intensity, 0.0f, kMaxIntensity, def.intensity);
    e.range = InRange(e.range, 1.0f, 50.0f, def.range);
    e.tiltDeg = InRange(e.tiltDeg, -90.0f, 90.0f, 0.0f);
    return e;
}

void HueToLinearRgb(float hue, float saturation, float outRgb[3]) noexcept {
    float h = std::fmod(Finite(hue, 0.0f), 360.0f);
    if (h < 0.0f) h += 360.0f;
    const float s = InRange(saturation, 0.0f, 1.0f, 0.0f);
    constexpr float kOffset[3] = { 5.0f, 3.0f, 1.0f };
    for (int i = 0; i < 3; ++i) {
        const float k = std::fmod(kOffset[i] + h / 60.0f, 6.0f);
        const float v = 1.0f - s * std::clamp((std::min)(k, 4.0f - k), 0.0f, 1.0f);
        outRgb[i] = v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    }
}

void FitAround(Element& e, const Camera& camera, const Subject& subject) noexcept {
    const float yaw = Finite(camera.yawDeg, 0.0f);
    const Axes axes = AxesOf(yaw);
    const Shape shape = ShapeOf(e);
    float width = 0.0f;
    float depth = 0.0f;
    Footprint(subject, yaw, width, depth);
    const float tall = InRange(subject.size[2], 0.0f, kMaxSizeM, Subject{}.size[2]);
    if (IsMask(shape)) {
        e.size[2] = tall - kHeadDownM + kBeamSlope * PlaceMask(e, yaw + 180.0f + kMaskSideDeg, subject);
        const Mask mask = MaskOf(shape);
        if (shape == Shape::ShadowWindow) e.size[2] += 0.25f * mask.high / mask.wide * e.size[0];
        e = Sanitize(e);
        return;
    }
    float shift = 0.0f; // of the element away from the subject
    float shiftRight = 0.0f;

    if (IsBackground(shape)) {
        float toSurface = 0.0f;
        for (int i = 0; i < 2; ++i) {
            toSurface += (Finite(subject.pos[i], 0.0f) - Finite(camera.pos[i], 0.0f)) * axes.away[i];
        }
        const float tanHalf = std::tan(0.5f * DegToRad(InRange(camera.vFovDeg, 1.0f, 170.0f, 50.0f)));
        const auto widthFor = [&](float behind) { // `behind`: from the subject to the lit surface
            const float distance = (std::max)(toSurface + 0.5f * depth + behind, 0.0f);
            const float frame = 2.0f * distance * tanHalf * 16.0f / 9.0f;
            return std::clamp((std::max)(width + 2.0f, 1.1f * frame), kMinSizeM, kMaxBackgroundM);
        };
        const auto heightFor = [&](float w) {
            return std::clamp((std::max)(tall + kTopFreeM, w * 9.0f / 16.0f), kMinSizeM, kMaxBackgroundM);
        };
        float gap = kBehindM;
        if (shape == Shape::Cove) {
            // The subject must stand in front of the curve. The curve depends on the height, which depends on the gap:
            // start from the longest gap.
            gap = (std::max)(kBehindM, (std::min)(kCoveRadiusM, 0.5f * heightFor(widthFor(kCoveRadiusM))));
        }
        e.size[0] = widthFor(gap);
        e.size[2] = heightFor(e.size[0]);
        if (shape == Shape::Cove) {
            e.size[1] = std::clamp(kFrontFreeM + depth + gap, kMinSizeM, kMaxSizeM);
            shift = 0.5f * depth + gap - 0.5f * e.size[1]; // the lit surface is at +depth/2
        } else {
            shift = 0.5f * depth + gap;
        }
    } else if (IsRoom(shape)) {
        // Each side at the largest of: free space of the subject, camera. `toCamera` = right, away and up.
        const float dx = Finite(camera.pos[0], 0.0f) - Finite(subject.pos[0], 0.0f);
        const float dy = Finite(camera.pos[1], 0.0f) - Finite(subject.pos[1], 0.0f);
        const float toCamera[3] = { dx * axes.right[0] + dy * axes.right[1], dx * axes.away[0] + dy * axes.away[1],
                                    Finite(camera.pos[2], 0.0f) - Finite(subject.pos[2], 0.0f) };
        const auto fit = [&](float half, float cameraAt, float& size, float& middle) {
            const float free = half + kRealSideFreeM;
            // A camera too far away stays outside: the box is around the subject first.
            const bool holds = std::fabs(cameraAt) + kCameraFreeM + free <= kMaxRealBoxM;
            const float lo = holds ? (std::min)(-free, cameraAt - kCameraFreeM) : -free;
            const float hi = holds ? (std::max)(free, cameraAt + kCameraFreeM) : free;
            size = hi - lo;
            middle = 0.5f * (lo + hi);
        };
        fit(0.5f * width, toCamera[0], e.size[0], shiftRight);
        fit(0.5f * depth, toCamera[1], e.size[1], shift);
        e.size[2] = (std::max)(tall + kRealTopFreeM, toCamera[2] + kCameraFreeM);
    } else if (shape == Shape::Backlight) {
        shift = 0.5f * depth + kBehindM;
        e.size[2] = tall + kBacklightUpM;
    } else if (IsLedPanel(shape)) {
        shift = 0.5f * depth + kBehindM;
        e.size[2] = tall - kHeadDownM;
    } else {
        // The free space is a box. A cylinder and a dome are sized to hold its corners.
        const float spread = shape == Shape::Cylinder ? std::sqrt(2.0f) : shape == Shape::Dome ? std::sqrt(3.0f) : 1.0f;
        e.size[0] = spread * (width + 2.0f * kSideFreeM);
        e.size[1] = spread * (depth + 2.0f * kSideFreeM);
        e.size[2] = (shape == Shape::Dome ? spread : 1.0f) * (tall + kTopFreeM);
    }

    e.headingDeg = yaw;
    e.pos[0] = Finite(subject.pos[0], 0.0f) + shift * axes.away[0] + shiftRight * axes.right[0];
    e.pos[1] = Finite(subject.pos[1], 0.0f) + shift * axes.away[1] + shiftRight * axes.right[1];
    e.pos[2] = Finite(subject.pos[2], 0.0f);
    e = Sanitize(e);
}

bool Apply(Stage& stage, const Request& request, const Camera& camera, const Subject& subject) noexcept {
    const int count = Count(stage);
    if (request.op == Op::Clear) {
        stage = Stage{};
        return true;
    }
    if (request.op == Op::Add) {
        if (count >= kMaxElements || request.value < 0 || request.value >= kPresetCount) return false;
        Element e = kPresets[request.value].element;
        FitAround(e, camera, subject);
        stage.elements[static_cast<std::size_t>(count)] = e;
        stage.count = count + 1;
        stage.darkWorld = stage.darkWorld || IsRoom(ShapeOf(e));
        return true;
    }
    if (request.index < 0 || request.index >= count) return false;
    Element& e = stage.elements[static_cast<std::size_t>(request.index)];

    switch (request.op) {
        case Op::Remove:
            std::copy(stage.elements.begin() + request.index + 1, stage.elements.begin() + count,
                      stage.elements.begin() + request.index);
            stage.elements[static_cast<std::size_t>(count - 1)] = Element{}; // operator== reads the whole array
            stage.count = count - 1;
            return true;
        case Op::LineUp: {
            if (IsMask(ShapeOf(e))) {
                (void)PlaceMask(e, Finite(camera.yawDeg, 0.0f) + 180.0f, subject);
                break;
            }
            const Axes axes = AxesOf(camera.yawDeg);
            const float camX = Finite(camera.pos[0], 0.0f);
            const float camY = Finite(camera.pos[1], 0.0f);
            const float distance = std::hypot(Finite(subject.pos[0], 0.0f) - camX, Finite(subject.pos[1], 0.0f) - camY);
            e.pos[0] = camX + distance * axes.away[0];
            e.pos[1] = camY + distance * axes.away[1];
            e.pos[2] = Finite(subject.pos[2], 0.0f);
            e.headingDeg = Finite(camera.yawDeg, 0.0f);
            break;
        }
        case Op::Around:
            FitAround(e, camera, subject);
            break;
        case Op::Nudge: {
            const Axes axes = AxesOf(camera.yawDeg);
            const float right = Finite(request.move[0], 0.0f);
            const float away = Finite(request.move[1], 0.0f);
            e.pos[0] += right * axes.right[0] + away * axes.away[0];
            e.pos[1] += right * axes.right[1] + away * axes.away[1];
            e.pos[2] += Finite(request.move[2], 0.0f);
            e.headingDeg = std::remainder(e.headingDeg + Finite(request.move[3], 0.0f), 360.0f);
            break;
        }
        case Op::Restore: {
            Element fresh = kPresets[e.preset < kPresetCount ? e.preset : 0].element;
            fresh.enabled = e.enabled;
            std::copy(e.pos, e.pos + 3, fresh.pos);
            fresh.headingDeg = e.headingDeg;
            e = fresh;
            break;
        }
        default:
            return false;
    }
    e = Sanitize(e);
    return true;
}

void MoveStage(Stage& stage, const float fromPos[3], float fromHeadingRad, const float toPos[3], float toHeadingRad) noexcept {
    const float turn = toHeadingRad - fromHeadingRad;
    const float c = std::cos(turn);
    const float s = std::sin(turn);
    for (int i = 0; i < Count(stage); ++i) {
        Element& e = stage.elements[static_cast<std::size_t>(i)];
        const float x = e.pos[0] - fromPos[0];
        const float y = e.pos[1] - fromPos[1];
        e.pos[0] = toPos[0] + c * x - s * y;
        e.pos[1] = toPos[1] + s * x + c * y;
        e.pos[2] = toPos[2] + e.pos[2] - fromPos[2];
        e.headingDeg = std::remainder(e.headingDeg + RadToDeg(turn), 360.0f);
        e = Sanitize(e);
    }
}

void LightNodes(const Element& element, std::vector<s6::lights::SpotCascadeNode>& outNodes) {
    const Element e = Sanitize(element);
    if (!e.enabled || !e.lightOn || e.intensity <= 0.0f) return;

    Nodes nodes;
    const Shape shape = ShapeOf(e);
    if (IsMask(shape) || shape == Shape::LightTubes) return;
    if (shape == Shape::Backlight) {
        nodes.Add(-0.5f * e.size[0], 0.0f, e.size[2]);
        nodes.Add(0.5f * e.size[0], 0.0f, e.size[2]);
    } else if (IsLedPanel(shape)) {
        // Behind the body, as for a lit wall: in front of it the lamp leaves a round spot.
        nodes.Add(0.0f, kLightGapM + kLedPanelBackM * e.size[0] / LedPanelOf(shape).wide, e.size[2]);
    } else if (IsLitWall(shape)) {
        // Behind the panels, where the lamp leaves no spot on them. These lamps go through objects. The body of a panel
        // grows with its scale: seen in the game, 15 cm is enough for a wall of 8 m and not for one of 12 m.
        WallNodes(nodes, e.size[0], kLightGapM * (1.0f + e.size[0] / 6.0f), 0.0f, e.size[2]);
    } else if (shape == Shape::Wall) {
        WallNodes(nodes, e.size[0], -kLightGapM, 0.0f, e.size[2]);
    } else if (shape == Shape::Cove) {
        // Only the flat part of the wall, above the curve.
        WallNodes(nodes, e.size[0], 0.5f * e.size[1] - kLightGapM, CoveRadius(e), e.size[2]);
    } else {
        VolumeNodes(nodes, shape, e.size);
    }

    float rgb[3]{};
    HueToLinearRgb(e.hue, e.saturation, rgb);
    const Axes axes = AxesOf(e.headingDeg);
    for (int i = 0; i < nodes.count; ++i) {
        const Point& p = nodes.at[static_cast<std::size_t>(i)];
        s6::lights::SpotCascadeNode node{};
        node.pos[0] = e.pos[0] + p.x * axes.right[0] + p.y * axes.away[0];
        node.pos[1] = e.pos[1] + p.x * axes.right[1] + p.y * axes.away[1];
        node.pos[2] = e.pos[2] + p.z;
        std::copy(rgb, rgb + 3, node.rgb);
        node.intensity = e.intensity / static_cast<float>(nodes.count);
        node.range = e.range;
        outNodes.push_back(node);
    }
}

bool MaskLight(const Element& element, s6::lights::StudioLight& out) noexcept {
    const Element e = Sanitize(element);
    const Shape shape = ShapeOf(e);
    if (!IsMask(shape) || !e.enabled || !e.lightOn || e.intensity <= 0.0f) return false;
    const Mask mask = MaskOf(shape);
    const Axes axes = AxesOf(e.headingDeg);
    out = {};
    out.type = s6::lights::LightType::Spot;
    out.castShadows = true;
    out.pos[0] = e.pos[0] + e.size[1] * axes.away[0];
    out.pos[1] = e.pos[1] + e.size[1] * axes.away[1];
    out.pos[2] = e.pos[2] + e.size[2] + e.size[1] * kBeamSlope;
    out.dirYawDeg = e.headingDeg + 180.0f;
    out.dirPitchDeg = -RadToDeg(std::atan(kBeamSlope));
    out.useKelvin = false;
    HueToLinearRgb(e.hue, e.saturation, out.rgb);
    out.intensity = e.intensity;
    out.range = e.range;
    const float half = 0.5f * e.size[0] * (std::min)(1.0f, mask.high / mask.wide);
    out.outerConeDeg = std::clamp(RadToDeg(std::atan2(half, e.size[1])), 2.0f, 80.0f);
    out.innerConeDeg = 0.8f * out.outerConeDeg;
    return true;
}

float PanelPower(float brightness) noexcept {
    const float b = InRange(brightness, 0.0f, 1.0f, 0.0f);
    return b <= 0.0f ? 0.0f : std::pow(10.0f, 4.0f * b);
}

std::vector<Panel> GamePanels(const Stage& stage) {
    constexpr float kOverlapM = 0.25f; // of two walls at a corner
    constexpr float kSinkM = 1.0f;     // the walls go into the ground, which is never flat
    constexpr float kFloorUpM = 0.02f; // the floor covers the ground
    constexpr float kBlackUpM = 0.08f; // seen in the game: rough asphalt still comes through a black floor at 5 cm
    constexpr float kHalfTurn = 3.14159265f;
    constexpr float kQuarterTurn = 0.5f * kHalfTurn;
    std::vector<Panel> out;
    for (int i = 0; stage.visible && i < Count(stage); ++i) {
        const Element e = Sanitize(stage.elements[static_cast<std::size_t>(i)]);
        const Shape shape = ShapeOf(e);
        if (!e.enabled) continue;
        const Axes axes = AxesOf(e.headingDeg);
        const float yaw = DegToRad(e.headingDeg);
        const float w = e.size[0];
        const float d = e.size[1];
        const float h = e.size[2];
        // right, away and up from the middle of the base
        const auto add = [&](std::uint64_t model, float right, float away, float up, float pitch, float turn, float scale) {
            Panel p{};
            p.model = model;
            p.pos[0] = e.pos[0] + right * axes.right[0] + away * axes.away[0];
            p.pos[1] = e.pos[1] + right * axes.right[1] + away * axes.away[1];
            p.pos[2] = e.pos[2] + up;
            p.pitchRad = pitch;
            p.yawRad = yaw + turn;
            p.scale = scale;
            out.push_back(p);
        };
        const auto shine = [&] { // the last one
            HueToLinearRgb(e.hue, e.saturation, out.back().glow);
            out.back().power = (std::max)(PanelPower(e.brightness), 1e-3f); // 0 would leave it as it was
        };
        if (shape == Shape::RealBox) {
            // One scale for the six: the panel is square and the game scales it evenly.
            const float side = (std::max)({ w, d, h + kSinkM }) + 2.0f * kOverlapM;
            const float scale = side / kPanelM;
            add(kConcreteModel, 0.0f, -0.5f * d, -kSinkM, 0.0f, 0.0f, scale);
            add(kConcreteModel, 0.0f, 0.5f * d, -kSinkM, 0.0f, kHalfTurn, scale);
            add(kConcreteModel, -0.5f * w, 0.0f, -kSinkM, 0.0f, -kQuarterTurn, scale);
            add(kConcreteModel, 0.5f * w, 0.0f, -kSinkM, 0.0f, kQuarterTurn, scale);
            add(kConcreteModel, 0.0f, -0.5f * side, h, -kQuarterTurn, 0.0f, scale);
            add(kConcreteModel, 0.0f, 0.5f * side, kFloorUpM, kQuarterTurn, 0.0f, scale);
        } else if (shape == Shape::ObsidianBox) {
            // The smallest half ellipse that holds the corners of a rectangle, and a little more
            const auto scaleFor = [](float wide, float high) {
                return 1.06f * std::hypot(0.5f * wide / kDoorHalfM, high / kDoorHighM);
            };
            // The door has its origin at one end of its foot, not in the middle. `x`, `y` = where that middle must be, on
            // the axes right and away, and (cx, cy) the axis of the foot.
            const auto door = [&](float x, float y, float up, float cx, float cy, float pitch, float turn, float scale) {
                const float half = (kDoorX + kDoorHalfM) * scale;
                add(kObsidianModel, x - cx * half, y - cy * half, up, pitch, turn, scale);
            };
            const auto wall = [&](float x, float y, float wide, float turn) {
                const float scale = scaleFor(wide, h + kSinkM);
                door(x, y, -kSinkM - kDoorZ * scale, std::cos(turn), std::sin(turn), 0.0f, turn, scale);
            };
            wall(0.0f, -0.5f * d, w, 0.0f);
            wall(0.0f, 0.5f * d, w, kHalfTurn);
            wall(-0.5f * w, 0.0f, d, -kQuarterTurn);
            wall(0.5f * w, 0.0f, d, kQuarterTurn);
            const float flat = scaleFor(w, d);
            const float foot = 0.5f * d + kDoorZ * flat;
            door(0.0f, -foot, h, 1.0f, 0.0f, -kQuarterTurn, 0.0f, flat);
            door(0.0f, foot, kBlackUpM, 1.0f, 0.0f, kQuarterTurn, 0.0f, flat);
            out.back().solid = true; // else the shoes sink into the black
        } else if (IsLitWall(shape)) {
            constexpr float kTileM = 2.0f; // about: a real wall is made of cabinets, and the LEDs stay small
            constexpr int kMaxAcross = 5;
            constexpr int kMaxDown = 5;
            constexpr float kLap = 0.99f;    // a row covers the edge of the one below, else the joint shows
            constexpr float kStepM = 0.004f; // which stands a little behind
            const bool led = shape == Shape::LedWall;
            const float ratio = led ? 1.0f : kLightHighM / kLightWideM;
            const int columns = led ? std::clamp(static_cast<int>(std::lround(w / kTileM)), 1, kMaxAcross) : 1;
            // A narrow tower gets wider rather than many objects.
            const float wide = (std::max)(w / static_cast<float>(columns), h / (kLap * ratio * static_cast<float>(kMaxDown)));
            const float high = wide * ratio;
            const float pitch = led ? high : kLap * high; // the joint of the LEDs is one more dark line of their grid
            const int rows = std::clamp(static_cast<int>(std::ceil(h / pitch - 1e-3f)), 1, kMaxDown);
            for (int row = 0; row < rows; ++row) {
                for (int column = 0; column < columns; ++column) {
                    add(led ? kLedModel : kLightModel,
                        wide * (static_cast<float>(column) + 0.5f - 0.5f * static_cast<float>(columns)),
                        led ? 0.0f : kStepM * static_cast<float>(row), h - 0.5f * high - pitch * static_cast<float>(row),
                        kQuarterTurn, 0.0f, wide / (led ? kLedM : kLightWideM));
                    shine();
                }
            }
        } else if (IsLedPanel(shape)) {
            const LedPanel panel = LedPanelOf(shape);
            add(panel.model, 0.0f, 0.0f, h, kQuarterTurn, 0.0f, w / panel.wide);
            shine();
            if (shape == Shape::LightTubes) {
                out.back().lamps = true;
                out.back().power = e.lightOn ? 1e-3f * e.intensity : 0.0f; // seen in the game: 5 lights the ground well
            }
        } else if (IsMask(shape)) {
            // It turns around its middle, not around the origin of the model.
            const Mask mask = MaskOf(shape);
            const float scale = w / mask.wide;
            const float tilt = DegToRad(e.tiltDeg);
            const float c = std::cos(tilt) * scale;
            const float s = std::sin(tilt) * scale;
            add(mask.model, -(c * mask.middle[0] + s * mask.middle[2]), -scale * mask.middle[1],
                h - (c * mask.middle[2] - s * mask.middle[0]), 0.0f, 0.0f, scale);
            out.back().rollRad = tilt;
        }
    }
    return out;
}

std::string ToJsonText(const Stage& stage) {
    json elements = json::array();
    for (int i = 0; i < Count(stage); ++i) {
        const Element e = Sanitize(stage.elements[static_cast<std::size_t>(i)]); // NaN would be written as null
        elements.push_back(json{
            {"preset", kPresets[e.preset].id},
            {"enabled", e.enabled},
            {"lightOn", e.lightOn},
            {"pos", {e.pos[0], e.pos[1], e.pos[2]}},
            {"heading", e.headingDeg},
            {"width", e.size[0]},
            {"depth", e.size[1]},
            {"height", e.size[2]},
            {"hue", e.hue},
            {"saturation", e.saturation},
            {"brightness", e.brightness},
            {"intensity", e.intensity},
            {"range", e.range},
            {"tilt", e.tiltDeg},
        });
    }
    return json{{"visible", stage.visible}, {"darkWorld", stage.darkWorld}, {"elements", std::move(elements)}}.dump();
}

Stage FromJsonText(const std::string& text) {
    const json root = json::parse(text);
    if (!root.is_object()) throw std::invalid_argument("stage: not an object");
    Stage stage{};
    stage.visible = root.value("visible", stage.visible);
    stage.darkWorld = root.value("darkWorld", stage.darkWorld);
    const auto list = root.find("elements");
    if (list == root.end()) return stage;
    if (!list->is_array()) throw std::invalid_argument("stage: elements is not a list");

    for (const json& j : *list) {
        if (stage.count >= kMaxElements) break;
        if (!j.is_object()) throw std::invalid_argument("stage: an element is not an object");
        const int preset = j.contains("preset") ? PresetFromId(j.at("preset").get<std::string>()) : 0;
        if (preset < 0) continue; // from a later version
        Element e = kPresets[preset].element;
        e.enabled = j.value("enabled", e.enabled);
        e.lightOn = j.value("lightOn", e.lightOn);
        if (const auto pos = j.find("pos"); pos != j.end()) {
            if (!pos->is_array() || pos->size() != 3 || !(*pos)[0].is_number() || !(*pos)[1].is_number() ||
                !(*pos)[2].is_number()) {
                throw std::invalid_argument("stage: pos is not three numbers");
            }
            for (std::size_t i = 0; i < 3; ++i) e.pos[i] = (*pos)[i].get<float>();
        }
        e.headingDeg = Number(j, "heading", e.headingDeg);
        e.size[0] = Number(j, "width", e.size[0]);
        e.size[1] = Number(j, "depth", e.size[1]);
        e.size[2] = Number(j, "height", e.size[2]);
        e.hue = Number(j, "hue", e.hue);
        e.saturation = Number(j, "saturation", e.saturation);
        e.brightness = Number(j, "brightness", e.brightness);
        e.intensity = Number(j, "intensity", e.intensity);
        e.range = Number(j, "range", e.range);
        e.tiltDeg = Number(j, "tilt", e.tiltDeg);
        stage.elements[static_cast<std::size_t>(stage.count++)] = Sanitize(e);
    }
    return stage;
}

Frame BuildFrame(const Stage& stage, const Camera& camera) noexcept {
    Frame frame{};
    const float finiteCheck = camera.pos[0] + camera.pos[1] + camera.pos[2] + camera.pitchDeg + camera.yawDeg +
                              camera.rollDeg + camera.vFovDeg + camera.nearClip;
    if (!stage.visible || !std::isfinite(finiteCheck)) return frame;

    const float p = DegToRad(camera.pitchDeg);
    const float y = DegToRad(camera.yawDeg);
    const float r = DegToRad(camera.rollDeg);
    const float away[3] = { -std::sin(y) * std::cos(p), std::cos(y) * std::cos(p), std::sin(p) };
    const float right0[3] = { std::cos(y), std::sin(y), 0.0f };
    const float up0[3] = { right0[1] * away[2] - right0[2] * away[1], right0[2] * away[0] - right0[0] * away[2],
                           right0[0] * away[1] - right0[1] * away[0] };
    for (int i = 0; i < 3; ++i) {
        frame.camera[0][i] = right0[i] * std::cos(r) - up0[i] * std::sin(r);
        frame.camera[1][i] = right0[i] * std::sin(r) + up0[i] * std::cos(r);
        frame.camera[2][i] = away[i];
    }
    frame.camera[0][3] = std::tan(0.5f * DegToRad(camera.vFovDeg));
    frame.camera[1][3] = camera.nearClip;

    for (int i = 0; i < Count(stage); ++i) {
        const Element e = Sanitize(stage.elements[static_cast<std::size_t>(i)]);
        if (!e.enabled || !IsDrawn(ShapeOf(e))) continue;
        GpuElement& gpu = frame.elements[frame.count++];
        float rgb[3]{};
        HueToLinearRgb(e.hue, e.saturation, rgb);
        const float matte = std::pow(e.brightness, 2.2f);
        const float glow = e.lightOn ? (std::min)(e.intensity, kMaxDrawnGlow) / kFullGlow : 0.0f;
        for (int c = 0; c < 3; ++c) {
            gpu.place[c] = e.pos[c] - camera.pos[c];
            gpu.colour[c] = rgb[c] * matte;
            gpu.glow[c] = rgb[c] * glow;
        }
        gpu.place[3] = DegToRad(e.headingDeg);
        gpu.size[0] = 0.5f * e.size[0];
        gpu.size[1] = 0.5f * e.size[1];
        gpu.size[2] = e.size[2];
        gpu.size[3] = static_cast<float>(ShapeOf(e));
        gpu.colour[3] = CoveRadius(e);
    }
    return frame;
}

} // namespace s6::stage
