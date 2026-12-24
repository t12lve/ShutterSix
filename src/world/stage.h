// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ShutterSix Stage: walls and hollow volumes around a subject. Pure data and geometry, no game call.
// The ASI owns the stage and publishes a Frame. The ReShade module draws it (shaders/ShutterSix_Stage.fxh).
// A Real Box is not drawn: it is made of objects of the game (world/real_box.h), so it blocks the light of the world.

#include "../lights/light_rig.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace s6::stage {

inline constexpr int kMaxElements = 8;
inline constexpr float kMinSizeM = 0.2f;
inline constexpr float kMaxSizeM = 60.0f;
inline constexpr float kMaxIntensity = 20.0f; // as for a studio light
inline constexpr float kFullGlow = 8.0f;      // the intensity that shows the colour at full strength on screen
inline constexpr float kMinRealBoxM = 2.0f;   // sizes that were tried in the game
inline constexpr float kMaxRealBoxM = 15.0f;

// The numbers go to the shader: never change one.
//
// Local axes from the heading, as for a camera of the game: Y away from the viewer, X to the right, Z up.
//   right = (cos h, sin h, 0), away = (-sin h, cos h, 0)
// So an element with the heading of the camera faces the camera. `pos` is the middle of the base, and the element
// fills x in [-w/2, w/2], y in [-d/2, d/2], z in [0, h].
enum class Shape : std::uint8_t {
    Wall = 0,     // the plane y = 0, seen from both sides
    Cove = 1,     // floor z = 0 and wall y = +d/2, joined by a quarter circle of CoveRadius(). No sides, no top
    Box = 2,      // closed
    Tunnel = 3,   // a box without its faces y = -d/2 and y = +d/2
    Cylinder = 4, // vertical, elliptic base, closed
    Dome = 5,     // half ellipsoid of height h, closed by its floor
    RealBox = 6,  // closed, made of objects of the game. The shader never gets it
};

struct Element {
    std::uint8_t preset = 0; // number in Presets(), gives the name and the shape
    bool enabled = true;     // off = not drawn, no light
    bool lightOn = false;    // the surface glows and lights the world
    float pos[3]{};
    float headingDeg = 0.0f;
    float size[3]{ 4.0f, 4.0f, 3.0f }; // width, depth, height in metres
    float hue = 0.0f;                  // [0..360)
    float saturation = 0.0f;           // [0..1], 0 = neutral
    float brightness = 0.5f;           // [0..1] of the surface on screen, 0 = black
    float intensity = kFullGlow;       // [0..kMaxIntensity]
    float range = 10.0f;               // [1..50] metres

    bool operator==(const Element&) const = default;
};

struct Stage {
    bool visible = true;    // off = nothing is drawn or lit, the list stays
    bool darkWorld = false; // hold midnight while the stage is on screen
    int count = 0;
    std::array<Element, kMaxElements> elements{};

    bool operator==(const Stage&) const = default;
};
static_assert(std::is_trivially_copyable_v<Stage>); // crosses from one DLL to the other

struct Preset {
    const char* label;
    const char* id; // goes into scene files and MCP commands: never rename or reuse one
    Shape shape;
    Element element;
};
// plain_wall, led_wall, studio_cove, black_box, colour_box, tunnel, cylinder, dome, real_box
std::span<const Preset> Presets() noexcept;
int PresetFromId(const std::string& id) noexcept; // -1 = unknown
Shape ShapeOf(const Element& e) noexcept;
bool IsBackground(Shape shape) noexcept; // Wall and Cove stand behind the subject, the others go around it

// min(1.5, 0.5 * depth, 0.5 * height). It goes to the shader in GpuElement.
float CoveRadius(const Element& e) noexcept;

// Every value in its range and finite.
Element Sanitize(Element e) noexcept;

// Hue and saturation at full value (HSV) as linear RGB [0..1].
void HueToLinearRgb(float hue, float saturation, float outRgb[3]) noexcept;

struct Camera {
    float pos[3]{};
    float pitchDeg = 0.0f;
    float yawDeg = 0.0f;
    float rollDeg = 0.0f;
    float vFovDeg = 50.0f;
    float nearClip = 0.05f;
};

// What an element goes around: middle of the base (on the ground), heading, and width/depth/height along that heading.
struct Subject {
    float pos[3]{};
    float headingDeg = 0.0f;
    float size[3]{ 0.6f, 0.6f, 1.9f };
};

// Buttons of the drawer and commands of the MCP server.
enum class Op : std::int32_t {
    Add,     // value = number in Presets(). Placed as by Around, which also gives it its size.
             // A Real Box also turns `darkWorld` on: by day the game leaves a small patch of sun in it
    Remove,
    Clear,   // removes the elements, `visible` and `darkWorld` go back to their defaults
    LineUp,  // straight in front of the camera and facing it, on the ground of the subject, as far away as the subject
    Around,  // fits the subject: see FitAround
    Nudge,   // move = metres to the right, away and up as the camera sees them, then degrees counterclockwise
    Restore, // size, colour and light of the preset. The place, the heading and On/Off stay
};
inline constexpr int kAroundCharacter = -1; // 0.. = the cast of the studio
inline constexpr int kAroundVehicle = -2;
struct Request {
    Op op = Op::Add;
    int index = 0; // element, not used by Add and Clear
    int value = 0;
    int around = kAroundCharacter; // who the caller must describe in `subject`. Apply does not read it
    float move[4]{};
};
// false = refused, the stage did not change: no such element or preset, or the stage is full.
bool Apply(Stage& stage, const Request& request, const Camera& camera, const Subject& subject) noexcept;

// The element faces the camera (heading = yaw) and stands on the ground of the subject.
//   Volume      centred on the subject. The turned footprint of the subject leaves 1.5 m free on each side, 1 m above.
//               A Cylinder and a Dome hold the corners of that free space, so they are larger.
//   Background  its lit surface 1 m behind the subject as the camera sees it. Width = the largest of: footprint + 2 m,
//               1.1 x the width of a 16:9 frame at that distance. Height = the largest of: subject + 1 m, width x 9/16.
//               20 m at most for both. A Cove stands further back when its curve is longer than 1 m: the subject stays
//               on the flat floor, with 1 m free in front.
//   Real Box    2.7 m free around the subject and 2.2 m above, and large enough to hold the camera too: its walls hide
//               the subject from outside.
void FitAround(Element& e, const Camera& camera, const Subject& subject) noexcept;

// The same stage around a character that stands elsewhere (as s6::world::MoveSceneTo).
void MoveStage(Stage& stage, const float fromPos[3], float fromHeadingRad, const float toPos[3], float toHeadingRad) noexcept;

// Point lights that make one element shine, for DRAW_LIGHT_WITH_RANGE. Appended to outNodes, 6 at most.
// None when the element is off, its light is off, or its intensity is 0. They stand 0.15 m off the lit surface
// (less in a very thin volume), on the side of the subject, spread over it. Their intensities add up to e.intensity, and
// each has the range of the element.
void LightNodes(const Element& e, std::vector<s6::lights::SpotCascadeNode>& outNodes);

// One of the six walls of a Real Box: an object of the game, kPanelM wide and high at scale 1. Its front face is the
// plane y = 0 of its own axes and looks along +Y, its foot is at z = 0, its body is behind the face.
struct Panel {
    float pos[3]{};
    float pitchRad = 0.0f;
    float yawRad = 0.0f;
    float scale = 1.0f;

    bool operator==(const Panel&) const = default;
};
inline constexpr float kPanelM = 4.19f;
// Front, back, left, right, roof, floor of each enabled Real Box. Nothing when the stage is not visible.
std::vector<Panel> RealBoxPanels(const Stage& stage);

// One stage as JSON text, for a saved scene. FromJsonText throws on a value of the wrong type, skips an unknown preset,
// and gives an empty stage for "{}".
std::string ToJsonText(const Stage& stage);
Stage FromJsonText(const std::string& text);

// What crosses to the ReShade module at each script tick, laid out for float4 uniforms.
struct GpuElement {
    float place[4]{};  // middle of the base MINUS the position of the camera (world axes), w = heading in radians
    float size[4]{};   // half width, half depth, height, shape number
    float colour[4]{}; // linear RGB of the matte surface = hue/saturation x brightness^2.2, w = CoveRadius()
    float glow[4]{};   // linear RGB = hue/saturation x intensity / kFullGlow, 0 when the light is off
};
struct Frame {
    std::uint32_t size = sizeof(Frame); // both DLLs must come from the same build
    std::int32_t count = 0;             // elements to draw, 0 = draw nothing
    float camera[3][4]{};               // unit vectors right, up, away. w = tan(vertical FOV / 2), near clip, 0
    GpuElement elements[kMaxElements]{};
};
static_assert(std::is_trivially_copyable_v<Frame>);

// The axes of a camera of the game, checked on pairs of real captures (74 to 95 % of the points agree):
//   away = (-sin y cos p, cos y cos p, sin p), right0 = (cos y, sin y, 0), up0 = right0 x away
//   right = right0 cos r - up0 sin r, up = right0 sin r + up0 cos r
// Keeps the enabled elements in the order of the list, without the Real Boxes. count = 0 when the stage is not visible.
Frame BuildFrame(const Stage& stage, const Camera& camera) noexcept;

// Export of ShutterSix.asi. Returns 0 when there is nothing to draw or when the sizes differ.
using PullFn = int (*)(Frame* out);

} // namespace s6::stage
