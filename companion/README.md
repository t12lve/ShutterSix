# ShutterSix Companion

![The companion with the preset "Slow-motion dive" sent to the game](../docs/media/feat-companion.jpg)

A desktop app beside the game: presets, characters, poses, expressions, shots and lights for the ShutterSix mod. One click applies them. French and English.

## Use

1. Start GTA VI with ShutterSix.
2. In the game, open the ShutterSix menu, tab Capture, and tick **Local MCP Bridge**. Or write `enabled=1` in section `[mcp]` of `ShutterSix.ini`.
3. Start the app: the Windows installer of the mod puts it in the Start menu and, if you want, on the desktop. It is also a single file, `ShutterSix-Companion-v0.1.0.exe`, on the [releases page](https://github.com/t12lve/ShutterSix/releases/latest). It connects by itself.

The bridge answers one program at a time. If an assistant uses it at the same moment, the app says "Busy" and waits.

Closing the window keeps the app beside the clock (Settings changes that). The icon there opens the window, switches FreeCam, takes a photo and quits.

| Key | |
|---|---|
| `1` to `5` | Change screen |
| `Ctrl K` or `/` | Search |
| Arrows, `Enter` | Move, apply |
| `F` | Favourite |
| `S` | Shuffle the layers that are not locked |
| `Ctrl S`, `Ctrl Z` | Save, undo |

**What needs which mod.** Version 0.10 is enough for most presets. Face marks, frozen poses, things in hands and the 2264 characters that nobody tried need version 0.11. Poses with weapons are in beta. The app reads the catalogue of the mod and shows only what is there.

**macOS and Linux.** The game and the bridge are on Windows. There, the app manages and prepares presets, and says so.

## Files

`%APPDATA%\ShutterSix Companion` on Windows, `~/Library/Application Support/ShutterSix Companion` on macOS, `~/.local/share/ShutterSix Companion` on Linux:

- `library.json`: your presets, favourites and settings. `library.backup.json` is the version before.
- `companion.log`: what was sent and what the mod answered.

A library that cannot be read is kept aside under another name, never deleted. A preset is exchanged as a `.s6preset.json` file. Each value of an imported file is checked before use.

The app opens no network port and loads nothing from the network.

## Build

```
cargo build --release          # target/release/shuttersix-companion
```

Linux needs the packages listed by Tauri (WebKitGTK 4.1, libayatana-appindicator).

## Check

```
cargo test -p s6-core          # protocol, presets, library, with a pretend mod
node --test tests/mix.test.mjs # layers, locks, shuffle
node tests/ui.smoke.mjs        # the interface in Edge or Chrome, with a pretend game
python tests/program.py target # Windows, after a release build: the real window, tray, second start, with a pretend mod
```

The page also runs in a plain browser: serve `ui/` and open `?mock=connected`, `offline`, `busy` or `old` (a 0.10 mod), with `&lang=fr` or `en`.

To try the program without the game:

```powershell
cargo run -p s6-core --example fake_mod -- \\.\pipe\my_test     # in one terminal
$env:SHUTTERSIX_MCP_PIPE = '\\.\pipe\my_test'                    # in another one
$env:S6_COMPANION_DATA_DIR = "$PWD\try"
target\release\shuttersix-companion.exe
```

## Where things are

| | |
|---|---|
| `core/` | Rust, no window: pipe, order of the commands, checks, library |
| `app/` | Window, tray, single instance (Tauri 2) |
| `ui/` | The page: plain HTML, CSS and JavaScript. `ui/data/` holds presets, poses and names |

Third-party work: [THIRD-PARTY.txt](THIRD-PARTY.txt). Design choices: [DESIGN.md](DESIGN.md).
