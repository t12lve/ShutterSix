# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds docs/fr/index.html from docs/index.html, so search engines can index the French page.

Run after every edit of docs/index.html:  python tools/build_fr_page.py
Visible text comes from the `fr` dictionary in docs/index.html. Head text and alt text are below.
"""

from html import escape
import json
from pathlib import Path
import re

DOCS = Path(__file__).resolve().parent.parent / "docs"
BASE = "https://t12lve.github.io/ShutterSix/"

# English text in docs/index.html -> French text. A missing English text stops the build.
TEXT = {
    "ShutterSix: GTA VI Photo Mode Mod with AI Camera (MCP)": "ShutterSix : mod photo GTA VI avec caméra IA (MCP)",
    "Free GTA VI PC photo mod. Describe a shot and your AI agent frames, focuses and saves it over local MCP. FreeCam, 16-bit EXR, depth maps, 45 LUTs.":
        "Mod photo gratuit pour GTA VI PC. Décris une photo : ton agent IA cadre et déclenche via un MCP local. FreeCam, EXR 16-bit, profondeur et 45 LUTs.",
    "Local MCP server that lets an AI agent control the ShutterSix camera in GTA VI on PC. 17 tools, beta.":
        "Serveur MCP local : un agent IA pilote la caméra ShutterSix dans GTA VI sur PC. 17 outils, bêta.",
    "Golden hour portrait of Jason between palm trunks in GTA VI, captured with ShutterSix":
        "Portrait de Jason à l'heure dorée entre des palmiers dans GTA VI, capturé avec ShutterSix",
    "Side profile portrait of Jason at golden hour with blurred palms in GTA VI, framed by an AI agent through ShutterSIX MCP":
        "Portrait de profil de Jason à l'heure dorée devant des palmiers flous dans GTA VI, cadré par un agent IA avec ShutterSIX MCP",
    "Jason lit by studio lights beside a carved tiki statue at night in GTA VI, shot by an AI agent through ShutterSIX MCP":
        "Jason éclairé par des lumières studio près d'une statue tiki, la nuit dans GTA VI, photo prise par un agent IA avec ShutterSIX MCP",
    "Lucia leaning from a pickup truck at dusk in GTA VI, captured in-game with ShutterSix":
        "Lucia penchée hors d'un pick-up au crépuscule dans GTA VI, capturée en jeu avec ShutterSix",
    "GTA VI portrait captured with ShutterSix showing shallow palm bokeh":
        "Portrait GTA VI capturé avec ShutterSix, palmiers en bokeh à l'arrière-plan",
    "Matching 16-bit linear depth buffer exported by ShutterSix":
        "Carte de profondeur linéaire 16-bit de la même photo, exportée par ShutterSix",
    "Live in-game ShutterSix Rangefinder drawer running DLSS 5 in 2-pass mode with on-screen toast":
        "Tiroir Rangefinder de ShutterSix en jeu avec DLSS 5 en 2 passes et notification à l'écran",
    "Live in-game ShutterSix Rangefinder drawer running DLSS 5 in 3-pass mode with shutter toast":
        "Tiroir Rangefinder de ShutterSix en jeu avec DLSS 5 en 3 passes et notification de capture",
    "ShutterSix Color tab open in GTA VI showing all seven DLSS 5 filter presets":
        "Onglet Color de ShutterSix dans GTA VI avec les sept presets de filtres DLSS 5",
    "ShutterSix Color tab open in GTA VI listing 45 hot-loaded 3D LUTs":
        "Onglet Color de ShutterSix dans GTA VI avec la liste des 45 LUTs 3D",
    "High-angle GTA VI FreeCam shot through sunlit foliage branches looking down at Jason on a dock":
        "Vue FreeCam en plongée dans GTA VI à travers le feuillage, vers Jason sur un ponton",
    "Golden hour widescreen portrait of Jason between twin palm trunks in GTA VI":
        "Portrait large de Jason à l'heure dorée entre deux troncs de palmiers dans GTA VI",
    "Play YouTube demo: an AI agent takes photos in GTA VI through ShutterSIX MCP":
        "Lire la démo YouTube : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP",
    "Video preview: an AI agent takes photos in GTA VI through ShutterSIX MCP":
        "Aperçu vidéo : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP",
    "LIVE DEMO · YOUTUBE": "DÉMO LIVE · YOUTUBE",
    'og:locale" content="en_US"': 'og:locale" content="fr_FR"',
    'og:locale:alternate" content="fr_FR"': 'og:locale:alternate" content="en_US"',
    '<html lang="en">': '<html lang="fr">',
    f'<link rel="canonical" href="{BASE}">': f'<link rel="canonical" href="{BASE}fr/">',
    f'<meta property="og:url" content="{BASE}">': f'<meta property="og:url" content="{BASE}fr/">',
    '<a class="ghost-btn" id="lang-link" href="./fr/" hreflang="fr" lang="fr">Français</a>':
        '<a class="ghost-btn" id="lang-link" href="../" hreflang="en" lang="en">English</a>',
    "docs/MCP_GUIDE_EN.md": "docs/MCP_GUIDE_FR.md",
    'aria-label="Primary"': 'aria-label="Navigation principale"',
}


def build(page: str) -> str:
    block = re.search(r"\n        fr: \{\n(.*?)\n        \}\n", page, re.S)
    if block is None:
        raise SystemExit("French dictionary not found in docs/index.html")
    fr = {k: json.loads(v) for k, v in re.findall(r'^ +(\w+): (".*"),?$', block.group(1), re.M)}

    def translate(m: re.Match) -> str:
        if m.group(2) not in fr:
            raise SystemExit(f"No French text for data-i18n={m.group(2)}")
        return m.group(1) + escape(fr[m.group(2)], quote=False) + "<"

    page = re.sub(r'(<[^<>]*\bdata-i18n="(\w+)"[^<>]*>)[^<]*<', translate, page)

    # Longest first: a short text can be part of a longer one.
    for english in sorted(TEXT, key=len, reverse=True):
        if english not in page:
            raise SystemExit(f"Text changed in docs/index.html, update TEXT: {english[:80]}")
        page = page.replace(english, TEXT[english])
    return page.replace('"./', '"../')


if __name__ == "__main__":
    source = (DOCS / "index.html").read_text(encoding="utf-8")
    out = DOCS / "fr" / "index.html"
    out.parent.mkdir(exist_ok=True)
    out.write_text(build(source), encoding="utf-8", newline="\n")
    print(f"Wrote {out}")
