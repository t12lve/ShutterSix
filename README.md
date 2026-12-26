<div align="center">

# ShutterSix

**Turn GTA VI into a full-frame camera rig.**  
RAW-grade EXR captures, 35mm optics, 45 3D `.cube` LUTs, multi-pass DLSS 5 filters, studio lights, and Dolly Cam paths — built for offline single-player PC virtual photography.

**English** · [Français](README.fr.md) · [Interactive HTML Guide (FR)](docs/GUIDE.html) · [ShutterSIX MCP Guide — Beta (EN)](docs/MCP_GUIDE_EN.md) · [Guide ShutterSIX MCP — Bêta (FR)](docs/MCP_GUIDE_FR.md) · [Official Film (YouTube)](https://www.youtube.com/watch?v=px36TSlTWew) · [MCP Demo](https://youtu.be/ETZ5jntNiRg) · [Changelog](CHANGELOG.md)

`v0.11.2` · `GPL-3.0` · `Tequila (Classic & Native) · Beddie · Darner · VODKA · VISE` · `ReShade 6.9.1 Bundled` · `ShutterSIX MCP (Beta)` · `Zero Telemetry`

<p align="center">
  <a href="https://www.youtube.com/watch?v=px36TSlTWew">
    <img src="https://img.youtube.com/vi/px36TSlTWew/maxresdefault.jpg" alt="This Isn't a Photo. | GTA VI Photo Mode Mod — ShutterSix" width="800">
  </a>
  <br>
  <em>▶ <a href="https://www.youtube.com/watch?v=px36TSlTWew">Watch the film on YouTube: This Isn't a Photo. | GTA VI Photo Mode Mod</a></em>
</p>

</div>

---

## Why ShutterSix exists

GTA VI looks unreal out of the box, but the built-in camera puts guardrails on almost everything photographers actually want to do: tight FOV caps, no real HDR/RAW export, no depth or cutout masks for Lightroom/Photoshop, no custom lights, and no way to dial in DLSS 5 Neural Rendering passes without fighting menus.

**ShutterSix** replaces all of that with a clean, rangefinder-inspired toolset that stays out of your frame until you ask for it. Drop it in via the Windows installer (auto-detects your runtime `mods\` / `VISE` `plugins\` folder and ships with ReShade 6.9.1 pre-wired), hit `End` — even **inside Native Photo Mode** — frame your shot on keyboard or controller, and snap with `F12` or `A`.

> **Rest in Peace VODKA.**<br>
> **Mod is tested & working with:** **Tequila** (`v0.6.0` classic & **`v0.7.1` Native PC renderer** — install into `tequila\native\` with **VISE `v1.0.1`**), **Beddie** (`v2.0.0`), **Darner** (FreeCam, poses and native Photo Mode verified), **LarpSandwich Native**, **VODKA** (up to `v0.9.2`), and **VISE** (`v0.9.10` / **`v1.0.1`**) on GTA VI PC (`1.0.2.1`) with ReShade `6.9.1`.

> **Zero telemetry. Single-player only.**<br>
> ShutterSix never sends personal or machine data anywhere. An optional, read-only GitHub Releases version check runs once at startup (disableable via `[updates] check_updates=0` in `ShutterSix.ini`). Offline single-player only — never run it online or next to anti-cheat.

---

## Everything ShutterSix does

### Optics & Camera Control
- **Universal Native Photo Mode Takeover & Cutscene Photo Mode Anywhere:** Press `End` inside GTA VI's built-in Photo Mode in **every situation** — free roam, vehicles, interiors, scripted animations, and interactive scenes (hooks `camPhotoModeDirector` directly, restoring exact native framing on exit) — or activate FreeCam straight inside cutscenes with script-safe `0.0001x` auto-slow time, 12 native GTA VI Photo Mode filters, and non-destructive composition framing guides (`2.39:1`, `16:9`, `4:5`, `1:1`, `9:16`, rule of thirds, center mark).
- **Unlocked 6-DoF No-Clip Flight:** Smooth damped flight through interiors, glass, vehicles, and terrain, with `STREAMING::SET_FOCUS_POS_AND_VEL` keeping high-res assets loaded wherever the lens goes.
- **True 35mm Full-Frame Focal Math (`1.0°–145.0°` vFOV):** 9 quick prime stops (`12 / 16 / 24 / 35 / 50 / 85 / 135 / 300 / 600 mm`), logarithmic scroll-wheel zoom, and smooth **Gamepad `D-pad Up/Down` zoom**.
- **Optical Fisheye:** Stereographic, Equidistant, and Equisolid lens projections with strength, auto-crop or circular vignette, lateral chromatic dispersion, and automatic ultra-wide vFOV boost (`130°–145°`) inside `ShutterSix_Optics.fx`.
- **Dual Depth of Field (Focal-Coupled & Calibrated in Meters):** Kill the game's native DoF with one click or run ShutterSix's **6-blade hexagonal optical DoF** driven by ReShade's `R32F` depth buffer (`f/1.2–f/22`, blur scaled naturally with 35mm focal length `12–600 mm` normalized to `1.0x` at `50 mm`, calibrated focus distance slider in meters `0.2–500 m` synced to `near_clip`, plus **Click-to-Focus** anywhere on screen).
- **Near Clip, LOD Persistence & Letterbox Removal:** Slide the near clip down to `0.01 m` for macro shots, keep close-up foliage/LOD crisp, and strip cutscene black bars.
- **Joystick & Look Tuning in the Drawer:** Tune move speed, look rate, separate stick / trigger / D-pad sensitivities (soft by default), cubic curve (expo), damping, and mouse sensitivity live — saved automatically to `ShutterSix.ini`.
- **DJI Remote Layout:** One click on `DJI RC` in the `Camera` tab (`Movement` → `Gamepad & Mouse`) (or `control_mode=dji`) flies the camera like a DJI drone in Mode 2: left stick climbs and turns, right stick flies level, `RT` / `LT` tilt the gimbal.

### One-Shutter RAW-Equivalent Capture Bundle
Press **`F12`**, **`Numpad 1`**, or **`A` on your controller** (while FreeCam is active). ShutterSix hides its UI and toasts automatically, renders off-thread without stalling gameplay, and drops a timestamped bundle into `%USERPROFILE%\Pictures\ShutterSix\YYYY-MM-DD_HHMMSS\`:

| File | Format | What it is for |
| :--- | :--- | :--- |
| `shot_XXXX.exr` | **16-bit Half-Float (`FP16`) OpenEXR** | Linear HDR beauty straight off the DX12 backbuffer before 8-bit clipping (optional FP32 `Z` depth + alpha cutout embedded) — built for Camera Raw, Photoshop, Lightroom, and Luminar Neo |
| `shot_XXXX.tif` | **16-bit RGB TIFF 6.0** | Uncompressed high-bit-depth still ready for heavy color grading |
| `shot_XXXX.png` | **Lossless 8-bit PNG** | Ready-to-share SDR still (Clamp sRGB or ACES Filmic tonemap) |
| `shot_XXXX_depth.tif` | **16-bit Linear Grayscale Depth** | Extracted from `S6_DepthTex` (`R32F`) for Photoshop *Lens Blur* or Luminar *Atmosphere AI* |
| `shot_XXXX_mask.png` | **2-Frame Differential Cutout Mask** | Automatically hides Player, Vehicle, or NPCs for 1 tick, diffs Depth A vs Depth B with 3×3 speckle cleanup, and restores visibility automatically |
| `shot_XXXX.json` | **Full Camera Sidecar** | Focal mm, vFOV, roll, XYZ, near clip, hotsample resolution, DoF, DLSS 5 filter/passes, LUT, fisheye, time of day, weather, and written file list |
| `_NR_OFF` + `_NR_ON` | **Dual NR Pair (Optional)** | Captures clean back-to-back shots with DLSS 5 Neural Rendering off and on |

### DLSS 5 Neural Rendering Filter Studio (`1 / 2 / 3` Passes)
Hooks `_nvngx.dll` cleanly above `nvngx_dlssnr.dll` (so NVIDIA caller validation and all VODKA presets keep working with zero `0xBAD00002` errors):
- **Modes:** `OFF`, `LIVE`, and `CAPTURE ONLY` (keeps FPS maxed while framing, enables NR for warm-up frames right before the shutter fires).
- **6 Community-Inspired Filters + `Custom`:**
  - **Standard (VODKA)** — native baseline passthrough (`1P`)
  - **Natural Faithful** — `Natural` style with restrained structure (`0.75`) and local tone (`0.45`) to enhance materials without halos or color drift (`1P`)
  - **Cinematic Clean** — filmic contrast and clean edges (`1P`)
  - **Portrait / Keep Faces** — gentle skin structure (`0.30`) + `AutoMask` tuned for `85–135 mm` close-ups (`1P`)
  - **Photoreal 2-Pass Mix** — Pass 1 `Natural` → Pass 2 `Cinematic` (`2P`)
  - **Heavy Editorial 3-Pass** — Pass 1–2 `Natural` → Pass 3 `Cinematic` (`3P`, capture-only multi-pass by default)
  - **Custom** — live tuning for `Style`, `Intensity`, `Local Structure`, `Local Tone`, `Skin Structure` (Auto or manual), and `Auto Mask`, persisted to `[dlss5]` in `ShutterSix.ini`.
- **Selectable Pass Count (`1 / 2 / 3 Passes`) + Capture-Only Multi-Pass:** Runs true D3D12 ping-pong multi-pass with dedicated NGX handles and automatic 1-pass fail-safe recovery. Flip **Multi-Pass on Capture Only** to frame smoothly at 1 pass and render 2–3 passes only when you hit the shutter.
- **Standalone NR Fallback (Without VODKA NR):** If VODKA's Neural Rendering is off, ShutterSix can invoke `_nvngx.dll` (`id=18`) directly from ReShade ahead of `ShutterSix_Optics.fx` using linearized ReShade depth (defaults safely to `Capture Only` for frozen Photo Mode shots, or switchable to `LIVE`, and yields automatically whenever VODKA NR is enabled).

### 3D `.cube` LUT Engine + ShutterSixPLUS (Free Forever)
- **GPU 3D LUT Pipeline:** Loads `17³`, `33³`, and `65³` `.cube` files into a `4225×65 RGBA16F` 2D strip in `ShutterSix_Optics.fx` with manual trilinear slice blending and zero slice bleed, plus fine film grain, `cos⁴` optical vignette, and 1-click `Bypass All Shaders`.
- **5 Starter LUTs Included:** `Kodak_2383_Clean`, `Portra_Neutral`, `Noir_HighContrast`, `Night_Neon_Balanced`, `Flat_Log_Edit`.
- **ShutterSixPLUS (40 Curated LUTs — Free Forever, Optional on Install):** 40 deduplicated `33³` `.cube` looks across 8 Leonida/Vice aesthetics: *Tropical/Vice*, *Neon Night*, *Art/Editorial*, *Warm Clean*, *Experimental/Glitch*, *Gritty Film Burn*, *Classy Luxury*, and *Monochrome Noir*. Drop your own `.cube` files into `%LOCALAPPDATA%\ShutterSix\luts\custom\` and hit `Reload`.

### Otis_Inf-Style Rig: Paths, Hotsampling, Studio Lights & World
- **Catmull-Rom Camera Paths (Dolly Cam):** Multi-node centripetal splines (`alpha = 0.5`), shortest-arc rotation blending, per-node FoV/Roll/ToD/LUT/DoF/Fisheye interpolation, loop, player-relative tracking, 3-octave handheld shake, and JSON save/load (`ShutterSixPaths.json`).
- **Video Shots:** Frame a start and an end, or pick `Push In`, `Pull Out`, `Truck`, `Crane`, `Orbit` or `Dolly Zoom` and an amount. 1 to 60 seconds, soft start and stop, preview, and `Keep as Path`.
- **Poses, Expressions, Look at Camera & Studio Cast:** 40 poses (12 of them are held actions) and 13 facial expressions for the character you play and for up to 8 added people (37 models). They stay while FreeCam or Photo Mode is open, and 10 seconds more. In Native Photo Mode (including with FreeCam + `Timestop` active), ShutterSix lets the world run up to 12 seconds depending on the pose (about 2 seconds for an expression), then holds it again. **`Look at Camera` / `Clear Look`** (`People` tab & MCP) turns the selected person's head and eyes toward the active camera — verified standing, with poses, and inside Native Photo Mode. **`Face Marks`** puts ten wounds and dirt effects of the game on the face (black eye, nosebleed, scratches, cuts, blood, mud, burns), several at once. The 12 **`Action`** poses hold one moment: side dive, aim, slide, fall, jump. **`Right Hand` / `Left Hand` (Beta)** put a pistol, a revolver, a micro SMG, a bat or a knife in each hand. A shotgun or a rifle takes both hands. In the action poses the arms stretch and the eyes follow the gun. `Apply to Everyone` gives the pose, the expression, the face marks and the items of the selected person to all.
- **Companion App (`companion/`):** presets for the whole picture on a second screen: camera, people, attitude and light, one click each, with variants, locks, favourites and undo. It lives in the system tray and talks to the mod over its local pipe. The Windows installer sets it up with its shortcuts. It is also a single file, **`ShutterSix-Companion-v0.1.0.exe`**, on the [releases page](https://github.com/t12lve/ShutterSix/releases/latest). See [companion/README.md](companion/README.md).
- **Six Staged Situations & Saved Scenes:** `Duo Selfie`, `Photo Shoot`, `Beach Day`, `Street Crew`, `Club Night` and `Police Stop` set up cast, camera, lights, time and weather in one click. Save up to 32 scenes of your own (including `Headlights`) and load them around the character or at their original place (`ShutterSixScenes.json`).
- **ShutterSix Stage (`Studio` tab):** Put a plain wall, a studio cove, a black box, a colour box, a tunnel, a cylinder or a dome around the character, a cast member or a vehicle. Every shape is made of real objects of the game, so nothing is drawn over people. `LED Wall` and `Light Wall` are panels of the game. `LED Rectangle`, `LED Square` and `LED Ring` hang one panel behind the head, `Light Tubes` are fluorescent tubes in any colour. `Shadow Blinds`, `Shadow Window` and `Shadow Leaves` throw a pattern of shadows on the face and the wall, like a studio cucoloris. `Black Box` is an absolute black room, `Real Box` a concrete one: they block the sun and the sky, so only your own lights count. From outside a closed room you see the inside. `Dark World` sits right next to `Show Stage`, turns on automatically when adding a closed volume, and turns off when deleting the last one. `Backlight` puts two strong lamps behind the subject. The elements can also be used in cutscenes (tried there: the black room, `LED Wall`, `Backlight` and `Shadow Blinds`). Each element has a size, a colour and a light; its row in the list switches it on or off and deletes it. `Plain Wall`, `Light Wall`, `Studio Cove`, `Colour Box`, `Tunnel`, `Cylinder` and `Dome` share one colour (the first one in the list wins). In FreeCam the game's icons (money, car) leave the picture while the stage is on screen (needs ReShade). Save a studio once, load it anywhere. Not tried yet: the cutscenes of a mission.
- **Dynamic Hotsampling:** Live borderless resize presets (`4:5 IG`, `2:3 Poster`, `1:1 Square`, `21:9 Scope`, `4K`, `6K`, `8K`, or custom `W×H`) plus 1-click **Restore Native**.
- **Uncapped Studio Light Rigs:** Point and Spot lights with Kelvin (`1800K–12000K`) or RGB color, `World` / `Camera Relative` / `Subject Relative` attachment, `Cast Shadows`, and JSON save/load (`ShutterSixRigs.json`).
- **Timestop, Slow-Mo, Headlights & World:** Script-safe `0.0001x` timestop by default (in FreeCam and outside FreeCam so `Esc + R` Native Photo Mode always stays reachable; `Hard Pause` remains selectable), `0.01x–4.0x` game speed, `+1..+10` frame advance (`Camera` tab), Alt-Tab Focus-Loss Guard, 5 persistent Camera Save Slots with dedicated one-click `Save` buttons below `1–5` (`Ctrl+Click` also kept), Time of Day (Sunrise, Noon, Golden Hour, Sunset, Blue Hour, Night), Day/Night Cycle, 9 Weathers, Wetness/Puddles, `Headlights` (`World` tab: `Game` / `On` / `Off`, targeting the vehicle in the center of the frame, else the player's vehicle or the last one driven — persisted in `Saved Scenes`), HUD toggle, and Actor visibility/invulnerability/NPC freeze.

| `Real Box`, one light, and a custom LUT for the black walls | `Real Box` inside the game's native Photo Mode |
| :---: | :---: |
| ![Jason lit from one side on pure black](docs/media/feat-box-black.jpg) | ![Native Photo Mode light menu inside the Real Box](docs/media/feat-pm-lights.jpg) |
| **28 poses** | **13 facial expressions** |
| ![Contact sheet of the 28 poses](docs/media/feat-poses.jpg) | ![Contact sheet of the 13 facial expressions](docs/media/feat-faces.jpg) |
| **12 held actions, an item in each hand** | **10 face marks** |
| ![Contact sheet of the 12 held actions](docs/media/feat-actions.jpg) | ![Contact sheet of the 10 face marks](docs/media/feat-marks.jpg) |
| **`Club Night`, one of the six staged situations** | **`LED Wall` from ShutterSix Stage** |
| ![Five people dance under pink and blue lights](docs/media/feat-sit-club.jpg) | ![Jason in front of a blue LED wall](docs/media/feat-led.jpg) |

**[See every function with its own capture on the website](https://t12lve.github.io/ShutterSix/#studio)**.

### ShutterSIX MCP (Beta · 100% Free, Opt-In, Local-Only)
Tell **Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI, or Cursor** — even with fast/small models like **Mistral** or **DeepSeek Flash** — what shot you want in one sentence:
- **1-Call Studio Macro (`shoot_photo`):** Automatically takes over FreeCam / Native Photo Mode, freezes time (`0.0001x` soft timestop), hides HUD, frames the subject via RAGE Z-up polar orbit & rule of thirds, fuzzy-matches your 45 LUTs, samples the real `R32F` depth map for tack-sharp 6-blade bokeh autofocus, tunes DLSS 5 NR + Hotsampling, and captures the full RAW bundle.
- **Live Visual Loop + 21 Granular Tools:** `preview_frame` returns a clean post-FX JPEG directly as an MCP `Image`, `sample_depth` locks focus on any point/zone, plus full control over Studio Lights, Dolly Paths, Video Shots, Scenes, Poses & Cast, Stage, Slots 1–5, Atmosphere, and Actor tools.
- **Zero Network Sockets:** Opt-in (`Capture > Local MCP Bridge (ShutterSIX MCP - Beta)` or `[mcp] enabled=1`) over a local-only Windows Named Pipe (`\\.\pipe\ShutterSix_MCP_v1`, `PIPE_REJECT_REMOTE_CLIENTS`).
- **100% Free & Open-Source (GPL v3):** **ShutterSIX MCP** itself is completely free. Any potential fees come strictly from the third-party AI client or model provider you choose (paid API or subscription).  
  *Tip:* Clients such as **OpenCode** offer free (usage-limited) options — for example via **DeepSeek** models — so you can try ShutterSIX MCP at zero cost. *(ShutterSix is not affiliated with OpenCode, and this is not a commercial partnership or sponsorship.)*

<p align="center">
  <a href="https://youtu.be/ETZ5jntNiRg">
    <img src="https://img.youtube.com/vi/ETZ5jntNiRg/maxresdefault.jpg" alt="An AI agent takes photos in GTA VI through ShutterSIX MCP" width="760">
  </a>
  <br>
  <em>▶ <a href="https://youtu.be/ETZ5jntNiRg">Watch the live demo on YouTube: an AI agent takes photos in GTA VI through ShutterSIX MCP</a></em>
</p>

| 1-Call `shoot_photo` (85mm Golden Hour, Autofocus Bokeh, DLSS 5 2-Pass) | Night Rain 35mm + Warm/Cyan Studio Lights + DLSS 5 3-Pass |
| :---: | :---: |
| ![ShutterSIX MCP 1-call 85mm Golden Hour portrait](docs/media/mcp-onecall-portrait.jpg) | ![ShutterSIX MCP night studio lights and 3-pass DLSS 5](docs/media/mcp-studio-lights-3x.jpg) |
| **Standalone DLSS 5 NR 2-Pass (VODKA NR OFF) · 1-Call `shoot_photo` Sunset Miami** | **Standalone Dual NR Split (`NR OFF` vs `Standalone NR 2-Pass`, 4K)** |
| ![ShutterSIX MCP Standalone DLSS 5 NR 2-pass Sunset Miami](docs/media/stdln-nr-sunset-portrait-2x.jpg) | ![ShutterSix Standalone DLSS 5 NR OFF vs 2-Pass comparison](docs/media/stdln-nr-split-compare.jpg) |

#### How to Install ShutterSIX MCP (1-Prompt AI Setup or Manual)
An **MCP (Model Context Protocol)** server is a small local helper your AI app launches in the background so it can use tools (camera, lighting, optics, shutter):
- **Let your AI install it automatically (Antigravity, OpenCode, Claude Code, Codex, Cursor):** paste this one prompt into the chat *(adjust your game folder)*:
  > *"Install and configure the local ShutterSIX MCP server in `E:\vodkaGTA\VODKA\ShutterSix_MCP`: run `pip install -r requirements.txt`, then register the `shuttersix` MCP server (`python E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py`) in your MCP config."*
- **Or 1-line CLI command:** `claude mcp add shuttersix -- python "<GameDir>/ShutterSix_MCP/server.py"` · `codex mcp add shuttersix -- python "<GameDir>/ShutterSix_MCP/server.py"`
- **Then enable the local bridge in GTA VI:** drawer (`Insert`) → `Capture` → tick **`Local MCP Bridge (ShutterSIX MCP - Beta)`** (live `MCP: READY` / `MCP: CONNECTED` status appears in the bottom-left bar). For manual copy-paste configs, see **[ShutterSIX MCP Guide (EN)](docs/MCP_GUIDE_EN.md)** / **[Guide ShutterSIX MCP (FR)](docs/MCP_GUIDE_FR.md)**.

### Smart Rendering Handoff (DLSS / FSR Frame Gen Safe)
ShutterSix runs across **Tequila** (`v0.6.0`), **Beddie** (`v2.0.0`), **Darner**, **VODKA** (up to `v0.9.2`, `mods\`), and **VISE** (`v0.9.10`, `plugins\`) without extra wrappers:
- **ReShade Loaded (`PIPE: RESHADE`):** `ShutterSix.asi` skips its own DX12 `Present` hook completely and talks to `ShutterSix_Pipe.addon64` over a 512-byte lock-free shared memory block (`Local\ShutterSix_IPC_v1`). Zero double DX12 hooks, zero Frame Gen crashes, and the Rangefinder UI/toasts draw cleanly without ever pressing `Home`.
- **No ReShade (`PIPE: STANDALONE`):** Falls back cleanly to `ShutterSix.asi`'s built-in DX12 Dear ImGui overlay with swapchain recovery intact.

---

## Controls (Auto AZERTY / QWERTY + Controller)

Keyboard layout is auto-detected on first run and **every key is rebindable live** in the `Keys` tab (`%LOCALAPPDATA%\ShutterSix\ShutterSix.ini`). Defaults stay completely clear of GTA VI, VODKA (`F5–F10`), and ReShade (`Home`).

The drawer has eight tabs: `Camera` (FreeCam, Timestop, Time & Frame Control, focal rail, DoF, guides, slots, movement), `Studio` (Stage with `Show Stage` & `Dark World`, studio lights, saved studios), `People` (cast, poses, expressions, actor basics), `World` (time, weather, headlights, situations, scenes), `Motion` (video shots, camera paths), `Look` (LUTs, filters, DLSS 5), `Capture` (multi-pass RAW, hotsampling, viewport guards, MCP) and `Keys`.

| Action | QWERTY | AZERTY | Controller (XInput) |
| :--- | :--- | :--- | :--- |
| Toggle FreeCam (works in Photo Mode) | `End` / `Ctrl+Shift+P` | `End` / `Ctrl+Shift+P` | — |
| Toggle Rangefinder Drawer | `Insert` | `Insert` | `LB + RB + Y` |
| **Shutter Capture (RAW/EXR/PNG/Mask)** | **`F12` / `Numpad 1`** | **`F12` / `Numpad 1`** | **`A`** *(FreeCam active, drawer closed)* |
| **Zoom In / Out (35mm Focal)** | **`3` / `4` · Scroll Wheel** | **`3` / `4` · Scroll Wheel** | **`D-pad Up` (+) / `D-pad Down` (−)** |
| Move Horizontal | `W` `A` `S` `D` | `Z` `Q` `S` `D` | Left Stick *(DJI: Right Stick)* |
| Ascend / Descend | `6` / `5` | `6` / `5` | `RT` / `LT` *(DJI: Left Stick up / down)* |
| Look | Mouse | Mouse | Right Stick *(DJI: Left Stick turns, `RT` / `LT` tilt)* |
| Roll Left / Right | `1` / `2` | `1` / `2` | `D-pad Left` / `D-pad Right` *(drawer closed)* or `LB` / `RB` |
| Fast / Micro-Precision Speed | `Shift` / `Ctrl` | `Shift` / `Ctrl` | `LS` Click |
| Flight Speed + / − | `+` / `-` | `+` / `-` | — |
| Reset Camera (Roll & FOV) | `B` | `B` | `Y` or `R3` |
| Teleport Player to Camera | `Ctrl+T` | `Ctrl+T` | `LB + RB + A` |
| Timestop (Pause / Resume) | `P` / `Numpad 0` | `P` / `Numpad 0` | — |
| Hide / Show Stage | `Numpad 2` | `Numpad 2` | — |
| Frame-Skip (`+N` frames) | `.` / `PageDown` | `.` / `PageDown` | — |
| Hide Game HUD / Minimap | `Delete` | `Delete` | — |
| Telemetry Strip / Cycle Corner | `PageUp` / `Ctrl+PageUp` | `PageUp` / `Ctrl+PageUp` | — |
| Camera Slots 1–5 (Save / Recall) | `Ctrl` + `F1–F4`, `Numpad 5` / bare key | `Ctrl` + `F1–F4`, `Numpad 5` / bare key | `Camera` tab (1-click `Save` / `1–5`) |

---

## Installation

### Option 1 — Classic Windows Installer (Recommended)
Run **`ShutterSix-Setup-v0.11.2.exe`** (Inno Setup 6, no admin required, clean Windows uninstaller):
1. Finds your **Tequila / Beddie / Darner / VODKA** folder and shows it, so you can pick another launcher. The mod goes into `plugins\` with **VISE**, into `mods\` without it (if you pick `mods\` directly, it auto-normalizes one level up so nothing nests).
2. Bundles official **ReShade 6.9.1 Add-on Support** + pre-configured `ShutterSix_Default.ini` + `ShutterSix_Optics.fx` (warns if a custom `dxgi.dll` is already present).
3. Lets you toggle **ShutterSixPLUS (40 free LUTs)** and the optional **ShutterSIX MCP (Beta)** (`ShutterSix_MCP\`) and drops offline guides into `ShutterSix_Docs\`.
4. Installs the **companion app** with a Start menu shortcut and, if you keep the box ticked, a desktop shortcut.

### Option 2 — ZIP / PowerShell Installer
Extract `ShutterSix-v0.11.2-Full-With-ShutterSixPLUS.zip` (or `Core.zip`) and run:
```powershell
.\install_shuttersix.ps1
# Or non-interactive:
.\install_shuttersix.ps1 -GameDir "E:\Games\VODKA" -Mode Auto
```

### Build from Source
Windows + Visual Studio 2022+ (C++ x64) + CMake 3.20+. Release builds use C++20, static CRT (`/MT`), and `/W4 /permissive- /WX`:
```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\package_release.ps1
```
See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the internals.

---

## Tech Stack, Resources & Credits

ShutterSix is open-source under **GNU GPL v3** ([LICENSE](LICENSE)) and stands on the shoulders of awesome open-source work (full license texts in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)):

| Resource | Role in ShutterSix | License |
| :--- | :--- | :--- |
| **[PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)** | Upstream fork base (v1.2.1 `bd33776`) | GPL-3.0-or-later |
| **[letilav0/VISE](https://github.com/letilav0/VISE)** | Standalone native bridge, `.pdata` discovery, invoker & fault guard | MIT |
| **[CaullenOmdahl/vi-spectator-cam](https://github.com/CaullenOmdahl/vi-spectator-cam)** | Scripted-camera lifecycle, Z-up flight math & damping | MIT |
| **[crosire/reshade](https://github.com/crosire/reshade)** | Add-on API `v6.8.0` (ABI 20) & bundled `v6.9.1.2251` Add-on Support runtime + `ReShade.fxh` | BSD-3-Clause |
| **[ocornut/imgui](https://github.com/ocornut/imgui)** | Rangefinder UI, drawer, telemetry strip & toasts (`v1.93.1`) | MIT |
| **[TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook)** | User-mode x64 DXGI/D3D12, XInput & `_nvngx.dll` detours (`v1.3.4`) | BSD-2-Clause |
| **[syoyo/tinyexr](https://github.com/syoyo/tinyexr)** + **miniz** | 16-bit half-float `FP16` OpenEXR writer (`v1.0.13`) | BSD-3-Clause / MIT |
| **[nothings/stb](https://github.com/nothings/stb)** | `stb_image_write.h` lossless PNG & mask encoding | MIT / Public Domain |
| **[nlohmann/json](https://github.com/nlohmann/json)** | Sidecar metadata, camera paths & light rig JSON (`v3.12.0`) | MIT |
| **skuza-oss/vodka** *(R.I.P.)* | Original runtime compatibility layer & DLSS 5 NR host for GTA VI PC (discontinued at `v0.9.2`) | Community |
| **DLSS 5 Community Presets** | Clean-room filter & multi-pass inspirations credited to **`ghostinthecamera/GITC-Uplift`**, **`wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass`**, **`Dagherbou/OptiScaler_DLSSNR`**, **`janblade/OptiScaler-F5-DLSSNR-Multipass`**, and **`zmodelerlover/OpenNR-ReShade`** | Community Credit |

---

## Support ShutterSix

ShutterSix and the 40-LUT **ShutterSixPLUS** pack are open-source (GPL v3) and free forever. If ShutterSix helped you nail your favorite Leonida shots, you can leave an optional tip of any amount:

- **[Support / Tip any amount on Streamlabs](https://streamlabs.com/t12lve/tip)**

