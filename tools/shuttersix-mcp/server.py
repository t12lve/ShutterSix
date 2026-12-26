# SPDX-License-Identifier: GPL-3.0-or-later
"""ShutterSIX MCP — Universal stdio MCP Server for ShutterSix (GTA VI PC Virtual Photography & Native Photo Mode).

Compatible with Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI, Cursor,
and tuned specifically so small models (Mistral, DeepSeek Flash, Llama, Qwen) succeed
from a single natural-language sentence via `shoot_photo`.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import threading
import time
from typing import Any, Literal

from mcp.server.fastmcp import FastMCP, Image

from presets import (
    ANGLES,
    BOKEH_PRESETS,
    COMPOSITIONS,
    DLSS5_MODES,
    MOOD_PRESETS,
    SHOT_TYPES,
    Weather,
    ZONE_TO_UV,
    pick_best_mood_lut,
    preset_cheatsheet,
    resolve_lut_name,
    sample_depth_grid,
    sample_subject_autofocus,
)
from shuttersix_pipe import ShutterSixPipeClient, ShutterSixPipeError

SERVER_INSTRUCTIONS = """
You control ShutterSix inside live single-player GTA VI PC (both Native Photo Mode and FreeCam).

WORKFLOW FOR FAST, ACCURATE PHOTOS (especially for single-sentence user requests):
1. Prefer `shoot_photo(...)` first! One single call handles FreeCam/Photo Mode takeover, freezing time,
   hiding HUD, subject polar framing, focal length, rule-of-thirds, time/weather, fuzzy LUT lookup,
   real depth-buffer autofocus + 6-blade bokeh, DLSS 5 Neural Rendering, hotsampling aspect ratio,
   and RAW multi-pass capture (EXR + PNG + 16-bit Depth + Cutout Mask + JSON sidecar).
2. If you want to visually inspect before capturing, call `shoot_photo(..., capture=False)` and then
   call `preview_frame()` to look at the live image, tweak with `move_camera`, `set_optics_and_bokeh`,
   `set_color_and_luts`, or `set_atmosphere`, and finish with `capture_raw()`.
3. Never invent 3D world coordinates when framing the player: use `shoot_photo` or `frame_subject(target="player")`.
4. Never guess raw `dof_focus_dist` values: leave `autofocus=True` in `shoot_photo` or call `sample_depth(..., apply_focus=True)`.
5. For people in the picture: `manage_scenes(action="stage", situation=...)` sets up a whole scene around the character,
   `direct_cast` adds people and gives poses and facial expressions. Wait until each cast member says `ready`.
6. For a studio look or a plain background: `manage_stage(action="add", preset=...)` puts a wall or a hollow volume around the subject.
   `manage_stage(action="update", dark_world=True)` takes the daylight away.
""".strip()

mcp = FastMCP("ShutterSIX MCP", instructions=SERVER_INSTRUCTIONS)
_client = ShutterSixPipeClient()


def set_pipe_client(client: ShutterSixPipeClient) -> None:
    """Replaces the active pipe client (used by automated tests)."""
    global _client
    _client = client


def _call(cmd: str, args: dict[str, Any] | None = None) -> dict[str, Any]:
    return _client.call(cmd, args or {})


def _read_tail(path: Path, max_lines: int = 80) -> str:
    if not path.exists():
        return f"(not found: {path})"
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        return "\n".join(lines[-max_lines:])
    except Exception as exc:
        return f"(error reading {path}: {exc})"


# =============================================================================
# 1. HERO MACRO TOOL (1-CALL STUDIO PHOTO — DESIGNED FOR SMALL & FRONTIER LLMS)
# =============================================================================


@mcp.tool()
def shoot_photo(
    shot_type: Literal[
        "portrait",
        "closeup",
        "full_body",
        "wide_cinematic",
        "street",
        "car_hero",
        "over_shoulder",
        "fisheye_skate",
        "keep_current",
    ] = "portrait",
    angle: Literal[
        "front",
        "three_quarter_right",
        "three_quarter_left",
        "profile_right",
        "profile_left",
        "low_heroic",
        "high_angle",
        "back",
        "dutch_left",
        "dutch_right",
        "keep_current",
    ] = "three_quarter_right",
    composition: Literal["center", "rule_of_thirds_left", "rule_of_thirds_right", "headroom_cinematic"] = "center",
    mood: Literal[
        "keep",
        "clean_neutral",
        "golden_hour",
        "sunset_miami",
        "blue_hour",
        "neon_night",
        "rainy_cyber",
        "noir_bw",
        "kodak_cinema",
        "vintage_film",
        "luxury_editorial",
    ] = "keep",
    bokeh: Literal["off", "subtle", "portrait", "creamy", "keep"] = "portrait",
    focal_mm: float | None = None,
    distance_m: float | None = None,
    dlss5: Literal["keep", "off", "natural", "cinematic", "portrait", "photoreal_2x", "editorial_3x"] = "keep",
    aspect: Literal["keep", "native", "4:5", "2:3", "1:1", "21:9", "4k"] = "keep",
    time_of_day: float | None = None,
    weather: Weather | None = None,
    lut_name: str | None = None,
    cutout_mask: Literal["none", "player", "vehicle", "npcs"] = "none",
    freeze_time: bool = True,
    autofocus: bool = True,
    capture: bool = True,
) -> dict[str, Any]:
    """One-call virtual photography studio macro for GTA VI (Native Photo Mode + FreeCam).

    Use this tool whenever the user describes a desired photo in natural language. It handles
    FreeCam activation, freezing time, hiding HUD, framing the player, lens focal length,
    atmosphere, LUT grading, real depth-buffer autofocus + 6-blade bokeh, DLSS 5 NR,
    aspect ratio hotsampling, and RAW multi-pass capture in one reliable sequence.
    Set `capture=False` if you want to inspect with `preview_frame()` before shooting.
    """
    applied: dict[str, Any] = {}

    # 1. Clean viewport + FreeCam takeover (automatically takes over Native Photo Mode if open)
    mode_args: dict[str, Any] = {
        "freecam": True,
        "hide_hud": True,
        "drawer_open": False,
        "wait_ms": 60,
    }
    if freeze_time:
        mode_args["timestop"] = True
        # Use 0.0001x soft timestop instead of hard pause so GTA VI applies SET_CAM_FOV,
        # weather/time transitions, and DRAW_LIGHT_WITH_RANGE cleanly without stalling.
        mode_args["hard_pause"] = False
    _call("set_mode", mode_args)
    applied["freecam"] = True
    applied["timestop"] = freeze_time

    # 2. Optional Hotsampling aspect ratio
    if aspect == "native":
        _call("set_hotsampling", {"restore_native": True})
        applied["aspect"] = "native"
    elif aspect != "keep":
        _call("set_hotsampling", {"preset": aspect})
        applied["aspect"] = aspect

    # 3. Framing (polar orbit around player with server-side Z-up math)
    comp = COMPOSITIONS[composition]
    spec = SHOT_TYPES.get(shot_type)
    if shot_type != "keep_current" and spec is not None:
        ang = ANGLES.get(angle)
        az = ang["azimuth_deg"] if ang is not None else spec.default_azimuth_deg
        el = ang["elevation_deg"] if ang is not None else spec.default_elevation_deg
        roll = ang["roll_deg"] if ang is not None else 0.0
        eff_focal = float(focal_mm) if focal_mm is not None else spec.focal_mm
        eff_dist = float(distance_m) if distance_m is not None else spec.distance_m

        frame_res = _call(
            "frame_subject",
            {
                "target": "player",
                "azimuth_deg": az,
                "elevation_deg": el,
                "distance_m": eff_dist,
                "height_offset_m": spec.height_offset_m,
                "focal_mm": eff_focal,
                "roll_deg": roll,
                "rule_of_thirds_x": comp["rule_of_thirds_x"],
                "rule_of_thirds_y": comp["rule_of_thirds_y"],
                "near_clip": spec.near_clip,
                "activate": True,
                "wait_ms": 60,
            },
        )
        applied["framing"] = frame_res.get("computed_pose", {})
        _call(
            "set_optics",
            {
                "fisheye_mode": spec.fisheye_mode,
                "fisheye_strength": spec.fisheye_strength,
                "fisheye_circular": spec.fisheye_circular,
                "fisheye_chromatic": spec.fisheye_chromatic,
                "native_dof_disabled": bokeh != "off",
                "foliage_lod_persist": True,
                "wait_ms": 40,
            },
        )
    elif focal_mm is not None:
        _call("set_optics", {"focal_mm": float(focal_mm), "wait_ms": 40})
        applied["focal_mm"] = float(focal_mm)

    # 4. Atmosphere & Mood (time, weather, wetness, puddles, LUT, grain, vignette)
    mood_cfg = MOOD_PRESETS.get(mood, {}) if mood != "keep" else {}
    atmo_args: dict[str, Any] = {}
    if time_of_day is not None:
        atmo_args["time_of_day_hours"] = float(time_of_day)
        atmo_args["clock_paused"] = True
    elif "time_of_day_hours" in mood_cfg:
        atmo_args["time_of_day_hours"] = mood_cfg["time_of_day_hours"]
        atmo_args["clock_paused"] = True

    if weather is not None:
        atmo_args["weather"] = weather
    elif "weather" in mood_cfg:
        atmo_args["weather"] = mood_cfg["weather"]

    if "wetness" in mood_cfg:
        atmo_args["wetness"] = mood_cfg["wetness"]
    if "puddles" in mood_cfg:
        atmo_args["puddles"] = mood_cfg["puddles"]

    if atmo_args:
        atmo_args["wait_ms"] = 50
        _call("set_atmosphere", atmo_args)
        applied["atmosphere"] = atmo_args

    color_args: dict[str, Any] = {}
    available_luts: list[dict[str, Any]] = []
    if lut_name is not None or "lut_candidates" in mood_cfg:
        lut_resp = _call("list_luts")
        available_luts = lut_resp.get("luts", [])

    if lut_name is not None:
        resolved = resolve_lut_name(lut_name, available_luts)
        color_args["lut_name"] = resolved if resolved is not None else lut_name
        color_args["lut_intensity"] = mood_cfg.get("lut_intensity", 0.85)
    elif "lut_candidates" in mood_cfg:
        picked = pick_best_mood_lut(mood_cfg["lut_candidates"], available_luts)
        if picked:
            color_args["lut_name"] = picked
            color_args["lut_intensity"] = mood_cfg.get("lut_intensity", 0.85)

    if "grain" in mood_cfg:
        color_args["grain"] = mood_cfg["grain"]
    if "vignette" in mood_cfg:
        color_args["vignette"] = mood_cfg["vignette"]

    if color_args:
        color_args["wait_ms"] = 60
        _call("set_color", color_args)
        applied["color"] = color_args

    # 5. DLSS 5 Neural Rendering
    if dlss5 != "keep" and dlss5 in DLSS5_MODES:
        nr_args = dict(DLSS5_MODES[dlss5])
        nr_args["wait_ms"] = 50
        _call("set_dlss5", nr_args)
        applied["dlss5"] = nr_args

    # 6. Optical 6-Blade Bokeh + Automatic Depth-Buffer Autofocus
    if bokeh != "keep" and bokeh in BOKEH_PRESETS:
        bcfg = dict(BOKEH_PRESETS[bokeh])
        if bcfg.get("optical_dof_enabled") and autofocus:
            # First sample depth cleanly without DoF obscuring anything, then lock onto foreground subject
            prev = _call("request_preview", {"settle_ms": 180, "timeout_ms": 4000})
            if prev.get("depth_available") and prev.get("depth_grid_path"):
                sampled = sample_subject_autofocus(prev["depth_grid_path"], comp["focus_u"], comp["focus_v"])
                if sampled.get("available"):
                    bcfg["dof_focus_dist"] = sampled["depth"]
                    applied["autofocus"] = {
                        "u": sampled["u"],
                        "v": sampled["v"],
                        "focus_dist": sampled["depth"],
                    }
        bcfg["native_dof_disabled"] = bool(bcfg.get("optical_dof_enabled", False))
        bcfg["wait_ms"] = 80
        _call("set_optics", bcfg)
        applied["bokeh"] = bcfg

    # 7. Capture RAW multi-pass bundle OR generate final preview
    result: dict[str, Any] = {"ok": True, "applied": applied}
    if capture:
        cap_args: dict[str, Any] = {
            "exr": True,
            "png": True,
            "depth": True,
            "json": True,
            "dual_nr": False,
            "mask": cutout_mask != "none",
            "mask_target": cutout_mask,
            "settle_ms": 200,
            "timeout_ms": 15000,
        }
        result["capture"] = _call("capture_raw", cap_args)
    else:
        result["preview"] = _call("request_preview", {"settle_ms": 220, "timeout_ms": 4000})
        result["next_hint"] = "Call preview_frame() to inspect the image, or capture_raw() to save the full RAW shot."
    return result


# =============================================================================
# 2. VISUAL INSPECTION & AUTOFOCUS TOOLS
# =============================================================================


@mcp.tool()
def get_scene_state() -> dict[str, Any]:
    """Returns full live ShutterSix & GTA VI state: camera pose, Native Photo Mode status,
    player coords/heading, lens/bokeh/fisheye, LUT, DLSS 5 NR, atmosphere, viewport, slots, lights, paths."""
    return _call("get_state")


@mcp.tool()
def preview_frame(settle_ms: int = 120) -> Image:
    """Captures a clean post-FX preview JPEG (<=1280px wide, zero ShutterSix UI/toasts) from GTA VI
    and returns it directly as an image so you can inspect framing, focus, lighting, and grading."""
    res = _call("request_preview", {"settle_ms": max(0, int(settle_ms)), "timeout_ms": 5000})
    jpg_path = Path(res.get("preview_path", ""))
    if not jpg_path.exists():
        raise ShutterSixPipeError(f"Preview image was not written at {jpg_path}.")
    return Image(data=jpg_path.read_bytes(), format="jpeg")


@mcp.tool()
def sample_depth(
    u: float | None = None,
    v: float | None = None,
    zone: Literal[
        "top_left",
        "top_center",
        "top_right",
        "mid_left",
        "center",
        "mid_right",
        "bot_left",
        "bot_center",
        "bot_right",
    ] = "center",
    apply_focus: bool = False,
    f_stop: float | None = None,
    refresh_preview: bool = True,
) -> dict[str, Any]:
    """Samples the real linearized ReShade depth buffer at screen point (u, v) in [0..1] or a named 3x3 zone.
    Set `apply_focus=True` to immediately lock ShutterSix's 6-blade Optical DoF focus onto that subject."""
    if refresh_preview:
        prev = _call("request_preview", {"settle_ms": 80, "timeout_ms": 4000})
        depth_path = Path(prev.get("depth_grid_path", ""))
    else:
        st = _call("get_state")
        depth_path = Path(st.get("data_dir", "")) / "mcp_depth_grid.json"

    zu, zv = ZONE_TO_UV.get(zone, (0.5, 0.5))
    tu = zu if u is None else float(u)
    tv = zv if v is None else float(v)
    sampled = sample_depth_grid(depth_path, tu, tv, radius=2)

    if apply_focus and sampled.get("available"):
        opt_args: dict[str, Any] = {
            "optical_dof_enabled": True,
            "native_dof_disabled": True,
            "dof_focus_dist": sampled["depth"],
            "wait_ms": 50,
        }
        if f_stop is not None:
            opt_args["dof_aperture_fstop"] = float(f_stop)
        _call("set_optics", opt_args)
        sampled["focus_applied"] = True
        if f_stop is not None:
            sampled["f_stop"] = float(f_stop)
    return sampled


# =============================================================================
# 3. CAMERA, MODE & FRAMING TOOLS (NATIVE PHOTO MODE + FREECAM)
# =============================================================================


@mcp.tool()
def set_photo_mode(
    freecam: bool | None = None,
    reset_camera: bool = False,
    timestop: bool | None = None,
    hard_pause: bool | None = None,
    time_scale: float | None = None,
    frame_skip: int | None = None,
    hide_hud: bool | None = None,
    drawer_open: bool | None = None,
) -> dict[str, Any]:
    """Controls FreeCam takeover (works inside GTA VI Native Photo Mode AND free roam),
    timestop, slow-motion time scale (0.01..4.0), frame-skip (+1..+10), HUD visibility, and drawer."""
    args: dict[str, Any] = {}
    if freecam is not None:
        args["freecam"] = freecam
    if reset_camera:
        args["reset_camera"] = True
    if timestop is not None:
        args["timestop"] = timestop
    if hard_pause is not None:
        args["hard_pause"] = hard_pause
    if time_scale is not None:
        args["time_scale"] = float(time_scale)
    if frame_skip is not None:
        args["frame_skip"] = int(frame_skip)
    if hide_hud is not None:
        args["hide_hud"] = hide_hud
    if drawer_open is not None:
        args["drawer_open"] = drawer_open
    return _call("set_mode", args)


@mcp.tool()
def frame_subject(
    azimuth_deg: float = 25.0,
    elevation_deg: float = 5.0,
    distance_m: float = 2.8,
    focal_mm: float = 50.0,
    height_offset_m: float = 0.55,
    rule_of_thirds_x: float = 0.0,
    rule_of_thirds_y: float = 0.0,
    roll_deg: float = 0.0,
    near_clip: float = 0.05,
    target_xyz: list[float] | None = None,
) -> dict[str, Any]:
    """Positions and aims the camera on a polar orbit around the player (or custom [x,y,z] target).
    azimuth_deg: 0=front of player, +90=right profile, -90=left profile, 180=behind.
    elevation_deg: + = high angle looking down, - = low heroic angle looking up.
    rule_of_thirds_x: -0.333 places subject on left third, +0.333 on right third."""
    args: dict[str, Any] = {
        "target": target_xyz if target_xyz and len(target_xyz) >= 3 else "player",
        "azimuth_deg": float(azimuth_deg),
        "elevation_deg": float(elevation_deg),
        "distance_m": float(distance_m),
        "focal_mm": float(focal_mm),
        "height_offset_m": float(height_offset_m),
        "rule_of_thirds_x": float(rule_of_thirds_x),
        "rule_of_thirds_y": float(rule_of_thirds_y),
        "roll_deg": float(roll_deg),
        "near_clip": float(near_clip),
        "activate": True,
    }
    return _call("frame_subject", args)


@mcp.tool()
def set_camera_pose(
    pos: list[float] | None = None,
    pitch: float | None = None,
    yaw: float | None = None,
    roll: float | None = None,
    focal_mm: float | None = None,
    vfov_deg: float | None = None,
    near_clip: float | None = None,
    activate: bool = True,
) -> dict[str, Any]:
    """Sets absolute RAGE Z-up camera coordinates, Euler angles (degrees), focal length (12..600mm) or vFOV, and near clip."""
    args: dict[str, Any] = {"activate": activate}
    if pos is not None and len(pos) >= 3:
        args["pos"] = [float(pos[0]), float(pos[1]), float(pos[2])]
    if pitch is not None:
        args["pitch"] = float(pitch)
    if yaw is not None:
        args["yaw"] = float(yaw)
    if roll is not None:
        args["roll"] = float(roll)
    if focal_mm is not None:
        args["focal_mm"] = float(focal_mm)
    elif vfov_deg is not None:
        args["vfov_deg"] = float(vfov_deg)
    if near_clip is not None:
        args["near_clip"] = float(near_clip)
    return _call("set_camera_pose", args)


@mcp.tool()
def move_camera(
    forward_m: float = 0.0,
    right_m: float = 0.0,
    up_m: float = 0.0,
    delta_pitch_deg: float = 0.0,
    delta_yaw_deg: float = 0.0,
    delta_roll_deg: float = 0.0,
    delta_focal_mm: float = 0.0,
) -> dict[str, Any]:
    """Nudges the active camera in camera-relative meters (forward/right/up) and angle/focal deltas.
    Ideal for fine-tuning framing after inspecting `preview_frame()`."""
    return _call(
        "move_camera",
        {
            "forward_m": float(forward_m),
            "right_m": float(right_m),
            "up_m": float(up_m),
            "delta_pitch_deg": float(delta_pitch_deg),
            "delta_yaw_deg": float(delta_yaw_deg),
            "delta_roll_deg": float(delta_roll_deg),
            "delta_focal_mm": float(delta_focal_mm),
            "activate": True,
        },
    )


# =============================================================================
# 4. OPTICS, BOKEH, COLOR, LUTS & DLSS 5 NEURAL RENDERING
# =============================================================================


@mcp.tool()
def set_optics_and_bokeh(
    focal_mm: float | None = None,
    roll_deg: float | None = None,
    near_clip: float | None = None,
    optical_dof_enabled: bool | None = None,
    dof_aperture_fstop: float | None = None,
    dof_focus_dist: float | None = None,
    dof_focus_uv: list[float] | None = None,
    native_dof_disabled: bool | None = None,
    fisheye_mode: Literal["off", "stereographic", "equidistant", "equisolid"] | None = None,
    fisheye_strength: float | None = None,
    fisheye_circular: bool | None = None,
    fisheye_chromatic: float | None = None,
    foliage_lod_persist: bool | None = None,
) -> dict[str, Any]:
    """Configures 35mm focal length (12..600mm), roll, near clip, 6-blade Optical Bokeh DoF,
    native game DoF override, optical Fisheye projection, and foliage LOD persistence."""
    args: dict[str, Any] = {}
    if focal_mm is not None:
        args["focal_mm"] = float(focal_mm)
    if roll_deg is not None:
        args["roll_deg"] = float(roll_deg)
    if near_clip is not None:
        args["near_clip"] = float(near_clip)
    if optical_dof_enabled is not None:
        args["optical_dof_enabled"] = optical_dof_enabled
    if dof_aperture_fstop is not None:
        args["dof_aperture_fstop"] = float(dof_aperture_fstop)
    if dof_focus_dist is not None:
        args["dof_focus_dist"] = float(dof_focus_dist)
    if dof_focus_uv is not None and len(dof_focus_uv) >= 2:
        args["dof_focus_uv"] = [float(dof_focus_uv[0]), float(dof_focus_uv[1])]
    if native_dof_disabled is not None:
        args["native_dof_disabled"] = native_dof_disabled
    if fisheye_mode is not None:
        args["fisheye_mode"] = fisheye_mode
    if fisheye_strength is not None:
        args["fisheye_strength"] = float(fisheye_strength)
    if fisheye_circular is not None:
        args["fisheye_circular"] = fisheye_circular
    if fisheye_chromatic is not None:
        args["fisheye_chromatic"] = float(fisheye_chromatic)
    if foliage_lod_persist is not None:
        args["foliage_lod_persist"] = foliage_lod_persist
    return _call("set_optics", args)


@mcp.tool()
def list_luts() -> dict[str, Any]:
    """Lists all installed 3D .cube LUTs (Starter, ShutterSixPLUS 40 LUTs, and User custom LUTs)."""
    return _call("list_luts")


@mcp.tool()
def set_color_and_luts(
    lut_name: str | None = None,
    lut_intensity: float | None = None,
    grain: float | None = None,
    vignette: float | None = None,
    bypass_all_shaders: bool | None = None,
) -> dict[str, Any]:
    """Applies a 3D .cube LUT (fuzzy-matched against installed LUTs; pass '' to clear),
    LUT intensity (0..1), fine film grain (0..0.25), optical vignette (0..1), or shader bypass."""
    args: dict[str, Any] = {}
    if lut_name is not None:
        if lut_name == "":
            args["lut_name"] = ""
        else:
            luts = _call("list_luts").get("luts", [])
            matched = resolve_lut_name(lut_name, luts)
            if matched is None:
                return {
                    "ok": False,
                    "error": f"No installed LUT matched '{lut_name}'. Call list_luts() to inspect available LUTs.",
                    "available_count": len(luts),
                }
            args["lut_name"] = matched
    if lut_intensity is not None:
        args["lut_intensity"] = float(lut_intensity)
    if grain is not None:
        args["grain"] = float(grain)
    if vignette is not None:
        args["vignette"] = float(vignette)
    if bypass_all_shaders is not None:
        args["bypass_all_shaders"] = bypass_all_shaders
    return _call("set_color", args)


@mcp.tool()
def set_dlss5(
    mode: Literal["off", "live", "capture_only"] | None = None,
    preset: Literal["standard", "natural", "cinematic", "portrait", "photoreal_2x", "editorial_3x", "custom"]
    | None = None,
    passes: int | None = None,
    intensity: float | None = None,
    style: Literal[0, 1, 2] | None = None,
    local_structure: float | None = None,
    local_tone: float | None = None,
    skin_structure: float | None = None,
    multipass_capture_only: bool | None = None,
    allow_standalone: bool | None = None,
) -> dict[str, Any]:
    """Controls DLSS 5 Neural Rendering (VODKA live or Standalone ReShade fallback):
    mode, community presets, pass count (1..3), intensity, style (0=Standard/1=Natural/2=Cinematic),
    and local structure/tone/skin tuning."""
    args: dict[str, Any] = {}
    if mode is not None:
        args["mode"] = mode
    if preset is not None:
        args["preset"] = preset
    if passes is not None:
        args["passes"] = int(passes)
    if intensity is not None:
        args["intensity"] = float(intensity)
    if style is not None:
        args["style"] = int(style)
    if local_structure is not None:
        args["local_structure"] = float(local_structure)
    if local_tone is not None:
        args["local_tone"] = float(local_tone)
    if skin_structure is not None:
        args["skin_structure"] = float(skin_structure)
    if multipass_capture_only is not None:
        args["multipass_capture_only"] = multipass_capture_only
    if allow_standalone is not None:
        args["allow_standalone"] = allow_standalone
    return _call("set_dlss5", args)


# =============================================================================
# 5. ATMOSPHERE, STUDIO LIGHTS, SLOTS/PATHS, ACTORS & HOTSAMPING
# =============================================================================


@mcp.tool()
def set_atmosphere(
    time_of_day_hours: float | None = None,
    clock_paused: bool | None = None,
    cycle_hours_per_second: float | None = None,
    weather: Weather | None = None,
    wetness: float | None = None,
    puddles: float | None = None,
    remove_letterbox: bool | None = None,
    release_world: bool = False,
) -> dict[str, Any]:
    """Sets GTA VI time of day (0..24h), day/night cycle speed (game hours per real second, 0..2, 0 holds the time),
    weather preset, surface wetness (0..1 or -1 to clear), puddles (0..1 or -1 to clear), cutscene letterbox removal,
    or releases control back to the game. This game build has no snow, hail or wind weather."""
    args: dict[str, Any] = {}
    if release_world:
        args["release_world"] = True
    else:
        if time_of_day_hours is not None:
            args["time_of_day_hours"] = float(time_of_day_hours)
        if clock_paused is not None:
            args["clock_paused"] = clock_paused
        if cycle_hours_per_second is not None:
            args["cycle_hours_per_second"] = float(cycle_hours_per_second)
        if weather is not None:
            args["weather"] = weather
        if wetness is not None:
            args["wetness"] = float(wetness)
        if puddles is not None:
            args["puddles"] = float(puddles)
        if remove_letterbox is not None:
            args["remove_letterbox"] = remove_letterbox
    return _call("set_atmosphere", args)


@mcp.tool()
def manage_studio_lights(
    action: Literal["list", "add", "update", "delete", "clear", "save_rig", "load_rig"] = "list",
    index: int | None = None,
    name: str | None = None,
    light_type: Literal["point", "spot"] = "point",
    attach: Literal["world", "camera", "subject"] = "subject",
    pos: list[float] | None = None,
    kelvin: float | None = None,
    rgb: list[float] | None = None,
    intensity: float | None = None,
    range_m: float | None = None,
    dir_pitch_deg: float | None = None,
    dir_yaw_deg: float | None = None,
    inner_cone_deg: float | None = None,
    outer_cone_deg: float | None = None,
    cast_shadows: bool | None = None,
    enabled: bool | None = None,
) -> dict[str, Any]:
    """Manages uncapped ShutterSix studio Point and Spot lights (key/fill/rim portrait lighting).
    intensity 0-50000: at midnight 500 = dim, 5000 = a well exposed key light, 20000 and more = hard backlight.
    cast_shadows=True: real shadows of people and objects. Without them, light goes through walls and bodies.
    When attach='subject', pos=[right_m, forward_m, up_m] is relative to the player (e.g. [1.5, 1.5, 1.2] = 45-deg key light)."""
    args: dict[str, Any] = {"action": action, "type": light_type, "attach": attach}
    if index is not None:
        args["index"] = int(index)
    if name is not None:
        args["name"] = name
    if pos is not None and len(pos) >= 3:
        args["pos"] = [float(pos[0]), float(pos[1]), float(pos[2])]
    if kelvin is not None:
        args["kelvin"] = float(kelvin)
    if rgb is not None and len(rgb) >= 3:
        args["rgb"] = [float(rgb[0]), float(rgb[1]), float(rgb[2])]
    if intensity is not None:
        args["intensity"] = float(intensity)
    if range_m is not None:
        args["range"] = float(range_m)
    if dir_pitch_deg is not None:
        args["dir_pitch_deg"] = float(dir_pitch_deg)
    if dir_yaw_deg is not None:
        args["dir_yaw_deg"] = float(dir_yaw_deg)
    if inner_cone_deg is not None:
        args["inner_cone_deg"] = float(inner_cone_deg)
    if outer_cone_deg is not None:
        args["outer_cone_deg"] = float(outer_cone_deg)
    if cast_shadows is not None:
        args["cast_shadows"] = cast_shadows
    if enabled is not None:
        args["enabled"] = enabled
    return _call("studio_lights", args)


@mcp.tool()
def manage_slots_and_paths(
    mode: Literal["slots", "paths"] = "slots",
    action: Literal["list", "save", "recall", "create", "append_node", "scrub", "play", "stop", "delete", "load"] = "list",
    slot: int = 1,
    path_index: int = 0,
    name: str | None = None,
    time_sec: float = 0.0,
    duration_sec: float = 3.0,
    loop: bool = False,
) -> dict[str, Any]:
    """Saves/recalls Camera Slots 1..5 (mode='slots') or creates/records/scrubs/plays Catmull-Rom Dolly Paths (mode='paths')."""
    if mode == "slots":
        return _call("slots", {"action": action, "slot": int(slot)})
    args: dict[str, Any] = {
        "action": action,
        "index": int(path_index),
        "time_sec": float(time_sec),
        "duration_sec": float(duration_sec),
        "loop": loop,
    }
    if name is not None:
        args["name"] = name
    return _call("dolly_path", args)


@mcp.tool()
def play_video_shot(
    mark: Literal["start", "end"] | None = None,
    shot_type: Literal[
        "free", "push_in", "pull_out", "truck_left", "truck_right", "crane_up", "crane_down",
        "orbit_left", "orbit_right", "dolly_zoom_in", "dolly_zoom_out",
    ] | None = None,
    distance_m: float | None = None,
    angle_deg: float | None = None,
    duration_sec: float | None = None,
    soft_start_and_stop: bool | None = None,
    play: bool | None = None,
    keep_as_path: bool = False,
) -> dict[str, Any]:
    """Video shot from a start to an end. Frame the start and call mark='start'. For 'free', frame the end and call mark='end'.
    The other types compute their end from distance_m (or angle_deg for the orbits). play=True starts it, False stops it."""
    args: dict[str, Any] = {"action": "shot"}
    for key, value in (
        ("mark", mark), ("type", shot_type), ("distance_m", distance_m), ("angle_deg", angle_deg),
        ("duration_sec", duration_sec), ("ease", soft_start_and_stop), ("play", play),
    ):
        if value is not None:
            args[key] = value
    if keep_as_path:
        args["keep"] = True
    return _call("dolly_path", args)


@mcp.tool()
def manage_scenes(
    action: Literal["list", "save", "load", "load_studio", "delete", "stage"] = "list",
    name: str = "Scene",
    index: int = 0,
    here: bool = True,
    situation: Literal["duo_selfie", "photo_shoot", "beach_day", "street_crew", "club_night", "police_stop"] | None = None,
) -> dict[str, Any]:
    """Saves and loads whole scenes: camera, time, weather, headlights, filter, LUT, lens, lights, pose, expression, face marks, hand items and cast.
    load with here=True rebuilds the scene around the character, here=False at the place where it was saved.
    load_studio takes only the walls and the lights of the scene and puts them around the character: a studio to use again.
    action='stage' sets up a ready-made situation around the character. It replaces the current cast and lights."""
    args: dict[str, Any] = {"action": action, "name": name, "index": int(index), "here": here}
    if situation is not None:
        args["situation"] = situation
    return _call("scenes", args)


@mcp.tool()
def direct_cast(
    actor: int = -1,
    pose: str | None = None,
    face: str | None = None,
    marks: list[str] | None = None,
    right_hand: str | None = None,
    left_hand: str | None = None,
    turn_to_camera: bool = False,
    look_at_camera: bool | None = None,
    move_right_m: float = 0.0,
    move_away_m: float = 0.0,
    turn_deg: float = 0.0,
    add_ped: str | None = None,
    add_ped_model: str | None = None,
    at_camera: bool = True,
    remove: bool = False,
    clear_cast: bool = False,
    show_catalog: bool = False,
) -> dict[str, Any]:
    """Poses, facial expressions and extra people (8 at most). actor=-1 is the player character, 0.. a member of `cast`.
    show_catalog=True returns every pose, face, mark, hand item and ped model name; 'none' stops a pose or an expression.
    marks puts wounds and dirt of the game on the face, several at once (["black_eye", "mud"]). It is the whole set: [] cleans.
    right_hand and left_hand hold a weapon of the game, for the picture only ("pistol", "bat"); "none" empties the hand.
    A long gun (shotgun_pump, shotgun_double, carbine, rifle_short) takes both hands: give it alone. Poses with weapons are in beta. The actions point the guns:
    side dive to the right of the person, wide dive to the left, the others in front. Two pistols: one stretched arm for each.
    Poses dive_side, dive_wide, dive_forward, aim, aim_one_hand, aim_kneel, slide, fall, jump, startled, open_arms and point
    are one moment of a movement, held still. Side dive with two pistols: pose="dive_side", right_hand="pistol", left_hand="pistol".
    add_ped_model adds any person of the game by the name of the model ("s_m_x_aa_clubdj_00"), placed as add_ped.
    look_at_camera=True turns the actor's head and eyes toward the current camera position; False clears look-at.
    add_ped puts someone 2.5 m in front of the camera, or beside the character with at_camera=False.
    Moves are in metres as the camera sees them. All of it ends 10 s after FreeCam and Photo Mode are both closed."""
    args: dict[str, Any] = {"actor": int(actor)}
    if pose is not None:
        args["pose"] = pose
    if face is not None:
        args["face"] = face
    if marks is not None:
        args["marks"] = list(marks)
    if right_hand is not None:
        args["right_hand"] = right_hand
    if left_hand is not None:
        args["left_hand"] = left_hand
    if turn_to_camera:
        args["turn_to_camera"] = True
    if look_at_camera is not None:
        args["look_at_camera"] = bool(look_at_camera)
    if move_right_m or move_away_m or turn_deg:
        args["move"] = {"right_m": float(move_right_m), "away_m": float(move_away_m), "turn_deg": float(turn_deg)}
    if add_ped is not None:
        args["add_ped"] = add_ped
    if add_ped_model is not None:
        args["add_ped_model"] = add_ped_model
    if add_ped is not None or add_ped_model is not None:
        args["at_camera"] = at_camera
    if remove:
        args["remove"] = True
    if clear_cast:
        args["clear_cast"] = True
    if show_catalog:
        args["catalog"] = True
    return _call("set_actor", args)


@mcp.tool()
def manage_stage(
    action: Literal["list", "add", "update", "fit", "line_up", "move", "restore", "remove", "clear"] = "list",
    index: int | None = None,
    preset: Literal[
        "plain_wall", "led_wall", "studio_cove", "black_box", "colour_box", "tunnel", "cylinder", "dome",
        "real_box", "obsidian_box", "light_wall", "backlight", "led_rectangle", "led_square", "led_ring",
        "shadow_blinds", "shadow_window", "shadow_leaves", "light_tubes",
    ] | None = None,
    around: str | int = "character",
    width_m: float | None = None,
    depth_m: float | None = None,
    height_m: float | None = None,
    hue: float | None = None,
    saturation: float | None = None,
    brightness: float | None = None,
    light_on: bool | None = None,
    intensity: float | None = None,
    range_m: float | None = None,
    tilt_deg: float | None = None,
    enabled: bool | None = None,
    visible: bool | None = None,
    dark_world: bool | None = None,
    move_right_m: float = 0.0,
    move_away_m: float = 0.0,
    move_up_m: float = 0.0,
    turn_deg: float = 0.0,
) -> dict[str, Any]:
    """ShutterSix Stage: walls, LED walls, studio coves, hollow volumes and lamps around a subject (8 at most).
    Real objects of the game, no flicker, in cutscenes too:
      black_box: absolute black room (2 to 15 m) that no lamp can light. It blocks the sun, the sky and the street lights, so
        only the lights inside count (backlight, manage_studio_lights). From outside a closed room or volume, faces facing away
        hide so you see inside. obsidian_box is the same.
      real_box: the same room in concrete. led_wall: a matrix of LEDs. light_wall: one even sheet of light.
        By day the sun washes these two out: brightness 1.0, or dark_world on.
      led_rectangle (round LEDs, 2:1), led_square (even sheet), led_ring (circles of round LEDs): one panel behind the head.
        width_m 0.2 to 4, height_m = height of its middle. Each kind has its own colour, shared by all its panels.
        light_on adds the lamp that lights the scene: the panel alone barely does.
      light_tubes: four fluorescent tubes in a frame, placed as the LED panels. They light the scene and make real shadows.
        Each one has its own hue, saturation and intensity. width_m (always 1.33), brightness and range_m do nothing here.
      shadow_blinds, shadow_window, shadow_leaves: an object that cuts a beam into shadows on the face (cucoloris), with its own
        lamp behind it. width_m 0.2 to 8, depth_m = from the object to the lamp, height_m = its middle, tilt_deg -90 to 90.
        line_up makes its light come from where the camera is: frame the light, line_up, then go back to the picture.
        light_on=False keeps the object only, for your own lamps (manage_studio_lights with cast_shadows=True).
      backlight: two lamps behind and above the subject, nothing in the picture but their light (silhouettes, rim light).
      plain_wall, studio_cove, colour_box, tunnel, cylinder, dome: walls and volumes made of sheets of light in the game.
        All light sheets (plain_wall, light_wall, studio_cove, colour_box, tunnel, cylinder, dome) take the colour and
        brightness of the first one in the list.
    add places a preset around 'character', 'vehicle' or a cast number and gives it a size. fit does it again, line_up puts the
    element in front of the camera, move works as the camera sees it, restore gives back the values of the preset.
    update changes the element `index`: size, hue 0-360, saturation and brightness 0-1, light_on, intensity, range_m 1-50.
    intensity 0-50000: at midnight 500 = dim, 5000 = lights a face, 20000 and more = hard backlight.
    In a cutscene, 'character' is the person nearest to the middle of the picture.
    update also sets visible (whole stage) and dark_world (midnight while the stage is on screen; the real hour comes back).
    Adding a closed volume (black_box, real_box, colour_box, cylinder, dome) turns dark_world on; deleting the last closed
    volume turns dark_world off.
    The stage shows only while FreeCam or native Photo Mode is open."""
    args: dict[str, Any] = {"action": action}
    if action in ("add", "fit", "line_up"):
        args["around"] = around
    if action == "move":
        args.update(right_m=float(move_right_m), away_m=float(move_away_m), up_m=float(move_up_m), turn_deg=float(turn_deg))
    for key, value in (
        ("index", index), ("preset", preset), ("width_m", width_m), ("depth_m", depth_m), ("height_m", height_m),
        ("hue", hue), ("saturation", saturation), ("brightness", brightness), ("light_on", light_on),
        ("intensity", intensity), ("range_m", range_m), ("tilt_deg", tilt_deg), ("enabled", enabled), ("visible", visible),
        ("dark_world", dark_world),
    ):
        if value is not None:
            args[key] = value
    return _call("stage", args)


@mcp.tool()
def set_actor_and_hotsampling(
    player_visible: bool | None = None,
    player_invincible: bool | None = None,
    freeze_npcs: bool | None = None,
    nudge_player_xyz_heading: list[float] | None = None,
    teleport_player_to_camera: bool = False,
    hotsample_preset: Literal["4:5", "2:3", "1:1", "21:9", "4k", "6k", "8k"] | None = None,
    hotsample_width: int | None = None,
    hotsample_height: int | None = None,
    restore_native_resolution: bool = False,
    headlights: Literal["game", "on", "off"] | None = None,
) -> dict[str, Any]:
    """Controls actor visibility/invulnerability/NPC freeze/repositioning AND dynamic borderless Hotsampling.
    headlights: of the vehicle in the middle of the picture, else the player's own or last one. 'on' and 'off' force
    them, 'game' gives them back."""
    out: dict[str, Any] = {}
    actor_args: dict[str, Any] = {}
    if player_visible is not None:
        actor_args["player_visible"] = player_visible
    if player_invincible is not None:
        actor_args["player_invincible"] = player_invincible
    if freeze_npcs is not None:
        actor_args["freeze_npcs"] = freeze_npcs
    if headlights is not None:
        actor_args["headlights"] = headlights
    if nudge_player_xyz_heading is not None and len(nudge_player_xyz_heading) >= 4:
        actor_args["nudge_player"] = {
            "dx": float(nudge_player_xyz_heading[0]),
            "dy": float(nudge_player_xyz_heading[1]),
            "dz": float(nudge_player_xyz_heading[2]),
            "d_heading_deg": float(nudge_player_xyz_heading[3]),
        }
    if teleport_player_to_camera:
        actor_args["teleport_player_here"] = True
    if actor_args:
        out["actor"] = _call("set_actor", actor_args)

    if restore_native_resolution:
        out["hotsampling"] = _call("set_hotsampling", {"restore_native": True})
    elif hotsample_preset is not None:
        out["hotsampling"] = _call("set_hotsampling", {"preset": hotsample_preset})
    elif hotsample_width is not None and hotsample_height is not None:
        out["hotsampling"] = _call("set_hotsampling", {"width": int(hotsample_width), "height": int(hotsample_height)})
    return out


# =============================================================================
# 6. RAW MULTI-PASS CAPTURE
# =============================================================================


@mcp.tool()
def capture_raw(
    exr: bool = True,
    tiff: bool = False,
    png: bool = True,
    depth: bool = True,
    mask_target: Literal["none", "player", "vehicle", "npcs"] = "none",
    dual_nr: bool = False,
    json_sidecar: bool = True,
) -> dict[str, Any]:
    """Triggers a full ShutterSix multi-pass RAW capture bundle (16-bit FP16 Linear EXR, optional 16-bit TIFF,
    lossless PNG, 16-bit Depth TIFF, 2-frame differential Cutout Mask PNG, Dual NR, and JSON sidecar).
    Returns the exact output folder and every written file path."""
    return _call(
        "capture_raw",
        {
            "exr": exr,
            "tiff": tiff,
            "png": png,
            "depth": depth,
            "mask": mask_target != "none",
            "mask_target": mask_target,
            "dual_nr": dual_nr,
            "json": json_sidecar,
            "settle_ms": 120,
            "timeout_ms": 18000,
        },
    )


# =============================================================================
# 7. MCP RESOURCES & GUIDED PROMPTS (FOR SMALL MODELS & DIAGNOSTICS)
# =============================================================================


@mcp.resource("shuttersix://state")
def resource_state() -> str:
    """Live JSON snapshot of GTA VI camera, Native Photo Mode, optics, LUT, DLSS 5 NR, and atmosphere."""
    return json.dumps(_call("get_state"), indent=2)


@mcp.resource("shuttersix://luts")
def resource_luts() -> str:
    """Installed 3D .cube LUT catalog (Starter, ShutterSixPLUS, User)."""
    return json.dumps(_call("list_luts"), indent=2)


@mcp.resource("shuttersix://presets")
def resource_presets() -> str:
    """Compact cheat-sheet of all shoot_photo preset values for small models."""
    return json.dumps(preset_cheatsheet(), indent=2)


@mcp.resource("shuttersix://diagnostics")
def resource_diagnostics() -> str:
    """Tail of ShutterSix.log for quick troubleshooting."""
    local_app = os.environ.get("LOCALAPPDATA", "")
    log_path = Path(local_app) / "ShutterSix" / "ShutterSix.log"
    return _read_tail(log_path, max_lines=100)


@mcp.prompt()
def take_portrait(vibe: str = "golden hour cinematic", aspect: str = "4:5") -> str:
    """Guided prompt to shoot a sharp 85mm portrait with autofocus bokeh and RAW capture."""
    return (
        f"Use `shoot_photo` to take an 85mm portrait in GTA VI with vibe '{vibe}' and aspect '{aspect}'. "
        "Choose the closest `mood`, set `shot_type='portrait'`, `bokeh='portrait'` (or `'creamy'` for heavy blur), "
        "`autofocus=True`, `freeze_time=True`, and `capture=False` first so you can inspect with `preview_frame()`. "
        "Once framing and focus look great, call `capture_raw()` and report the saved file paths."
    )


@mcp.prompt()
def cinematic_wide(scene_mood: str = "neon night rain") -> str:
    """Guided prompt to shoot a 21:9 anamorphic cinematic wide shot."""
    return (
        f"Use `shoot_photo` with `shot_type='wide_cinematic'`, `aspect='21:9'`, `composition='rule_of_thirds_left'`, "
        f"matching `mood` for '{scene_mood}', `bokeh='subtle'`, and `dlss5='photoreal_2x'`. "
        "Preview with `preview_frame()`, refine with `move_camera()` if needed, then save via `capture_raw()`."
    )


@mcp.prompt()
def editorial_instagram_4x5(subject_focus: str = "luxury street fashion") -> str:
    """Guided prompt for a vertical 4:5 editorial portrait with cutout mask."""
    return (
        f"Shoot a vertical 4:5 editorial photo in GTA VI for '{subject_focus}' using `shoot_photo` with "
        "`aspect='4:5'`, `shot_type='full_body'`, `angle='low_heroic'`, `mood='luxury_editorial'`, "
        "`bokeh='portrait'`, `cutout_mask='player'`, and `capture=True`."
    )


@mcp.prompt()
def car_hero_shot(time_vibe: str = "sunset miami") -> str:
    """Guided prompt for a low-angle automotive hero shot with reflections."""
    return (
        f"Shoot an automotive hero photo in GTA VI with vibe '{time_vibe}' using `shoot_photo`: "
        "`shot_type='car_hero'`, `angle='low_heroic'`, `mood='sunset_miami'`, `bokeh='subtle'`, "
        "`dlss5='cinematic'`, `cutout_mask='vehicle'`, `capture=True`."
    )


def _start_heartbeat_thread() -> None:
    """Keeps ShutterSix's in-game Telemetry Strip ('MCP: CONNECTED') live while an AI client runs ShutterSIX MCP."""

    def _worker() -> None:
        while True:
            try:
                _client.call("ping", {})
            except Exception:
                pass
            time.sleep(20.0)

    t = threading.Thread(target=_worker, name="shuttersix-mcp-heartbeat", daemon=True)
    t.start()


def main() -> None:
    _start_heartbeat_thread()
    mcp.run(transport="stdio")


if __name__ == "__main__":
    main()
