# ShutterSix — Project Rules

## Session Workflow — Graphify & Ponytail (Mandatory)

- **Graphify first (`.agents/rules/graphify.md`)**: Before grepping or reading raw source files for architecture/symbol lookups, query the project knowledge graph in `graphify-out/` (`graphify def`, `graphify callers`, `graphify query`, `graphify-out/wiki/index.md`, or the `shuttersix-graphify` MCP tools). After modifying code files, run `graphify update .` (or rely on the installed Git hooks).
- **Ponytail discipline (`.agents/rules/ponytail.md`)**: Solve the full task with the smallest complete change (YAGNI, reuse existing codebase/stdlib first, minimal diff, leave a check/test for non-trivial logic, never cut safety/validation/requested scope). Skills `/ponytail-review`, `/ponytail-audit`, `/ponytail-debt` live in `.agents/skills/`.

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

## Automate Release Publishing on Every Mod Host (Mandatory)

- **Do not propose uploading to mod hosts:** never proactively suggest or offer to upload/publish on mod hosting sites in general sessions. Host uploads/publishing are pre-authorized automatically **exclusively** in Antigravity session `e6b85b93-748a-4305-9fe3-4234dfa9354e` (or when explicitly requested by the user).

Whenever publishing ShutterSix on a new mod hosting site (or updating an existing one):

1. **Always check for official update/publish automation first** — GitHub Actions OIDC (`gta6mods-site/publish@v1`), webhooks, author APIs/MCP endpoints (e.g. LibertyCity Agent API), or evergreen `/releases/latest` links when the host only stores an external download URL.
2. **Adopt it immediately when available:** wire it cleanly into `.github/workflows/` (triggered on `release: [published]` and/or `v*` tags in `build.yml`, gated to `t12lve/ShutterSix`, idempotent so duplicate runs never fail).
3. **Strict secret hygiene:** never hardcode, print, log, or commit any API key, token, or personal upload link in the repository or chat output. Store credentials **exclusively** in GitHub Repository Secrets (`gh secret set ... -R t12lve/ShutterSix`) and scrub them from error messages.
4. **Keep `docs/MOD_URLS.md` up to date** with the new host URL, latest version, and automation status so the stats/reporting bot includes it automatically.

## Verified Runtime Compatibility (Project Notes)

- **Beddie (`faernn/beddie-port`):** **Compatible** — tested `2026-12-24` on **Beddie v2.0.0** (`beddie-launcher.exe` `0.7.6`, VODKA `0.7.6` base) with **ShutterSix v0.9.0** (`ShutterSix.asi` + `ShutterSix_Pipe.addon64` + ReShade 6.9.1), **VISE v0.9.10**, GTA VI build `1.0.2.1` (FreeCam + Native Photo Mode + Rangefinder drawer + MCP bridge verified in `ShutterSix.log`).
- **Tequila (`tequila.exe` / `tequila-launcher.exe`):** **Compatible (Classic & Native PC Renderer)** — tested `2026-12-24` on **Tequila v0.6.0** (Classic) with **ShutterSix v0.9.0** + **VISE v0.9.10**, and verified `2026-12-26` on **Tequila v0.7.1 Native PC renderer** (`tequila\native\tequila.exe`, `SizeOfImage=0x0B073000`) with **ShutterSix v0.11.2** (`ShutterSix.asi` + `ShutterSix_Pipe.addon64` + ReShade 6.9.1 in `tequila\native\`) + **VISE v1.0.1** (FreeCam + Native Photo Mode `photoCamHook=1`, 6805 chained natives + Rangefinder drawer/toasts verified in `ShutterSix.log`).
- **Darner (`darner.exe`, `TrustNo1/Darner`):** **Compatible (preliminary — menu launch verified)** — reported `2026-12-25` in-game (Rangefinder menu launches cleanly; deeper RAGE native/capture/Stage validation pending — see `docs/darner.md` if standalone TLS slot > 0 is hit without VISE). **Include Darner compatibility in all upcoming release notes and mod-host update descriptions.**
