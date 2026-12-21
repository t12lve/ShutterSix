# SPDX-License-Identifier: GPL-3.0-or-later
"""Pure-stdlib Windows Named Pipe client for ShutterSix (zero pywin32 dependency).

Communicates over local-only \\.\\pipe\\ShutterSix_MCP_v1 using newline-delimited UTF-8 JSON.
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import json
import os
import sys
import threading
import time
from typing import Any

DEFAULT_PIPE_NAME = r"\\.\pipe\ShutterSix_MCP_v1"

GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
ERROR_FILE_NOT_FOUND = 2
ERROR_PIPE_BUSY = 231


class ShutterSixPipeError(RuntimeError):
    """Raised when the local ShutterSix Named Pipe is unavailable or returns an error."""


def _get_kernel32() -> ctypes.WinDLL:
    if sys.platform != "win32":
        raise ShutterSixPipeError("ShutterSIX MCP pipe client requires Windows.")
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)

    k32.CreateFileW.argtypes = [
        wintypes.LPCWSTR,
        wintypes.DWORD,
        wintypes.DWORD,
        wintypes.LPVOID,
        wintypes.DWORD,
        wintypes.DWORD,
        wintypes.HANDLE,
    ]
    k32.CreateFileW.restype = wintypes.HANDLE

    k32.WaitNamedPipeW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD]
    k32.WaitNamedPipeW.restype = wintypes.BOOL

    k32.WriteFile.argtypes = [
        wintypes.HANDLE,
        wintypes.LPCVOID,
        wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD),
        wintypes.LPVOID,
    ]
    k32.WriteFile.restype = wintypes.BOOL

    k32.ReadFile.argtypes = [
        wintypes.HANDLE,
        wintypes.LPVOID,
        wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD),
        wintypes.LPVOID,
    ]
    k32.ReadFile.restype = wintypes.BOOL

    k32.CloseHandle.argtypes = [wintypes.HANDLE]
    k32.CloseHandle.restype = wintypes.BOOL
    return k32


class ShutterSixPipeClient:
    """Thread-safe JSON request/response client for the local ShutterSix Named Pipe."""

    def __init__(self, pipe_name: str | None = None, connect_timeout_ms: int = 2500) -> None:
        self.pipe_name = pipe_name or os.environ.get("SHUTTERSIX_MCP_PIPE") or DEFAULT_PIPE_NAME
        self.connect_timeout_ms = max(200, int(connect_timeout_ms))
        self._lock = threading.Lock()
        self._next_id = 1
        self._k32: ctypes.WinDLL | None = None

    def _kernel32(self) -> ctypes.WinDLL:
        if self._k32 is None:
            self._k32 = _get_kernel32()
        return self._k32

    def _open_pipe(self) -> int:
        k32 = self._kernel32()
        deadline = time.monotonic() + (self.connect_timeout_ms / 1000.0)
        not_found_deadline = time.monotonic() + min(0.25, self.connect_timeout_ms / 1000.0)
        last_err = 0

        while True:
            handle = k32.CreateFileW(
                self.pipe_name,
                GENERIC_READ | GENERIC_WRITE,
                0,
                None,
                OPEN_EXISTING,
                0,
                None,
            )
            if handle != INVALID_HANDLE_VALUE:
                return int(handle)

            last_err = ctypes.get_last_error()
            if last_err == ERROR_PIPE_BUSY:
                remaining_ms = int(max(50.0, (deadline - time.monotonic()) * 1000.0))
                if time.monotonic() < deadline and k32.WaitNamedPipeW(self.pipe_name, remaining_ms):
                    continue
            elif last_err == ERROR_FILE_NOT_FOUND and time.monotonic() < not_found_deadline:
                # Brief retry handles single-instance pipe server turnaround between rapid back-to-back calls.
                time.sleep(0.015)
                continue
            break

        if last_err == ERROR_FILE_NOT_FOUND:
            raise ShutterSixPipeError(
                f"ShutterSIX MCP bridge is not running on {self.pipe_name}. "
                "Start GTA VI, open the ShutterSix drawer (Insert), go to the Capture tab, "
                "and tick 'Local MCP Bridge (ShutterSIX MCP - Beta)' — or set [mcp] enabled=1 in "
                "%LOCALAPPDATA%\\ShutterSix\\ShutterSix.ini."
            )
        raise ShutterSixPipeError(
            f"Failed to connect to ShutterSIX MCP bridge ({self.pipe_name}), Win32 error {last_err}."
        )

    def call(self, cmd: str, args: dict[str, Any] | None = None) -> dict[str, Any]:
        """Send one JSON command and return the parsed `data` dictionary."""
        with self._lock:
            req_id = self._next_id
            self._next_id += 1
            payload = (json.dumps({"id": req_id, "cmd": cmd, "args": args or {}}, separators=(",", ":")) + "\n").encode(
                "utf-8"
            )

            k32 = self._kernel32()
            handle = self._open_pipe()
            try:
                written = wintypes.DWORD(0)
                total = 0
                while total < len(payload):
                    chunk = payload[total:]
                    ok = k32.WriteFile(handle, chunk, len(chunk), ctypes.byref(written), None)
                    if not ok or written.value == 0:
                        err = ctypes.get_last_error()
                        raise ShutterSixPipeError(f"Pipe write failed for '{cmd}' (Win32 error {err}).")
                    total += written.value

                buf = ctypes.create_string_buffer(8192)
                chunks: list[bytes] = []
                read_bytes = wintypes.DWORD(0)
                while True:
                    ok = k32.ReadFile(handle, buf, 8192, ctypes.byref(read_bytes), None)
                    if not ok or read_bytes.value == 0:
                        break
                    data = buf.raw[: read_bytes.value]
                    chunks.append(data)
                    if b"\n" in data:
                        break
            finally:
                k32.CloseHandle(handle)

        raw = b"".join(chunks).decode("utf-8", errors="replace").strip()
        if not raw:
            raise ShutterSixPipeError(f"ShutterSix returned an empty reply for '{cmd}'.")
        first_line = raw.splitlines()[0]
        try:
            resp = json.loads(first_line)
        except json.JSONDecodeError as exc:
            raise ShutterSixPipeError(f"Invalid JSON from ShutterSix for '{cmd}': {exc}") from exc

        if not resp.get("ok", False):
            err_msg = resp.get("error") or resp.get("data", {}).get("error") or f"Command '{cmd}' failed."
            raise ShutterSixPipeError(str(err_msg))
        data_out = resp.get("data")
        return data_out if isinstance(data_out, dict) else {"value": data_out}
