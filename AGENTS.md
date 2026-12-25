# ShutterSix — Project Rules

## Keep the User Guide Up to Date (Mandatory)

After **every** notable change to ShutterSix, review and update **`docs/GUIDE.html`** before finishing or packaging a release.

Specifically, update `docs/GUIDE.html` whenever a change affects:
- Controls, hotkeys, or gamepad bindings (table in section `02`, workflow in section `04`, migration note in section `07`).
- Drawer tabs, sliders, presets, or toasts (`Camera`, `Studio`, `People`, `World`, `Motion`, `Look`, `Capture`, `Keys` in section `05`).
- Capture formats, depth/mask pipeline, LUTs, or DLSS 5 Neural Rendering behavior (sections `05` and `06`).
- Native Photo Mode behavior, runtime handoff, installer options, `ShutterSix.ini` sections, or version number (sections `01`, `03`, `07`, header & footer).

When the change is user-facing or alters a headline feature/control, also keep `README.md`, `README.fr.md`, `docs/index.html`, and `CHANGELOG.md` aligned before running `package_release.ps1` (which bundles `docs/GUIDE.html` into the Windows installer).

## Watermark All Showcase Captures Automatically (Mandatory)

Whenever taking or exporting showcase/illustration captures for ShutterSix (for `docs/media/`, `README.md`, `docs/GUIDE.html`, GitHub, or release notes), **always** apply the official bottom-left ShutterSix logo + **Bebas Neue** `SHUTTERSIX` watermark automatically using:

```powershell
python tools\watermark_capture.py <input.png> <output.jpg> --max-width 1600 --quality 90
```

Assets used by the watermark script: `assets/logo.png` and `assets/fonts/BebasNeue-Regular.ttf`.
