# Changelog

All notable changes to **ShutterSix** (GPL-3.0-or-later fork of [PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.11.2] - 2026-12-26

### Added
- **Optional Startup Update Check (`src/update_check.{h,cpp}`, `src/ui/rangefinder_ui.{h,cpp}`):** checks GitHub Releases once on startup (read-only, zero telemetry). When a newer release is available, shows a discreet 10-second `ShutterSix Update` card in the top-right corner (never included in captures) and an `UPDATE vX.Y.Z` button in the `Insert` drawer header. Disable anytime with `[updates] check_updates=0` in `ShutterSix.ini`.

### Fixed
- **Native-Mode Runners (Tequila v0.7.1 Native PC Renderer, Darner Native, LarpSandwich Native) — Native Photo Mode & Direct Engine Hooks (`src/rage/rage_runtime.{h,cpp}`):** `FindMappedGta6Image()` previously required an exact `SizeOfImage == 184995840` (`0x0B06D000`), which skipped rewritten native PC executables that append a small bootstrap section (such as Tequila v0.7.1 Native's `native\tequila.exe` at `185020416` / `0x0B073000`). ShutterSix now validates `coffTimestamp == 0x6AF783D4`, the `script_tick` prologue at `0x03DE2550`, and `imageSize` within `[kExpectedImageSize, kExpectedImageSize + 16 MiB]`, restoring full Native Photo Mode camera takeover (`photo_cam`), time-of-day/pause hooks (`time_fold`, `photo_pause`), material/shadow hooks, and chained script ticks on Tequila v0.7.1 Native (with VISE `v1.0.1` + ReShade `6.9.1` installed in `tequila\native\`).

## [0.11.1] - 2026-12-26

### Added
- **The Companion App in the Windows Installer (`installer/ShutterSix.iss`):** `ShutterSix Companion` is a component of the full installation, with a Start menu shortcut and a desktop shortcut (a box to untick). One copy serves every launcher. An update or an uninstall closes the app first. Your presets stay after an uninstall.

### Fixed
- **The Installer Put the Mod in the Wrong Folder on an Update:** when ShutterSix was already installed, the page of the game folder did not show, and `mods\` was selected although VISE was there. The page now always shows, and the choice follows the folder: `plugins\` with VISE, `mods\` without it. A copy of `ShutterSix.asi` left in the other folder is removed.
- **Launcher Names:** the installer and `install_shuttersix.ps1` now find Tequila, Beddie and Darner by their own files, and the pages name them.

## [0.11.0] - 2026-12-26

### Added
- **ShutterSix Companion (`companion/`):** a small desktop program for a second screen. One click sets the camera, the people, the pose and the light: 27 presets, each with variants, and your own, saved from the game. Lock a part, mix the others, undo. It lists the poses, the faces, the face marks, the hand items, 37 tried people and 2264 more by model name (not tried). It stays in the system tray, opens no network port, and works next to an MCP client. Windows only for the link with the game. macOS and Linux were not built yet.
- **`Face Marks` in the `People` Tab (`src/world/pose_catalog.h`, `src/world/studio_cast.{h,cpp}`):** ten wounds and dirt effects of the game on the face of the character and of added people: `Black Eye`, `Beaten Up`, `Nosebleed`, `Blood: Forehead`, `Scratches`, `Cut: Brow`, `Cut: Nose`, `Covered in Blood`, `Mud` and `Burnt`. Several can be on at once, and `None` cleans the face. They show at once, also with `Timestop` or `Hard Pause`. They leave with the poses, 10 seconds after FreeCam and Photo Mode are closed. `Saved Scenes` keep them (`"marks"`, scenes without this field load clean), and `Apply to Everyone` copies them. Over MCP: `direct_cast(marks=["black_eye", "mud"])`, and `marks=[]` cleans.
- **12 `Action` Poses in the `People` Tab (`src/world/pose_catalog.h`, `src/world/studio_cast.{h,cpp}`):** one moment of a movement, held still: `Side Dive`, `Wide Dive`, `Forward Dive`, `Aim`, `Aim, One Hand`, `Aim, Kneeling`, `Slide`, `Fall`, `Jump`, `Startled`, `Open Arms` and `Point`. The person stays at the same place. For the character and for added people, with `Timestop`, with `Hard Pause` and in the native Photo Mode. An action of your character ends 3 seconds after FreeCam and Photo Mode are closed. Over MCP: `direct_cast(pose="dive_side")`.
- **`Right Hand` and `Left Hand` in the `People` Tab, in Beta (`src/rage/ped_spawn.{h,cpp}`):** poses with weapons are a beta feature: a hand or an item can still look wrong in some poses. A pistol, a service pistol, a revolver, a micro SMG, two shotguns, a carbine, a short rifle, a bat or a knife, one item for each hand. The palm is on the grip and the barrel follows the forearm. A long gun takes both hands, in every pose. In a calm pose, the item takes the place of the phone, the cigarette or the glass. In the dives, the slide, the fall and the jump, the arms stretch and the eyes follow the gun: to the right of the person in `Side Dive`, to the left in `Wide Dive`, in front in the others. With two pistols, each arm aims (`src/world/weapon_hold.h`). The weapons that the character already carries are out of sight meanwhile. The item is only for the picture: it does not shoot. `Saved Scenes` keep the items (`"right_hand"`, `"left_hand"`), and `Apply to Everyone` copies them. Over MCP: `direct_cast(right_hand="pistol", left_hand="pistol")`.
- **Any Person of the Game by Its Model Name, over MCP:** `direct_cast(add_ped_model="s_m_x_aa_clubdj_00")`. A name that is not a person is refused. The 37 models of the drawer do not change.

## [0.10.0] - 2026-12-25

### Added
- **`Light Wall` in the Stage:** one even sheet of light behind the subject, for silhouettes.
- **`Backlight` in the Stage:** two lamps behind and above the subject. Only their light shows in the picture.
- **`LED Rectangle`, `LED Square` and `LED Ring` in the Stage:** one real LED panel of the game behind the head of the subject, up to 4 m wide, with a lamp behind it. Hue, saturation, brightness, intensity and range as for the lit walls. Each kind has its own colour, shared by all the panels of that kind.
- **`Shadow Blinds`, `Shadow Window` and `Shadow Leaves` in the Stage:** a mask for light (a cucoloris): a real object of the game between the subject and a lamp of its own, which throws the pattern on the face and on the wall behind. Width up to 8 m, `Tilt`, height, distance, hue, saturation and intensity of the lamp. With the light off only the object stays, for a studio spot with `Cast Shadows`. The blinds also block a lamp of the native Photo Mode, but no clear pattern was obtained with it yet.
- **`Light Tubes` in the Stage:** four real fluorescent tubes of the game in a frame, 1.33 m, with their own colour and intensity. Two of these elements can have two colours. Their size is fixed: the game does not scale their light.
- **The Stage in Cutscenes:** all elements are now allowed there, around the person nearest to the middle of the picture. The absolute black room (now `Black Box`), `LED Wall`, `Backlight` and `Shadow Blinds` were tried in the short scene that plays after loading. The other elements and the cutscenes of a mission were not tried.
- **`Headlights` (`Game` / `On` / `Off`):** in the `World` tab, targeting the vehicle in the center of the frame, else the character's vehicle or the last one driven. Saved and restored in `Saved Scenes` (`ShutterSixScenes.json` under `"sky"` on `Load Here` / `Load at Origin`; legacy scenes default cleanly to `Game`). Over MCP: `set_actor_and_hotsampling(headlights="on")`.
- **One Row per Item:** Stage elements, studio lights and people each show as a list. Click a row to select it. `On` / `Off` switches an element or a light, `X` deletes, in any order.
- **`Apply to Everyone` in the `People` Tab:** the character and all added people take the pose and the expression of the selected person.
- **Character `Look at Camera` (`People` Tab & MCP):** `Look at Camera` and `Clear Look` buttons directly below `Face Camera` (and `direct_cast(..., look_at_camera=True/False)` over MCP) turn the selected person's head and eyes toward the active camera (via `TASK_LOOK_AT_ENTITY` + per-frame `IK::_INVERSE_KINEMATICS_REQUEST_LOOK_AT`, cleared with `TASK_CLEAR_LOOK_AT`). Verified standing, with poses, and inside Native Photo Mode.
- **One-Click Camera Save Slots (`Camera` Tab):** dedicated `Save` buttons directly below recall chips `1–5` so saving a camera position no longer requires `Ctrl+Click` (`Ctrl+Click` and `Ctrl+F1–F4`/`Numpad 5` remain supported).
- **`Darner` Runtime Compatibility (Initial Check):** ShutterSix loads and the Rangefinder menu launches under **Darner** (`mods\`), alongside **Tequila**, **Beddie**, **VODKA** and **VISE** (full camera, capture and Stage pass not all checked on Darner yet).

### Changed
- **The Drawer Has New Tabs, by Task (`src/ui/`):** `Camera` (was `Optics`, now also holds `Timestop` next to `FreeCam` and `Time & Frame Control`), `Studio` (Stage elements with `Dark World` next to `Show Stage`, studio lights, `Saved Studios`), `People` (list, pose and expression, move and turn, `Actor Basics` with the redundant `Nudge` row removed, `Teleport Player Here`), `World` (time and weather, `Headlights`, `Staged Situations`, `Saved Scenes`), `Motion` (video shots and camera paths), `Look` (was `Color`), `Capture` and `Keys`. The `Rig`, `Scene` and `Stage` tabs are gone.
- **Every Stage Shape Is Now Made of Real Objects of the Game (`src/world/stage.{h,cpp}`):** `Plain Wall`, `Studio Cove`, `Colour Box`, `Tunnel`, `Cylinder` and `Dome` are sheets of light of the game. Nothing is drawn over people any more. These shapes and `Light Wall` share one colour and one brightness: the first of the list wins. `Plain Wall` is seen from the front only. A scene saved with an older version keeps its numbers: set `Brightness` again if a shape looks too bright or washed out. By day, raise `Brightness` or turn `Dark World` on. Adding a closed volume turns `Dark World` on, and deleting the last closed volume turns it off.
- **`Black Box` Is Now a Room of Absolute Black:** 2 to 15 m. Its six sides are an absolute black object of the game. It blocks the sun, the sky and the street lights, and no lamp lights its walls. Keep one light on: without any, the automatic exposure of the game turns the black into a dark grey after a few seconds. A scene saved with a `Black Box` or an `Obsidian Box` still loads, as this room, at a size between 2 and 15 m.
- **From Outside a Closed Room One Sees the Inside:** a side that turns its back to the camera hides itself.
- **No Stage Option in the Installer:** The installer component `Stage`, the script switch `-SkipStage` and the file `ShutterSix_Stage.fxh` are gone. An update removes the file. The Stage tools are always there, also without ReShade.
- **`LED Wall` Is Now Made of Real Panels of the Game (`src/rage/material.{h,cpp}`, `src/world/real_box.{h,cpp}`):** ReShade no longer draws it, so it does not flicker around hair, mouths and chins with DLSS frame generation. Measured on the frames on screen at x4: 0.0 to 1.0 pixel of 10,000 per frame, 4.5 to 7.6 before. All LED Walls share one colour. By day, raise `Brightness` to 100 % or turn `Dark World` on. A scene saved with an older version gets the new wall: lower its `Brightness` to about 55 % if its colour looks washed out.
- **Light Intensity Goes Up to 50,000 (was 20):** for studio lights and for the Stage, also over MCP. At night 500 is dim, 5,000 lights a face, 20,000 and more is a hard backlight.
- **Focal-Length-Coupled Optical DoF (`shaders/ShutterSix_Optics.fx`, `src/optics/focal_math.h`):** the 6-blade hexagonal bokeh circle of confusion scales monotonically with the active 35 mm focal length (`12–600 mm`, normalized to `1.0x` at `50 mm` — crisper wide-angle, creamier telephoto).
- **Calibrated Focus Distance in Meters (`Camera` Tab, `src/optics/focal_math.h`):** the Optical DoF focus slider displays and edits real distance in meters (`0.2–500 m`), calibrated against GTA VI's Reverse-Z depth buffer and active `near_clip` (~1 mm accuracy across `0.05–0.50 m` near clip). Normalized depth storage remains 100% backward-compatible with existing scenes, paths, INI, and MCP.
- **`Timestop without FreeCam` Defaults to Script-Safe `0.0001x`:** keeps `Esc + R` Native Photo Mode reachable at any time; `Hard Pause` (`SET_GAME_PAUSED`) remains selectable in the `Camera` tab.

### Fixed
- **Stage Shapes Covered Hair, Cars and Light Tubes for One Image:** the shapes drawn by ReShade used the depth picture, which could come one image late. No shape is drawn any more.
- **Poses and Expressions Did Not Start in the Native Photo Mode:** the game is paused there, so added people did not move. ShutterSix now lets the world run while a pose or expression starts (up to 12 seconds depending on the pose, about 2 seconds for an expression), then holds it again — including when FreeCam and `Timestop` (`0.0001x`) are both active inside Native Photo Mode.
- **A Change from One Pose to Another Could Stay Half-Done While Time Was Held.**
- **People and Stage Shapes Disappeared on the Way from FreeCam to the Native Photo Mode:** the time in the pause menu no longer counts in their 10 seconds.
- **`Cast Shadows` Did Nothing (`src/rage/shadow_light.{h,cpp}`):** a studio light with this box ticked now casts real shadows, of people and of objects. A spot with shadows is one true beam: it is not as strong at the same number, so set its `Intensity` again (about 5,000 at 3 m by night). Lights without shadows are unchanged. Saved scenes with `Cast Shadows` ticked now show these shadows.
- **All Lamps Went Out for One Frame, Several Times a Minute (`src/rage/script_scheduler.h`):** ShutterSix skipped a frame of the game when it came less than 8.3 ms after the one before, which happens after a slow frame. Measured with time held: 10 dark frames in 245 seconds before, none in 110 seconds now. This was in every version so far.
- **Holes in a `Real Box` Added or Resized in the Native Photo Mode (`src/rage/material.cpp`):** the paused game used the size that the wall had before scaling, and hid the wall when that small box left the picture.

## [0.9.0] - 2026-12-24

### Added
- **`Scene` Tab:** one place for people, poses, expressions, staged situations and saved scenes.
- **Poses and Facial Expressions (`src/world/pose_catalog.h`, `src/world/studio_cast.{h,cpp}`):** 28 poses (arms crossed, phone selfie, smoke, sit, dance, photographer, ...) and 13 expressions, for the character you play and for added people. `Left`, `Right`, `Closer`, `Away`, `Turn` and `Face Camera` place each of them without losing the pose.
- **Studio Cast (`src/rage/ped_spawn.{h,cpp}`, `src/world/ped_catalog.h`):** up to 8 people from a list of 37, in front of the camera or beside the character. ShutterSix only ever deletes the people that it created. Poses and cast stay while FreeCam or Photo Mode is open, and 10 seconds more. They leave at once when a cutscene starts. Not checked yet inside the game's native Photo Mode.
- **Six Staged Situations (`src/world/situations.h`):** `Duo Selfie`, `Photo Shoot`, `Beach Day`, `Street Crew`, `Club Night` and `Police Stop` place a cast, a camera, lights, a time and a weather around the character.
- **Saved Scenes (`src/world/scene_preset.{h,cpp}`, `ShutterSixScenes.json`):** up to 32 scenes with camera, time, weather, filter, LUT, lens effects, lights, pose, expression and cast. `Load Here` rebuilds the scene around the character, `Load at Origin` puts it back where you saved it.
- **Video Shots in the `Rig` Tab (`src/paths/shot_presets.{h,cpp}`):** frame a start and an end, or pick `Push In`, `Pull Out`, `Truck`, `Crane`, `Orbit` or `Dolly Zoom` and an amount. 1 to 60 seconds, soft start and stop, preview, `Keep as Path`, and a `Play / stop shot` key without a default binding. New path nodes also get a duration setting: it was fixed at 3 seconds.
- **ShutterSix Stage, an Optional Part (`src/world/stage.{h,cpp}`, `src/ui/stage_tab.{h,cpp}`, `shaders/ShutterSix_Stage.fxh`):** up to 8 simple elements around the character, a cast member or a vehicle. Backgrounds: `Plain Wall`, `LED Wall`, `Studio Cove`. Hollow volumes to stand in: `Black Box`, `Colour Box`, `Tunnel`, `Cylinder`, `Dome`. Each has its own size (0.2 to 60 m), place, colour, and a light with on / off, intensity and range. ShutterSix draws them in ReShade at their real depth, so the character stands in front of them and depth of field, LUTs and captures include them. `Dark World` holds midnight while the stage is on screen. Saved scenes keep the stage. The drawer has a `Stage` tab, and `Numpad 2` hides or shows the stage. Ticked by default in the installer; without it, the tab is absent. Tried in game with VISE in FreeCam; `Real Box` and one drawn wall also inside the native Photo Mode, with the game's own lights in the box.
- **`Real Box` in the Stage (`src/world/real_box.{h,cpp}`):** six real concrete walls of the game around the subject, 2 to 15 m. They block the sun, the sky and the street lights, so only the lights that you add count, with real shadows and bounces. ShutterSix only ever deletes the walls that it created.
- **Game Icons Leave the Picture (`src/pipe/pipe_game_ui.{h,cpp}`):** money, car and house icons no longer show in FreeCam while the stage is on screen, or while the game HUD is hidden (`Delete`). Needs the ReShade module. Frame rate at the same place: 188.2 with the icons on screen, 187.3 without them (frame generation on). Off in the native Photo Mode and in the pause menu, whose menus use the same layer.
- **Saved Studios in the `Stage` Tab:** `Load Studio Here` takes only the walls and the lights of a saved scene and puts them around the character. Over MCP: `manage_scenes(action="load_studio")`.
- **Four MCP Tools:** `direct_cast`, `manage_scenes`, `manage_stage` and `play_video_shot`.

### Known Issue
- **A Drawn Shape Can Cover the Person:** ReShade sometimes gives an incomplete depth image. The shape then hides part of the person, or all of the person, on screen and in the photo. Seen with DLSS frame generation x4 on. `Real Box` does not have this issue.

### Fixed
- **Crash With the Drawer Open (`src/pipe/pipe_dx12_ui.cpp`):** the ReShade module read the window messages of the game on one thread while it drew the drawer on another. Both used the same ImGui pointer, so the game could stop at any moment while the drawer was open. The module no longer reads these messages itself.
- **Frame-Skip Did Nothing:** `.`, `PageDown` and the `+1..+10` buttons have had no effect since v0.1.0. The world now advances by the number of frames asked for, then stops again.

## [0.8.0] - 2026-12-24

### Added
- **Time & Weather at the Top of the `Rig` Tab (`src/world/time_weather.h`, `src/ui/rangefinder_ui.cpp`):** `Sunrise`, `Noon`, `Golden Hour`, `Sunset`, `Blue Hour` and `Night` buttons. All but `Night` follow the sunrise and sunset of the game, which change with the season.
- **Day/Night Cycle:** a slider sets the speed in game hours per real second (up to 2). It starts from the time on screen and also runs while the world is frozen. Over MCP: `set_atmosphere(cycle_hours_per_second=...)`.
- **Two `Reset` Buttons:** one next to the time, one next to the weather. The first stops the cycle and returns the clock to the time before the first change. The second returns to the weather before the first change and clears wetness and puddles.
- **Five Weathers:** `Clouds`, `Overcast`, `Mist`, `Drizzle` and `Hurricane`.

### Changed
- **`Snow`, `Hail` and `Wind` Are Gone:** the weather table of the game holds no such type that a script can reach, so they never did anything. Over MCP, these names and unknown ones now return an error with the list of valid names, instead of silently giving the weather back to the game. `mist` is now its own weather and no longer means `fog`.
- **Giving the Time Back Restores It:** the clock returns to the time before the first change, also with `Give Time and Weather Back to the Game` and MCP `release_world`. Before, the game went on from the time that ShutterSix had set.
- **The Time Slider Shows the Real Clock** of the game until you move it. The JSON sidecar and the MCP state do the same: they always said `12.0` before.
- **MCP `blue_hour` Mood:** 18.4 h instead of 20.1 h, which was full night.

### Fixed
- **`Sun` Did Nothing:** the game has no weather with that name. It now asks for `SUNNY`.
- **Giving the Weather Back Did Nothing (`src/rage_cam_session.cpp`):** the release cleared another slot, so the game stayed on the chosen weather. ShutterSix now restores the weather that the game showed before and clears the right slot. If a mission held its own weather, that hold ends too.
- The log now has a `Sky check` line ten ticks after each change, with the clock, the sky and the weather that the game really shows. Confirmed in the running game under VISE: time of day, `Sun`, `Rain`, `Thunder` and `Overcast` inside the native Photo Mode; `Drizzle`, `Hurricane` and the cycle in free roam. Not tried in game yet: `Fog`, `Clouds`, `Mist`, the cycle inside the native Photo Mode and the two `Reset` buttons.

## [0.7.0] - 2026-12-23

### Added
- **DJI Remote Layout (`src/input.{h,cpp}`, `src/camera.{h,cpp}`):** `[gamepad] control_mode=dji`, or the `DJI RC` button in the `Optics` tab, maps the gamepad like a DJI remote in Mode 2. Left stick: up / down and turn. Right stick: level flight that ignores the camera tilt. `RT` / `LT`: gimbal tilt up / down. `classic` stays the default.
- **Gamepad Sensitivities:** `stick_sens`, `trigger_sens` and `dpad_sens` (`0.05`–`2`) in `[gamepad]` and in the `Optics` tab.

### Changed
- **Softer Gamepad by Default:** the three sensitivities start at `0.35`, also for an existing `ShutterSix.ini`. `1.00` gives the previous stick and trigger range back. `RT` / `LT` now use the same curve as the sticks, so a light press stays slow. The D-pad has no pressure in XInput: roll and zoom start at 20 % and reach full rate after 1.2 s. `LB` / `RB`, keyboard and mouse keep their speed.

### Fixed
- **Native Photo Mode Under VISE (`src/backend.cpp`, `src/tick_arbiter.h`):** VISE sends its ticks once per game frame number, and the game freezes that number in the native Photo Mode, so FreeCam only answered `PAUSED BY GAME`. The hook on the Photo Mode camera was not installed under VISE either (v0.6.1 and earlier). ShutterSix now also runs its own script hook, chained on top of VISE's, and keeps VISE's ticks as a fallback. If that hook cannot attach, the toast says `BLOCKED BY VISE`. The log names the runtime, the hook state and the reason.
- **Timestop Ignored in Cutscenes (`src/rage/time_fold.h`, `src/rage_cam_session.cpp`):** the game can apply the greatest of its time channels instead of the least, which cancelled the `0.0001x` hold and slow motion. ShutterSix now switches that mode while it holds time and gives it back afterwards. The log records the scale that the game applied before the hold and ten ticks into it. Covered by unit tests, not confirmed in a live cutscene yet.
- **Two Different Timestop Toasts for One Key Press:** all of them now say `TIMESTOP ON` / `OFF`. A new `PAUSE REFUSED BY GAME` toast appears if a cutscene keeps running.

## [0.6.1] - 2026-12-23

### Changed
- **Gamepad D-pad Left / Right Tilts the Camera (`src/input.{h,cpp}`):** With FreeCam active and the drawer closed, `D-pad Left` / `D-pad Right` now roll the camera like `LB` / `RB` (same `roll_rate`). Flight speed steps left the D-pad and stay on `+` / `-` and in the drawer.

## [0.6.0] - 2026-12-23

### Added
- **Photo Mode Anywhere (Cutscenes), Native Photo Filters & Framing Guides (`src/optics/photo_studio_presets.h`, `src/rage_cam_session.{h,cpp}`, `src/ui/rangefinder_ui.{h,cpp}`, `src/mcp/mcp_bridge.cpp`):** FreeCam during cutscenes (`ANIMSCENE::_IS_CUTSCENE_PLAYING` + `IS_SCREEN_FADED_IN` guard, no-ped tolerance, script-safe `0.0001x` auto-slow time persisted via `cutscene_auto_pause`), native GTA VI Photo Mode timecycle filters (`Photo 05–10`, `Color Temp`, `Vibrancy`, `Flashback`, `Night Vision` + strength slider), and non-destructive framing guides (`2.39:1`, `16:9`, `4:5`, `1:1`, `9:16`, rule of thirds, center mark) exposed in the drawer and MCP bridge.

### Fixed
- **Universal Native Photo Mode Takeover Across All Camera Classes & Scripted Scenes (`src/rage/photo_cam.{h,cpp}`, `src/rage_cam_session.cpp`, `src/freecam.cpp`, `tests/vicecam_tests.cpp`):** Moved the Native Photo Mode vtable hook from a single camera class's entry 32 (`0x63D96D0`, which was bypassed whenever Photo Mode instantiated its scripted/interactive-scene camera `0x63D95C0` whose entry 32 is a shared `ret` no-op, triggering `FREECAM : NO CAMERA ACCESS`) up to `camPhotoModeDirector`'s post-effect frame slot (vtable `0x63D97E0`, entry 13 `0x007379F0`). Writing only to `m_PostEffectFrame` (`+0x180`) while `camPhotoModeDirector` is active and dominant covers every Photo Mode camera class, runs after camera/director shakers and FOV clamps, leaves `m_Frame` (`+0x20`) pristine so static cameras restore cleanly on `Release()`, skips player-ped freezing in Native Photo Mode (protecting synced animations), publishes `SetFov`/`SetRoll`/`SetNearClip`/`ResetToPlayer` immediately in `PHOTO_MODE`, and logs `photoLive`, `photoSlotOk`, `photoCalls`, and `camHash` on toggle.
- **Multi-Swapchain & DirectComposition Overlay Mod Compatibility (`src/pipe/pipe_runtime_filter.h`, `src/pipe/pipe_main.cpp`, `src/pipe/pipe_state.h`, `src/dxgi_hook.cpp`, `shaders/ShutterSix_Optics.fx`):** Locked `ShutterSix_Pipe.addon64` onto the primary Direct3D 12 game swapchain (requiring D3D12 + valid `HWND` + minimum viewport size and preventing smaller secondary runtimes from superseding an active viewport), made `activeRuntime` thread-safe across render/overlay threads (`std::atomic` + lifecycle mutex), filtered `init_swapchain` / `destroy_swapchain` resets strictly to the active game swapchain, disabled ReShade effects on offscreen/DirectComposition runtimes (`hwnd == nullptr`) and `ShutterSix_Optics` on secondary runtimes, preserved source alpha (`src.a`) in `ShutterSix_Optics.fx` so premultiplied-alpha HUD overlays never turn opaque black, and hardened `FindMainGameWindow` to skip click-through/tool overlay windows (`WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE`) and select the largest game window. Fixes invisible UI, missing depth buffers, hijacked captures, and opaque black speedometer backgrounds when running alongside DirectComposition HUD mods such as **1World-SpeedHUD**.

## [0.5.0] - 2026-12-21

### Added
- **ShutterSIX MCP — Beta (`tools/shuttersix-mcp/`):** 100% free, open-source standard `stdio` Python MCP server (Beta) compatible with **Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI, and Cursor** (with ready-to-copy client config templates in `tools/shuttersix-mcp/configs/`).
- **Small-Model-Friendly 1-Call Studio Macro (`shoot_photo`):** Engineered specifically so lightweight and fast models (**Mistral, DeepSeek Flash, Qwen, Llama**) nail complete GTA VI shots from a single natural-language sentence — server-side RAGE Z-up polar framing, `0.0001x` soft timestop (so `SET_CAM_FOV`, weather, and studio lights update cleanly), rule-of-thirds offsets, fuzzy `.cube` LUT resolver calibrated to the 45 installed LUTs, foreground-locked `R32F` depth-buffer autofocus + 6-blade bokeh, DLSS 5 NR presets, hotsampling aspect ratio, and RAW multi-pass capture.
- **17 Orthogonal MCP Tools + 4 Resources + 4 Prompts:** Full programmatic access to **Native Photo Mode** (`photo_mode_live` + automatic `photo_cam` takeover), 6-DoF camera pose/orbit/nudge, `preview_frame` live post-FX JPEG visual loop, `sample_depth` autofocus, 35 mm optics/fisheye/bokeh, 45 LUTs, DLSS 5 NR (1–3 passes + Standalone), atmosphere, uncapped studio lights, Catmull-Rom Dolly paths, slots 1–5, actor controls, hotsampling, and RAW capture.
- **Opt-In Local-Only In-Game MCP Bridge — Beta (`src/mcp/mcp_bridge.{h,cpp}`, `src/mcp/mcp_framing.h`):** Zero network sockets — listens exclusively on `\\.\pipe\ShutterSix_MCP_v1` with `PIPE_REJECT_REMOTE_CLIENTS`, disabled by default (`[mcp] enabled=0`), toggleable live via **`Capture > Local MCP Bridge (ShutterSIX MCP - Beta)`** with live status in both the drawer chip (`MCP BETA` / `MCP LIVE`) and the bottom-left Telemetry Strip (`MCP: OFF` / `MCP: READY` / `MCP: CONNECTED`).
- **4K Crisp TrueType Overlay & Larger Toasts (`src/pipe/pipe_dx12_ui.cpp`, `src/pipe/pipe_viewport.h`, `src/ui/rangefinder_ui.cpp`):** Loaded vector TrueType (`segoeui.ttf` / `consola.ttf`) with dynamic `FontScaleDpi` + `ScaleAllSizes` and raised 4K (`2160p`) UI/toast scaling (`2.16×` vs `1.75×`) so texts, telemetry strip, and toasts read comfortably on 4K displays.
- **Fast Post-FX Preview & 64×36 Linear Depth Grid Handshake (`src/ipc/shuttersix_ipc.h`, `src/pipe/pipe_capture.cpp`):** Added ABI-safe `previewReqSeq` / `previewAckSeq` inside the 512-byte IPC block (zero size change), fast `WriteJpegRgb8` preview export (`<=1280px`, zero ShutterSix UI/toasts), 64×36 linear `R32F` depth grid + 3×3 zone medians (`mcp_depth_grid.json`), and `mcp_last_capture.json` manifest emission for exact RAW file reporting.
- **Bilingual EN & FR ShutterSIX MCP Guides + Showcase Captures (`docs/MCP_GUIDE_EN.md`, `docs/MCP_GUIDE_FR.md`, `docs/media/mcp-*.jpg`):** Complete beginner-friendly MCP setup instructions for all 6 major clients, free/open-source cost & non-affiliation notice, prompt engineering tips for small models, and live-captured 4K showcase illustrations bundled into the Windows installer and release ZIPs alongside updated `docs/GUIDE.html`.

### Fixed
- **Standalone DLSS 5 NR Under Streamline DLSS-G 4x Frame Gen (`src/pipe/pipe_dlss_nr.cpp`, `src/pipe/pipe_main.cpp`):** Captured `_nvngx.dll`'s exact wrapped `ID3D12Device*` (`g_ngxDevice`), isolated all swapchain backbuffer and `S6_DepthTex` copies onto ReShade's present queue (`rsQueue`) with strict `D3D12_RESOURCE_STATE_COMMON` cross-queue handoffs, added `ALLOW_UNORDERED_ACCESS` to staging textures, and aligned all `DLSSNR.*` eval/create parameters with VODKA — eliminating both the `D3D12Core` descriptor-heap crash and the `0x887A002B` (`DXGI_ERROR_ACCESS_DENIED`) GPU device removal. Live-verified at 4K (`3840x2160`) across 1x / 2x / 3x passes, Capture Only, Live, and Dual NR + EXR with VODKA NR disabled.
- **Named Pipe Back-to-Back Reliability & Dual NR Manifest Sync (`src/mcp/mcp_bridge.cpp`, `tools/shuttersix-mcp/shuttersix_pipe.py`, `tools/shuttersix-mcp/server.py`, `tools/shuttersix-mcp/presets.py`):** Kept the server's `\\.\pipe\ShutterSix_MCP_v1` handle open across client disconnects (`DisconnectNamedPipe`) + added brief client retry on `ERROR_FILE_NOT_FOUND` (eliminating rapid back-to-back call drops); updated `capture_raw(dual_nr=True)` to wait for both `_NR_OFF` and `_NR_ON` async disk writes and merge their file lists; prevented `shoot_photo` from inheriting stale `dual_nr` flags; and tuned `sunset_miami` time-of-day from `18.6` to `17.75` for rich golden-magenta Vice City sunset light.
- **Freeze NPCs / NPC Cutout Mask Deadlock & Managed Light ABI (`src/rage_cam_session.cpp`, `tests/vicecam_tests.cpp`):** Fixed `PED::GET_CLOSEST_PED` (`0x58807E9B3CC54789`) to match the binary-verified 10-cell RAGE9 ABI — passing a 16-byte writable `vise::NativeHandle*` out-pointer in cell `[5]` and reading its `bool` return instead of passing `false` (`nullptr`), which previously faulted while holding the engine's global entity mutex and caused a 30-second game hang/watchdog assertion (`0x80000003`) whenever **Freeze NPCs** or **NPC Cutout Mask** was activated. Added `.exists()` guards on NPC freeze/unfreeze and removed the mismatched single-arg `GRAPHICS::_SET_LIGHT_SHADOWS_ENABLED` call from immediate-mode `DRAW_LIGHT_WITH_RANGE` studio lights (which targets managed script light pool indices).

## [0.4.0] - 2026-12-21

### Added
- **Conflict-Free Default Key Layout & INI Migration:** New defaults avoid GTA VI and VODKA shortcuts (`Insert` drawer, `F12` / `Numpad 1` capture, `PageUp` telemetry, `6` / `5` up/down, `1` / `2` roll, `3` / `4` FOV, `B` reset, `F1..F4` + `Numpad 5` slots). Existing `ShutterSix.ini` files migrate once to `keys_version=2`.
- **DLSS 5 Neural Rendering Filter Studio & Standalone Fallback (`src/optics/dlss_nr_presets.h`, `src/pipe/pipe_dlss_nr.cpp`):** Added 6 community-inspired DLSS 5 filter presets (`Standard VODKA`, `Natural Faithful`, `Cinematic Clean`, `Portrait / Keep Faces`, `Photoreal 2-Pass Mix`, `Heavy Editorial 3-Pass`) plus `Custom`, user-selectable **1 / 2 / 3 passes** via D3D12 ping-pong textures + dedicated NGX pass handles (with automatic fail-safe fallback), **Standalone NR (without VODKA)** fallback running directly from ReShade pre-`ShutterSix_Optics` whenever VODKA NR is off (defaulting safely to `Capture Only` with linearized ReShade depth and zero motion vectors, yielding immediately whenever VODKA NR runs), **Multi-Pass on Capture Only**, live tuning persisted to `[dlss5]` in `ShutterSix.ini`, and full JSON sidecar logging (community inspirations credited in `THIRD_PARTY_NOTICES.md`).
- **Gamepad D-Pad Smooth Zoom & `A` Shutter:** While FreeCam is active (and the drawer is closed), `A` triggers a full ShutterSix capture (`LB + RB + A` still teleports), `D-pad Up` zooms in, and `D-pad Down` zooms out logarithmically across `12–600 mm` (flight speed step moved to `D-pad Right` / `D-pad Left`).
- **Full ReShade Drawer Wiring (`src/ui/drawer_state.h`):** All drawer controls are now bound to shared state, including mouse wheel adjustment, keyboard text entry, and **Movement & Joystick Speed** controls (`Move / Left Stick`, `Right Stick Look`, `Stick Curve (Expo)`, `Mouse Look`) persisted to `ShutterSix.ini`.
- **Capture Formats:** EXR, TIFF, PNG, `R32F` depth, cutout mask, and JSON sidecar export.
- **Installer Safety Warning:** The installer warns when a foreign `dxgi.dll` is present in the game folder.

### Fixed
- **Rangefinder Drawer / Toast Blur Under Optical DoF & Fisheye (`src/pipe/pipe_dx12_ui.cpp`):** Flushed ReShade's immediate command list (`flush_immediate_command_list()`) right before executing the overlay command list so `ShutterSix_Optics.fx` (Optical DoF, Fisheye, 3D LUTs) always finishes on the GPU queue before ShutterSix's Rangefinder drawer, Telemetry Strip, and toasts draw on top.
- **DoF / Optics & Calibrated 6-Blade Bokeh:** Fixed `ShutterSix_Optics.fx::S6_ComputeCoC` thin-lens saturation bug (where close subjects stayed at max blur even at `f/22`), refined hexagonal bokeh gather and specular energy preservation (verified visually on real GTA VI depth maps), and added quick aperture stops (`f/1.4`, `f/2.8`, `f/5.6`, `f/8`, `f/16`) to the `Optics` drawer.
- **DLSS 5 Neural Rendering Preset Loading (`_nvngx.dll` Core Hook):** Moved the NGX D3D12 evaluation hook from `nvngx_dlssnr.dll` (whose caller check rejected non-`_nvngx.dll` return addresses with `0xBAD00002`, causing VODKA to disable Neural Rendering for the session) to `_nvngx.dll!NVSDK_NGX_D3D12_EvaluateFeature`, and initialized first-run `nrIntensity` to `1.0f` so VODKA DLSS 5 NR presets load and run cleanly.
- **ShutterSixPLUS LUT Catalog Names:** `ScanLutDirectory` now uses unique `.cube` filename stems instead of generic authoring-software `TITLE` headers (`3D LUT Creator Pro` / `ColorFinale Export`), restoring all 40 ShutterSixPLUS LUTs in the Color tab with unique ImGui IDs.
- **Depth Log Noise:** Depth logging is quiet and no longer spams the log.

### Tests
- All **604 tests pass** (`314` core + `290` ShutterSix unit tests).

## [0.3.0] - 2026-12-21

### Fixed
- **Timestop / Game HUD Toggles in the ReShade Drawer:** the drawer now asks `ShutterSix.asi` to flip them (`timeToggleSeq`, `hudToggleSeq`). The old state copy could never turn them off again, and it forced hard pause and a hidden HUD whenever the drawer opened.
- **Always-Visible DX12 Overlay in `ShutterSix_Pipe.addon64`:** Replaced ReShade's `register_overlay(nullptr, ...)` (which only appeared inside the collapsed `Home` Add-ons tab) with an isolated Dear ImGui DX12 context rendered directly inside `reshade::addon_event::reshade_present` on every frame — toasts, Telemetry Strip (`H`), and Right Drawer (`Tab`) now work with `Home` closed and zero double DX12 `Present` hooks.
- **ReShade Startup Shader Compilation:** Set `NoReloadOnInit=0` in `installer/reshade_preset/ReShade.ini` and auto-patched existing `ReShade.ini` installs during upgrade so `ShutterSix_Optics.fx` compiles automatically at launch without pressing `Home`.
- **Foreground Window Focus Bug (`PipePumpThreadProc`):** Replaced `fg == hwnd` check with PID-based `GetWindowThreadProcessId(GetForegroundWindow(), &fgPid) == GetCurrentProcessId()` and adopted ReShade's exact swapchain `HWND` from IPC (`gameHwnd`), preventing hotkeys from being ignored under multi-window `vodka.exe` setups.
- **Native Photo Mode Camera Takeover:** `End` inside native Photo Mode now drives the game's own Photo Mode camera (`src/rage/photo_cam.*`). The engine never renders a scripted camera over it and its update overwrites `SET_CAM_*`, so the pose is written right after that update. `End` again gives the native framing back.
- **Input Locked Without a Camera:** FreeCam now releases the keyboard and mouse by itself when the game does not render its camera (Photo Mode closed, or scripted camera refused while paused), and the `FREECAM` toast reports the real result (`PHOTO MODE`, `ON`, `OFF`, `NO CAMERA ACCESS`, `UNAVAILABLE`).
- **Invisible Toasts and Telemetry Strip on Scaled Desktops:** the overlay was clipped to the DPI-virtualized window size (3072x1728 for a 3840x2160 back buffer at 125%). It now uses the back-buffer size, scales the mouse to match, and scales its text with the resolution.
- **Lost or Doubled Toasts:** a toast overwritten in shared memory by the ReShade pipe is sent again, and one action shows one toast.
- **Dead Clicks in the ReShade Drawer:** `ShutterSix.asi` swallowed mouse presses before the add-on saw them, so the drawer showed the cursor but ignored clicks. The add-on now reads the button state directly.
- **Default Telemetry Strip Visibility:** New installs (and legacy `mode=hidden` upgrades) default to `mode=minimal` so users immediately see ShutterSix is active (still toggleable with `H`).

### Added
- **Key Rebinding (`Keys` tab):** the drawer lists every hotkey. Click one, press the new key (`Esc` cancels). The choice goes to `ShutterSix.ini` and is hot-reloaded. Actions that share a key show in orange. `Reset all to defaults` restores the layout defaults. New `src/keybinds.*`, unit-tested. While a key is awaited (and until it is released) all ShutterSix hotkeys are blocked (`UiFlags::kKeyCaptureActive`).
- **Telemetry Strip Checkbox:** `Telemetry Strip (H)` in the drawer's Capture tab hides or shows the bottom-left strip. The choice is saved, like with the `H` key.
- **IPC Toast Mailbox (`Local\ShutterSix_IPC_v1`):** Added `gameHwnd`, `toastSeq`, `toastTone`, `toastLabel[24]`, and `toastValue[40]` inside the 512-byte cache-line-aligned IPC block so `ShutterSix.asi` dispatches discreet Rangefinder toasts directly through `ShutterSix_Pipe.addon64` on every hotkey.
- **Diagnostic Log (`%LOCALAPPDATA%\ShutterSix\ShutterSix.log`):** Lightweight timestamped log recording startup mode, `RageRuntime` bridge status, hotkey presses, camera handles/flags, and Photo Mode fallback attempts (zero per-frame spam).
- **Automatic `dist\` Cleanup:** `package_release.ps1` now removes older `ShutterSix-Setup-v*.exe` and `ShutterSix-v*-*.zip` files before staging so `dist\` always holds only the latest release.

## [0.2.0] - 2026-12-21

### Added
- **Discreet Rangefinder Toast Notifications:** Thread-safe, anti-slop top-right toast stack (matte `#16181B`, 1px hairline border, 2px Leica-red / sage / slate left accent bar) with automatic diff detection across FreeCam, Timestop, HUD, DoF, Fisheye, LUT, DLSS 5 NR, LOD persistence, Letterbox, Focus-Loss Guard, Actor toggles, Hotsampling, Paths, and Shutter actions. Auto-hides during capture.
- **Native Photo Mode Integration:**
  - Seeds FreeCam from `CAMERA::GET_FINAL_RENDERED_CAM_{COORD,ROT,FOV,NEAR_CLIP}` instead of `GET_GAMEPLAY_CAM_*`.
  - Passive telemetry polling when FreeCam is off so the Telemetry Strip and ReShade pipe mirror the live native Photo Mode framing.
  - Script pause immunity (`MISC::SET_THIS_SCRIPT_CAN_BE_PAUSED(false)` while active) and lowered `kDefaultFallbackDeferWait` (`80ms` -> `16ms`) for ~60 Hz ticks during paused Photo Mode.
  - Pause-ownership protection (`enteredPauseFlags_`) so exiting or frame-skipping never unpauses native Photo Mode's own pause.
  - Aggressive `SET_CAM_ACTIVE` / `RENDER_SCRIPT_CAMS` re-assert while paused so native Photo Mode cannot steal rendering back.
- **Offline French HTML Guide (`docs/GUIDE.html`):** Self-contained Rangefinder-styled user guide with AZERTY/QWERTY keybind switcher, bundled into `{app}\ShutterSix_Docs\GUIDE.html` by the installer.
- **ReShade Pipe Diagnostics:** Added `reshade::log::message` startup/runtime/overlay/IPC/NR logs and `PIPE READY` + IPC state-diff toasts inside `ShutterSix_Pipe.addon64`.

### Fixed
- **Zero-Freeze Dead-Man Input Watchdog:** `FreeCam::IsScriptTickFresh(350)` prevents `Input::SetCaptured(true)` from ever locking the user's keyboard/mouse if `scrThread_interp` stalls. Pressing `End` on a stale tick forces immediate input release.
- **ReShade Overlay Registration:** Switched `ShutterSix_Pipe.addon64` to `reshade::register_overlay(nullptr, &OnAlwaysVisibleOverlay)` with a dedicated `"ShutterSix"` settings tab so the Rangefinder overlay and toasts integrate cleanly with ReShade 6.8+/6.9.1.
- **IPC State Clobbering:** `FreeCam::SyncIpc` now preserves all pipe-owned UI/optics/LUT/NR/capture fields from shared memory instead of overwriting them on every pump tick.
- **Shader Uniform Sync:** `S6_DofUseClickFocus` and `S6_DofMaxBlur` are now pushed alongside all other `S6_*` uniforms.

### Changed
- Bumped project version to `0.2.0` (`CMakeLists.txt`, `installer/ShutterSix.iss`, `docs/GUIDE.html`).
- Expanded test suite to **287+ assertions** (`184+` core/PhotoMode/watchdog checks + `103` ShutterSix unit tests).

## [0.1.0] - 2026-12-21

### Added
- Initial GPL-3.0 fork of **PEVsufferer/ViceCam** (v1.2.1 `bd33776`) rebranded to **ShutterSix**.
- **Smart Rendering Handoff:** `ShutterSix.asi` + optional `ShutterSix_Pipe.addon64` (ReShade 6.8+ ABI 20, header-only `imgui_function_table_19250`) communicating over a lock-free 512-byte seqlock shared memory block (`Local\ShutterSix_IPC_v1`).
- **P0 Optics & Camera Control:** Decoupled `1.0°–145.0°` vFOV / 35mm focal rail (`12–600 mm`), `ShutterSix_Optics.fx` (Stereographic / Equidistant / Equisolid fisheye, 6-blade hexagonal iris DoF, 2D-unwrapped `65³` LUT strip, film grain, vignette), Near Clip, LOD persistence, Dual Timestop, Frame-Skip, Alt-Tab Focus-Loss Guard, and 5 Camera Save Slots.
- **P1 RAW-Equivalent Multi-Pass Capture & Rig:** Async off-render-thread `FP16` OpenEXR (`tinyexr` + `miniz`), 16-bit TIFF beauty/depth, lossless PNG (`stb_image_write`), 2-frame differential cutout mask, JSON sidecars (`nlohmann/json`), dynamic borderless Hotsampling, and centripetal Catmull-Rom Camera Paths (Dolly Cam).
- **P2 Color, Lighting & World:** 3D `.cube` LUT engine, 5 starter LUTs, **ShutterSixPLUS** (40 curated GTA VI LUTs, Free Forever, optional on first install), DLSS 5 NR bridge (`OFF` / `LIVE` / `CAPTURE ONLY` / Dual NR), uncapped Studio Light Rigs (Point & Spot cascades with Kelvin RGB), Atmosphere/Weather/Wetness/Puddles, and Actor basics.
- **Precision Rangefinder UI & Classic Installer:** Matte graphite/slate UI (`Optics | Color | Capture | Rig`), AZERTY/QWERTY auto-detection, isolated `%LOCALAPPDATA%\ShutterSix\` storage, Inno Setup 6 dark wizard (`ShutterSix-Setup-v0.1.0.exe`) with custom ShutterSix Leica/Hasselblad branding, bundled ReShade `6.9.1.2251` Add-on Support + pre-configured preset, real VODKA/VISE auto-detection, and zero telemetry/networking.
