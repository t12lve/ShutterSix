// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ShutterSix Stage: walls and hollow volumes around a subject. Pure data and geometry, no game call.
// The ASI owns the stage and publishes a Frame. The ReShade module draws it (shaders/ShutterSix_Stage.fxh).
// From RealBox on, the shapes are not drawn: they are objects of the game (world/real_box.h) and lamps. The game itself
// hides them behind the hair and the hands, reflects them and lights with them. So they never flicker on a face.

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
inline constexpr float kMaxIntensity = s6::lights::kMaxIntensity;
inline constexpr float kFullGlow = 8.0f;      // the intensity that shows the colour at full strength on screen
inline constexpr float kMaxDrawnGlow = 20.0f; // a drawn surface gets no brighter above it, its light does
inline constexpr float kMinRealBoxM = 2.0f;   // sizes that were tried in the game
inline constexpr float kMaxRealBoxM = 15.0f;
inline constexpr float kMaxLedPanelM = 4.0f;  // a model of 5 to 21 cm
inline constexpr float kMaxMaskM = 8.0f;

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
    // The shader never gets the next ones.
    RealBox = 6,     // closed, concrete
    ObsidianBox = 7, // closed, a black that no lamp can light
    LedWall = 8,     // the plane y = 0, a matrix of LEDs, seen from the front only
    LightWall = 9,   // the same, one even sheet of light
    Backlight = 10,  // no surface: two lamps at the height h, size[0] apart
    // One panel of LEDs, size[0] wide, its middle at the height h, seen from the front only.
    LedRectangle = 11, // 14 x 7 round LEDs, twice as wide as high
    LedSquare = 12,    // one even sheet
    LedRing = 13,      // three circles of round LEDs
    // An object that cuts a beam into shadows, and a lamp behind it. The heading goes from the subject to the lamp.
    // size = width, from the object to the lamp, height of the middle.
    ShadowBlinds = 14, // open slats
    ShadowWindow = 15, // eight panes
    ShadowLeaves = 16, // ivy on a wire fence
    LightTubes = 17,   // four fluorescent tubes in a frame: an LED panel whose light is its own
};

struct Element {
    std::uint8_t preset = 0; // number in Presets(), gives the name and the shape
    bool enabled = true;     // off = not drawn, no light
    bool lightOn = false;    // the surface glows and lights the world. The walls and panels of light glow without it
    float pos[3]{};
    float headingDeg = 0.0f;
    float size[3]{ 4.0f, 4.0f, 3.0f }; // width, depth, height in metres
    float hue = 0.0f;                  // [0..360)
    float saturation = 0.0f;           // [0..1], 0 = neutral
    float brightness = 0.5f;           // [0..1] of the surface on screen, 0 = black. PanelPower() for a wall of light
    float intensity = kFullGlow;       // [0..kMaxIntensity]
    float range = 10.0f;               // [1..50] metres
    float tiltDeg = 0.0f;              // [-90..90] of a mask, in its own plane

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
// plain_wall, led_wall, studio_cove, black_box, colour_box, tunnel, cylinder, dome, real_box, obsidian_box, light_wall,
// backlight, led_rectangle, led_square, led_ring, shadow_blinds, shadow_window, shadow_leaves, light_tubes
std::span<const Preset> Presets() noexcept;
int PresetFromId(const std::string& id) noexcept; // -1 = unknown
Shape ShapeOf(const Element& e) noexcept;
bool IsBackground(Shape shape) noexcept; // the walls and the Cove stand behind the subject, the others go around it
constexpr bool IsDrawn(Shape shape) noexcept { return shape < Shape::RealBox; } // by the ReShade module
constexpr bool IsRoom(Shape shape) noexcept { return shape == Shape::RealBox || shape == Shape::ObsidianBox; }
constexpr bool IsLitWall(Shape shape) noexcept { return shape == Shape::LedWall || shape == Shape::LightWall; }
constexpr bool IsLedPanel(Shape shape) noexcept {
    return (shape >= Shape::LedRectangle && shape <= Shape::LedRing) || shape == Shape::LightTubes;
}
constexpr bool IsMask(Shape shape) noexcept { return shape >= Shape::ShadowBlinds && shape <= Shape::ShadowLeaves; }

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
             // A room also turns `darkWorld` on: by day the game leaves a small patch of sun in a Real Box, and it
             // exposes for the sun, so that the lamps inside look weak
    Remove,
    Clear,   // removes the elements, `visible` and `darkWorld` go back to their defaults
    LineUp,  // straight in front of the camera and facing it, on the ground of the subject, as far away as the subject.
             // A mask: its light comes from where the camera is
    Around,  // fits the subject: see FitAround
    Nudge,   // move = metres to the right, away and up as the camera sees them, then degrees counterclockwise
    Restore, // size, colour and light of the preset. The place, the heading and On/Off stay
};
// 0.. = the cast of the studio. In a cutscene, the character is the person nearest to the middle of the picture.
inline constexpr int kAroundCharacter = -1;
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
//   Room        2.7 m free around the subject and 2.2 m above, and large enough to hold the camera too: its walls hide
//               the subject from outside.
//   Backlight   1 m behind the subject and 0.3 m above its head.
//   LED panel   1 m behind the subject, its middle behind the head. It keeps its width.
//   Mask        0.9 m from the subject, on the right of the camera: the light comes at 55 degrees. Its beam goes down a
//               little, to the head. It keeps its width and the distance of its lamp. A window is a quarter of its height
//               higher: a pane on the face, not the cross of its bars.
void FitAround(Element& e, const Camera& camera, const Subject& subject) noexcept;

// The same stage around a character that stands elsewhere (as s6::world::MoveSceneTo).
void MoveStage(Stage& stage, const float fromPos[3], float fromHeadingRad, const float toPos[3], float toHeadingRad) noexcept;

// Point lights that make one element shine, for DRAW_LIGHT_WITH_RANGE. Appended to outNodes, 6 at most.
// None when the element is off, its light is off, or its intensity is 0. They stand 0.15 m off the lit surface
// (less in a very thin volume), on the side of the subject, spread over it. Their intensities add up to e.intensity, and
// each has the range of the element. A Backlight is two nodes at its place, an LED panel is one behind its body.
// None for a mask, see MaskLight, and none for the tubes, which light the scene themselves.
void LightNodes(const Element& e, std::vector<s6::lights::SpotCascadeNode>& outNodes);

// The lamp of a mask, for rage::shadow_light: aimed at its middle, and its beam is no larger than the mask.
// false = not a mask, off, its light is off, or its intensity is 0.
bool MaskLight(const Element& e, s6::lights::StudioLight& out) noexcept;

// One object of the game. The game rolls it, then pitches it, then turns it, and scales it evenly.
struct Panel {
    std::uint64_t model = 0;
    float pos[3]{};
    float pitchRad = 0.0f;
    float rollRad = 0.0f;
    float yawRad = 0.0f;
    float scale = 1.0f;
    float glow[3]{};    // linear RGB of the light that the surface gives out
    float power = 0.0f; // 0 = the material stays as the game made it
    bool lamps = false; // the lamps of the object take the colour and the power instead of the material. 0 = off
    bool solid = false; // people stand on it

    bool operator==(const Panel&) const = default;
};
// prop_am_wall_concrete_backdrop_01a: kPanelM wide and high. Its front face is the plane y = 0 of its own axes and looks
// along +Y, its foot is at z = 0, its body is behind the face.
inline constexpr std::uint64_t kConcreteModel = 0x77CAC227B9F81819ull;
inline constexpr float kPanelM = 4.19f;
// prop_am_door_ufo_black_to_black_01a: black on both sides whatever the light. Half an ellipse that stands on its long
// side, from x = kDoorX and z = kDoorZ, kDoorHalfM to each side and kDoorHighM up. Its black plane is y = 0.
inline constexpr std::uint64_t kObsidianModel = 0x3A5AEF8DADA2F787ull;
inline constexpr float kDoorX = -0.154f;
inline constexpr float kDoorZ = -0.147f;
inline constexpr float kDoorHalfM = 2.13f;
inline constexpr float kDoorHighM = 3.11f;
// le_b_panel_dancefloor and le_screen_blank_16x9: they lie on their back around their middle and look up along +Z.
inline constexpr std::uint64_t kLedModel = 0x3E58CCD48C1273E9ull;
inline constexpr float kLedM = 0.5098f; // wide and high
inline constexpr std::uint64_t kLightModel = 0xA47F3E7EDF6BAF0Full;
inline constexpr float kLightWideM = 0.5314f;
inline constexpr float kLightHighM = 0.2991f;
// le_led_panel_rect_01, le_led_panel_square_01, le_led_panel_circ_lrg_01: they lie the same way. The body of the rectangle
// ends kLedPanelBackM behind its middle.
struct LedPanel {
    std::uint64_t model = 0;
    float wide = 1.0f;
};
constexpr LedPanel LedPanelOf(Shape shape) noexcept {
    return shape == Shape::LedRectangle ? LedPanel{ 0x8BBAF9B7996FA139ull, 0.10f }
           : shape == Shape::LedSquare  ? LedPanel{ 0xC3988EA4D334E1D9ull, 0.05f }
           : shape == Shape::LedRing    ? LedPanel{ 0x3F41007FAC927B39ull, 0.221f }
           : shape == Shape::LightTubes ? LedPanel{ 0xB87DE32824DFBBB5ull, 1.331f } // prop_am_light_panel_fluoro_01a
                                        : LedPanel{};
}
inline constexpr float kLedPanelBackM = 0.0155f;
// prop_am_cs_blinds_vertical_01a, prop_am_window_ma_mar_03a, prop_am_fence_wire_veg_01a: they stand upright, seen along Y.
struct Mask {
    std::uint64_t model = 0;
    float wide = 1.0f;
    float high = 1.0f;
    float middle[3]{}; // from the origin of the model
};
constexpr Mask MaskOf(Shape shape) noexcept {
    return shape == Shape::ShadowBlinds   ? Mask{ 0x6A10E07EB0CAFBECull, 2.394f, 1.390f, { 0.0f, -0.068f, -0.686f } }
           : shape == Shape::ShadowWindow ? Mask{ 0x98B85D2649C3B3B9ull, 2.641f, 1.325f, { 1.3205f, 0.0f, 0.6625f } }
           : shape == Shape::ShadowLeaves ? Mask{ 0xDF02AF3D2C6408D3ull, 5.312f, 2.709f, { 1.949f, -0.0155f, 1.2225f } }
                                          : Mask{};
}

// The power that the material of a wall or a panel of light gets from Element::brightness: 1 to 10 000, each step looks the same.
float PanelPower(float brightness) noexcept;

// The objects that each enabled element needs. Nothing when the stage is not visible.
//   Room       front, back, left, right, roof, floor
//   Lit wall   tiles that cover the width, from the top down. The last row goes into the ground.
//   LED panel  one
//   Mask       one
std::vector<Panel> GamePanels(const Stage& stage);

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
// Keeps the enabled elements in the order of the list, only those that IsDrawn. count = 0 when the stage is not visible.
Frame BuildFrame(const Stage& stage, const Camera& camera) noexcept;

// Export of ShutterSix.asi. Returns 0 when there is nothing to draw or when the sizes differ.
using PullFn = int (*)(Frame* out);

} // namespace s6::stage
