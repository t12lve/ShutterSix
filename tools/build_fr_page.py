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
    "Local MCP server that lets an AI agent control the ShutterSix camera in GTA VI on PC. 21 tools, beta.":
        "Serveur MCP local : un agent IA pilote la caméra ShutterSix dans GTA VI sur PC. 21 outils, bêta.",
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
    "ShutterSix Look tab open in GTA VI showing all seven DLSS 5 filter presets":
        "Onglet Look de ShutterSix dans GTA VI avec les sept presets de filtres DLSS 5",
    "ShutterSix Look tab open in GTA VI listing 45 hot-loaded 3D LUTs":
        "Onglet Look de ShutterSix dans GTA VI avec la liste des 45 LUTs 3D",
    "High-angle GTA VI FreeCam shot through sunlit foliage branches looking down at Jason on a dock":
        "Vue FreeCam en plongée dans GTA VI à travers le feuillage, vers Jason sur un ponton",
    "Golden hour widescreen portrait of Jason between twin palm trunks in GTA VI":
        "Portrait large de Jason à l'heure dorée entre deux troncs de palmiers dans GTA VI",
    "Jason with crossed arms on a pure black background in GTA VI, lit from one side inside a ShutterSix Real Box":
        "Jason bras croisés sur un fond entièrement noir dans GTA VI, éclairé de côté dans une Real Box ShutterSix",
    "Close portrait lit by a single lamp inside the Real Box":
        "Portrait serré éclairé par une seule lampe dans la Real Box",
    "Jason under one overhead light, the concrete walls of the Real Box lost in the dark":
        "Jason sous une seule lumière au plafond, les murs en béton de la Real Box dans le noir",
    "Blue and pink studio lights on Jason and on the concrete wall of the Real Box":
        "Lumières studio bleue et rose sur Jason et sur le mur en béton de la Real Box",
    "Lucia and Jason side by side inside the Real Box with a warm and a cold light":
        "Lucia et Jason côte à côte dans la Real Box avec une lumière chaude et une froide",
    "Lucia backlit in pink against the concrete wall of the Real Box":
        "Lucia à contre-jour rose devant le mur en béton de la Real Box",
    "Lucia and Jason face the camera under a cold teal light in the Real Box":
        "Lucia et Jason face à la caméra sous une lumière froide bleu-vert dans la Real Box",
    "The lighting menu of the GTA VI native Photo Mode, with a spotlight placed on Jason inside a ShutterSix Real Box":
        "Le menu des lumières du Mode Photo natif de GTA VI, avec un projecteur placé sur Jason dans une Real Box ShutterSix",
    "Jason from behind in a Real Box lit green by the lights of the native Photo Mode":
        "Jason de dos dans une Real Box éclairée en vert par les lumières du Mode Photo natif",
    "The same green box from a tilted camera":
        "La même boîte verte avec une caméra inclinée",
    "The same green box, level and from closer":
        "La même boîte verte, à plat et de plus près",
    "The same green box, camera moved to the left":
        "La même boîte verte, caméra déplacée à gauche",
    "Jason jumps off a wooden deck at night, taken inside the native Photo Mode":
        "Jason saute d'une terrasse en bois la nuit, photo prise dans le Mode Photo natif",
    "Jason in front of a bright white ShutterSix Stage wall, inside the native Photo Mode":
        "Jason devant un mur blanc lumineux de ShutterSix Stage, dans le Mode Photo natif",
    "Jason lit by a warm lamp in front of a blue LED wall at night":
        "Jason éclairé par une lampe chaude devant un mur LED bleu, la nuit",
    "Jason with a grey wall from ShutterSix Stage":
        "Jason avec un mur gris de ShutterSix Stage",
    "Jason with a purple LED wall from ShutterSix Stage":
        "Jason avec un mur LED violet de ShutterSix Stage",
    "Jason with a grey studio cove from ShutterSix Stage":
        "Jason avec un fond studio gris de ShutterSix Stage",
    "Jason with a black box from ShutterSix Stage":
        "Jason avec une boîte noire de ShutterSix Stage",
    "Jason with a pink box from ShutterSix Stage":
        "Jason avec une boîte rose de ShutterSix Stage",
    "Jason with a blue tunnel open onto the street from ShutterSix Stage":
        "Jason avec un tunnel bleu ouvert sur la rue de ShutterSix Stage",
    "Jason with a orange cylinder from ShutterSix Stage":
        "Jason avec un cylindre orange de ShutterSix Stage",
    "Jason with a blue dome from ShutterSix Stage":
        "Jason avec un dôme bleu de ShutterSix Stage",
    "Contact sheet of the 28 ShutterSix poses, each with its name":
        "Planche des 28 poses de ShutterSix, chacune avec son nom",
    "Contact sheet of the 13 ShutterSix facial expressions on Jason, each with its name":
        "Planche des 13 expressions du visage de ShutterSix sur Jason, chacune avec son nom",
    "Jason in a row with eight people added by ShutterSix in GTA VI":
        "Jason en rang avec huit personnes ajoutées par ShutterSix dans GTA VI",
    "Jason and Lucia with crossed arms, side by side in daylight":
        "Jason et Lucia bras croisés, côte à côte en plein jour",
    "Jason takes a phone photo beside Lucia at sunset":
        "Jason prend une photo au téléphone à côté de Lucia, au coucher du soleil",
    "Jason poses for a photographer beside his car":
        "Jason pose pour un photographe à côté de sa voiture",
    "Four people drink and dance in the sun":
        "Quatre personnes boivent et dansent au soleil",
    "Five people in a line on a dark street, one lit from above":
        "Cinq personnes en ligne dans une rue sombre, une éclairée par le haut",
    "Five people dance at night under pink and blue lights":
        "Cinq personnes dansent la nuit sous des lumières roses et bleues",
    "Two police officers face Jason under red and blue lights":
        "Deux policiers face à Jason sous des lumières rouges et bleues",
    "The ShutterSix companion app with its presets and four coloured blocks: camera, people, attitude and light":
        "L'appli compagnon ShutterSix avec ses presets et quatre blocs de couleur : cadre, personnages, attitude et lumière",
    "A saved scene loaded around Jason: three people, their poses and a purple LED wall":
        "Une scène sauvegardée rechargée autour de Jason : trois personnes, leurs poses et un mur LED violet",
    "A Real Box with the money and car icons of the game on the left, and without them on the right":
        "Une Real Box avec l'argent et l'icône de voiture du jeu à gauche, et sans eux à droite",
    "Seaplane seen from above over turquoise water, with a tilted horizon":
        "Hydravion vu du dessus au-dessus d'une eau turquoise, avec un horizon incliné",
    "Blue iguana on a dirt road in front of Jason on a pink mobility scooter":
        "Iguane bleu sur un chemin devant Jason sur un scooter rose",
    "The same sunset scene at 12, 35 and 85 mm, side by side":
        "La même scène au coucher du soleil à 12, 35 et 85 mm, côte à côte",
    "Jason in profile at sunset with a soft blurred bay behind him":
        "Jason de profil au coucher du soleil devant une baie floue",
    "Ultra-wide view of Jason in an orange hat on a fast airboat":
        "Vue ultra grand-angle de Jason avec un chapeau orange sur un hydroglisseur lancé",
    "Car frozen in mid-air during a crash on a bridge":
        "Voiture figée en l'air pendant un accident sur un pont",
    "Orange classic car under palm trees at golden hour":
        "Voiture ancienne orange sous des palmiers à l'heure dorée",
    "Jason beside an empty road under a green hurricane sky":
        "Jason au bord d'une route vide sous un ciel vert d'ouragan",
    "Woman with turquoise hair in a salon, split into five colour looks":
        "Femme aux cheveux turquoise dans un salon, image découpée en cinq rendus",
    "Close-up of an older man with glasses, with fine skin and beard detail":
        "Gros plan d'un homme âgé à lunettes, peau et barbe très détaillées",
    "Jason holds a colourful fish, dark on the left and developed on the right":
        "Jason tient un poisson coloré, sombre à gauche et développé à droite",
    "The same shot as a colour picture, a depth map and a white cutout mask":
        "La même photo en couleur, en carte de profondeur et en masque blanc",
    "Jason holds a phone in full sun, seen from below":
        "Jason tient un téléphone en plein soleil, vu d'en bas",
    "Motorboat in the waves under an orange and purple sky":
        "Bateau à moteur dans les vagues sous un ciel orange et violet",
    "Small boat on a wide calm sea at dusk":
        "Petit bateau sur une grande mer calme au crépuscule",
    "Jason in profile with a diving mask and air tank at dusk":
        "Jason de profil avec masque et bouteille de plongée au crépuscule",
    "Play YouTube demo: an AI agent takes photos in GTA VI through ShutterSIX MCP":
        "Lire la démo YouTube : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP",
    "Video preview: an AI agent takes photos in GTA VI through ShutterSIX MCP":
        "Aperçu vidéo : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP",
    "Play YouTube film: This Isn't a Photo. | GTA VI Photo Mode Mod":
        "Lire le film YouTube : This Isn't a Photo. | GTA VI Photo Mode Mod",
    "Video preview: This Isn't a Photo. | GTA VI Photo Mode Mod":
        "Aperçu vidéo : This Isn't a Photo. | GTA VI Photo Mode Mod",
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
