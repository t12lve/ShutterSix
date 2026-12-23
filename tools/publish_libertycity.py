#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Update an existing LibertyCity.net mod listing from a GitHub Release via the LC Agent API.

Reads the personal author key exclusively from the LIBERTYCITY_AGENT_KEY environment variable
(never printed, logged, or stored in the repository).
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request


BASE_HOST = "https://libertycity.net/agent"


def _scrub(text: str, secret: str) -> str:
    return text.replace(secret, "***") if secret else text


def _api_request(base_url: str, secret: str, path: str, payload: dict | None = None, timeout: int = 30) -> dict:
    url = f"{base_url}{path}"
    data = None
    headers = {"User-Agent": "ShutterSix-ReleaseBot/1.0", "Accept": "application/json"}
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method="POST" if payload is not None else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            raw = resp.read().decode("utf-8", errors="replace")
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"LibertyCity HTTP {exc.code} on {path}: {_scrub(body[:400], secret)}") from None
    except Exception as exc:
        raise RuntimeError(f"LibertyCity request failed on {path}: {_scrub(str(exc), secret)}") from None

    try:
        parsed = json.loads(raw)
    except json.JSONDecodeError:
        raise RuntimeError(f"LibertyCity returned non-JSON on {path}: {_scrub(raw[:200], secret)}") from None
    if not isinstance(parsed, dict):
        raise RuntimeError(f"Unexpected LibertyCity response type on {path}")
    return parsed


def build_edit_payload(current_file: dict, file_id: int, version: str, upload_id: str) -> dict:
    """Build a minimal /submit patch keeping screenshots, description markup, and permissions intact."""
    clean_ver = version.lstrip("vV")
    new_title = f"ShutterSix v{clean_ver}"
    payload: dict = {
        "file_id": file_id,
        "title": new_title,
        "archives": [{"id": upload_id, "version": clean_ver}],
        "agent": "GitHub Actions",
    }
    translations = []
    for tr in current_file.get("translations") or []:
        lang = tr.get("language")
        desc = tr.get("description")
        if lang and desc is not None:
            translations.append({"language": lang, "title": new_title, "description": desc})
    if translations:
        payload["translations"] = translations
    return payload


def already_at_version(current_file: dict, version: str) -> bool:
    clean_ver = version.lstrip("vV")
    return any((a.get("version") or "").lstrip("vV") == clean_ver for a in (current_file.get("archives") or []))


def publish(file_id: int, version: str, asset_url: str, secret: str, poll_timeout_s: int = 240) -> int:
    clean_ver = version.lstrip("vV")
    if not secret:
        print("LIBERTYCITY_AGENT_KEY is not set; skipping LibertyCity.net publish.")
        return 0
    if not asset_url.startswith("https://"):
        raise RuntimeError("Asset URL must start with https://")

    base_url = f"{BASE_HOST}/{urllib.parse.quote(secret, safe='')}"

    info = _api_request(base_url, secret, f"/file?id={file_id}")
    if not info.get("ok") or not isinstance(info.get("file"), dict):
        raise RuntimeError(f"GET /file failed: {_scrub(str(info.get('error', info)), secret)}")
    current_file = info["file"]

    if already_at_version(current_file, clean_ver):
        print(f"LibertyCity file #{file_id} is already at version {clean_ver}; skipping.")
        return 0

    print(f"Uploading {asset_url.rsplit('/', 1)[-1]} to LibertyCity.net for file #{file_id} (v{clean_ver})...")
    up = _api_request(base_url, secret, "/upload", {"url": asset_url}, timeout=60)
    if not up.get("ok") or not isinstance(up.get("upload"), dict):
        raise RuntimeError(f"POST /upload failed: {_scrub(str(up.get('error', up)), secret)}")

    upload_obj = up["upload"]
    upload_id = str(upload_obj.get("id") or "")
    if not upload_id:
        raise RuntimeError("POST /upload returned no upload id")

    deadline = time.monotonic() + poll_timeout_s
    while upload_obj.get("status") not in ("ready", "error"):
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Timed out waiting for LibertyCity upload {upload_id} (status={upload_obj.get('status')})")
        time.sleep(5)
        st = _api_request(base_url, secret, f"/upload?id={urllib.parse.quote(upload_id, safe='')}")
        if not st.get("ok") or not isinstance(st.get("upload"), dict):
            raise RuntimeError(f"GET /upload status failed: {_scrub(str(st.get('error', st)), secret)}")
        upload_obj = st["upload"]

    if upload_obj.get("status") != "ready":
        raise RuntimeError(f"LibertyCity upload failed: {_scrub(str(upload_obj.get('error', upload_obj)), secret)}")

    patch = build_edit_payload(current_file, file_id, clean_ver, upload_id)
    res = _api_request(base_url, secret, "/submit", patch, timeout=60)
    if not res.get("ok"):
        hint = res.get("hint")
        if hint:
            raise RuntimeError(f"LibertyCity moderation hint (check_id={hint.get('check_id')}): {hint.get('text')}")
        raise RuntimeError(f"POST /submit failed: {_scrub(str(res.get('error', res)), secret)}")

    print(f"LibertyCity file #{file_id} updated to v{clean_ver} (status={res.get('status')}, url={res.get('url')})")
    return 0


def _self_test() -> None:
    sample = {
        "file_id": 250926,
        "archives": [{"id": "f1", "version": "0.6.0"}],
        "translations": [{"language": "ru", "title": "ShutterSix v0.6.0", "description": "RU [b]desc[/b]"}],
    }
    assert already_at_version(sample, "v0.6.0")
    assert already_at_version(sample, "0.6.0")
    assert not already_at_version(sample, "v0.7.0")
    patch = build_edit_payload(sample, 250926, "v0.7.0", "u999")
    assert patch["file_id"] == 250926
    assert patch["title"] == "ShutterSix v0.7.0"
    assert patch["archives"] == [{"id": "u999", "version": "0.7.0"}]
    assert "description" not in patch
    assert "screenshots" not in patch
    assert patch["translations"] == [{"language": "ru", "title": "ShutterSix v0.7.0", "description": "RU [b]desc[/b]"}]
    assert _scrub("https://libertycity.net/agent/deadbeef/upload", "deadbeef") == "https://libertycity.net/agent/***/upload"
    print("publish_libertycity self-test passed.")


def main() -> int:
    parser = argparse.ArgumentParser(description="Update a LibertyCity.net mod listing from a GitHub Release.")
    parser.add_argument("--file-id", type=int, default=250926)
    parser.add_argument("--version", default="")
    parser.add_argument("--asset-url", default="")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        _self_test()
        return 0
    if not args.version or not args.asset_url:
        parser.error("--version and --asset-url are required")

    secret = os.environ.get("LIBERTYCITY_AGENT_KEY", "").strip()
    return publish(args.file_id, args.version, args.asset_url, secret)


if __name__ == "__main__":
    sys.exit(main())
