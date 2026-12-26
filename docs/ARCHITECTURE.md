# ShutterSix — Architecture

Technical architecture for the ShutterSix virtual photography suite (DirectX 12 / RAGE 9). User controls and installation are in [`README.md`](../README.md).

## 1. Module Layout

| Area | Files | Responsibility |
| --- | --- | --- |
| Entry & runtime | `src/dllmain.cpp`, `src/backend.{h,cpp}`, `src/vicesuite.h` | `InitializeASI` export, VISE vs Standalone detection, `%LOCALAPPDATA%\ShutterSix\` storage isolation, cross-DLL mutexes |
| Shared IPC | `src/ipc/shuttersix_ipc.h`, `src/ipc/ipc_channel.{h,cpp}` | 512-byte cache-line-aligned lock-free seqlock block (`Local\ShutterSix_IPC_v1`) |
| Standalone DX12 | `src/dxgi_hook.{h,cpp}`, `src/vtable_indices.h`, `src/vtable_check.c` | MinHook vtable detours (used only when `ShutterSix_Pipe.addon64` is absent) |
| Input & hotkeys | `src/input.{h,cpp}`, `src/config.{h,cpp}` | WndProc subclass, user32/XInput suppression, Alt-Tab Focus-Loss Guard, AZERTY/QWERTY auto-detect, `ShutterSix.ini` hot-reload |
| Optics & camera | `src/optics/focal_math.h`, `src/camera.{h,cpp}`, `src/hotsample.{h,cpp}` | 35mm focal math (`1.0°–145.0°`), 9-stop rail, fisheye vFOV boost, 5 camera slots, borderless dynamic hotsampling |
| Camera paths & lights | `src/paths/spline_path.{h,cpp}`, `src/lights/light_rig.{h,cpp}` | Centripetal Catmull-Rom Dolly Cam, player-relative coords, handheld shake, uncapped Kelvin/RGB Point & Spot cascade rigs |
| Video shots | `src/paths/shot_presets.{h,cpp}` | Pure `BuildShot(Shot) -> CameraPath`; eased as a whole with `CameraPath::easeWholePath` |
| Scenes & studio cast | `src/world/scene_preset.{h,cpp}`, `src/world/situations.h`, `src/world/studio_cast.{h,cpp}`, `src/world/{pose,ped}_catalog.h`, `src/rage/ped_spawn.{h,cpp}` | Scenes hold ids, never list positions; `MoveSceneTo` moves camera, world lights, cast and stage; poses, expressions, ped creation and their lifetime |
| ShutterSix Stage | `src/world/stage.{h,cpp}`, `src/ui/stage_tab.{h,cpp}` | Walls and hollow volumes made of game objects only, no shader. `GamePanels` lists the light sheets, dark objects, LED panels and masks of each element and hides a face when the camera is behind it. Lamps are nodes given to `DRAW_LIGHT_WITH_RANGE`, the masks use `rage::shadow_light`. See `docs/specs/shuttersix-stage.md` |
| Real Box | `src/world/real_box.{h,cpp}`, `src/rage/ped_spawn.{h,cpp}` | All the objects of the Stage, placed from `GamePanels`. Created one at a time far above the player, found there with `GET_CLOSEST_OBJECT_OF_TYPE`, then placed. **Claim before delete** (`SET_ENTITY_AS_MISSION_ENTITY`): the game ignores `DELETE_OBJECT` from a script that does not own the object, and our tick does not always run in the same script |
| Game icons | `src/pipe/pipe_game_ui.{h,cpp}` | The game draws its interface in a layer, then puts it over the image with one blended triangle. The target has the size **and the format** of the final image; scene passes have other formats. ReShade draw events leave this triangle out while `UiFlags::kHideGameIcons` is set. `DLSSG.HUDLess` is no way out: that image still contains the money |
| Session & natives | `src/freecam.{h,cpp}`, `src/rage_cam_session.{h,cpp}`, `src/rage/*` | Render/script mailbox, RAGE 9 native calls on `vise_host_api_v1`, 2-frame mask entity toggle, PE/native scan |
| Shared UI | `src/ui/rangefinder_style.{h,cpp}`, `src/ui/rangefinder_ui.{h,cpp}`, `src/ui/stage_tab.{h,cpp}`, `src/overlay.{h,cpp}`, `src/inspector.{h,cpp}` | Precision Rangefinder Right Drawer (`Camera / Studio / People / World / Motion / Look / Capture / Keys`) and 28px Telemetry Strip, pure ImGui |
| ReShade 6.8+ Pipe | `src/pipe/{pipe_state.h,pipe_dlss_nr.*,pipe_lut_upload.*,pipe_capture.*,pipe_main.cpp}` | Companion add-on (`ShutterSix_Pipe.addon64`, ABI 20), DLSS 5 NR bridge, LUT texture upload, HDR/depth capture, overlay handoff |
| Shader & LUTs | `shaders/ShutterSix_Optics.fx`, `src/lut/{cube_lut.*,starter_luts.*}` | Optical fisheye, 6-blade hexagonal bokeh DoF, 2D-unwrapped 3D LUT sampling, grain/vignette, `.cube` parser & generator |
| Capture I/O | `src/capture/{tiff_writer.*,exr_writer.*,png_writer.*,cutout_mask.*,capture_bundle.*}` | Uncompressed 16-bit TIFF, FP16 OpenEXR (ZIP), lossless PNG, 2-frame differential cutout mask, async writer & JSON sidecar |
| Packaging & tests | `install_shuttersix.ps1`, `package_release.ps1`, `tests/*` | Offline PS 5.1 installer, Core + Full release archives, `shuttersix_tests.exe`, `ShutterSixTestHost.exe` |

## 2. Storage Isolation

All writable runtime data is isolated under `%LOCALAPPDATA%\ShutterSix\` (no files written into the game directory by the ASI):
- `ShutterSix.ini` — bindings, layout, camera defaults, capture directory
- `ShutterSixPaths.json` — saved Catmull-Rom camera paths
- `ShutterSixRigs.json` — saved studio light rigs
- `ShutterSixScenes.json` — saved scenes
- `luts\starter\` — 5 built-in `33³` `.cube` starter LUTs
- `luts\ShutterSixPLUS\` — 40 curated `33³` `.cube` LUTs + `manifest.json` (Free Forever, optional, default ON)
- `luts\custom\` — user-supplied `.cube` files

Captured multi-pass bundles write to `%USERPROFILE%\Pictures\ShutterSix\YYYY-MM-DD_HHMMSS\` (configurable).

Cross-DLL synchronization mutexes are namespaced to `Local\ShutterSix_D3D12HookInit` and `Local\ShutterSix_WndProcInit`.

## 3. Lock-Free Shared Memory IPC (`Local\ShutterSix_IPC_v1`)

`s6::ipc::ShutterSixIpcBlock` (`src/ipc/shuttersix_ipc.h`) is `alignas(64)`, standard-layout, trivially copyable, and static-asserted to exactly **`512` bytes** (`magic = 0x50493653u`, `version = 1u`). Synchronization uses a seqlock sequence counter (`std::atomic_ref<uint32_t>`): writers increment to odd before writing and even after; readers retry if odd or changed across the copy.

| Offset | Field Group | Contents |
| --- | --- | --- |
| `0x000` | Header & flags | `magic`, `version`, `seq`, `pipeFlags`, `uiFlags`, `captureFlags` |
| `0x018` | Heartbeats | `asiHeartbeat`, `pipeHeartbeat` |
| `0x028` | Telemetry | `pos[3]`, `rot[3]`, `vFovDeg`, `focalMm`, `nearClip`, `timeScale`, `timeOfDayHours`, `hotsampleW/H`, `nativeW/H` |
| `0x064` | Optics & shader | `fisheyeMode/Strength/Circular/Chromatic`, `opticalDofEnabled`, `dofFocusDist`, `dofApertureFStop`, `dofFocusUv[2]`, `lutIndex`, `lutIntensity`, `grainIntensity`, `vignetteIntensity` |
| `0x098` | DLSS 5 NR | `nrMode` (`0=OFF`, `1=LIVE`, `2=CAPTURE ONLY`), `nrWarmupFrames`, `nrIntensity`, `nrDetected` |
| `0x0A8` | Capture & mask | `captureReqSeq`, `captureAckSeq`, `maskTarget`, `maskPhase`, `captureErrorCode`, `lutReloadSeq` |
| `0x0C0` | Active LUT | `activeLutName[64]` (UTF-8, null-terminated) |
| `0x100` | Capture path | `captureDir[128]` (UTF-8, null-terminated) |
| `0x180` | Reserved | `reserved[128]` (zero-padded for future minor fields) |

## 4. Smart Rendering Handoff

To prevent double DX12 `Present` hooks from conflicting with DLSS/FSR Frame Generation:

```text
Game Process (DX12 / RAGE 9)
  |
  +-- ShutterSix.asi (mods/ or plugins/)
  |     |-- Input, hotkeys, Focus-Loss Guard, hotsampling
  |     |-- Script-thread camera, paths, lights, atmosphere, mask toggle
  |     |-- Writes telemetry & requests -> Local\ShutterSix_IPC_v1
  |     '-- Checks for ShutterSix_Pipe.addon64:
  |           |-- PRESENT  -> Skip DX12 Present UI hook (pipe renders UI)
  |           '-- ABSENT   -> Install DX12 Present hook (PIPE: STANDALONE)
  |
  '-- ShutterSix_Pipe.addon64 (optional, ReShade 6.8+ ABI 20)
        |-- Reads Local\ShutterSix_IPC_v1, bumps pipeHeartbeat
        |-- Pushes S6_* uniforms & uploads 3D LUT strip to ShutterSix_Optics.fx
        |-- Bridges DLSS 5 NR (OFF / LIVE / CAPTURE ONLY / Dual NR)
        |-- Renders shared s6::ui Rangefinder UI inside reshade_overlay
        '-- Captures HDR backbuffer + generic depth -> AsyncCaptureWriter
```

## 5. `ShutterSix_Optics.fx` Shader & 2D LUT Strip Layout

`shaders/ShutterSix_Optics.fx` is a single ReShade 6.8+ FX shader (`technique ShutterSix_Optics`) with `S6_BypassAll` master bypass:
- **Fisheye:** Stereographic (`1`), Equidistant (`2`), Equisolid (`3`), strength `0..1.5`, auto-crop vs circular, lateral chromatic dispersion.
- **Optical DoF:** Uses `ReShade::GetLinearizedDepth` with a 6-blade hexagonal bokeh iris, f-stop aperture (`1.2..22.0`), focus distance (`0.001..1.0`), and click-to-focus UV picking.
- **3D LUT Strip:** Fixed `texture S6_LutTex` of `4225 x 65` (`65*65 x 65`, `RGBA16F`). Any active `N³` LUT (`2 <= N <= 65`, standard `17³` / `33³` / `65³`) is packed into the top-left `(N*N) x N` region as `texel_x = b * N + r`, `texel_y = g`, matching `s6::lut::PackTo2DStripRGBA8` / `PackTo2DStripRGBA16F` with half-texel inset UV and manual `b0`/`b1` slice blending.
- **Finish:** Shadow/midtone-weighted fine film grain and `cos^4` optical vignette.

## 6. Capture Pipeline & 2-Frame Differential Cutout Mask

`AsyncCaptureWriter` runs a bounded queue on a dedicated worker thread so disk encoding never stalls gameplay or presentation.

- **HDR Beauty (`exr_writer`):** Captures backbuffer via staging copy (`gpu_to_cpu`), converting `R16G16B16A16_FLOAT` (scRGB) or `R10G10B10A2_UNORM` (ST.2084 PQ EOTF normalized to 203-nit diffuse white) directly to 16-bit half-float (`FP16`) OpenEXR (ZIP compression, optional FP32 `Z` and `A` channels) without 8-bit SDR clipping.
- **Depth (`tiff_writer`):** Self-contained little-endian uncompressed TIFF 6.0 writer (16-bit BlackIsZero grayscale depth and optional 16-bit RGB beauty).
- **Mask & SDR (`png_writer`):** Lossless 8-bit PNG via `stb_image_write` (Unicode path safe via callback writer), supporting `ClampSrgb`, `Reinhard`, and `AcesFilmic`.
- **Sidecar (`capture_bundle`):** `shot_XXXX.json` via `nlohmann/json`.

**2-Frame Cutout Mask State Machine:**
1. `Pipe` receives `captureReqSeq` and hides the UI overlay for capture frames.
2. `Pipe` captures Frame A (beauty + `depthA`). If `maskTarget == 0`, jumps straight to async submit.
3. `Pipe` sets `maskPhase = HideEntity` and waits up to 5 frames.
4. `ASI` script tick hides the target entity (`Player` / `Vehicle` / nearby `NPCs`) via `SET_ENTITY_VISIBLE(..., false)` and acknowledges `FrameB_Ready` trigger.
5. `Pipe` captures Frame B (`depthB`), sets `maskPhase = RestoreEntity`, and runs `ComputeDifferentialMask` (`abs(depthA - depthB) > eps`, 3x3 majority speckle filter, optional separable box feather).
6. `ASI` immediately restores `SET_ENTITY_VISIBLE(..., true)`. A 10-frame safety timeout guarantees entities never remain hidden if IPC stalls.

## 7. Verified RAGE 9 Native Boundaries

Camera, world, actor, and lighting paths strictly target natives verified in `third_party/vise/vise_natives.hpp` / `vise_game.hpp`:
- **Pose traps:** `SET_ENTITY_HEADING` does nothing on a ped that plays a scenario. Use `_SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET`, then start the scenario again. `CLEAR_PED_TASKS` finishes the animation first (up to 5 s) and, in the same tick, also cancels a new pose: stop with `CLEAR_PED_TASKS_IMMEDIATELY`.
- **Held time and people:** the game creates peds, poses and expressions only while the world runs. ShutterSix lets it run while a ped is created, up to 12 s while a pose starts (depending on the pose), and 2 s after other changes, then holds time again (also in native Photo Mode via `src/rage/photo_pause.h`). A held action is one clip at a fixed phase and rate 0. An item in a hand is a weapon object, created by its own pinned task in `src/rage/ped_spawn.cpp` and attached to the hand; it is deleted with its person.
- **Ped creation:** `PED::_CREATE_PED_OUTFIT_VARIANT` returns a task on the heap of the running script. Call it only inside ShutterSix's own script hook, pin the task, and read the ped from it.
- **Timestop trap:** Passing `0.0f` to `World::set_time_scale` trips `g_TimeScaleLocked`. In FreeCam, cutscenes, and native Photo Mode, ShutterSix always uses `0.0001f` time scale (with `_UNLOCK_TIME_SCALE`) because `MISC::SET_GAME_PAUSED` freezes the view, brings the minimap back, or can leave other script threads frozen after Photo Mode exit; hard pause via `MISC::SET_GAME_PAUSED` applies only when timestop is used outside FreeCam and outside native Photo Mode.
- **Wetness vs rain:** `MISC::SET_RAIN` is orphaned; surface wetness uses `MISC::SET_WIND_DIRECTION` (cleared with `_CLEAR_WIND_DIRECTION`). Puddles use `_SET_PUDDLE_LEVEL_OVERRIDE`.
- **Spot lights:** `DRAW_SPOT_LIGHT*` is absent in the native table. `s6::lights::ComputeSpotCascade` decomposes spot cones into stepped point-light nodes rendered with `GRAPHICS::DRAW_LIGHT_WITH_RANGE`, `_SET_LIGHT_SHADOWS_ENABLED`, and `PLAYER::_SET_SPOT_LIGHT_*`.
- **Known gaps:** No legacy `FIND_FIRST_PED` / `GET_ALL_PEDS` enumerators, no native stencil cutout mask, no `DISPLAY_HUD` / `HIDE_HUD_AND_RADAR_THIS_FRAME` (uses `MAP::_SET_SHOW_MINIMAP_OVERRIDE`), no dedicated fog density or foliage density native, and no single-frame-advance native.

## 8. Build, Dependencies & Verification

- C++20, static CRT (`/MT`), `/W4 /permissive- /EHsc /utf-8 /WX`.
- Dependencies: MinHook `1.3.4`, Dear ImGui `1.93.1` (FetchContent); vendored `crosire/reshade` `v6.8.0` (ABI 20), `syoyo/tinyexr` `v1.0.13` + `miniz`, `nothings/stb` (`stb_image_write.h`), `nlohmann/json` `v3.12.0`.
- `shuttersix_tests.exe` (`ctest`) validates legacy ViceCam modules plus ShutterSix optics math, Catmull-Rom paths, studio light rigs, 512B IPC seqlock framing, `.cube` parsing & starter/ShutterSixPLUS LUTs, and multi-pass capture writers.
- `ShutterSixTestHost.exe` provides a local DX12 window for live swapchain and overlay verification.
- Single-player only: input/DX12 hooks and engine calls will trip anti-cheat systems.
