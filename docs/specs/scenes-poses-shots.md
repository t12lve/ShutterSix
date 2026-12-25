# Shots, scenes, poses, studio cast

Target version: 0.9.0. One release holds every part.

## Behaviour

### Shots (`Motion` tab)

- `Set Start` stores the current camera. `Set End` stores the current camera and selects `Free A > B`.
- Types: `Free A > B`, `Push In`, `Pull Out`, `Truck Left`, `Truck Right`, `Crane Up`, `Crane Down`, `Orbit Left`, `Orbit Right`, `Dolly Zoom In`,
  `Dolly Zoom Out`.
- `Free A > B` starts and ends exactly on the two stored cameras.
- Every other type needs the start and an amount only. The picture does not jump at the start: the aim offset between the
  camera and its subject, measured on the start camera, holds during the whole shot.
- The subject is the player character when it is in front of the camera and near. Else it is a point 5 m ahead.
- `Preview` moves the camera to any moment of the shot. `Play Shot` runs it. `Keep as Path` stores a copy in Camera Paths.
- Duration: 1 to 60 s. `Soft Start / Stop` eases the whole shot, not each part of it.
- A key can play and stop the shot. It has no default key.
- Camera Paths get the missing control for the duration of a new node.

### Scenes (`World` tab)

- A scene stores: camera, time, day cycle, weather, wetness, puddles, photo filter, fisheye, depth of field, LUT, grain,
  vignette, light rig, pose and expression of the character, the cast, and the stage.
- `Load Here` places camera and world lights around the character, as they were around it when the scene was saved.
- `Load at Origin` places them at the saved world position.
- 32 scenes at most. A name that exists already gets a number, so a save never replaces another scene.
- File: `%LOCALAPPDATA%\ShutterSix\ShutterSixScenes.json`, `schemaVersion` 1. It holds names (weather, filter, LUT), never list
  positions. ShutterSix ignores an unknown name. It never overwrites a file that it cannot read.

### Poses & cast (`People` tab), staged situations (`World` tab)

- 28 poses and 13 facial expressions, for the character and for each cast member. `None` stops them at once.
- 37 ped models, 8 cast members at most. The game picks face and clothes, so they differ each time.
- A pose, an expression and the cast live while FreeCam or native Photo Mode is open, plus 10 s. A cutscene ends them at once.
  Closing FreeCam does not: opening Photo Mode closes it.
- ShutterSix deletes only the peds that it created.
- Refused with a toast: no character, in a vehicle (poses and moves), in a cutscene, ninth cast member, unknown name.
- A turn or a move starts the pose again, because the game ignores a new heading during a pose.
- A move stops at an edge: more than 2 m of height difference, or no ground. A ped of a scene follows the same limit. Only
  `Add at Camera` goes down to the ground from any height.
- While time is held (and in native Photo Mode, via `src/rage/photo_pause.h`), the world runs during a creation, up to 12 s
  while a pose starts (depending on the pose), and 2 s after other changes. The game does nothing for peds in held time.
- A staged situation is a scene around the character, in a constant table (`src/world/situations.h`). It keeps filter, LUT and
  lens. It replaces cast and lights. When the player is Lucia, `Duo Selfie` brings Jason.
- `Load at Origin` brings the cast only within 60 m of the saved place: further away, the game has not loaded the ground.

## Measured in game (VISE, free roam, Jason, 2026-12-24)

- 37 of 37 models, 28 of 28 poses and 13 of 13 expressions. A ped takes 1 to 1.5 s.
- 20 creations and deletions in a row, 8 of them in hard pause, without a crash.
- Cast gone 10.0 to 10.1 s after FreeCam closed. A scene with a cast loads at the same offsets in another place.

Not tried: native Photo Mode, VODKA without VISE, Lucia as the player character, the buttons with a real mouse.

## Acceptance

- First and last camera of each shot are exact. `Orbit` keeps its distance and `Dolly Zoom` keeps the size of the subject
  within 2 %. An eased shot does not slow down in its middle. An old paths file reads as before.
- A scene survives save and load. `Load Here` is right after the character moved and turned.
- Everything works in native Photo Mode, with VISE and with VODKA alone.

## Assumptions

- DLSS 5 settings stay out of scenes: they depend on the computer.
- A shot does not move focus: camera paths compute focus values but do not send them to the ReShade add-on.
- The current shot stays outside the list of Camera Paths until `Keep as Path`. It uses the same player.
