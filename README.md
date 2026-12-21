# ShutterSix

Virtual photography suite for single-player, offline **Grand Theft Auto VI** (DirectX 12 / RAGE 9). Provides unlocked optics, headless or ReShade-assisted RAW-equivalent multi-pass capture, neural-rendering integration, camera paths, custom studio lighting, and 3D `.cube` color grading with an anti-slop Rangefinder interface.

**Zero telemetry. Zero networking.** ShutterSix opens no sockets, performs no update checks, and makes no outbound requests. Do not use it online or alongside anti-cheat software.

ShutterSix is a fork of **[PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)** (GNU GPL v3), incorporating camera lifecycle and native-bridge work derived from **[CaullenOmdahl/vi-spectator-cam](https://github.com/CaullenOmdahl/vi-spectator-cam)** (MIT) and **[letilav0/VISE](https://github.com/letilav0/VISE)** (MIT).

---

## Runtime Architecture & Smart Rendering Handoff

ShutterSix supports both **VISE** (`plugins/`) and **VODKA / Standalone ASI** (`mods/`) runtimes, and pairs automatically with an optional **ReShade 6.8+ companion add-on** (`ShutterSix_Pipe.addon64`) and shader (`ShutterSix_Optics.fx`):

| Runtime | Install Location | Native / Script Tick | UI & Capture Path |
| --- | --- | --- | --- |
| `VISE` | `plugins/ShutterSix.asi` | VISE host (`vise_plugin_init`) | ReShade Pipe if loaded, else Standalone DX12 |
| `VODKA` / Standalone | `mods/ShutterSix.asi` | Built-in PE/native discovery + `scrThread_interp` hook | ReShade Pipe if loaded, else Standalone DX12 |

**Smart Rendering Handoff:** When `ShutterSix_Pipe.addon64` is detected in-process, `ShutterSix.asi` skips installing its own DX12 `Present` UI hook and communicates over a 512-byte lock-free shared-memory block (`Local\ShutterSix_IPC_v1`). The ReShade add-on renders the shared Rangefinder UI inside ReShade's overlay pass and captures directly from the HDR backbuffer and generic depth buffer, eliminating double DX12 hook conflicts with DLSS/FSR Frame Generation. When ReShade is absent, `ShutterSix.asi` falls back seamlessly to its built-in DirectX 12 Dear ImGui overlay (`PIPE: STANDALONE`).

Standalone ASI mode identifies the supported game build by PE header (image size and timestamp). On any other build, use VISE mode.

---

## Features

### P0 — Optics, Camera & Neural Rendering Bridge
- **Unlocked 6-DoF No-Clip Camera:** Damped exponential flight, roll, near-clip override (`0.01–5.0`, default `0.05`), close-range foliage/LOD persistence (`OVERRIDE_LODSCALE_THIS_FRAME`), cutscene camera unlock, and letterbox bar removal.
- **35mm Equivalent Focal Math:** Full-frame vFOV (`1.0°–145.0°`) mapped to focal length with a 9-stop rail (`12 / 16 / 24 / 35 / 50 / 85 / 135 / 300 / 600 mm`) and logarithmic wheel zoom.
- **Optical Fisheye:** Stereographic, Equidistant, and Equisolid projections with strength, auto-crop vs circular vignette, lateral chromatic dispersion, and automatic vFOV boost (`130°–145°`) in `ShutterSix_Optics.fx`.
- **Dual Depth of Field:** Toggle native game DoF and drive an optical ReShade DoF pass with a 6-blade hexagonal iris, f-stop aperture (`f/1.2–f/22`), and click-to-focus UV picking.
- **DLSS 5 Neural Rendering Bridge:** Auto-detects `nvngx_dlssnr.dll` and ReShade NR runtimes in-process. Supports `OFF`, `LIVE`, and `CAPTURE ONLY` (warms up for N frames before shutter capture, then disables for framing FPS). Displays `NR: NOT DETECTED` when absent.
- **Camera Save Slots:** Persist and recall 5 camera poses (`pos`, `pitch`, `yaw`, `roll`, `vFOV`, `nearClip`).

### P1 — RAW-Equivalent Capture & Otis_Inf Toolkit
- **Multi-Pass Async Capture:** Off-render-thread bounded queue writing sequential `shot_0001`..`shot_9999` bundles into `%USERPROFILE%\Pictures\ShutterSix\YYYY-MM-DD_HHMMSS\`:
  - `shot_XXXX.exr`: 16-bit half-float (`FP16`) OpenEXR beauty (scRGB / ST.2084 HDR10 linearized, no 8-bit SDR clipping), optional FP32 `Z` depth and `A` cutout alpha.
  - `shot_XXXX_depth.tif`: 16-bit uncompressed grayscale TIFF 6.0 depth map (plus optional 16-bit RGB beauty TIFF).
  - `shot_XXXX.png` / `shot_XXXX_mask.png`: Lossless 8-bit PNG SDR (Clamp / Reinhard / ACES Filmic) and cutout alpha mask.
  - `shot_XXXX.json`: Full sidecar metadata (optics, pose, DoF, NR state, LUT, fisheye, atmosphere, written files).
  - Optional Dual NR export (`_NR_OFF` and `_NR_ON` suffixes).
- **2-Frame Differential Cutout Mask:** Automated IPC handshake hides the target entity (Player / Vehicle / NPCs) for one tick between Frame A and Frame B depth captures, applies 3x3 speckle cleanup and optional feathering, and auto-restores with a 10-frame safety timeout.
- **Dynamic Hotsampling:** Borderless window resize presets (`4:5`, `2:3`, `1:1`, `21:9`, `4K`, `6K`, `8K`), custom `W x H`, and 1-click restore to native resolution.
- **Timestop & Frame Control:** Hard pause (`MISC::SET_GAME_PAUSED`) or `0.0001x` fallback (`_UNLOCK_TIME_SCALE`), slow-motion (`0.01x–4.0x`), frame-skip (`+1..+10`), and decoupled NPC freeze.
- **Catmull-Rom Camera Paths ("Dolly Cam"):** Centripetal spline evaluation (`alpha = 0.5`), shortest-arc angle interpolation, per-node FoV/Roll/ToD/LUT/DoF/Fisheye keys, loop, player-relative mode, deterministic 3-octave handheld shake, and JSON persistence (`ShutterSixPaths.json`).
- **Focus-Loss Guard:** Optional WndProc suppression of `WM_KILLFOCUS` / `WM_ACTIVATE(WA_INACTIVE)` / `WM_ACTIVATEAPP(FALSE)` while FreeCam is active.

### P2 — Color Grading, Lighting & World Control
- **3D `.cube` LUT Engine:** Native parser and CPU/GPU evaluator supporting `17³`, `33³`, and `65³` LUTs packed into a `4225 x 65` `RGBA16F` 2D strip in `ShutterSix_Optics.fx` with manual trilinear slice blending and zero cross-slice bleed.
- **5 Built-In Starter LUTs (`assets/luts/starter/`, `33³`):** `Kodak_2383_Clean.cube`, `Portra_Neutral.cube`, `Noir_HighContrast.cube`, `Night_Neon_Balanced.cube`, and `Flat_Log_Edit.cube`.
- **ShutterSixPLUS (Free Forever, Optional — Default ON):** 40 curated, SHA-256-deduplicated `33³` `.cube` LUTs (~50.3 MB) covering 8 Vice/Leonida aesthetics (5 each): *Tropical / Miami / Vice*, *Neon Night*, *Art / Editorial*, *Instagram Clean / Warm*, *Glitch / Experimental*, *Gritty / Trash / Film Burn*, *Classy / Luxury*, and *Monochrome / Noir*.
- **Custom Studio Light Rigs:** Uncapped Point and Spot lights (cascade-decomposed for `DRAW_LIGHT_WITH_RANGE`) with Kelvin (`1800K–12000K`) or RGB color, `World` / `CameraRelative` / `SubjectRelative` attachment, optional ambient dimming, and JSON persistence (`ShutterSixRigs.json`).
- **Atmosphere & Actor Basics:** Time-of-day clock, verified weather JOAAT32 presets, surface wetness (`MISC::SET_WIND_DIRECTION`), puddle level override, minimap toggle, player visibility/invulnerability/reposition, and nearby NPC freeze.

---

## Default Controls (Conflict-Free)

Windows keyboard layout is auto-detected on first run (`0x040C` French / `0x080C` Belgian -> AZERTY; all others -> QWERTY). Defaults avoid VODKA (`F5–F10`), VISE (`Insert` / `F4`), and ReShade (`Home`).

| Action | QWERTY | AZERTY | Controller |
| --- | --- | --- | --- |
| Toggle FreeCam | `End` / `Ctrl+Shift+P` | `End` / `Ctrl+Shift+P` | `L3 + R3` |
| Toggle Right Drawer | `Tab` | `Tab` | `LB + RB + Y` |
| Toggle Telemetry Strip | `H` | `H` | — |
| Toggle Game HUD | `Delete` | `Delete` | — |
| Move Forward / Left / Back / Right | `W` `A` `S` `D` | `Z` `Q` `S` `D` | Left Stick |
| Ascend / Descend | `Q` / `E` | `A` / `E` | `RT` / `LT` |
| Look | Mouse | Mouse | Right Stick |
| Focal Length (mm) | Scroll Wheel | Scroll Wheel | — |
| Fast / Micro-Precision Speed | `Shift` / `Ctrl` | `Shift` / `Ctrl` | `LS` click |
| Shutter Capture | `Space` / `F11` | `Space` / `F11` | — |
| Timestop / Freeze | `P` / `Numpad 0` | `P` / `Numpad 0` | — |
| Frame-Skip (`+N` frames) | `.` / `PageDown` | `.` / `PageDown` | — |
| Save / Recall Camera Slot 1–5 | `Ctrl+F1..F5` / `F1..F5` | `Ctrl+F1..F5` / `F1..F5` | — |

Settings live in `%LOCALAPPDATA%\ShutterSix\ShutterSix.ini` with live hot-reload. Every bind matches its exact modifier mask.

---

## Installation

### Classic Windows Installer (Recommended)

Run `ShutterSix-Setup-v0.1.0.exe` (built with Inno Setup 6, zero telemetry, no admin rights required). The wizard:
- Auto-detects common GTA VI folders (with a Browse button for custom paths).
- Lets you choose **Auto-detect**, **VODKA (`mods\`)**, or **VISE (`plugins\`)**.
- Provides component checkboxes: **Core** (required), **ReShade 6.8+ Pipe & Optics Shader** (on by default), **Starter LUTs (5)** (on by default), and **ShutterSixPLUS — 40 Curated GTA VI LUTs (Free Forever)** (on by default).
- Registers a clean Windows uninstaller (`unins000.exe`) under **Settings -> Apps**.

### PowerShell Installer (Optional)

You can also use `install_shuttersix.ps1` (PowerShell 5.1+, offline, zero telemetry) from either a release archive or the repository root:

```powershell
# Interactive (prompts for game folder; ShutterSixPLUS defaults to [Y/n])
.\install_shuttersix.ps1

# Non-interactive install (auto-detects VODKA vs VISE, includes ShutterSixPLUS)
.\install_shuttersix.ps1 -GameDir "C:\Games\GTA_VI" -Mode Auto

# Core install without ShutterSixPLUS
.\install_shuttersix.ps1 -GameDir "C:\Games\GTA_VI" -SkipShutterSixPlus

# Preview changes without modifying disk
.\install_shuttersix.ps1 -GameDir "C:\Games\GTA_VI" -DryRun

# Remove installed binaries, shader, and LUT packs
.\install_shuttersix.ps1 -GameDir "C:\Games\GTA_VI" -Uninstall
```

Installed layout:
- `ShutterSix.asi` -> `<GameDir>\mods\` (VODKA) or `<GameDir>\plugins\` (VISE)
- `ShutterSix_Pipe.addon64` -> `<GameDir>\` (when ReShade is detected)
- `ShutterSix_Optics.fx` -> `<GameDir>\reshade-shaders\Shaders\`
- Starter LUTs (5 `.cube`) -> `%LOCALAPPDATA%\ShutterSix\luts\starter\`
- ShutterSixPLUS (40 `.cube` + `manifest.json`) -> `%LOCALAPPDATA%\ShutterSix\luts\ShutterSixPLUS\`

---

## Building from Source

Requires Windows, Visual Studio 2022 or newer (C++ x64 workload), and CMake 3.20+. Release builds use C++20, static CRT (`/MT`), and `/W4 /permissive- /WX` (warnings as errors).

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\package_release.ps1
```

`package_release.ps1` produces two archives plus `SHA256SUMS.txt` in `dist/`:
- `ShutterSix-<version>-Full-With-ShutterSixPLUS.zip`
- `ShutterSix-<version>-Core.zip`

Architecture details are documented in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## License & Credits

ShutterSix is licensed under the GNU GPL v3 (see [LICENSE](LICENSE)).

- Upstream base: **[PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)** (GPL-3.0-or-later).
- Scripted-camera lifecycle and flight math derived from **[CaullenOmdahl/vi-spectator-cam](https://github.com/CaullenOmdahl/vi-spectator-cam)** (MIT).
- Native bridge, invoker, fault guard, and SDK headers derived from **[letilav0/VISE](https://github.com/letilav0/VISE)** (MIT).
- Third-party headers: Dear ImGui, MinHook, `crosire/reshade` (`v6.8.0`), `syoyo/tinyexr` (`v1.0.13`) + `miniz`, `nothings/stb` (`stb_image_write.h`), `nlohmann/json` (`v3.12.0`). Full notices in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
