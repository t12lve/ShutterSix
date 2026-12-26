<div align="center">

# ShutterSix

**Transforme GTA VI en vrai boîtier plein format.**  
Captures RAW EXR 16-bit, optiques 35 mm, 45 LUTs `.cube` 3D, filtres DLSS 5 multi-passes, éclairages studio et rails Dolly Cam — pensé pour la photo virtuelle solo sur PC.

[English](README.md) · **Français** · [Guide HTML interactif](docs/GUIDE.html) · [Guide ShutterSIX MCP — Bêta (FR)](docs/MCP_GUIDE_FR.md) · [ShutterSIX MCP Guide — Beta (EN)](docs/MCP_GUIDE_EN.md) · [Film officiel (YouTube)](https://www.youtube.com/watch?v=px36TSlTWew) · [Démo MCP](https://youtu.be/ETZ5jntNiRg) · [Changelog](CHANGELOG.md)

`v0.11.2` · `GPL-3.0` · `Tequila (Classique & Natif) · Beddie · Darner · VODKA · VISE` · `ReShade 6.9.1 inclus` · `ShutterSIX MCP (Bêta)` · `Zéro télémétrie`

<p align="center">
  <a href="https://www.youtube.com/watch?v=px36TSlTWew">
    <img src="https://img.youtube.com/vi/px36TSlTWew/maxresdefault.jpg" alt="This Isn't a Photo. | GTA VI Photo Mode Mod — ShutterSix" width="800">
  </a>
  <br>
  <em>▶ <a href="https://www.youtube.com/watch?v=px36TSlTWew">Regarder le film sur YouTube : This Isn't a Photo. | GTA VI Photo Mode Mod</a></em>
</p>

</div>

---

## Pourquoi ShutterSix ?

GTA VI est déjà une claque visuelle, mais la caméra d'origine bride vite dès qu'on veut shooter sérieusement : FOV limité, pas de vrai export HDR/RAW, pas de carte de profondeur ni de masque cutout pour Photoshop/Lightroom, pas d'éclairages studio, et aucun moyen simple de choisir ses filtres et passes DLSS 5 en direct.

**ShutterSix** rassemble tout ça dans une interface minimaliste façon télémètre Leica qui reste discrète jusqu'au moment où tu l'appelles. Tu lances l'installeur Windows (il détecte automatiquement ton dossier runtime `mods\` ou `VISE` `plugins\` et embarque ReShade 6.9.1 déjà pré-réglé), tu appuies sur `End` — même **directement dans le Mode Photo natif** — tu cadres au clavier ou à la manette, et tu shootes avec `F12` ou `A`.

> **Rest in Peace VODKA.**<br>
> **Mod testé et fonctionnel avec :** **Tequila** (`v0.6.0` classique & **`v0.7.1` mode natif PC** — installer dans `tequila\native\` avec **VISE `v1.0.1`**), **Beddie** (`v2.0.0`), **Darner** (FreeCam, poses et Mode Photo natif vérifiés), **LarpSandwich Native**, **VODKA** (jusqu'à `v0.9.2`) et **VISE** (`v0.9.10` / **`v1.0.1`**) sur GTA VI PC (`1.0.2.1`) avec ReShade `6.9.1`.

> **Zéro télémétrie. Solo uniquement.**<br>
> ShutterSix n'envoie jamais aucune donnée personnelle ou machine. Une vérification optionnelle en lecture seule sur GitHub Releases tourne une fois au démarrage (désactivable via `[updates] check_updates=0` dans `ShutterSix.ini`). Usage solo hors-ligne uniquement — ne jamais lancer en ligne ou avec un anti-cheat.

---

## Tout ce que ShutterSix sait faire

### Optique & Caméra débridée
- **Mode Photo natif universel & Mode Photo en cutscenes (Photo Mode Anywhere) :** appuie sur `End` dans le Mode Photo de GTA VI dans **toutes les situations** — jeu libre, véhicules, intérieurs, animations scriptées et scènes interactives (pilote directement `camPhotoModeDirector` et restitue le cadrage natif exact à la sortie) — ou active la FreeCam pendant les cinématiques avec ralenti auto `0.0001x` sûr, 12 filtres photo natifs GTA VI et guides de cadrage non destructifs (`2.39:1`, `16:9`, `4:5`, `1:1`, `9:16`, règle des tiers, repère central).
- **Vol 6-DoF No-Clip illimité :** traverse vitres, intérieurs, véhicules et décors en douceur (amorti exponentiel), avec suivi du streaming (`SET_FOCUS_POS_AND_VEL`) pour garder des textures nettes partout.
- **Vraies focales 35 mm plein format (`1.0°–145.0°` vFOV) :** rail rapide 9 focales (`12 / 16 / 24 / 35 / 50 / 85 / 135 / 300 / 600 mm`), zoom molette logarithmique et **zoom fluide à la manette (`D-pad Haut / Bas`)**.
- **Fisheye optique :** projections *Stereographic*, *Equidistant* et *Equisolid*, force réglable, recadrage auto ou vignette circulaire, dispersion chromatique et boost vFOV automatique (`130°–145°`) dans `ShutterSix_Optics.fx`.
- **Double profondeur de champ (couplée à la focale & calibrée en mètres) :** coupe le DoF natif du jeu en un clic ou active le **DoF optique 6 lames hexagonales** piloté par la profondeur `R32F` de ReShade (ouverture `f/1.2–f/22`, flou proportionnel à la focale 35 mm `12–600 mm` calibré à `1.0x` à 50 mm, curseur de mise au point calibré en mètres `0.2–500 m` selon le `near_clip` actif + **Click-to-Focus** n'importe où sur l'image).
- **Near Clip, persistance LOD & barres noires :** approche-toi jusqu'à `0.01 m` pour la macro, garde la végétation détaillée de près et retire les bandes noires des cinématiques.
- **Réglage manette & souris en direct :** vitesse de vol, vitesse de regard, sensibilités séparées des sticks, des gâchettes et de la croix (douces par défaut), courbe exponentielle, amorti et sensibilité souris directement dans l'onglet `Camera` (sauvegardés dans `ShutterSix.ini`).
- **Mode manette DJI :** un clic sur `DJI RC` dans l'onglet `Camera` (`Movement` → `Gamepad & Mouse`) (ou `control_mode=dji`) pilote la caméra comme un drone DJI en Mode 2 : le stick gauche monte et tourne, le stick droit vole à plat, `RT` / `LT` inclinent la nacelle.

### Capture Multi-Passes « Équivalent RAW » en un déclenchement
Appuie sur **`F12`**, **`Numpad 1`** ou **`A` sur ta manette** (en FreeCam). ShutterSix masque son interface et ses toasts, écrit en arrière-plan sans freeze et range chaque prise dans `%USERPROFILE%\Pictures\ShutterSix\YYYY-MM-DD_HHMMSS\` :

| Fichier | Format | À quoi il sert |
| :--- | :--- | :--- |
| `shot_XXXX.exr` | **OpenEXR 16-bit Half-Float (`FP16`)** | Image HDR linéaire capturée sur le backbuffer DX12 avant clipping 8-bit (canal `Z` FP32 et alpha cutout intégrables) — idéale pour Camera Raw, Photoshop, Lightroom ou Luminar Neo |
| `shot_XXXX.tif` | **TIFF 6.0 16-bit RGB** | Fichier non compressé 16-bit prêt pour un étalonnage poussé |
| `shot_XXXX.png` | **PNG 8-bit sans perte** | Cliché SDR prêt à partager (Clamp sRGB ou tonemap ACES Filmic) |
| `shot_XXXX_depth.tif` | **Carte de profondeur 16-bit linéaire** | Issue du tampon `R32F` (`S6_DepthTex`) pour *Flou d'objectif* Photoshop ou *Atmosphere AI* Luminar |
| `shot_XXXX_mask.png` | **Masque cutout 2 frames automatique** | Cache le Joueur, Véhicule ou les PNJ pendant 1 tick, calcule le différentiel de profondeur nettoyé (3×3) et réaffiche la cible automatiquement |
| `shot_XXXX.json` | **Sidecar EXIF complet** | Focale mm, vFOV, roulis, XYZ, near clip, résolution hotsampling, DoF, filtre/passes DLSS 5, LUT, fisheye, heure, météo et liste des fichiers écrits |
| `_NR_OFF` + `_NR_ON` | **Paire Dual NR (optionnel)** | Capture automatiquement la même scène sans puis avec DLSS 5 Neural Rendering |

### Studio de Filtres DLSS 5 Neural Rendering (`1 / 2 / 3` passes)
Hook propre sur `_nvngx.dll` au-dessus de `nvngx_dlssnr.dll` (préserve la validation NVIDIA et tous les presets VODKA, zéro erreur `0xBAD00002`) :
- **Modes :** `OFF`, `LIVE` et `CAPTURE ONLY` (garde tes FPS au max pour cadrer, active le NR uniquement quelques frames avant le cliché).
- **6 filtres inspirés par la communauté + `Custom` :**
  - **Standard (VODKA)** — rendu de base VODKA sans surcharge (`1P`)
  - **Natural Faithful** — style `Natural`, structure douce (`0.75`) et ton local mesuré (`0.45`) pour sublimer les matières sans halos ni dérive couleur (`1P`)
  - **Cinematic Clean** — contraste cinéma propre sans sur-accentuation (`1P`)
  - **Portrait / Keep Faces** — `Skin Structure 0.30` + `AutoMask` pour des gros plans `85–135 mm` propres (`1P`)
  - **Photoreal 2-Pass Mix** — Passe 1 `Natural` → Passe 2 `Cinematic` (`2P`)
  - **Heavy Editorial 3-Pass** — Passes 1–2 `Natural` → Passe 3 `Cinematic` (`3P`, multi-passes uniquement à la capture par défaut)
  - **Custom** — réglages live de `Style`, `Intensity`, `Local Structure`, `Local Tone`, `Skin Structure` (Auto ou manuel) et `Auto Mask`, mémorisés dans `ShutterSix.ini`.
- **Choix du nombre de passes (`1 / 2 / 3 Passes`) + Multi-Pass Capture Only :** vrai multi-passes D3D12 en ping-pong avec handles NGX dédiés et filet de sécurité automatique (repli propre à 1 passe sans écran noir). L'option **Multi-Pass on Capture Only** te laisse cadrer à 1 passe fluide et lance tes 2 ou 3 passes au moment du déclencheur.
- **Repli Standalone NR (sans VODKA NR actif) :** si le Neural Rendering est coupé dans VODKA, ShutterSix peut exécuter `_nvngx.dll` (`id=18`) directement depuis ReShade avant `ShutterSix_Optics.fx` avec la depth map linéarisée ReShade (démarre en `Capture Only` par sécurité pour le Mode Photo figé, basculable en `LIVE`, et rend immédiatement la main dès que VODKA NR est actif).

### Moteur LUT 3D `.cube` + ShutterSixPLUS (Gratuit pour toujours)
- **Pipeline LUT GPU :** charge à chaud les fichiers `.cube` `17³`, `33³` et `65³` dans une bande `4225×65 RGBA16F` (`ShutterSix_Optics.fx`) avec interpolation trilinéaire propre, grain argentique fin, vignettage `cos⁴` et `Bypass All Shaders`.
- **5 LUTs Starter incluses :** `Kodak_2383_Clean`, `Portra_Neutral`, `Noir_HighContrast`, `Night_Neon_Balanced`, `Flat_Log_Edit`.
- **ShutterSixPLUS (40 LUTs triées sur le volet — Gratuit pour toujours, optionnel à l'install) :** 40 LUTs `33³` couvrant 8 ambiances Vice/Leonida (*Tropical/Vice*, *Neon Night*, *Art/Editorial*, *Warm Clean*, *Experimental/Glitch*, *Gritty Film Burn*, *Classy Luxury*, *Monochrome Noir*). Ajoute tes propres `.cube` dans `%LOCALAPPDATA%\ShutterSix\luts\custom\` puis clique sur `Reload`.

### Boîte à outils Otis_Inf : Chemins, Hotsampling, Studio Lights & Monde
- **Chemins caméra Catmull-Rom (Dolly Cam) :** splines centripètes multi-nœuds, interpolation FoV / Roulis / Heure / LUT / DoF / Fisheye par nœud, boucle, suivi relatif au joueur, tremblement main levée et sauvegarde JSON (`ShutterSixPaths.json`).
- **Plans vidéo :** cadre un départ et une arrivée, ou choisis `Push In`, `Pull Out`, `Truck`, `Crane`, `Orbit` ou `Dolly Zoom` et une amplitude. De 1 à 60 secondes, départ et arrêt doux, aperçu et `Keep as Path`.
- **Poses, expressions, regard caméra et troupe de studio :** 40 poses (dont 12 actions figées) et 13 expressions du visage, pour le personnage que tu joues et pour 8 personnes ajoutées au maximum (37 modèles). Elles restent tant que FreeCam ou le Mode Photo est ouvert, plus 10 secondes. Dans le Mode Photo natif (y compris avec FreeCam + `Timestop` actifs), ShutterSix laisse le monde avancer jusqu'à 12 secondes selon la pose (environ 2 secondes pour une expression), puis le fige à nouveau. **`Look at Camera` / `Clear Look`** (onglet `People` & MCP) tourne la tête et le regard de la personne sélectionnée vers la caméra active — vérifié debout, avec poses et dans le Mode Photo natif. **`Face Marks`** pose sur le visage dix effets de blessure et de saleté du jeu (œil au beurre noir, nez en sang, griffures, coupures, sang, boue, brûlures), plusieurs à la fois. Les 12 poses **`Action`** tiennent un instant : saut de côté, visée, glissade, chute, saut. **`Right Hand` / `Left Hand` (bêta)** mettent un pistolet, un revolver, un micro SMG, une batte ou un couteau dans chaque main. Un fusil prend les deux mains. Dans les actions, les bras se tendent et le regard suit l'arme. `Apply to Everyone` donne à tous la pose, l'expression, les marques du visage et les objets de la personne sélectionnée.
- **Appli compagnon (`companion/`) :** des presets pour toute l'image, sur un deuxième écran : cadre, personnages, attitude et lumière, un clic chacun, avec variantes, verrous, favoris et annulation. Elle reste dans la zone de notification et parle au mod par son canal local. L'installeur Windows la met en place avec ses raccourcis. Elle existe aussi en un seul fichier, **`ShutterSix-Companion-v0.1.0.exe`**, sur la [page des versions](https://github.com/t12lve/ShutterSix/releases/latest). Voir [companion/README.md](companion/README.md).
- **Six mises en situation et scènes sauvegardées :** `Duo Selfie`, `Photo Shoot`, `Beach Day`, `Street Crew`, `Club Night` et `Police Stop` placent troupe, caméra, lumières, heure et météo en un clic. Sauvegarde jusqu'à 32 scènes (phares `Headlights` inclus) et rappelle-les autour du personnage ou à leur lieu d'origine (`ShutterSixScenes.json`).
- **ShutterSix Stage (onglet `Studio`) :** pose un mur uni, un fond de studio, une boîte noire, une boîte de couleur, un tunnel, un cylindre ou un dôme autour du personnage, d'un membre de la troupe ou d'un véhicule. Chaque forme est faite de vrais objets du jeu : rien n'est dessiné par-dessus les gens. `LED Wall` et `Light Wall` sont des panneaux du jeu. `LED Rectangle`, `LED Square` et `LED Ring` placent un seul panneau derrière la tête, `Light Tubes` pose des tubes fluorescents de la couleur de ton choix. `Shadow Blinds`, `Shadow Window` et `Shadow Leaves` projettent un motif d'ombres sur le visage et le mur, comme un cucoloris de studio. `Black Box` est une pièce d'un noir absolu, `Real Box` une pièce en béton : elles arrêtent le soleil et le ciel, seules tes lumières comptent. De l'extérieur d'une pièce fermée, on voit l'intérieur. `Dark World` se trouve à côté de `Show Stage`, s'allume automatiquement à l'ajout d'un volume fermé et s'éteint quand tu supprimes le dernier. `Backlight` place deux fortes lampes derrière le sujet. Les éléments s'utilisent aussi dans les cinématiques (essayés là : la pièce noire, `LED Wall`, `Backlight` et `Shadow Blinds`). Chaque élément a une taille, une couleur et une lumière ; sa ligne dans la liste l'allume, l'éteint et le supprime. `Plain Wall`, `Light Wall`, `Studio Cove`, `Colour Box`, `Tunnel`, `Cylinder` et `Dome` partagent la même couleur (le premier de la liste l'emporte). En FreeCam, les icônes du jeu (argent, voiture) quittent l'image tant que le décor est affiché (ReShade nécessaire). Sauvegarde un studio une fois, recharge-le partout. Pas encore essayé : les cinématiques de mission.
- **Hotsampling dynamique :** redimensionnement sans bordure à la volée (`4:5 IG`, `2:3 Poster`, `1:1`, `21:9`, `4K`, `6K`, `8K` ou sur-mesure) + bouton **Restore Native**.
- **Éclairages studio illimités :** lumières Point et Spot avec température Kelvin (`1800K–12000K`) ou RGB, attache `World` / `Camera` / `Subject`, `Cast Shadows` et sauvegarde JSON (`ShutterSixRigs.json`).
- **Timestop, Slow-Mo, Phares & Monde :** ralenti sûr `0.0001x` par défaut (en FreeCam comme hors FreeCam pour garder `Esc + R` Mode Photo natif toujours accessible ; `Hard Pause` reste sélectionnable), vitesse `0.01x–4.0x`, avance image par image (`+1..+10`) dans l'onglet `Camera`, garde Alt-Tab, 5 Slots caméra avec boutons `Save` en un clic juste sous `1–5` (`Ctrl+Clic` conservé), Heure (lever, midi, golden hour, coucher, heure bleue, nuit), cycle jour/nuit, 9 météos, Flaques / Humidité, `Headlights` (onglet `World` : `Game` / `On` / `Off`, visant le véhicule au milieu de l'image, sinon celui du personnage ou le dernier conduit — sauvegardés dans `Saved Scenes`), masquage HUD et contrôles Acteur / PNJ.

| `Real Box`, une seule lumière, et un LUT personnel pour les murs noirs | `Real Box` dans le Mode Photo natif du jeu |
| :---: | :---: |
| ![Jason éclairé de côté sur fond noir](docs/media/feat-box-black.jpg) | ![Menu des lumières du Mode Photo natif dans la Real Box](docs/media/feat-pm-lights.jpg) |
| **28 poses** | **13 expressions du visage** |
| ![Planche des 28 poses](docs/media/feat-poses.jpg) | ![Planche des 13 expressions du visage](docs/media/feat-faces.jpg) |
| **12 actions figées, un objet dans chaque main** | **10 marques du visage** |
| ![Planche des 12 actions figées](docs/media/feat-actions.jpg) | ![Planche des 10 marques du visage](docs/media/feat-marks.jpg) |
| **`Club Night`, une des six mises en situation** | **`LED Wall` de ShutterSix Stage** |
| ![Cinq personnes dansent sous des lumières roses et bleues](docs/media/feat-sit-club.jpg) | ![Jason devant un mur LED bleu](docs/media/feat-led.jpg) |

**[Voir chaque fonction avec sa capture sur le site](https://t12lve.github.io/ShutterSix/fr/#studio)**.

### ShutterSIX MCP (Bêta · 100 % gratuit, Opt-in, 100 % local)
Demande en une phrase à **Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI ou Cursor** — même avec de petits modèles comme **Mistral** ou **DeepSeek Flash** — de prendre la photo que tu veux :
- **Macro studio en 1 appel (`shoot_photo`) :** active la FreeCam (y compris dans le Mode Photo natif), fige le temps (ralenti `0.0001x`), masque le HUD, cadre ton sujet en coordonnées polaires Z-up + règle des tiers, choisit une de tes 45 LUTs, mesure la vraie profondeur `R32F` pour un autofocus bokeh 6 lames net sur le sujet, applique DLSS 5 + Hotsampling et lance la capture RAW complète.
- **Boucle visuelle + 21 outils complets :** `preview_frame` renvoie un aperçu JPEG propre post-FX directement en image MCP, `sample_depth` fait la mise au point sur n'importe quelle zone, plus accès total aux Studio Lights, Dolly Paths, plans vidéo, scènes, poses et troupe, Stage, Slots 1–5, météo et acteur.
- **Zéro port réseau :** opt-in (`Capture > Local MCP Bridge (ShutterSIX MCP - Beta)` ou `[mcp] enabled=1`) sur tube nommé Windows local uniquement (`\\.\pipe\ShutterSix_MCP_v1`, `PIPE_REJECT_REMOTE_CLIENTS`).
- **100 % gratuit & open-source (GPL v3) :** **ShutterSIX MCP** est entièrement gratuit. D'éventuels frais peuvent uniquement venir du service ou fournisseur d'IA que tu choisis (abonnement ou clé API payante).  
  *Astuce :* certains clients comme **OpenCode** proposent des options gratuites (avec limites d'utilisation), par exemple via des modèles **DeepSeek**, pour tester ShutterSIX MCP sans frais. *(ShutterSix n'est pas affilié à OpenCode et il ne s'agit pas d'un partenariat commercial.)*

<p align="center">
  <a href="https://youtu.be/ETZ5jntNiRg">
    <img src="https://img.youtube.com/vi/ETZ5jntNiRg/maxresdefault.jpg" alt="Un agent IA prend des photos dans GTA VI avec ShutterSIX MCP" width="760">
  </a>
  <br>
  <em>▶ <a href="https://youtu.be/ETZ5jntNiRg">Voir la démo live sur YouTube : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP</a></em>
</p>

| 1 appel `shoot_photo` (85 mm Golden Hour, Autofocus Bokeh, DLSS 5 2 passes) | Nuit sous la pluie 35 mm + Lumières Studio + DLSS 5 3 passes |
| :---: | :---: |
| ![Portrait 85 mm Golden Hour par ShutterSIX MCP](docs/media/mcp-onecall-portrait.jpg) | ![Lumières studio nuit et DLSS 5 3 passes par ShutterSIX MCP](docs/media/mcp-studio-lights-3x.jpg) |
| **Standalone DLSS 5 NR 2 passes (sans NR VODKA) · 1 appel `shoot_photo` Sunset Miami** | **Comparaison Dual NR autonome (`NR OFF` vs `Standalone NR 2 passes`, 4K)** |
| ![Sunset Miami 50 mm en DLSS 5 NR Standalone 2 passes](docs/media/stdln-nr-sunset-portrait-2x.jpg) | ![Comparaison Dual NR Standalone OFF vs 2 passes](docs/media/stdln-nr-split-compare.jpg) |

#### Comment installer ShutterSIX MCP (en 1 phrase via ton IA, ou manuellement)
Un serveur **MCP (Model Context Protocol)** est un petit module local lancé automatiquement par ton application IA pour lui donner des outils (caméra, lumières, optiques, capture) :
- **Installation auto par ton IA (Antigravity, OpenCode, Claude Code, Codex, Cursor) :** colle simplement cette phrase dans le chat *(remplace par ton dossier de jeu)* :
  > *« Installe et configure le serveur MCP local ShutterSIX MCP dans `E:\vodkaGTA\VODKA\ShutterSix_MCP` : lance `pip install -r requirements.txt`, puis ajoute le serveur MCP `shuttersix` (`python E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py`) dans ta configuration MCP. »*
- **Ou en 1 commande CLI :** `claude mcp add shuttersix -- python "<DossierJeu>/ShutterSix_MCP/server.py"` · `codex mcp add shuttersix -- python "<DossierJeu>/ShutterSix_MCP/server.py"`
- **Puis active le pont dans GTA VI :** tiroir (`Insert`) → `Capture` → coche **`Local MCP Bridge (ShutterSIX MCP - Beta)`** (statut live `MCP: READY` / `MCP: CONNECTED` en bas à gauche). Pour la config manuelle fichier par fichier, voir **[Guide ShutterSIX MCP (FR)](docs/MCP_GUIDE_FR.md)** / **[ShutterSIX MCP Guide (EN)](docs/MCP_GUIDE_EN.md)**.

### Smart Rendering Handoff (compatible DLSS / FSR Frame Gen)
Fonctionne sous **Tequila** (`v0.6.0`), **Beddie** (`v2.0.0`), **Darner**, **VODKA** (jusqu'à `v0.9.2`, `mods\`) et **VISE** (`v0.9.10`, `plugins\`) :
- **Avec ReShade (`PIPE: RESHADE`) :** `ShutterSix.asi` n'installe aucun hook DX12 `Present` et délègue tout à `ShutterSix_Pipe.addon64` via mémoire partagée lock-free (`512` octets). Zéro double hook, zéro crash Frame Gen, et l'interface/toasts s'affichent sans jamais ouvrir `Home`.
- **Sans ReShade (`PIPE: STANDALONE`) :** bascule automatiquement sur le rendu DX12 intégré de `ShutterSix.asi`.

---

## Raccourcis (AZERTY / QWERTY auto + Manette)

La disposition clavier est détectée automatiquement au premier lancement et **chaque touche est modifiable à chaud** dans l'onglet `Keys`. Zéro conflit avec GTA VI, VODKA (`F5–F10`) et ReShade (`Home`).

Le tiroir a huit onglets : `Camera` (FreeCam, Timestop, Time & Frame Control, rail 35 mm, DoF, guides, slots, mouvement), `Studio` (Stage avec `Show Stage` et `Dark World`, lumières studio, studios sauvegardés), `People` (troupe, poses, expressions, acteur), `World` (heure, météo, phares, mises en situation, scènes), `Motion` (plans vidéo, chemins caméra), `Look` (LUTs, filtres, DLSS 5), `Capture` (RAW multi-passes, hotsampling, gardes viewport, MCP) et `Keys`.

| Action | AZERTY | QWERTY | Manette XInput |
| :--- | :--- | :--- | :--- |
| Activer / Quitter FreeCam (et Mode Photo) | `End` / `Ctrl+Shift+P` | `End` / `Ctrl+Shift+P` | — |
| Ouvrir / Fermer le tiroir | `Insert` | `Insert` | `LB + RB + Y` |
| **Déclencher la capture (RAW/EXR/PNG/Mask)** | **`F12` / `Numpad 1`** | **`F12` / `Numpad 1`** | **`A`** *(FreeCam active, tiroir fermé)* |
| **Zoom avant / arrière (focale 35 mm)** | **`3` / `4` · Molette** | **`3` / `4` · Molette** | **`D-pad Haut` (+) / `D-pad Bas` (−)** |
| Déplacement horizontal | `Z` `Q` `S` `D` | `W` `A` `S` `D` | Stick gauche *(DJI : stick droit)* |
| Monter / Descendre | `6` / `5` | `6` / `5` | `RT` / `LT` *(DJI : stick gauche haut / bas)* |
| Regarder | Souris | Souris | Stick droit *(DJI : stick gauche tourne, `RT` / `LT` inclinent)* |
| Roulis gauche / droite | `1` / `2` | `1` / `2` | `D-pad Gauche` / `D-pad Droite` *(tiroir fermé)* ou `LB` / `RB` |
| Vitesse rapide / Micro-précision | `Shift` / `Ctrl` | `Shift` / `Ctrl` | Clic stick gauche (`LS`) |
| Vitesse + / − | `+` / `-` | `+` / `-` | — |
| Réinitialiser roulis & FOV | `B` | `B` | `Y` ou `R3` |
| Téléporter le joueur ici | `Ctrl+T` | `Ctrl+T` | `LB + RB + A` |
| Timestop (Pause / Reprise) | `P` / `Numpad 0` | `P` / `Numpad 0` | — |
| Cacher / montrer Stage | `Numpad 2` | `Numpad 2` | — |
| Frame-Skip (`+N` images) | `.` / `PageDown` | `.` / `PageDown` | — |
| Masquer le HUD du jeu | `Suppr` (`Delete`) | `Delete` | — |
| Bandeau télémétrie / Changer de coin | `PageUp` / `Ctrl+PageUp` | `PageUp` / `Ctrl+PageUp` | — |
| Slots caméra 1–5 (Sauver / Rappeler) | `Ctrl` + `F1–F4`, `Numpad 5` / touche seule | `Ctrl` + `F1–F4`, `Numpad 5` / touche seule | Onglet `Camera` (`Save` / `1–5` en un clic) |

---

## Installation

### Option 1 — Installeur Windows classique (Recommandé)
Lance **`ShutterSix-Setup-v0.11.2.exe`** (Inno Setup 6, sans droits admin, désinstalleur Windows propre) :
1. Trouve ton dossier **Tequila / Beddie / Darner / VODKA** et te le montre, pour que tu puisses choisir un autre launcher. Le mod va dans `plugins\` avec **VISE**, dans `mods\` sans lui — et il remonte d'un niveau si tu pointes directement `mods\`.
2. Inclut **ReShade 6.9.1 Add-on Support** + preset `ShutterSix_Default.ini` + shader `ShutterSix_Optics.fx` (avec alerte si un autre `dxgi.dll` est déjà présent).
3. Te laisse cocher ou non **ShutterSixPLUS (40 LUTs gratuites)** et le module optionnel **ShutterSIX MCP (Bêta)** (`ShutterSix_MCP\`) et installe les guides hors-ligne dans `ShutterSix_Docs\`.
4. Installe l'**appli compagnon** avec un raccourci dans le menu Démarrer et, si tu laisses la case cochée, un raccourci sur le bureau.

### Option 2 — Archive ZIP / PowerShell
Décompresse `ShutterSix-v0.11.2-Full-With-ShutterSixPLUS.zip` (ou `Core.zip`) et exécute :
```powershell
.\install_shuttersix.ps1
```

---

## Ressources, Stack Technique & Crédits

ShutterSix est publié sous licence **GNU GPL v3** ([LICENSE](LICENSE)) et remercie chaleureusement tous les projets open-source et créateurs communautaires sur lesquels il s'appuie (licences complètes dans [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)) :

| Ressource | Rôle dans ShutterSix | Licence |
| :--- | :--- | :--- |
| **[PEVsufferer/ViceCam](https://github.com/PEVsufferer/ViceCam)** | Base du fork upstream (v1.2.1 `bd33776`) | GPL-3.0-or-later |
| **[letilav0/VISE](https://github.com/letilav0/VISE)** | Pont natif standalone, découverte `.pdata`, invoker & fault guard | MIT |
| **[CaullenOmdahl/vi-spectator-cam](https://github.com/CaullenOmdahl/vi-spectator-cam)** | Cycle de vie caméra scriptée, base Z-up & amorti de vol | MIT |
| **[crosire/reshade](https://github.com/crosire/reshade)** | Add-on API `v6.8.0` (ABI 20) & runtime inclus `v6.9.1.2251` Add-on Support + `ReShade.fxh` | BSD-3-Clause |
| **[ocornut/imgui](https://github.com/ocornut/imgui)** | Interface Rangefinder, tiroir, bandeau télémétrie & toasts (`v1.93.1`) | MIT |
| **[TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook)** | Hooks x64 DXGI/D3D12, XInput et `_nvngx.dll` (`v1.3.4`) | BSD-2-Clause |
| **[syoyo/tinyexr](https://github.com/syoyo/tinyexr)** + **miniz** | Export OpenEXR 16-bit `FP16` (`v1.0.13`) | BSD-3-Clause / MIT |
| **[nothings/stb](https://github.com/nothings/stb)** | Encodage PNG sans perte et masques (`stb_image_write.h`) | MIT / Public Domain |
| **[nlohmann/json](https://github.com/nlohmann/json)** | Sidecars EXIF JSON, chemins caméra & rigs lumière (`v3.12.0`) | MIT |
| **skuza-oss/vodka** *(R.I.P.)* | Couche d'exécution PC d'origine & hôte DLSS 5 Neural Rendering (arrêtée en `v0.9.2`) | Communauté |
| **Presets communautaires DLSS 5** | Inspirations clean-room pour les filtres et le multi-passes créditées à **`ghostinthecamera/GITC-Uplift`**, **`wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass`**, **`Dagherbou/OptiScaler_DLSSNR`**, **`janblade/OptiScaler-F5-DLSSNR-Multipass`** et **`zmodelerlover/OpenNR-ReShade`** | Crédit communautaire |

---

## Soutenir ShutterSix

ShutterSix et le pack de 40 LUTs **ShutterSixPLUS** sont open-source (GPL v3) et gratuits pour toujours. Si ShutterSix t'aide à sortir tes plus beaux clichés de Leonida, tu peux faire un don libre du montant de ton choix :

- **[Faire un don libre sur Streamlabs](https://streamlabs.com/t12lve/tip)**

