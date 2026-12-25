# ShutterSix Stage: walls and hollow volumes for photos

Status: `Real Box` tried in game on 2026-12-24 with VISE, in FreeCam and inside the native Photo Mode: the six walls stay, the
lights of the game work inside, its menu stays readable.
`Obsidian Box`, `LED Wall`, `Light Wall` and `Backlight`: tried on 2026-12-25 with Tequila and VISE in FreeCam (Jason, Lucia) and in
the native Photo Mode (Jason). All but `Light Wall` also in the short scene that plays after loading. Not tried: the cutscenes of a
mission.
`LED Rectangle`, `LED Square`, `LED Ring`, `Light Tubes`, `Shadow Blinds`, `Shadow Window` and `Shadow Leaves`: tried on 2026-12-25 with
Tequila and VISE in FreeCam (Lucia, and the blinds and the window with Jason). The LED panels, `Light Tubes` and `Shadow Blinds` also in
the native Photo Mode, `Shadow Blinds` also in the scene after loading. It blocks a lamp of the native Photo Mode, but
no clear pattern was obtained with that lamp yet (too close to the mask).
`Plain Wall`, `Studio Cove`, `Black Box`, `Colour Box`, `Tunnel`, `Cylinder` and `Dome` made of game objects: tried on
2026-12-25 with Tequila and VISE in FreeCam (time free and held) and in native Photo Mode — 0 flicker frames over `Light Tubes`
out of 1,758 with a moving camera.

## Goal

Put a simple set around a character, a ped or a vehicle: a plain wall, an LED wall, a studio backdrop, or a hollow volume to
stand in. Each element has a size, a colour and a light of its own.

## Shapes are objects of the game

Some shapes were drawn by a ReShade shader from the depth picture. This caused a defect, now closed: the depth picture can be one
image late, and the backdrop was then painted over hair, cars and light tubes. `DepthCopyBeforeClears` does not solve it.

Now no shape is drawn. Each shape is made of objects of the game, so the game itself hides them behind the hair and the hands.

- A surface is made of light sheets (`le_screen_blank_16x9`) or of dark objects (the two rooms).
- A face of a cove, of a volume or of a room is hidden when the camera is behind it: from outside, one sees the inside.
- The material of a model is shared by all its objects. So all objects of the same model have one colour.

## Behaviour

**Elements** (8 at most)
- Backgrounds: `Plain Wall` (one wall of light sheets), `Studio Cove` (floor that curves up into a wall).
- Hollow volumes: `Black Box` (the room of the `Obsidian Box`), `Colour Box`, `Tunnel` (open at both ends), `Cylinder`, `Dome`.
  The subject stands inside.
- Width, depth and height are separate, 0.2 to 60 m. In a room (`Real Box`, `Obsidian Box`, `Black Box`): 2 to 15 m.
- `Real Box`: six concrete walls of the game (`prop_am_wall_concrete_backdrop_01a`), 2 to 15 m. Real objects: they block the light
  of the world and take light and shadow. From outside, the face between the camera and the subject is hidden. No collision.
- `Obsidian Box`: the same room with six panels of an absolute black (`prop_am_door_ufo_black_to_black_01a`): no lamp lights them.
  Its floor is 8 cm above the ground, because rough ground comes through below that, and people stand on it.
- `LED Wall` (`le_b_panel_dancefloor`, a grid of LEDs) and `Light Wall` (`le_screen_blank_16x9`, one even sheet): tiles of the game
  whose material gets the colour and the power of the element. Seen from the front only.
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
- `On / Off`: off, the element has no object and gives no light.
- `Hue`, `Saturation` (0 % = neutral), `Brightness` (0 % = black) of the surface.
- `Light On / Off`, `Intensity` (0 to 50 000, as for studio lights), `Range` (1 to 50 m). At midnight 500 is dim, 5 000 lights a
  face, 20 000 and more is a hard backlight. At intensity 0 or with the light off there is no lamp.
- Light sheets and LED walls shine by themselves: `Brightness` b gives the power 10^(4b). `Light On` adds lamps.
- `Line Up with Camera`: in front of the camera, facing it. `Fit Around`: the character, a cast member, or the vehicle of the
  character (the last one when they stand beside it). Move, turn, raise. `Restore Default`, `Delete`.

**World light**
- `Dark World` holds the game at midnight while the stage is on screen, plus 10 s so that the sky does not jump between FreeCam
  and Photo Mode. The hour that the user set, or the clock of the game, is untouched and comes back. The drawer, the MCP server and
  saved scenes show that hour, never midnight.
- `Real Box` stops the light by itself. Measured at 11 h, lamp off: mean luminance 1.7 of 255 inside. `Dark World` sits right next
  to `Show Stage`; adding a closed volume (`Black Box`, `Real Box`, `Colour Box`, `Cylinder` or `Dome`) turns it on automatically
  (by day the game leaves a patch of sun on the floor, where the shadow of the head would fall), and removing the last closed
  volume turns it off again. The user can also toggle it manually.

**Icons of the game**
- While the stage is on screen in FreeCam, or the game HUD is hidden, the interface layer of the game is left out: money, map icons,
  subtitles. Never in native Photo Mode nor with the pause menu open. Not seen in game yet: the pause menu over a stage.

**Lifetime**
- Lit only while FreeCam or native Photo Mode is open.
- The objects stay 10 s after FreeCam closes, as the cast does. They also work in a cutscene, where the subject is the person
  nearest to the middle of the picture, not the character of the player.
- The material of a model is shared by all its objects, those of the map included: the game's own colour and power are read before
  the first write, and written back when the last object of that model goes.
- A saved scene names its presets, so `led_wall` of version 0.9.0 loads as the new wall, with its old brightness (80 % by default).
- `Load Studio Here` puts the walls and the lights of a saved scene around the character and leaves camera, sky and cast alone.
- The list stays until the game closes or `Clear Stage`. A saved scene holds the stage, `Load Here` moves it with the character.
- `Show Stage` hides and shows everything, with the drawer or with a key (`Numpad 2` by default). The key works in native Photo Mode.

**No installer option**
- The stage needs no shader file. An update removes the old `ShutterSix_Stage.fxh`.

## Known limits

- All the light sheets share one colour and one power: `Plain Wall`, `Light Wall`, `Studio Cove`, `Colour Box`, `Tunnel`, `Cylinder`
  and `Dome`. All the `LED Wall`s share one too, and all the LED panels of one kind. The first of the list wins.
- With no light on at all in an `Obsidian Box`, the automatic exposure of the game brightens the rest of light within a few seconds:
  the black goes up to about 14 of 255. With one lamp on the subject it is 1 of 255. The filter of the game that lowers
  the exposure (`PhotoMode_ExposureMin`) also darkens the subject, `NoAmbientmult` changes nothing: neither is used.
- The default brightness of the lit walls is for the night. At noon they look off below 85 % and vivid at 100 %.
- During a cutscene nobody steps up on the floor of an `Obsidian Box`: it hides the lowest centimetres of the feet. Seen in game.
- A volume or a room does not remove what already stands inside it: a real wall, a lamp post or a car stays visible.
- The floor of a volume of light sheets is 8 cm above the base: real ground that rises higher shows through it.
- The lamps of the stage (`DRAW_LIGHT_WITH_RANGE`), those of the masks excepted, cast no shadow and go through objects. So the lamps
  of a lit wall or of a volume stand behind its sheets, at a distance that grows with its size: closer, they leave white spots on
  it. The body of an LED panel grows with its scale (15.5 mm behind the middle at scale 1), so its lamp stands 15 cm behind that body.

## Assumptions

- `src/rage/material.*` calls and reads addresses of build 1.0.2.1. The bytes and the vtables are checked first, every access is
  guarded, and one fault turns it off for the session: the walls then keep the colour of the game (`LED COLOUR NOT AVAILABLE`).
- `src/rage/shadow_light.*` fills a light of the renderer at each script tick with the functions of build 1.0.2.1, for the masks and for
  the `Studio Lights` with `Cast Shadows`. Same checks and guards: on another build a studio light is drawn without shadows, and a mask
  gives no light.
- A lamp lasts one frame, so the script must tick once in each. Measured at 60 fps: the script that carries the tick comes back up to
  3.5 ms later in the same frame, and the frame after a slow one starts 6.5 ms or more after the last tick. The limit is 5 ms
  (`ScriptTickScheduler::kRuntimeInterval`). At 8.33 ms frames were lost, at 1 ms there were two ticks in many frames. Not measured above 60 fps.
- While it is paused (native Photo Mode) the game keeps the unscaled box of a new or resized object, and skips the object when that
  small box leaves the picture. `ScaleBounds` writes the scaled box in the record of the object, then a real move of 1 cm makes the
  game read it. Seen before the fix: up to 25 % of the picture open in a box added in Photo Mode. After: 0.03 % or less in ten directions.

## Contract between the parts

- `src/world/stage.h`: data and geometry, no game call. `GamePanels` lists the objects of each element: model, place, turn, scale,
  colour, power, and if the face is hidden. `LightNodes` and `MaskLight` give the lamps.
- `src/world/real_box.*` creates, moves, colours, hides and deletes these objects at each script tick.

## Acceptance

- Each shape stands on the ground, passes behind the character and keeps its place when the camera moves.
- From outside a volume or a room, the inside is seen.
- `Light Off` and intensity 0 give no light node. `Off` gives neither light nor object.
- A stage survives save, load, `Load Here` after a move and a turn. An old scene file loads with an empty stage.
- With `Dark World` on, a saved scene holds the real hour.
