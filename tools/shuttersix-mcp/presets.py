# SPDX-License-Identifier: GPL-3.0-or-later
"""Curated photography presets, fuzzy LUT resolver, and depth-grid autofocus for ShutterSIX MCP.

Designed so small and fast models (Mistral, DeepSeek Flash, Llama, Qwen) can compose
pro-grade GTA VI shots using clear photography terms instead of raw 3D math or depth scalars.
"""

from __future__ import annotations

from dataclasses import dataclass
import json
from pathlib import Path
from typing import Any, Literal, get_args

# Same names as src/world/time_weather.h: the bridge refuses any other weather.
Weather = Literal[
    "game", "sun", "rain", "thunder", "fog", "clouds", "overcast", "mist", "drizzle", "hurricane"
]


@dataclass(frozen=True)
class ShotTypeSpec:
    focal_mm: float
    distance_m: float
    height_offset_m: float
    near_clip: float = 0.05
    fisheye_mode: str = "off"
    fisheye_strength: float = 0.0
    fisheye_circular: bool = False
    fisheye_chromatic: float = 0.0
    default_elevation_deg: float = 0.0
    default_azimuth_deg: float = 25.0


SHOT_TYPES: dict[str, ShotTypeSpec] = {
    "portrait": ShotTypeSpec(focal_mm=85.0, distance_m=2.1, height_offset_m=0.58, default_elevation_deg=2.0, default_azimuth_deg=22.0),
    "closeup": ShotTypeSpec(focal_mm=135.0, distance_m=1.4, height_offset_m=0.64, near_clip=0.03, default_elevation_deg=0.0, default_azimuth_deg=15.0),
    "full_body": ShotTypeSpec(focal_mm=50.0, distance_m=4.0, height_offset_m=0.10, default_elevation_deg=0.0, default_azimuth_deg=20.0),
    "wide_cinematic": ShotTypeSpec(focal_mm=24.0, distance_m=5.5, height_offset_m=0.30, default_elevation_deg=4.0, default_azimuth_deg=35.0),
    "street": ShotTypeSpec(focal_mm=35.0, distance_m=3.6, height_offset_m=0.35, default_elevation_deg=2.0, default_azimuth_deg=30.0),
    "car_hero": ShotTypeSpec(focal_mm=35.0, distance_m=5.2, height_offset_m=-0.10, default_elevation_deg=-6.0, default_azimuth_deg=38.0),
    "over_shoulder": ShotTypeSpec(focal_mm=50.0, distance_m=1.8, height_offset_m=0.62, default_elevation_deg=3.0, default_azimuth_deg=150.0),
    "fisheye_skate": ShotTypeSpec(
        focal_mm=12.0,
        distance_m=1.6,
        height_offset_m=-0.20,
        near_clip=0.02,
        fisheye_mode="stereographic",
        fisheye_strength=0.68,
        fisheye_circular=False,
        fisheye_chromatic=0.035,
        default_elevation_deg=-22.0,
        default_azimuth_deg=25.0,
    ),
}

ANGLES: dict[str, dict[str, float]] = {
    "front": {"azimuth_deg": 0.0, "elevation_deg": 0.0, "roll_deg": 0.0},
    "three_quarter_right": {"azimuth_deg": 35.0, "elevation_deg": 3.0, "roll_deg": 0.0},
    "three_quarter_left": {"azimuth_deg": -35.0, "elevation_deg": 3.0, "roll_deg": 0.0},
    "profile_right": {"azimuth_deg": 90.0, "elevation_deg": 0.0, "roll_deg": 0.0},
    "profile_left": {"azimuth_deg": -90.0, "elevation_deg": 0.0, "roll_deg": 0.0},
    "low_heroic": {"azimuth_deg": 24.0, "elevation_deg": -16.0, "roll_deg": 0.0},
    "high_angle": {"azimuth_deg": 28.0, "elevation_deg": 26.0, "roll_deg": 0.0},
    "back": {"azimuth_deg": 180.0, "elevation_deg": 4.0, "roll_deg": 0.0},
    "dutch_left": {"azimuth_deg": 25.0, "elevation_deg": -4.0, "roll_deg": -11.0},
    "dutch_right": {"azimuth_deg": -25.0, "elevation_deg": -4.0, "roll_deg": 11.0},
}

COMPOSITIONS: dict[str, dict[str, float]] = {
    "center": {"rule_of_thirds_x": 0.0, "rule_of_thirds_y": 0.0, "focus_u": 0.50, "focus_v": 0.48},
    "rule_of_thirds_left": {"rule_of_thirds_x": -0.333, "rule_of_thirds_y": 0.08, "focus_u": 0.34, "focus_v": 0.45},
    "rule_of_thirds_right": {"rule_of_thirds_x": 0.333, "rule_of_thirds_y": 0.08, "focus_u": 0.66, "focus_v": 0.45},
    "headroom_cinematic": {"rule_of_thirds_x": 0.0, "rule_of_thirds_y": 0.14, "focus_u": 0.50, "focus_v": 0.43},
}

BOKEH_PRESETS: dict[str, dict[str, Any]] = {
    "off": {"optical_dof_enabled": False},
    "subtle": {"optical_dof_enabled": True, "dof_aperture_fstop": 5.6},
    "portrait": {"optical_dof_enabled": True, "dof_aperture_fstop": 2.8},
    "creamy": {"optical_dof_enabled": True, "dof_aperture_fstop": 1.4},
}

MOOD_PRESETS: dict[str, dict[str, Any]] = {
    "clean_neutral": {
        "lut_candidates": ["Portra_Neutral", "Kodak_2383_Clean"],
        "lut_intensity": 0.65,
        "grain": 0.015,
        "vignette": 0.12,
    },
    "golden_hour": {
        "time_of_day_hours": 17.5,
        "weather": "sun",
        "lut_candidates": ["Warm_Golden_Hour_1", "Kodak_2383_Clean", "Golden", "Warm", "Portra_Neutral"],
        "lut_intensity": 0.85,
        "grain": 0.025,
        "vignette": 0.20,
    },
    "sunset_miami": {
        "time_of_day_hours": 17.75,
        "weather": "sun",
        "wetness": 0.25,
        "puddles": 0.20,
        "lut_candidates": ["Vice_Sunset_Hues", "Miami", "Vice_Sunkissed", "Sunset", "Kodak_2383_Clean"],
        "lut_intensity": 0.90,
        "grain": 0.025,
        "vignette": 0.22,
    },
    "blue_hour": {
        "time_of_day_hours": 18.4,
        "weather": "sun",
        "wetness": 0.35,
        "puddles": 0.30,
        "lut_candidates": ["Vice_Caribbean_Nights", "Night_Neon_Balanced", "Blue", "Teal", "Kodak_2383_Clean"],
        "lut_intensity": 0.85,
        "grain": 0.03,
        "vignette": 0.26,
    },
    "neon_night": {
        "time_of_day_hours": 22.75,
        "weather": "sun",
        "wetness": 0.65,
        "puddles": 0.55,
        "lut_candidates": ["Neon_Vibrant_Pop", "Night_Neon_Balanced", "Neon", "Night"],
        "lut_intensity": 0.90,
        "grain": 0.03,
        "vignette": 0.28,
    },
    "rainy_cyber": {
        "time_of_day_hours": 23.25,
        "weather": "rain",
        "wetness": 0.95,
        "puddles": 0.85,
        "lut_candidates": ["Neon_Teal_And_Orange", "Night_Neon_Balanced", "Neon", "Teal"],
        "lut_intensity": 0.92,
        "grain": 0.035,
        "vignette": 0.30,
    },
    "noir_bw": {
        "time_of_day_hours": 21.5,
        "weather": "fog",
        "wetness": 0.55,
        "puddles": 0.45,
        "lut_candidates": ["Noir_HighContrast", "Noir_Smart_Contrast", "Noir", "Mono"],
        "lut_intensity": 1.0,
        "grain": 0.055,
        "vignette": 0.38,
    },
    "kodak_cinema": {
        "lut_candidates": ["Kodak_2383_Clean", "Kodak", "Cinema", "Film"],
        "lut_intensity": 0.90,
        "grain": 0.03,
        "vignette": 0.22,
    },
    "vintage_film": {
        "lut_candidates": ["Gritty_Brownie_Retro", "Portra_Neutral", "Retro", "Film", "Kodak_2383_Clean"],
        "lut_intensity": 0.85,
        "grain": 0.05,
        "vignette": 0.30,
    },
    "luxury_editorial": {
        "lut_candidates": ["Luxury_Californian_Gold", "Luxury_Warm_Smooth", "Editorial_Vanilla_Pastel", "Luxury", "Portra_Neutral"],
        "lut_intensity": 0.82,
        "grain": 0.02,
        "vignette": 0.18,
    },
}

DLSS5_MODES: dict[str, dict[str, Any]] = {
    "off": {"mode": "off"},
    "natural": {"mode": "capture_only", "preset": "natural", "passes": 1},
    "cinematic": {"mode": "capture_only", "preset": "cinematic", "passes": 1},
    "portrait": {"mode": "capture_only", "preset": "portrait", "passes": 1},
    "photoreal_2x": {"mode": "capture_only", "preset": "photoreal_2x", "passes": 2},
    "editorial_3x": {"mode": "capture_only", "preset": "editorial_3x", "passes": 3},
}

ZONE_TO_UV: dict[str, tuple[float, float]] = {
    "top_left": (0.17, 0.17),
    "top_center": (0.50, 0.17),
    "top_right": (0.83, 0.17),
    "mid_left": (0.17, 0.50),
    "center": (0.50, 0.50),
    "mid_right": (0.83, 0.50),
    "bot_left": (0.17, 0.83),
    "bot_center": (0.50, 0.83),
    "bot_right": (0.83, 0.83),
}


def resolve_lut_name(query: str, available_luts: list[dict[str, Any]]) -> str | None:
    """Fuzzy-matches a requested LUT name/keyword against the installed LUT catalog."""
    q = (query or "").strip()
    if not q:
        return ""
    names = [str(item.get("name", "")) for item in available_luts if item.get("name")]
    if not names:
        return q

    ql = q.lower()
    for n in names:
        if n.lower() == ql:
            return n
    for n in names:
        if n.lower().startswith(ql):
            return n
    for n in names:
        if ql in n.lower():
            return n
    tokens = [t for t in ql.replace("_", " ").replace("-", " ").split() if len(t) >= 3]
    if tokens:
        best_name = None
        best_score = 0
        for n in names:
            nl = n.lower()
            score = sum(1 for t in tokens if t in nl)
            if score > best_score:
                best_score = score
                best_name = n
        if best_name and best_score > 0:
            return best_name
    return None


def pick_best_mood_lut(candidates: list[str], available_luts: list[dict[str, Any]]) -> str | None:
    """Returns the first candidate that matches an installed LUT, preferring exact matches."""
    for cand in candidates:
        match = resolve_lut_name(cand, available_luts)
        if match:
            return match
    return candidates[0] if candidates else None


def sample_depth_grid(depth_grid_path: str | Path, u: float, v: float, radius: int = 1) -> dict[str, Any]:
    """Reads mcp_depth_grid.json and samples a robust median depth around normalized (u, v)."""
    p = Path(depth_grid_path)
    if not p.exists():
        return {"available": False, "error": f"Depth grid not found at {p}"}
    try:
        data = json.loads(p.read_text(encoding="utf-8"))
    except Exception as exc:
        return {"available": False, "error": f"Failed to parse depth grid: {exc}"}

    if not data.get("available"):
        return {"available": False, "error": "ReShade depth buffer was not available on the last preview frame."}

    gw = int(data.get("grid_width", 0))
    gh = int(data.get("grid_height", 0))
    grid = data.get("grid", [])
    if gw <= 0 or gh <= 0 or len(grid) < gw * gh:
        return {"available": False, "error": "Depth grid payload is empty or malformed."}

    cu = min(max(float(u), 0.0), 1.0)
    cv = min(max(float(v), 0.0), 1.0)
    gx = min(gw - 1, max(0, int(round(cu * (gw - 1)))))
    gy = min(gh - 1, max(0, int(round(cv * (gh - 1)))))

    samples: list[float] = []
    for dy in range(-radius, radius + 1):
        ny = min(gh - 1, max(0, gy + dy))
        for dx in range(-radius, radius + 1):
            nx = min(gw - 1, max(0, gx + dx))
            samples.append(float(grid[ny * gw + nx]))
    samples.sort()
    median_val = samples[len(samples) // 2]

    return {
        "available": True,
        "u": round(cu, 4),
        "v": round(cv, 4),
        "depth": round(median_val, 6),
        "min": data.get("min"),
        "max": data.get("max"),
        "center": data.get("center"),
        "zones_3x3": data.get("zones_3x3", {}),
    }


def sample_subject_autofocus(depth_grid_path: str | Path, focus_u: float, focus_v: float) -> dict[str, Any]:
    """Probes a tight subject window around (focus_u, focus_v..focus_v+0.12) and locks onto
    the closest real foreground surface so autofocus never slips onto the background sky."""
    candidates: list[dict[str, Any]] = []
    for du in (-0.04, 0.0, 0.04):
        for dv in (0.0, 0.06, 0.12):
            s = sample_depth_grid(depth_grid_path, focus_u + du, focus_v + dv, radius=1)
            if s.get("available") and float(s["depth"]) > 0.002:
                candidates.append(s)
    if not candidates:
        return sample_depth_grid(depth_grid_path, focus_u, focus_v, radius=2)
    return min(candidates, key=lambda item: float(item["depth"]))


def preset_cheatsheet() -> dict[str, Any]:
    """Concise catalog exposed as shuttersix://presets for small LLMs."""
    return {
        "shot_types": {
            k: {"focal_mm": v.focal_mm, "distance_m": v.distance_m, "fisheye": v.fisheye_mode}
            for k, v in SHOT_TYPES.items()
        },
        "angles": list(ANGLES.keys()),
        "compositions": list(COMPOSITIONS.keys()),
        "moods": list(MOOD_PRESETS.keys()),
        "bokeh": list(BOKEH_PRESETS.keys()),
        "dlss5": list(DLSS5_MODES.keys()),
        "aspects": ["keep", "native", "4:5", "2:3", "1:1", "21:9", "4k"],
        "cutout_masks": ["none", "player", "vehicle", "npcs"],
        "weather": list(get_args(Weather)),
    }
