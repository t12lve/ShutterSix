# ShutterSIX MCP (Bêta) — Guide de Photographie IA (Français)

> **FONCTIONNALITÉ EN BÊTA** · **100 % gratuit · 100 % local · Zéro réseau · Opt-in**  
> **ShutterSIX MCP** est actuellement en **bêta** — les outils et réglages peuvent évoluer selon vos retours. ShutterSix n'ouvre aucun port TCP/UDP : le pont intégré écoute uniquement sur un tube nommé Windows local (`\\.\pipe\ShutterSix_MCP_v1`, flag noyau `PIPE_REJECT_REMOTE_CLIENTS`) et reste **désactivé par défaut** (`[mcp] enabled=0`).

> **100 % gratuit & Open-Source (GPL v3) :** **ShutterSIX MCP** ne coûte rien. D'éventuels frais peuvent uniquement venir du client ou fournisseur d'IA que tu choisis d'utiliser (abonnement ou clé API payante).  
> **Astuce pour essayer gratuitement :** certains clients comme **OpenCode** proposent des options gratuites (soumises à des limites d'utilisation), par exemple via des modèles **DeepSeek** — idéal pour découvrir ShutterSIX MCP sans frais. *(ShutterSix n'est en aucun cas affilié à OpenCode et cette mention ne constitue pas un partenariat commercial.)*

Pilote **ShutterSix** et le **Mode Photo natif de GTA VI** avec une simple phrase en français ou en anglais depuis n'importe quel agent IA compatible MCP : **Antigravity, OpenCode, Claude Desktop, Claude Code, Codex CLI, Cursor**, y compris avec des modèles rapides ou locaux (**Mistral, DeepSeek Flash, Qwen, Llama**).

<p align="center">
  <a href="https://youtu.be/ETZ5jntNiRg">
    <img src="https://img.youtube.com/vi/ETZ5jntNiRg/maxresdefault.jpg" alt="Un agent IA prend des photos dans GTA VI avec ShutterSIX MCP" width="720">
  </a>
  <br>
  <em>▶ <a href="https://youtu.be/ETZ5jntNiRg">Voir la démo live sur YouTube : un agent IA prend des photos dans GTA VI avec ShutterSIX MCP</a></em>
</p>

| 1 appel `shoot_photo` (85 mm Golden Hour, Autofocus Bokeh, DLSS 5 2 passes) | Nuit sous la pluie 35 mm + Lumières Studio + DLSS 5 3 passes |
| :---: | :---: |
| ![Portrait 85 mm Golden Hour par ShutterSIX MCP](media/mcp-onecall-portrait.jpg) | ![Lumières studio nuit et DLSS 5 3 passes par ShutterSIX MCP](media/mcp-studio-lights-3x.jpg) |

---

## 0. Qu'est-ce qu'un MCP et comment ça s'installe ?

Un **MCP (Model Context Protocol)** est une petite passerelle locale que ton application IA (OpenCode, Antigravity, Claude Desktop, Cursor…) lance automatiquement sur ton PC pour lui donner des outils concrets (ici : déplacer la caméra de ShutterSix, régler la météo/focale/bokeh/lumières et déclencher la capture RAW).

Pour installer **ShutterSIX MCP**, tu as deux options :

### Option express — Demander directement à ton outil IA (le plus simple)
Si tu utilises **Antigravity, OpenCode, Claude Code, Codex ou Cursor**, colle simplement cette phrase dans le chat (en adaptant ton dossier de jeu) :
> *« Installe et configure le serveur MCP local **ShutterSIX MCP** dans `E:\vodkaGTA\VODKA\ShutterSix_MCP` : installe ses dépendances avec `pip install -r requirements.txt`, puis ajoute le serveur MCP `shuttersix` (`python E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py`) dans ta configuration MCP. »*

Ou en une seule commande PowerShell si ton client possède une CLI :
- **Claude Code :** `claude mcp add shuttersix -- python "E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py"`
- **Codex CLI :** `codex mcp add shuttersix -- python "E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py"`

*(Il ne te restera qu'à cocher la case MCP dans le jeu à l'étape 2 !)*

### Option manuelle (3 étapes)
1. **Installer Python + le SDK MCP** (étape 1, une seule fois).
2. **Activer le pont local dans ShutterSix** (étape 2, une case à cocher en jeu).
3. **Copier le petit bloc de config dans ton application IA** et la redémarrer (étape 3).

---

## 1. Prérequis (2 minutes)

1. **ShutterSix `v0.5.0+`** installé dans GTA VI (`VODKA\mods\ShutterSix.asi` + `ShutterSix_Pipe.addon64` + `ShutterSix_Optics.fx` recommandés pour l'aperçu visuel, l'autofocus bokeh, les LUTs, DLSS 5 et la capture RAW EXR).
2. **Python 3.10+** installé sur Windows (`python --version`).
3. Installe le SDK MCP Python officiel une seule fois :
   ```powershell
   pip install -r tools\shuttersix-mcp\requirements.txt
   ```
   *(Si tu as utilisé l'installeur Windows, le serveur MCP est déjà copié dans `<DossierJeu>\ShutterSix_MCP\` — lance `pip install -r "<DossierJeu>\ShutterSix_MCP\requirements.txt"`.)*

---

## 2. Activer le pont MCP dans le jeu (Opt-in)

Au choix :

- **En jeu (instantané) :** lance GTA VI, ouvre le tiroir ShutterSix (**`Insert`**), onglet **`Capture`** → **`Viewport Guards`**, et coche **`Local MCP Bridge (ShutterSIX MCP - Beta)`**. Une pastille verte **`MCP BETA`** s'affiche dans l'en-tête du tiroir.
- **Via le fichier INI :** édite `%LOCALAPPDATA%\ShutterSix\ShutterSix.ini` et ajoute/modifie :
  ```ini
  [mcp]
  enabled=1
  ```
  *(Rechargé à chaud en moins de 500 ms, sans redémarrer le jeu.)*

---

## 3. Connecter ton agent IA (Configurations prêtes à copier)

Remplace `D:/ShutterSix/tools/shuttersix-mcp/server.py` par ton vrai chemin (par exemple `E:/vodkaGTA/VODKA/ShutterSix_MCP/server.py` si tu as utilisé l'installeur Windows). Tous les modèles de config sont aussi disponibles dans [`tools/shuttersix-mcp/configs/`](../tools/shuttersix-mcp/configs/).

### Google Antigravity
Ajoute dans `~/.gemini/antigravity/mcp_config.json` (ou la config MCP de ton workspace) :
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

### OpenCode (DeepSeek Flash, Mistral, Claude, GPT, Ollama…)
Ajoute dans `opencode.json` (racine du projet ou `~/.config/opencode/opencode.json`) :
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "shuttersix": {
      "type": "local",
      "command": ["python", "D:/ShutterSix/tools/shuttersix-mcp/server.py"],
      "enabled": true
    }
  }
}
```

### Claude Desktop
Ajoute dans `%APPDATA%\Claude\claude_desktop_config.json`, puis redémarre Claude Desktop :
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

### Claude Code (CLI)
Une seule commande dans PowerShell :
```powershell
claude mcp add shuttersix -- python D:/ShutterSix/tools/shuttersix-mcp/server.py
```

### OpenAI Codex CLI
Une seule commande dans PowerShell :
```powershell
codex mcp add shuttersix -- python D:/ShutterSix/tools/shuttersix-mcp/server.py
```
Ou manuellement dans `%USERPROFILE%\.codex\config.toml` :
```toml
[mcp_servers.shuttersix]
command = "python"
args = ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
```

### Cursor
Ajoute dans `.cursor/mcp.json` (ou les réglages MCP globaux de Cursor) :
```json
{
  "mcpServers": {
    "shuttersix": {
      "command": "python",
      "args": ["D:/ShutterSix/tools/shuttersix-mcp/server.py"]
    }
  }
}
```

---

## 4. Exemples en une seule phrase (pensé pour les petits modèles !)

ShutterSIX MCP embarque un outil studio tout-en-un appelé **`shoot_photo`**, spécialement conçu pour que les **petits modèles rapides** (**Mistral, DeepSeek Flash, Qwen, Llama**) réussissent autant que les gros modèles multimodaux. Le serveur calcule lui-même la géométrie 3D RAGE Z-up, la règle des tiers, la recherche floue dans tes 45 LUTs, et **l'autofocus réel sur le tampon de profondeur `R32F`** — l'IA n'a jamais besoin d'inventer des coordonnées XYZ ni des valeurs brutes de profondeur.

### Phrases prêtes à tester
- **Portrait 85 mm + Bokeh + Golden Hour :**  
  *« Prends un portrait 85 mm golden hour de mon perso en contre-plongée sur le tiers gauche avec un gros bokeh crémeux et capture en RAW. »*
- **Format vertical Instagram 4:5 + Masque cutout :**  
  *« Fais un cliché vertical 4:5 éditorial luxe plein pied avec bokeh portrait et masque cutout du joueur, puis capture. »*
- **Nuit néon pluvieuse + DLSS 5 2 passes :**  
  *« Cadre un plan large cinéma 21:9 de nuit sous la pluie façon néon avec DLSS 5 Photoreal 2 passes et capture en RAW. »*
- **Photo auto (Car Hero) :**  
  *« Prends une photo basse 35 mm coucher de soleil Miami sur la voiture avec masque cutout véhicule. »*
- **Fisheye skate :**  
  *« Fais un plan fisheye 12 mm très bas en angle cassé avec un rendu film vintage. »*
- **Mode visuel itératif (agents multimodaux — Antigravity, Claude, GPT) :**  
  *« Prépare un gros plan trois-quarts en Noir & Blanc, montre-moi d'abord l'aperçu `preview_frame` sans capturer pour qu'on peaufine ensemble, puis lance `capture_raw`. »*

---

## 5. Astuces pour les petits modèles (Mistral, DeepSeek Flash, LLM locaux)

Si tu utilises un petit modèle rapide ou sans vision :
1. **Formule une phrase claire** avec le type de plan (`portrait`, `closeup`, `full_body`, `wide_cinematic`, `car_hero`, `fisheye_skate`), l'angle (`front`, `three_quarter_right`, `low_heroic`, `high_angle`, `dutch_left`), l'ambiance (`golden_hour`, `sunset_miami`, `neon_night`, `rainy_cyber`, `noir_bw`, `kodak_cinema`, `vintage_film`, `luxury_editorial`) et le bokeh (`off`, `subtle`, `portrait`, `creamy`).
2. **Garde `autofocus=True` et `capture=True`** (valeurs par défaut) : `shoot_photo` lit automatiquement la vraie distance du sujet dans le depth buffer de GTA VI pour que le visage soit parfaitement net, puis sauvegarde le bundle complet `.exr` + `.png` + `_depth.tif` + `.json`.
3. Instruction système optionnelle à coller dans OpenCode / Mistral / Ollama :
   > *« Pour prendre une photo dans GTA VI, appelle toujours l'outil `shoot_photo` du serveur MCP `shuttersix` en une seule étape avec `autofocus=True`. N'invente jamais de coordonnées 3D ni de distance de profondeur brute. »*

---

## 6. Référence complète des outils MCP (21 outils + 4 ressources + 4 prompts)

| Outil | Rôle |
| :--- | :--- |
| **`shoot_photo`** | **Macro studio en 1 appel :** prise de contrôle FreeCam / Mode Photo natif, timestop, masquage HUD, cadrage polaire, règle des tiers, focale, ambiance/météo/LUT, autofocus depth + bokeh 6 lames, DLSS 5 NR, hotsampling et capture RAW. |
| `get_scene_state` | État complet en direct : caméra, `photo_mode_live`, position/cap du joueur, optique, LUT, DLSS 5 NR, atmosphère, viewport, slots, lumières, chemins. |
| `preview_frame` | Capture un aperçu JPEG propre post-FX (`<=1280px`, zéro UI/toast ShutterSix) renvoyé directement en `Image` MCP pour inspection visuelle. |
| `sample_depth` | Lit la vraie profondeur linéaire `R32F` au point `(u, v)` ou sur une zone 3×3 (`center`, `mid_left`…) et règle l'autofocus DoF optique en 1 clic (`apply_focus=True`). |
| `set_photo_mode` | Active/quitte la FreeCam (compatible Mode Photo natif et jeu libre), reset caméra, timestop, ralenti (`0.01x–4.0x`), frame-skip (`+1..+10`), masquage HUD, ouverture/fermeture tiroir. |
| `frame_subject` | Orbite polaire autour du joueur (`"player"`) ou d'un point `[x, y, z]` (`azimuth_deg`, `elevation_deg`, `distance_m`, `focal_mm`, `rule_of_thirds_x/y`, `roll_deg`). |
| `set_camera_pose` | Position absolue RAGE Z-up (`pos`, `pitch`, `yaw`, `roll`, `focal_mm`/`vfov_deg`, `near_clip`). |
| `move_camera` | Déplacement fin relatif à la caméra (`forward_m`, `right_m`, `up_m`, deltas d'angles et de focale). |
| `set_optics_and_bokeh` | Focale `12–600 mm`, roulis, near clip, bokeh 6 lames (`f/1.2–f/22`), désactivation DoF natif, Fisheye (`stereographic`/`equidistant`/`equisolid`), persistance LOD. |
| `list_luts` | Liste toutes les LUTs `.cube` installées (5 Starter + 40 ShutterSixPLUS + User). |
| `set_color_and_luts` | Applique une LUT `.cube` (recherche floue ; `""` la retire), intensité, grain, vignettage, bypass shaders. |
| `set_dlss5` | DLSS 5 NR (`off`/`live`/`capture_only`), 6 presets + Custom, `1–3` passes, style/structure/ton/peau et repli Standalone NR. |
| `set_atmosphere` | Heure (`0–24h`), cycle jour/nuit (`cycle_hours_per_second`), pause horloge, météo (`sun`, `rain`, `thunder`, `fog`, `clouds`, `overcast`, `mist`, `drizzle`, `hurricane` ; un autre nom renvoie une erreur), humidité, flaques, suppression barres noires, `release_world`. |
| `manage_studio_lights` | Lumières studio Point & Spot illimitées (attache `world`/`camera`/`subject`, Kelvin/RGB, cônes, sauvegarde/chargement JSON). `cast_shadows` donne de vraies ombres ; un spot demande alors une `intensity` plus haute. |
| `manage_slots_and_paths` | Sauvegarde/rappel des Slots caméra `1–5` et gestion complète des chemins Catmull-Rom Dolly Cam. |
| `play_video_shot` | Plan vidéo d'un départ à une arrivée : `mark="start"` / `"end"`, `shot_type` (`free`, `push_in`, `pull_out`, `truck_left/right`, `crane_up/down`, `orbit_left/right`, `dolly_zoom_in/out`), amplitude, `duration_sec` (`1–60`), `play`, `keep_as_path`. |
| `manage_scenes` | Sauver, charger (`here=True` autour du personnage, `here=False` au lieu d'origine), supprimer et lister des scènes complètes (phares `headlights` inclus : `game`/`on`/`off` ; les anciennes scènes restent sur `game`). `load_studio` prend seulement les murs et les lumières d'une scène, autour du personnage. `action="stage"` monte `duo_selfie`, `photo_shoot`, `beach_day`, `street_crew`, `club_night` ou `police_stop`. |
| `direct_cast` | Poses, expressions du visage, `marks=["black_eye", "mud"]` (blessures et saleté sur le visage ; la liste complète à chaque fois, `[]` nettoie), `look_at_camera=True/False` (oriente la tête et le regard de la personne sélectionnée vers la caméra active — fonctionne debout, avec poses et dans le Mode Photo natif), `right_hand="pistol"` / `left_hand="knife"` (**bêta** : un objet dans chaque main, `"none"` la vide ; une arme longue comme `"carbine"` prend les deux mains, donne-la donc seule), des actions figées comme `pose="dive_side"`, et jusqu'à 8 personnes ajoutées. `add_ped_model="<nom du modèle>"` ajoute n'importe quelle personne du jeu par son nom de modèle ; un nom qui n'est pas une personne est refusé. `actor=-1` désigne le personnage. `show_catalog=True` renvoie tous les noms. Attendre que chaque membre de la troupe soit `ready`. |
| `manage_stage` | ShutterSix Stage, fait de vrais objets du jeu : `add` pose un `preset` (`plain_wall`, `led_wall`, `studio_cove`, `black_box`, `colour_box`, `tunnel`, `cylinder`, `dome`, `real_box`, `obsidian_box`, `light_wall`, `backlight`, `led_rectangle`, `led_square`, `led_ring`, `shadow_blinds`, `shadow_window`, `shadow_leaves`, `light_tubes`) autour de `"character"`, `"vehicle"` ou d'un numéro de la troupe, puis `update` règle taille, `hue`, `saturation`, `brightness`, `light_on`, `intensity`, `range_m`. Aussi `fit`, `line_up`, `move`, `restore`, `remove`, `clear`, et `visible` / `dark_world` avec `update` (ajouter un volume fermé allume `dark_world` ; supprimer le dernier volume fermé l'éteint). 8 éléments au maximum. `real_box` = six vrais murs qui arrêtent la lumière du monde ; `black_box` = la même pièce en noir absolu (`obsidian_box` est identique à `black_box`). Pour une pièce, attends `real_walls` = 6 (il compte tous les objets du décor), éclaire avec `manage_studio_lights` ; de dehors d'une pièce ou d'un volume fermé, on voit l'intérieur. Toutes les nappes de lumière (`plain_wall`, `studio_cove`, `colour_box`, `tunnel`, `cylinder`, `dome` et `light_wall`) prennent la couleur et la luminosité de la première de la liste. `led_rectangle`, `led_square`, `led_ring` = un panneau LED derrière la tête, pour lesquels `height_m` = hauteur de son centre. `shadow_blinds`, `shadow_window`, `shadow_leaves` = un cache devant sa propre lampe : `depth_m` = distance de la lampe derrière lui, `tilt_deg` = son inclinaison, `light_on=False` garde seulement l'objet. `light_tubes` = quatre tubes fluorescents dans un cadre de taille fixe. |
| `set_actor_and_hotsampling` | Visibilité/invulnérabilité/déplacement/téléportation du joueur, gel des PNJ, phares (`headlights` : `game`, `on`, `off`, aussi dans l'onglet `World` ; vise le véhicule au milieu de l'image, sinon celui du joueur ou le dernier conduit) et Hotsampling sans bordure (`4:5`, `2:3`, `1:1`, `21:9`, `4K`, `6K`, `8K`, `restore_native`). |
| `capture_raw` | Déclenche l'export multi-passes complet (`.exr`, `.tif`, `.png`, `_depth.tif`, `_mask.png`, Dual NR, `.json`) et retourne les chemins exacts des fichiers écrits. |

**Ressources MCP :** `shuttersix://state`, `shuttersix://luts`, `shuttersix://presets`, `shuttersix://diagnostics`.  
**Prompts guidés MCP :** `take_portrait`, `cinematic_wide`, `editorial_instagram_4x5`, `car_hero_shot`.

---

## 7. Dépannage rapide

- **`ShutterSIX MCP bridge is not running on \\.\pipe\ShutterSix_MCP_v1`**  
  Vérifie que GTA VI tourne avec ShutterSix `v0.5.0+`, ouvre le tiroir (`Insert`) → onglet `Capture` → coche **`Local MCP Bridge (ShutterSIX MCP - Beta)`** (ou mets `[mcp] enabled=1` dans `%LOCALAPPDATA%\ShutterSix\ShutterSix.ini`).
- **`preview_frame` ou `capture_raw` indique que le pipe ReShade n'est pas actif**  
  L'aperçu visuel, l'autofocus depth, les LUTs, le bokeh optique, DLSS 5 et la capture RAW EXR nécessitent `ShutterSix_Pipe.addon64` sous ReShade 6.8/6.9 (badge `PIPE: RESHADE`). La caméra, le Mode Photo natif, la météo, les lumières studio et le hotsampling fonctionnent aussi en mode Standalone.
- **Vérifier le serveur MCP sans lancer GTA VI :**
  ```powershell
  python tools\shuttersix-mcp\test_mcp_server.py
  ```
