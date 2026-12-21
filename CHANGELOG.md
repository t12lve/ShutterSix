# Changelog

All notable changes to **ShutterSix** (GPL-3.0-or-later fork of [PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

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
