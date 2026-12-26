# ShutterSIX MCP (Beta) — AI Virtual Photography Guide (English)

> **BETA FEATURE** · **100% Free · 100% Local-Only · Zero Networking · Opt-In**  
> **ShutterSIX MCP** is currently in **Beta** — tool schemas and defaults may evolve based on community feedback. ShutterSix never opens a TCP/UDP port: its in-game bridge listens exclusively on a local Windows Named Pipe (`\\.\pipe\ShutterSix_MCP_v1`) created with `PIPE_REJECT_REMOTE_CLIENTS` and is **disabled by default** (`[mcp] enabled=0`).

> **100% Free & Open-Source (GPL v3):** **ShutterSIX MCP** itself is completely free. Any potential fees come strictly from the third-party AI client or model provider you choose to use (paid API usage or subscriptions).  
> **Free-to-Try Tip:** Clients such as **OpenCode** offer free (usage-limited) options — for example via **DeepSeek** models — which makes it easy to test ShutterSIX MCP at zero cost. *(ShutterSix is not affiliated with OpenCode, and this tip is not a commercial partnership or sponsorship.)*

Control **ShutterSix** and **GTA VI Native Photo Mode** with plain English or French sentences from any MCP-compatible AI agent: **Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI, Cursor**, and small/fast local or cloud models (**Mistral, DeepSeek Flash, Qwen, Llama**).

<p align="center">
  <a href="https://youtu.be/ETZ5jntNiRg">
    <img src="https://img.youtube.com/vi/ETZ5jntNiRg/maxresdefault.jpg" alt="An AI agent takes photos in GTA VI through ShutterSIX MCP" width="720">
  </a>
  <br>
  <em>▶ <a href="https://youtu.be/ETZ5jntNiRg">Watch the live demo on YouTube: an AI agent takes photos in GTA VI through ShutterSIX MCP</a></em>
</p>

| 1-Call `shoot_photo` (85mm Golden Hour, Autofocus Bokeh, DLSS 5 2-Pass) | Night Rain 35mm + Warm/Cyan Studio Lights + DLSS 5 3-Pass |
| :---: | :---: |
| ![ShutterSIX MCP 1-call 85mm Golden Hour portrait](media/mcp-onecall-portrait.jpg) | ![ShutterSIX MCP night studio lights and 3-pass DLSS 5](media/mcp-studio-lights-3x.jpg) |

---

## 0. What Is an MCP and How Do You Install It?

An **MCP (Model Context Protocol)** server is a small local helper your AI app (OpenCode, Antigravity, Claude Desktop, Cursor, etc.) starts automatically in the background so the model can call real tools (framing ShutterSix's camera, setting weather/optics/bokeh/studio lights, and capturing RAW stills).

You can install **ShutterSIX MCP** in two ways:

### Express Option — Let Your AI Tool Install It for You (Easiest)
If you use **Antigravity, OpenCode, Claude Code, Codex, or Cursor**, just paste this single prompt into the chat (replacing the folder with your game directory):
> *"Install and configure the local **ShutterSIX MCP** server in `E:\vodkaGTA\VODKA\ShutterSix_MCP`: install its dependencies with `pip install -r requirements.txt`, then register the `shuttersix` MCP server (`python E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py`) in your MCP config."*

Or run a single CLI command in PowerShell:
- **Claude Code:** `claude mcp add shuttersix -- python "E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py"`
- **Codex CLI:** `codex mcp add shuttersix -- python "E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py"`

*(Then simply tick the in-game MCP checkbox in Step 2!)*

### Manual Option (3 Quick Steps)
1. **Install Python + the MCP SDK** (Step 1, one time only).
2. **Enable the local bridge in ShutterSix** (Step 2, a single in-game checkbox).
3. **Paste the short config snippet into your AI app** and restart/reload it (Step 3).

---

## 1. Prerequisites (2 minutes)

1. **ShutterSix `v0.5.0+`** installed in GTA VI (`VODKA\mods\ShutterSix.asi` + `ShutterSix_Pipe.addon64` + `ShutterSix_Optics.fx` recommended for previews, autofocus bokeh, LUTs, DLSS 5, and RAW EXR capture).
2. **Python 3.10+** installed on Windows (`python --version`).
3. Install the official MCP Python SDK once:
   ```powershell
   pip install -r tools\shuttersix-mcp\requirements.txt
   ```
   *(If you installed via the Windows Setup wizard, the MCP server is already copied into `<GameDir>\ShutterSix_MCP\` — run `pip install -r "<GameDir>\ShutterSix_MCP\requirements.txt"`.)*

---

## 2. Enable the In-Game Bridge (Opt-In)

Choose **either** method:

- **In-Game (Live Toggle):** Launch GTA VI, open the ShutterSix drawer (**`Insert`**), go to the **`Capture`** tab → **`Viewport Guards`**, and tick **`Local MCP Bridge (ShutterSIX MCP - Beta)`**. A green **`MCP BETA`** status chip appears in the drawer header.
- **Via Config File:** Edit `%LOCALAPPDATA%\ShutterSix\ShutterSix.ini` and set:
  ```ini
  [mcp]
  enabled=1
  ```
  *(ShutterSix hot-reloads `ShutterSix.ini` within 500 ms — no game restart needed.)*

---

## 3. Connect Your AI Agent (Copy-Paste Configs)

Replace `D:/ShutterSix/tools/shuttersix-mcp/server.py` below with your actual path (for example `E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py` if you used the Windows installer). Ready-to-copy templates are also in [`tools/shuttersix-mcp/configs/`](../tools/shuttersix-mcp/configs/).

### Google Antigravity
Add to `~/.gemini/antigravity/mcp_config.json` (or your workspace MCP config):
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

### OpenCode (DeepSeek Flash, Mistral, Claude, GPT, Ollama, etc.)
Add to your `opencode.json` (project root or `~/.config/opencode/opencode.json`):
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "shuttersix": {
      "type": "local",
      "command": ["python", "D:/ShutterSix/tools/shuttersix-mcp/server.py"],
      "enabled": true
    }
  }
}
```

### Claude Desktop
Add to `%APPDATA%\Claude\claude_desktop_config.json`, then restart Claude Desktop:
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

### Claude Code (CLI)
Run one command in PowerShell:
```powershell
claude mcp add shuttersix -- python D:/ShutterSix/tools/shuttersix-mcp/server.py
```

### OpenAI Codex CLI
Run one command in PowerShell:
```powershell
codex mcp add shuttersix -- python D:/ShutterSix/tools/shuttersix-mcp/server.py
```
Or manually add to `%USERPROFILE%\.codex\config.toml`:
```toml
[mcp_servers.shuttersix]
command = "python"
args = ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
```

### Cursor
Add to `.cursor/mcp.json` (or global Cursor MCP settings):
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

---

## 4. One-Sentence Prompts (Works Great on Small Models!)

ShutterSIX MCP includes a single-call studio macro tool called **`shoot_photo`** engineered specifically for **small and fast models** (**Mistral, DeepSeek Flash, Qwen, Llama**) as well as frontier multimodal models. The server computes all 3D RAGE Z-up polar coordinates, rule-of-thirds offsets, fuzzy LUT matching, and **real R32F depth-buffer autofocus** automatically — the LLM never has to guess XYZ coordinates or raw depth numbers.

### Copy-Paste Prompt Examples
- **Portrait + Bokeh + Golden Hour:**  
  *"Take an 85mm golden hour portrait of my character from a low heroic angle on the left third, creamy bokeh, and save the RAW shot."*
- **Vertical Instagram 4:5 + Cutout Mask:**  
  *"Shoot a 4:5 luxury editorial full-body photo with portrait bokeh, player cutout mask, and capture it."*
- **Neon Night Rain + 2-Pass DLSS 5:**  
  *"Frame a 21:9 wide cinematic rainy neon night shot with 2-pass DLSS 5 Photoreal and capture RAW."*
- **Automotive Hero Shot:**  
  *"Take a low 35mm sunset Miami car hero shot with vehicle cutout mask."*
- **Skate / Action Fisheye:**  
  *"Do a 12mm fisheye skate shot from a low Dutch angle with vintage film look."*
- **Iterative Visual Mode (Multimodal Agents — Claude, Antigravity, GPT-4o/5):**  
  *"Frame a three-quarter close-up portrait in Noir black & white, show me `preview_frame` first without capturing so we can adjust framing together, then save RAW."*

---

## 5. Tips for Small Models (Mistral, DeepSeek Flash, Local LLMs)

If you use a lightweight or local model without vision:
1. **Ask in one clear sentence** mentioning: *shot type* (`portrait`, `closeup`, `full_body`, `wide_cinematic`, `car_hero`, `fisheye_skate`), *angle* (`front`, `three_quarter_right`, `low_heroic`, `high_angle`, `dutch_left`), *mood* (`golden_hour`, `sunset_miami`, `neon_night`, `rainy_cyber`, `noir_bw`, `kodak_cinema`, `vintage_film`, `luxury_editorial`), and *bokeh* (`off`, `subtle`, `portrait`, `creamy`).
2. **Leave `autofocus=True` and `capture=True`** (the defaults!) so `shoot_photo` automatically reads GTA VI's live depth map to nail eye/subject focus and immediately saves the `.exr` + `.png` + `_depth.tif` + `.json` bundle.
3. Optional system prompt snippet you can paste into any lightweight agent (OpenCode / Ollama / Mistral):
   > *"To take photos in GTA VI, always call the `shoot_photo` tool from the `shuttersix` MCP server in one step with `autofocus=True`. Never invent 3D coordinates or raw depth numbers."*

---

## 6. Complete MCP Tool Reference (21 Tools + 4 Resources + 4 Prompts)

| Tool | Purpose |
| :--- | :--- |
| **`shoot_photo`** | **1-call studio macro:** FreeCam/Photo Mode takeover, timestop, HUD hide, polar orbit framing, rule of thirds, focal length, mood/weather/LUT, depth-buffer autofocus + 6-blade bokeh, DLSS 5 NR, aspect ratio hotsampling, and RAW capture. |
| `get_scene_state` | Full live snapshot: camera pose, `photo_mode_live`, player coords/heading, optics, LUT, DLSS 5 NR, atmosphere, viewport, slots, lights, paths. |
| `preview_frame` | Captures a clean post-FX JPEG (`<=1280px`, zero ShutterSix UI/toasts) directly as an MCP `Image` for visual inspection. |
| `sample_depth` | Reads the real linearized `R32F` depth map at `(u, v)` or any 3×3 zone (`center`, `mid_left`, etc.) and optionally locks 6-blade Optical DoF focus onto it (`apply_focus=True`). |
| `set_photo_mode` | Toggle FreeCam (works inside GTA VI Native Photo Mode AND free roam), reset camera, timestop, time scale (`0.01x–4.0x`), frame-skip (`+1..+10`), hide HUD, toggle drawer. |
| `frame_subject` | Polar orbit framing around `"player"` or `[x, y, z]` (`azimuth_deg`, `elevation_deg`, `distance_m`, `focal_mm`, `rule_of_thirds_x/y`, `roll_deg`). |
| `set_camera_pose` | Direct absolute RAGE Z-up `pos`, `pitch`, `yaw`, `roll`, `focal_mm`/`vfov_deg`, `near_clip`. |
| `move_camera` | Camera-relative nudges (`forward_m`, `right_m`, `up_m`, angle & focal deltas). |
| `set_optics_and_bokeh` | Focal length (`12–600mm`), roll, near clip, 6-blade bokeh (`f/1.2–f/22`), native DoF override, Fisheye (`stereographic`/`equidistant`/`equisolid`), foliage LOD persist. |
| `list_luts` | Lists all installed Starter, ShutterSixPLUS (40 LUTs), and User `.cube` LUTs. |
| `set_color_and_luts` | Fuzzy-matched `.cube` LUT (`""` clears), intensity, grain, vignette, shader bypass. |
| `set_dlss5` | DLSS 5 NR mode (`off`/`live`/`capture_only`), presets (`standard`..`editorial_3x`), `1–3` passes, style/structure/tone/skin tuning, Standalone NR fallback. |
| `set_atmosphere` | Time of day (`0–24h`), day/night cycle (`cycle_hours_per_second`), clock pause, weather (`sun`, `rain`, `thunder`, `fog`, `clouds`, `overcast`, `mist`, `drizzle`, `hurricane`; another name returns an error), wetness, puddles, letterbox removal, `release_world`. |
| `manage_studio_lights` | Uncapped Point & Spot studio lights (`world`/`camera`/`subject` attached, Kelvin/RGB, cones, rig JSON save/load). `cast_shadows` gives real shadows; a spot then needs a higher `intensity`. |
| `manage_slots_and_paths` | Save/recall Camera Slots `1–5` and create/append/scrub/play Catmull-Rom Dolly paths. |
| `play_video_shot` | Video shot from a start to an end: `mark="start"` / `"end"`, `shot_type` (`free`, `push_in`, `pull_out`, `truck_left/right`, `crane_up/down`, `orbit_left/right`, `dolly_zoom_in/out`), amount, `duration_sec` (`1–60`), `play`, `keep_as_path`. |
| `manage_scenes` | Save, load (`here=True` around the character, `here=False` at the saved place), delete and list whole scenes (including vehicle `headlights`: `game`/`on`/`off`; legacy scenes default to `game`). `load_studio` takes only the walls and the lights of a scene, around the character. `action="stage"` sets up `duo_selfie`, `photo_shoot`, `beach_day`, `street_crew`, `club_night` or `police_stop`. |
| `direct_cast` | Poses, facial expressions, `marks=["black_eye", "mud"]` (wounds and dirt on the face; the whole set each time, `[]` cleans), `look_at_camera=True/False` (turns the selected person's head and eyes toward the active camera — works standing, with poses, and inside Native Photo Mode), `right_hand="pistol"` / `left_hand="knife"` (**beta**: an item in each hand, `"none"` empties it; a long gun such as `"carbine"` takes both hands, so give it alone), held actions such as `pose="dive_side"`, and up to 8 added people. `add_ped_model="<model name>"` adds any person of the game by its model name; a name that is not a person is refused. `actor=-1` is the character. `show_catalog=True` returns every name. Wait until each cast member says `ready`. |
| `manage_stage` | ShutterSix Stage, made of real objects of the game: `add` a `preset` (`plain_wall`, `led_wall`, `studio_cove`, `black_box`, `colour_box`, `tunnel`, `cylinder`, `dome`, `real_box`, `obsidian_box`, `light_wall`, `backlight`, `led_rectangle`, `led_square`, `led_ring`, `shadow_blinds`, `shadow_window`, `shadow_leaves`, `light_tubes`) around `"character"`, `"vehicle"` or a cast number, then `update` its size, `hue`, `saturation`, `brightness`, `light_on`, `intensity`, `range_m`. Also `fit`, `line_up`, `move`, `restore`, `remove`, `clear`, and `visible` / `dark_world` with `update` (adding a closed volume turns `dark_world` on; deleting the last closed volume turns it off). 8 elements at most. `real_box` = six real walls that block the light of the world; `black_box` = the same room in absolute black (`obsidian_box` is the same as `black_box`). For one room wait until `real_walls` = 6 (it counts all the objects of the stage), light it with `manage_studio_lights`; from outside a closed room or volume one sees the inside. All light sheets (`plain_wall`, `studio_cove`, `colour_box`, `tunnel`, `cylinder`, `dome` and `light_wall`) take the colour and brightness of the first one in the list. `led_rectangle`, `led_square`, `led_ring` = one LED panel behind the head, for which `height_m` = height of its middle. `shadow_blinds`, `shadow_window`, `shadow_leaves` = a mask in front of a lamp of its own: `depth_m` = distance of the lamp behind it, `tilt_deg` = its tilt, `light_on=False` keeps only the object. `light_tubes` = four fluorescent tubes in a frame of a fixed size. |
| `set_actor_and_hotsampling` | Player visibility/invulnerability/nudge/teleport, NPC freeze, headlights (`headlights`: `game`, `on`, `off`, also in the `World` tab; targets the vehicle in the center of the frame, else the player's vehicle or the last one driven), and borderless Hotsampling (`4:5`, `2:3`, `1:1`, `21:9`, `4K`, `6K`, `8K`, `restore_native`). |
| `capture_raw` | Triggers full RAW multi-pass export (`.exr`, `.tif`, `.png`, `_depth.tif`, `_mask.png`, Dual NR, `.json`) and returns exact written file paths. |

**MCP Resources:** `shuttersix://state`, `shuttersix://luts`, `shuttersix://presets`, `shuttersix://diagnostics`.  
**MCP Prompts:** `take_portrait`, `cinematic_wide`, `editorial_instagram_4x5`, `car_hero_shot`.

---

## 7. Troubleshooting

- **`ShutterSIX MCP bridge is not running on \\.\pipe\ShutterSix_MCP_v1`**  
  Make sure GTA VI is running with ShutterSix `v0.5.0+`, open the drawer (`Insert`) → `Capture` → tick **`Local MCP Bridge (ShutterSIX MCP - Beta)`** (or set `[mcp] enabled=1` in `%LOCALAPPDATA%\ShutterSix\ShutterSix.ini`).
- **`preview_frame` or `capture_raw` says ReShade pipe is not active**  
  Previews, depth autofocus, LUTs, optical bokeh, DLSS 5, and RAW EXR capture require `ShutterSix_Pipe.addon64` running under ReShade 6.8/6.9 (`PIPE: RESHADE` badge in the drawer). Camera pose, Native Photo Mode, atmosphere, studio lights, and hotsampling still work even in Standalone mode.
- **Verify the MCP server locally without launching GTA VI:**
  ```powershell
  python tools\shuttersix-mcp\test_mcp_server.py
  ```
