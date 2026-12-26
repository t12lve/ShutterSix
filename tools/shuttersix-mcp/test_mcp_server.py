# SPDX-License-Identifier: GPL-3.0-or-later
"""Automated unit & Win32 Named Pipe integration tests for ShutterSIX MCP server."""

from __future__ import annotations

import asyncio
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))

import presets
import server
from shuttersix_pipe import ShutterSixPipeClient, ShutterSixPipeError


class FakePipeClient:
    """In-memory recorder simulating ShutterSix.asi Named Pipe responses."""

    def __init__(self, temp_dir: Path) -> None:
        self.temp_dir = temp_dir
        self.calls: list[tuple[str, dict]] = []
        self.preview_path = temp_dir / "mcp_preview.jpg"
        self.depth_path = temp_dir / "mcp_depth_grid.json"

        # Minimal valid JPEG SOI + EOI payload
        self.preview_path.write_bytes(b"\xff\xd8\xff\xe0\x00\x10JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00\xff\xd9")

        # 64x36 linear depth grid: background 0.85, center subject patch 0.012
        gw, gh = 64, 36
        grid = [0.85] * (gw * gh)
        for y in range(10, 26):
            for x in range(16, 48):
                grid[y * gw + x] = 0.012
        self.depth_path.write_text(
            json.dumps(
                {
                    "available": True,
                    "source_width": 3840,
                    "source_height": 2160,
                    "grid_width": gw,
                    "grid_height": gh,
                    "min": 0.012,
                    "max": 0.85,
                    "center": 0.012,
                    "zones_3x3": {"center": 0.012, "top_left": 0.85},
                    "grid": grid,
                }
            ),
            encoding="utf-8",
        )

    def call(self, cmd: str, args: dict | None = None) -> dict:
        args = dict(args or {})
        self.calls.append((cmd, args))
        if cmd == "list_luts":
            return {
                "active_lut": "",
                "count": 4,
                "luts": [
                    {"name": "Kodak_2383_Clean", "category": "Starter", "size": 33},
                    {"name": "Portra_Neutral", "category": "Starter", "size": 33},
                    {"name": "Noir_HighContrast", "category": "Starter", "size": 33},
                    {"name": "4E_Miami_Sunset_Pro", "category": "ShutterSixPLUS", "size": 33},
                ],
            }
        if cmd == "request_preview":
            return {
                "ok": True,
                "timed_out": False,
                "preview_path": str(self.preview_path),
                "depth_grid_path": str(self.depth_path),
                "depth_available": True,
                "pipe_active": True,
            }
        if cmd == "frame_subject":
            return {
                "target_mode": "player",
                "computed_pose": {"pos": [1.0, 2.0, 3.0], "pitch": -4.0, "yaw": 145.0, "focal_mm": args.get("focal_mm", 85.0)},
                "camera": {"active": True, "cam_type": "PHOTO_MODE"},
            }
        if cmd == "capture_raw":
            return {
                "ok": True,
                "shot_number": 42,
                "base_name": "shot_0042",
                "directory": str(self.temp_dir),
                "files_written": ["shot_0042.exr", "shot_0042.png", "shot_0042_depth.tif", "shot_0042.json"],
                "missing": [],
            }
        if cmd == "get_state":
            return {
                "version": "0.5.0",
                "pipe_active": True,
                "depth_available": True,
                "data_dir": str(self.temp_dir),
                "camera": {"active": True, "cam_type": "PHOTO_MODE", "photo_mode_live": True},
            }
        return {"ok": True}


class TestShutterSixMcp(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="s6_mcp_test_")
        self.tmp_dir = Path(self._tmp.name)
        self.fake = FakePipeClient(self.tmp_dir)
        server.set_pipe_client(self.fake)  # type: ignore[arg-type]

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_presets_and_fuzzy_lut_matching(self) -> None:
        luts = self.fake.call("list_luts")["luts"]
        self.assertEqual(presets.resolve_lut_name("kodak", luts), "Kodak_2383_Clean")
        self.assertEqual(presets.resolve_lut_name("miami sunset", luts), "4E_Miami_Sunset_Pro")
        self.assertEqual(presets.resolve_lut_name("", luts), "")
        self.assertIsNone(presets.resolve_lut_name("nonexistent_xyz", luts))

        picked = presets.pick_best_mood_lut(["Miami", "Kodak_2383_Clean"], luts)
        self.assertEqual(picked, "4E_Miami_Sunset_Pro")

        sheet = presets.preset_cheatsheet()
        self.assertIn("portrait", sheet["shot_types"])
        self.assertIn("golden_hour", sheet["moods"])
        self.assertIn("photoreal_2x", sheet["dlss5"])

    def test_weather_names_match_the_bridge(self) -> None:
        header = Path(__file__).resolve().parents[2] / "src" / "world" / "time_weather.h"
        in_bridge = re.findall(r'\{ "\w+",\s+"(\w+)",\s+s6::optics::PhotoJoaat32', header.read_text(encoding="utf-8"))
        self.assertEqual(presets.preset_cheatsheet()["weather"], ["game", *in_bridge])
        for name, mood in presets.MOOD_PRESETS.items():
            self.assertIn(mood.get("weather", "game"), in_bridge + ["game"], name)

    def test_set_atmosphere_runs_the_day_cycle(self) -> None:
        server.set_atmosphere(cycle_hours_per_second=0.5, weather="hurricane")
        self.assertEqual(self.fake.calls[-1], ("set_atmosphere", {"cycle_hours_per_second": 0.5, "weather": "hurricane"}))

    def test_shot_and_situation_names_match_the_bridge(self) -> None:
        src = Path(__file__).resolve().parents[2] / "src"
        shots = re.findall(r'\{ "[^"]+",\s+"(\w+)" \}', (src / "paths" / "shot_presets.h").read_text(encoding="utf-8"))
        stages = re.findall(r'\{ "[^"]+", "(\w+)", [\d.]+f', (src / "world" / "situations.h").read_text(encoding="utf-8"))
        text = Path(server.__file__).read_text(encoding="utf-8")
        for names, count in ((shots, 11), (stages, 6)):
            self.assertEqual(len(names), count)
            for name in names:
                self.assertIn(f'"{name}"', text)

    def test_headlights_go_to_the_actor_command_only_when_asked(self) -> None:
        for state in ("on", "off", "game"):
            server.set_actor_and_hotsampling(headlights=state)
            self.assertEqual(self.fake.calls[-1], ("set_actor", {"headlights": state}))
        server.set_actor_and_hotsampling(freeze_npcs=True)
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"freeze_npcs": True}))
        preset_hdr = Path(__file__).resolve().parents[2] / "src" / "world" / "scene_preset.h"
        self.assertIn('kHeadlightNames = { "game", "on", "off" }', preset_hdr.read_text(encoding="utf-8"))
        bridge = Path(__file__).resolve().parents[2] / "src" / "mcp" / "mcp_bridge.cpp"
        self.assertIn("s6::world::FindHeadlights", bridge.read_text(encoding="utf-8"))

    def test_studio_tools_send_only_what_was_asked(self) -> None:
        server.play_video_shot(mark="start", shot_type="orbit_left", angle_deg=90.0, play=True)
        self.assertEqual(
            self.fake.calls[-1],
            ("dolly_path", {"action": "shot", "mark": "start", "type": "orbit_left", "angle_deg": 90.0, "play": True}),
        )
        server.play_video_shot(play=False)
        self.assertEqual(self.fake.calls[-1], ("dolly_path", {"action": "shot", "play": False}))
        server.manage_scenes(action="stage", situation="club_night")
        cmd, args = self.fake.calls[-1]
        self.assertEqual((cmd, args["action"], args["situation"]), ("scenes", "stage", "club_night"))
        server.direct_cast(add_ped="dj", at_camera=False)
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"actor": -1, "add_ped": "dj", "at_camera": False}))
        server.direct_cast(actor=2, pose="phone", face="smile", move_right_m=0.5)
        self.assertEqual(
            self.fake.calls[-1],
            ("set_actor", {"actor": 2, "pose": "phone", "face": "smile",
                           "move": {"right_m": 0.5, "away_m": 0.0, "turn_deg": 0.0}}),
        )
        server.direct_cast(actor=1, marks=["black_eye", "mud"])
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"actor": 1, "marks": ["black_eye", "mud"]}))
        server.direct_cast(pose="dive_side", right_hand="pistol", left_hand="pistol")
        self.assertEqual(
            self.fake.calls[-1],
            ("set_actor", {"actor": -1, "pose": "dive_side", "right_hand": "pistol", "left_hand": "pistol"}),
        )
        server.direct_cast(add_ped_model="s_m_x_aa_clubdj_00")
        self.assertEqual(
            self.fake.calls[-1],
            ("set_actor", {"actor": -1, "add_ped_model": "s_m_x_aa_clubdj_00", "at_camera": True}),
        )
        server.direct_cast(marks=[])  # an empty list cleans the face
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"actor": -1, "marks": []}))
        server.direct_cast(actor=-1, look_at_camera=True)
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"actor": -1, "look_at_camera": True}))
        server.direct_cast(actor=0, look_at_camera=False)
        self.assertEqual(self.fake.calls[-1], ("set_actor", {"actor": 0, "look_at_camera": False}))
        server.manage_stage(action="add", preset="black_box", around="vehicle")
        self.assertEqual(self.fake.calls[-1], ("stage", {"action": "add", "around": "vehicle", "preset": "black_box"}))
        server.manage_stage(action="update", index=0, light_on=False, intensity=0.0)
        self.assertEqual(
            self.fake.calls[-1], ("stage", {"action": "update", "index": 0, "light_on": False, "intensity": 0.0})
        )

    def test_depth_grid_sampling(self) -> None:
        center = presets.sample_depth_grid(self.fake.depth_path, 0.5, 0.5)
        self.assertTrue(center["available"])
        self.assertAlmostEqual(center["depth"], 0.012, places=4)

        corner = presets.sample_depth_grid(self.fake.depth_path, 0.02, 0.02)
        self.assertTrue(corner["available"])
        self.assertAlmostEqual(corner["depth"], 0.85, places=4)

        # Smart subject autofocus locks onto the foreground patch even when focus_u sits near its edge
        af = presets.sample_subject_autofocus(self.fake.depth_path, 0.23, 0.35)
        self.assertTrue(af["available"])
        self.assertAlmostEqual(af["depth"], 0.012, places=4)

    def test_shoot_photo_one_call_studio_macro(self) -> None:
        res = server.shoot_photo(
            shot_type="portrait",
            angle="low_heroic",
            composition="rule_of_thirds_left",
            mood="sunset_miami",
            bokeh="creamy",
            dlss5="photoreal_2x",
            aspect="4:5",
            cutout_mask="player",
            freeze_time=True,
            autofocus=True,
            capture=True,
        )
        self.assertTrue(res["ok"])
        self.assertEqual(res["applied"]["autofocus"]["focus_dist"], 0.012)
        self.assertEqual(res["applied"]["color"]["lut_name"], "4E_Miami_Sunset_Pro")
        self.assertEqual(res["applied"]["bokeh"]["dof_aperture_fstop"], 1.4)
        self.assertEqual(res["capture"]["shot_number"], 42)

        cmds = [c for c, _ in self.fake.calls]
        self.assertIn("set_mode", cmds)
        self.assertIn("set_hotsampling", cmds)
        self.assertIn("frame_subject", cmds)
        self.assertIn("set_atmosphere", cmds)
        self.assertIn("set_color", cmds)
        self.assertIn("set_dlss5", cmds)
        self.assertIn("request_preview", cmds)
        self.assertIn("capture_raw", cmds)

        # Verify autofocus ran before final capture and soft pause was used
        self.assertLess(cmds.index("request_preview"), cmds.index("capture_raw"))
        set_mode_args = dict(self.fake.calls[cmds.index("set_mode")][1])
        self.assertIs(set_mode_args.get("hard_pause"), False)

    def test_preview_frame_and_sample_depth_apply(self) -> None:
        img = server.preview_frame(settle_ms=10)
        self.assertTrue(img.data.startswith(b"\xff\xd8\xff"))

        d = server.sample_depth(zone="center", apply_focus=True, f_stop=2.0)
        self.assertTrue(d["available"])
        self.assertTrue(d["focus_applied"])
        self.assertAlmostEqual(d["depth"], 0.012, places=4)

    def test_fastmcp_registry_tools_resources_prompts(self) -> None:
        async def inspect() -> tuple[list[str], list[str], list[str]]:
            tools = [t.name for t in await server.mcp.list_tools()]
            resources = [str(r.uri) for r in await server.mcp.list_resources()]
            prompts = [p.name for p in await server.mcp.list_prompts()]
            return tools, resources, prompts

        tools, resources, prompt_names = asyncio.run(inspect())
        self.assertGreaterEqual(len(tools), 16)
        self.assertIn("shoot_photo", tools)
        self.assertIn("preview_frame", tools)
        self.assertIn("sample_depth", tools)
        self.assertIn("capture_raw", tools)
        self.assertIn("set_dlss5", tools)
        self.assertIn("shuttersix://presets", resources)
        self.assertIn("shuttersix://state", resources)
        self.assertIn("take_portrait", prompt_names)

    @unittest.skipUnless(sys.platform == "win32", "Win32 Named Pipe integration test runs on Windows")
    def test_real_win32_named_pipe_roundtrip_and_missing_pipe_error(self) -> None:
        # 1. Non-existent pipe gives actionable user instructions
        missing_client = ShutterSixPipeClient(pipe_name=rf"\\.\pipe\ShutterSix_NoSuchPipe_{os.getpid()}", connect_timeout_ms=250)
        with self.assertRaises(ShutterSixPipeError) as ctx:
            missing_client.call("ping")
        self.assertIn("Local MCP Bridge", str(ctx.exception))

        # 2. Spin up a real local-only Windows Named Pipe server and test real ctypes round-trip
        pipe_name = rf"\\.\pipe\ShutterSix_MCP_Test_{os.getpid()}"
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.CreateNamedPipeW.argtypes = [
            wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
            wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
        ]
        k32.CreateNamedPipeW.restype = wintypes.HANDLE
        k32.ConnectNamedPipe.argtypes = [wintypes.HANDLE, wintypes.LPVOID]
        k32.ConnectNamedPipe.restype = wintypes.BOOL
        k32.ReadFile.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
        k32.ReadFile.restype = wintypes.BOOL
        k32.WriteFile.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
        k32.WriteFile.restype = wintypes.BOOL
        k32.FlushFileBuffers.argtypes = [wintypes.HANDLE]
        k32.FlushFileBuffers.restype = wintypes.BOOL
        k32.DisconnectNamedPipe.argtypes = [wintypes.HANDLE]
        k32.CloseHandle.argtypes = [wintypes.HANDLE]

        PIPE_ACCESS_DUPLEX = 0x00000003
        PIPE_TYPE_BYTE = 0x00000000
        PIPE_REJECT_REMOTE_CLIENTS = 0x00000008
        ready = threading.Event()
        server_error: list[str] = []

        def pipe_worker() -> None:
            h = k32.CreateNamedPipeW(
                pipe_name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS,
                1, 4096, 4096, 0, None,
            )
            if h == ctypes.c_void_p(-1).value:
                server_error.append(f"CreateNamedPipeW failed: {ctypes.get_last_error()}")
                ready.set()
                return
            ready.set()
            try:
                k32.ConnectNamedPipe(h, None)
                buf = ctypes.create_string_buffer(4096)
                got = wintypes.DWORD(0)
                k32.ReadFile(h, buf, 4096, ctypes.byref(got), None)
                req = json.loads(buf.raw[: got.value].decode("utf-8").strip())
                reply = (json.dumps({"id": req["id"], "ok": True, "data": {"echo_cmd": req["cmd"], "version": "0.5.0"}}) + "\n").encode("utf-8")
                written = wintypes.DWORD(0)
                k32.WriteFile(h, reply, len(reply), ctypes.byref(written), None)
                k32.FlushFileBuffers(h)
                k32.DisconnectNamedPipe(h)
            finally:
                k32.CloseHandle(h)

        t = threading.Thread(target=pipe_worker, daemon=True)
        t.start()
        ready.wait(timeout=2.0)
        self.assertFalse(server_error, f"Named pipe server error: {server_error}")

        real_client = ShutterSixPipeClient(pipe_name=pipe_name, connect_timeout_ms=2000)
        reply = real_client.call("ping", {"hello": "world"})
        t.join(timeout=2.0)
        self.assertEqual(reply["echo_cmd"], "ping")
        self.assertEqual(reply["version"], "0.5.0")


if __name__ == "__main__":
    unittest.main(verbosity=2)
