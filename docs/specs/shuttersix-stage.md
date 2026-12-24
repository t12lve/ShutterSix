# ShutterSix Stage: walls and hollow volumes for photos

Status: tried in game on 2026-12-24 with VISE, in FreeCam. `Real Box` also inside the native Photo Mode: the six walls stay, the lights of the game work inside, its menu stays readable. One drawn wall was also seen in Photo Mode. Not tried: the seven other drawn shapes in Photo Mode, VODKA alone.

## Goal

Put a simple set around a character, a ped or a vehicle: a plain wall, an LED wall, a studio backdrop, or a hollow volume to
stand in. Each element has a size, a colour and a light of its own. An optional part of the installer, ticked by default.

## Behaviour

**Elements** (8 at most)
- Backgrounds: `Plain Wall`, `LED Wall`, `Studio Cove` (floor that curves up into a wall).
- Hollow volumes: `Black Box`, `Colour Box`, `Tunnel` (open at both ends), `Cylinder`, `Dome`. The subject stands inside.
- Width, depth and height are separate, 0.2 to 60 m.
- `Real Box`: six concrete walls of the game (`prop_am_wall_concrete_backdrop_01a`), 2 to 15 m. Real objects: they block the light
  of the world, take light and shadow, and hide the subject from outside. No collision. The ReShade module does not draw them.

**Controls of an element**, modelled on the light menu of the game's own Photo Mode
- `On / Off`: off, the element is not drawn and gives no light.
- `Hue`, `Saturation` (0 % = neutral), `Brightness` (0 % = black) of the surface.
- `Light On / Off`, `Intensity` (0 to 20, as for studio lights), `Range` (1 to 50 m). With the light on, the surface glows with
  its colour and lights the character and the world. At intensity 0 or with the light off it gives no light at all.
- `Line Up with Camera`: in front of the camera, facing it. `Fit Around`: the character, a cast member, or the vehicle of the
  character (the last one when they stand beside it). Move, turn, raise. `Restore Default`, `Delete`.

**What the image shows**
- An element is drawn at its real place: what stands in front of it hides it, it hides what is behind it.
- A volume shows only its inner side. From outside, the walls between the camera and the subject do not exist.
- The skin rule: a point of the game hides an element only when it stands more than 3 cm off its surface. So a floor of the
  stage covers the real ground, and a wall set against a real wall does not flicker. A point within 3 cm of the floor of any
  element, inside its width and depth, hides nothing: no strip of real ground shows at the foot of a wall inside a box.
- A volume or a Cove at brightness 0 with its light off is pure black.
- Order of a frame: the image of the game, DLSS 5 Neural Rendering, the stage, then depth of field, LUT, vignette, grain. Depth
  of field, the exported depth and the cutout mask use one depth that contains the stage.
- `Bypass All Shaders` and the frame without DLSS 5 of a double capture keep the stage: it is part of the scene, not a filter.

**World light**
- `Dark World` holds the game at midnight while the stage is on screen, plus 10 s so that the sky does not jump between FreeCam
  and Photo Mode. The hour that the user set, or the clock of the game, is untouched and comes back. The drawer, the MCP server and
  saved scenes show that hour, never midnight.
- `Real Box` stops the light by itself. Measured at 11 h, lamp off: mean luminance 1.7 of 255 inside. Adding one also turns `Dark
  World` on: by day the game leaves a patch of sun on the floor, where the shadow of the head would fall. The user can turn it off.

**Icons of the game**
- While the stage is on screen in FreeCam, or the game HUD is hidden, the interface layer of the game is left out: money, map icons,
  subtitles. Never in native Photo Mode nor with the pause menu open. Not seen in game yet: the pause menu over a stage.

**Lifetime**
- Drawn and lit only while FreeCam or native Photo Mode is open. A Black Box must never blind someone who plays.
- The walls of a Real Box stay 10 s after FreeCam closes, as the cast does, and leave at once when a cutscene starts.
- `Load Studio Here` puts the walls and the lights of a saved scene around the character and leaves camera, sky and cast alone.
- The list stays until the game closes or `Clear Stage`. A saved scene holds the stage, `Load Here` moves it with the character.
- `Show Stage` hides and shows everything, with the drawer or with a key (`Numpad 2` by default). The key works in native Photo Mode.

**Optional part**
- Without `ShutterSix_Stage.fxh` or without the ReShade module, the `Stage` tab is absent, nothing is lit, and all else works as
  before. Unticking the option in the installer over an older version removes the file.

## Known limits

- Open defect: ReShade copies the depth at present time, and the copy is sometimes incomplete. A drawn shape then covers part of the person or all of the person, on screen and in captures. Seen with DLSS frame generation x4: 1.5 % of the frames at normal speed, and three of the LED wall captures of 2026-12-24. To try: `[DEPTH] DepthCopyBeforeClears=1` in `ReShade.ini`. `Real Box` is not concerned.

- Elements are drawn after the image of the game: no reflection of them in the game, no shadow of the character on them, and
  the photo that the game itself saves does not contain them. ShutterSix captures do.
- **They also cover the menu of the native Photo Mode** where no closer object stands: hide the stage with the key, set the lights
  of the game, show the stage again.
- The lights of the game do not brighten the surfaces: only the settings of the element do.
- Only a Real Box stops sunlight. For the others, `Dark World` is the answer.
- What does not write depth (glass, smoke, some hair) does not hide an element.
- Real ground that rises more than 3 cm above the base shows through a floor. A floor also covers the lowest 3 cm of the feet.
- Outlines come from the depth of the game: an object one pixel wide can disappear, and hair keeps a rim of 1 to 2 pixels of the
  old background.
- Without VODKA, the standalone DLSS 5 pass reads the depth of the previous frame, which contains the stage, with a colour that
  does not. The stage covers those pixels afterwards. The effect on outlines was not measured.

## Assumptions

- The depth buffer gives metres along the view axis: `z = near * (1 + 999 * lin) / (1 - lin)`, `lin` = `ReShade::GetLinearizedDepth`
  with a far plane of 1000. Checked on pairs of real captures of one place: best match at scale 1.00.
- The axes of the camera, roll included, are those of `src/world/stage.h`: 74 to 95 % of the points agree within 1.5 % between
  `2026-12-23_193913` shots 6, 8 and 9 (roll 0, 92 and -8 degrees).
- The camera of the image is the last rendered camera of the game, read at each script tick. A moving camera can show a delay
  of one frame: to be measured in game.

## Contract between the parts

- `src/world/stage.h`: data, geometry, and `Frame`. The ASI builds a `Frame` at each script tick from the last rendered camera and
  gives it through its own export and lock. The module reads it when ReShade starts the effects of a frame.
- Uniforms of `ShutterSix_Stage.fxh`, which defines `S6_STAGE`:
  - `int S6_StageCount`, 0 = draw nothing
  - `float4 S6_StageCamera[3]` = `Frame::camera`
  - `float4 S6_StageElements[32]` = `Frame::elements`, 4 per element: place, size, colour, glow
- `ShutterSix_Optics.fx` includes the file with `#if exists`. Proven with ReShade 6.9.1, with and without the file.

## Acceptance

- Offline, on real captures with depth: each shape stands on the ground, passes behind the character, keeps its place when the
  camera moves, and has clean edges at 4K.
- `Light Off` and intensity 0 give no light node. `Off` gives neither light nor pixels.
- A stage survives save, load, `Load Here` after a move and a turn. An old scene file loads with an empty stage.
- With `Dark World` on, a saved scene holds the real hour.
- Without the optional file the shader compiles and gives the same image as before. With the file and no element, too.
- With ReShade in the test host, the final shader compiles without an error, with and without the file.
