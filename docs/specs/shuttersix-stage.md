# ShutterSix Stage: walls and hollow volumes for photos

Status: tried in game on 2026-12-24 with VISE, in FreeCam. `Real Box` also inside the native Photo Mode: the six walls stay, the lights of the game work inside, its menu stays readable. One drawn wall was also seen in Photo Mode. Not tried: the other drawn shapes in Photo Mode, VODKA alone.
`Obsidian Box`, `LED Wall`, `Light Wall` and `Backlight`: tried on 2026-12-25 with Tequila and VISE in FreeCam (Jason, Lucia) and in
the native Photo Mode (Jason). All but `Light Wall` also in the short scene that plays after loading. Not tried: the cutscenes of a
mission.
`LED Rectangle`, `LED Square`, `LED Ring`, `Light Tubes`, `Shadow Blinds`, `Shadow Window` and `Shadow Leaves`: tried on 2026-12-25 with
Tequila and VISE in FreeCam (Lucia, and the blinds and the window with Jason). The LED panels, `Light Tubes` and `Shadow Blinds` also in
the native Photo Mode, `Shadow Blinds` also in the scene after loading. It blocks a lamp of the native Photo Mode, but
no clear pattern was obtained with that lamp yet (too close to the mask).

## Goal

Put a simple set around a character, a ped or a vehicle: a plain wall, an LED wall, a studio backdrop, or a hollow volume to
stand in. Each element has a size, a colour and a light of its own. An optional part of the installer, ticked by default.

## Behaviour

**Elements** (8 at most)
- Drawn backgrounds: `Plain Wall`, `Studio Cove` (floor that curves up into a wall).
- Hollow volumes: `Black Box`, `Colour Box`, `Tunnel` (open at both ends), `Cylinder`, `Dome`. The subject stands inside.
- Width, depth and height are separate, 0.2 to 60 m.
- `Real Box`: six concrete walls of the game (`prop_am_wall_concrete_backdrop_01a`), 2 to 15 m. Real objects: they block the light
  of the world, take light and shadow, and hide the subject from outside. No collision. The ReShade module does not draw them.
- `Obsidian Box`: the same room with six panels of an absolute black (`prop_am_door_ufo_black_to_black_01a`): no lamp lights them.
  Its floor is 8 cm above the ground, because rough ground comes through below that, and people stand on it.
- `LED Wall` (`le_b_panel_dancefloor`, a grid of LEDs) and `Light Wall` (`le_screen_blank_16x9`, one even sheet): tiles of the game
  whose material gets the colour and the power of the element. Seen from the front only. `LED Wall` was a drawn shape before.
- `LED Rectangle` (`le_led_panel_rect_01`, 14 x 7 round LEDs), `LED Square` (`le_led_panel_square_01`, one even sheet), `LED Ring`
  (`le_led_panel_circ_lrg_01`, three circles of LEDs): one panel, its middle behind the head of the subject. Its shape is that of
  the model, so it has one size, its width: 4 m at most, because the models are 5 to 21 cm wide.
- `Shadow Blinds` (`prop_am_cs_blinds_vertical_01a`), `Shadow Window` (`prop_am_window_ma_mar_03a`), `Shadow Leaves`
  (`prop_am_fence_wire_veg_01a`): a mask 0.9 m from the subject, 55 degrees to its side, and a spot with shadows behind it, whose beam is
  no larger than the mask. Width 8 m at most, tilt -90 to 90 degrees. `Light Off` keeps the object. `Line Up`: the light comes from
  where the camera is.
- `Light Tubes` (`prop_am_light_panel_fluoro_01a`): two tubes, 1.331 m. The game does not scale their glow, so the size is fixed. The
  colour and the power belong to each object (`_SET_LIGHTS_COLOR_FOR_ENTITY` takes integers 0 to 255, intensity / 1000).
- `Backlight`: no surface, two lamps 1 m behind the subject and 0.3 m above its head.

**Controls of an element**, modelled on the light menu of the game's own Photo Mode
- `On / Off`: off, the element is not drawn and gives no light.
- `Hue`, `Saturation` (0 % = neutral), `Brightness` (0 % = black) of the surface.
- `Light On / Off`, `Intensity` (0 to 50 000, as for studio lights), `Range` (1 to 50 m). At midnight 500 is dim, 5 000 lights a
  face, 20 000 and more is a hard backlight. With the light on, a drawn surface glows with its colour and lights the character and
  the world; the glow stops growing at 20. At intensity 0 or with the light off it gives no light at all.
- `LED Wall` and `Light Wall` shine by themselves: `Brightness` b gives the power 10^(4b). `Light On` adds lamps behind the panels.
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
- The walls that are objects of the game stay 10 s after FreeCam closes, as the cast does. They also work in a cutscene, where
  the subject is the person nearest to the middle of the picture, not the character of the player.
- The material of a model is shared by all its objects, those of the map included: the game's own colour and power are read before
  the first write, and written back when the last wall of that model goes.
- A saved scene names its presets, so `led_wall` of version 0.9.0 loads as the new wall, with its old brightness (80 % by default).
- `Load Studio Here` puts the walls and the lights of a saved scene around the character and leaves camera, sky and cast alone.
- The list stays until the game closes or `Clear Stage`. A saved scene holds the stage, `Load Here` moves it with the character.
- `Show Stage` hides and shows everything, with the drawer or with a key (`Numpad 2` by default). The key works in native Photo Mode.

**Optional part**
- Without `ShutterSix_Stage.fxh` or without the ReShade module, the `Stage` tab is absent, nothing is lit, and all else works as
  before. Unticking the option in the installer over an older version removes the file.

## Known limits

- All the `LED Wall`s share one colour, all the `Light Wall`s too, and all the LED panels of one kind: the first of the list wins.
- With no light on at all in an `Obsidian Box`, the automatic exposure of the game brightens the rest of light within a few seconds:
  the black goes up to about 14 of 255. With one lamp on the subject it is 1 of 255. The filter of the game that lowers
  the exposure (`PhotoMode_ExposureMin`) also darkens the subject, `NoAmbientmult` changes nothing: neither is used.
- The default brightness of the lit walls is for the night. At noon they look off below 85 % and vivid at 100 %.
- During a cutscene nobody steps up on the floor of an `Obsidian Box`: it hides the lowest centimetres of the feet. Seen in game.
- A room does not remove what already stands inside it: a real wall, a lamp post or a car stays visible.
- The lamps of the stage (`DRAW_LIGHT_WITH_RANGE`), those of the masks excepted, cast no shadow and go through objects. So the lamps of a lit wall stand behind
  its panels, at a distance that grows with its width: closer, they leave white spots on it. The body of an LED panel grows with its
  scale (15.5 mm behind the middle at scale 1), so its lamp stands 15 cm behind that body.
- Open defect: ReShade copies the depth at present time, and the copy is sometimes incomplete. A drawn shape then covers part of the person or all of the person, on screen and in captures. Seen with DLSS frame generation x4: 1.5 % of the frames at normal speed, and three captures of the drawn LED wall of 2026-12-24. Generated frames also make a drawn wall flicker around moving hair, mouths and chins: 4.5 to 7.6 pixels of 10 000 per frame, against 0.0 to 1.0 with the panels of the game that replace it. To try: `[DEPTH] DepthCopyBeforeClears=1` in `ReShade.ini`. The walls that are objects of the game are not concerned.

- Elements are drawn after the image of the game: no reflection of them in the game, no shadow of the character on them, and
  the photo that the game itself saves does not contain them. ShutterSix captures do.
- **They also cover the menu of the native Photo Mode** where no closer object stands: hide the stage with the key, set the lights
  of the game, show the stage again.
- The lights of the game do not brighten the surfaces: only the settings of the element do.
- Only a Real Box and an Obsidian Box stop sunlight. For the others, `Dark World` is the answer.
- What does not write depth (glass, smoke, some hair) does not hide an element.
- Real ground that rises more than 3 cm above the base shows through a floor. A floor also covers the lowest 3 cm of the feet.
- Outlines come from the depth of the game: an object one pixel wide can disappear, and hair keeps a rim of 1 to 2 pixels of the
  old background.
- Without VODKA, the standalone DLSS 5 pass reads the depth of the previous frame, which contains the stage, with a colour that
  does not. The stage covers those pixels afterwards. The effect on outlines was not measured.

## Assumptions

- `src/rage/material.*` calls and reads addresses of build 1.0.2.1. The bytes and the vtables are checked first, every access is
  guarded, and one fault turns it off for the session: the walls then keep the colour of the game (`LED COLOUR NOT AVAILABLE`).
- `src/rage/shadow_light.*` fills a light of the renderer at each script tick with the functions of build 1.0.2.1, for the masks and for
  the `Rig` lights with `Cast Shadows`. Same checks and guards: on another build a `Rig` light is drawn without shadows, and a mask
  gives no light.
- A lamp lasts one frame, so the script must tick once in each. Measured at 60 fps: the script that carries the tick comes back up to
  3.5 ms later in the same frame, and the frame after a slow one starts 6.5 ms or more after the last tick. The limit is 5 ms
  (`ScriptTickScheduler::kRuntimeInterval`). At 8.33 ms frames were lost, at 1 ms there were two ticks in many frames. Not measured above 60 fps.
- While it is paused (native Photo Mode) the game keeps the unscaled box of a new or resized object, and skips the object when that
  small box leaves the picture. `ScaleBounds` writes the scaled box in the record of the object, then a real move of 1 cm makes the
  game read it. Seen before the fix: up to 25 % of the picture open in a box added in Photo Mode. After: 0.03 % or less in ten directions.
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
