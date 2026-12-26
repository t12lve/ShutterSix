//! From a mix of layers to the commands of the mod, in the order that works, and back.
//!
//! Order: FreeCam, sky, camera, subject, cast, stage, lamps, lens, look. The stage goes behind the subject as the
//! camera sees it and eyes turn to where the camera is, so the camera comes before them.

use crate::catalog::{catalog, eye_of, mid_of};
use crate::geometry::*;
use crate::preset::*;
use crate::protocol::LinkError;
use crate::transport::{Patience, Transport};
use serde::{Deserialize, Serialize};
use serde_json::{json, Map, Value};
use std::sync::Mutex;
use std::time::Duration;

/// Who gets the pose and the camera: -1 = the character of the player, 0.. = the cast.
pub const PLAYER: i64 = -1;

/// What this mod can do beyond the first version of its catalogue.
#[derive(Debug, Clone, Default, PartialEq, Serialize)]
pub struct Abilities {
    pub poses: Vec<String>,
    pub faces: Vec<String>,
    pub ped_models: Vec<String>,
    /// Absent = this mod has no face marks.
    pub marks: Option<Vec<String>>,
    /// Absent = nothing can be put in hands.
    pub hand_items: Option<Vec<String>>,
    /// This mod takes any model of the game by its name.
    pub add_ped_model: bool,
}

impl Abilities {
    pub fn read(catalog: &Value) -> Self {
        let list = |key: &str| -> Option<Vec<String>> {
            Some(catalog.get(key)?.as_array()?.iter().filter_map(|v| v.as_str().map(String::from)).collect())
        };
        Self {
            poses: list("poses").unwrap_or_default(),
            faces: list("faces").unwrap_or_default(),
            ped_models: list("ped_models").unwrap_or_default(),
            marks: list("marks"),
            hand_items: list("hand_items"),
            add_ped_model: catalog["add_ped_model"] == true,
        }
    }
}

/// Something that did not go as asked. `code` is for the page, `detail` completes the sentence.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Note {
    pub code: &'static str,
    pub detail: String,
}

#[derive(Debug, Default, Serialize)]
pub struct Report {
    /// Layers that went to the game.
    pub done: Vec<&'static str>,
    pub notes: Vec<Note>,
}

impl Report {
    fn note(&mut self, code: &'static str, detail: impl Into<String>) {
        let note = Note { code, detail: detail.into() };
        if !self.notes.contains(&note) {
            self.notes.push(note);
        }
    }
}

pub struct Engine<'a> {
    pub link: &'a dyn Transport,
    pub abilities: &'a Abilities,
}

/// The subject of the picture.
struct Subject {
    actor: i64,
    pos: Vec3,
    heading_deg: f64,
    eye_m: f64,
    mid_m: Option<f64>,
}

impl Subject {
    fn head(&self) -> Vec3 {
        [self.pos[0], self.pos[1], self.pos[2] + self.eye_m - ORIGIN_UP_M]
    }
}

fn vec3(v: &Value) -> Option<Vec3> {
    Some([v.get(0)?.as_f64()?, v.get(1)?.as_f64()?, v.get(2)?.as_f64()?])
}

fn num(v: &Value) -> f64 {
    v.as_f64().unwrap_or(0.0)
}

fn person(state: &Value, actor: i64) -> Option<&Value> {
    if actor == PLAYER { Some(&state["player"]) } else { state["cast"].get(usize::try_from(actor).ok()?) }
}

fn subject(state: &Value, actor: i64, act: Option<&Act>) -> Option<Subject> {
    let who = person(state, actor)?;
    let pose = act.and_then(|a| a.pose.as_deref()).or(who["pose"].as_str()).unwrap_or("none");
    let (eye_m, mid_m) = (eye_of(pose), mid_of(pose));
    Some(Subject { actor, pos: vec3(&who["pos"])?, heading_deg: num(&who["heading_deg"]), eye_m, mid_m })
}

/// Height of the aim point from the middle of the character.
fn aim_up(shot: &Shot, s: &Subject) -> f64 {
    let height = match shot.aim {
        Aim::Eyes => s.eye_m,
        Aim::Chest => s.mid_m.unwrap_or((s.eye_m - 0.3).max(0.15)),
        Aim::Body => s.mid_m.unwrap_or(s.eye_m * 0.55),
    };
    height + shot.aim_up_m - ORIGIN_UP_M
}

fn near_clip(shot: &Shot) -> f64 {
    if shot.fisheye.is_some() { 0.02 } else { NEAR_CLIP_M }
}

fn frame_args(shot: &Shot, s: &Subject) -> Value {
    let mut args = json!({
        "azimuth_deg": shot.azimuth_deg, "elevation_deg": shot.elevation_deg, "distance_m": shot.distance_m,
        "focal_mm": shot.focal_mm, "roll_deg": shot.roll_deg, "height_offset_m": aim_up(shot, s),
        "rule_of_thirds_x": shot.thirds_x, "rule_of_thirds_y": shot.thirds_y, "near_clip": near_clip(shot),
        "activate": true, "wait_ms": 80,
    });
    if s.actor != PLAYER {
        args["target"] = json!(s.pos); // frame_subject follows only the player by itself
        args["heading_deg"] = json!(s.heading_deg);
    }
    args
}

fn optics_args(shot: &Shot) -> Value {
    let mut args = json!({
        "fisheye_mode": if shot.fisheye.is_some() { "stereographic" } else { "off" },
        "optical_dof_enabled": shot.aperture.is_some(),
        "native_dof_disabled": shot.aperture.is_some(),
    });
    if let Some(f) = &shot.fisheye {
        args["fisheye_strength"] = json!(f.strength);
        args["fisheye_circular"] = json!(f.circular);
        args["fisheye_chromatic"] = json!(f.chromatic);
    }
    if let Some(stop) = shot.aperture {
        args["dof_aperture_fstop"] = json!(stop);
        args["dof_focus_dist"] = json!(depth_of(shot.distance_m, near_clip(shot)));
    }
    args
}

fn sky_args(light: &Light) -> Option<Value> {
    let mut args = Map::new();
    if let Some(hour) = light.hour {
        args.insert("time_of_day_hours".into(), json!(hour));
        args.insert("clock_paused".into(), json!(true));
    }
    for (key, v) in [("wetness", light.wetness), ("puddles", light.puddles)] {
        if let Some(v) = v {
            args.insert(key.into(), json!(v));
        }
    }
    if let Some(w) = &light.weather {
        args.insert("weather".into(), json!(w));
    }
    (!args.is_empty()).then_some(Value::Object(args))
}

fn lamp_args(lamp: &Lamp, s: &Subject) -> Value {
    let mut args = json!({
        "action": "add", "name": lamp.role, "enabled": true, "type": "point", "intensity": lamp.intensity,
        "range": lamp.range_m, "cast_shadows": lamp.beam,
    });
    match lamp.rgb {
        Some(rgb) => args["rgb"] = json!(rgb),
        None => args["kelvin"] = json!(lamp.kelvin.unwrap_or(5600.0)),
    }
    if lamp.on_camera {
        args["attach"] = json!("camera");
        args["pos"] = json!([0.12, 0.0, 0.18]); // where a flash sits
        return args;
    }
    let local = orbit_local(lamp.azimuth_deg, lamp.elevation_deg, lamp.distance_m);
    let up = s.eye_m - ORIGIN_UP_M;
    let base = if s.actor == PLAYER {
        args["attach"] = json!("subject"); // stays with the player when they move
        args["pos"] = json!([local[0], local[1], local[2] + up]);
        0.0
    } else {
        args["attach"] = json!("world");
        args["pos"] = json!(orbit(s.head(), s.heading_deg, lamp.azimuth_deg, lamp.elevation_deg, lamp.distance_m));
        s.heading_deg
    };
    if lamp.beam {
        let (pitch, yaw) = look(local, [0.0; 3]);
        args["type"] = json!("spot");
        args["dir_pitch_deg"] = json!(pitch);
        args["dir_yaw_deg"] = json!(wrap(yaw + base));
        args["inner_cone_deg"] = json!(26.0);
        args["outer_cone_deg"] = json!(48.0);
    }
    args
}

/// The mod puts the n-th person beside the player: right, left, further right... This is where.
fn arrival_side(n: usize, in_vehicle: bool) -> f64 {
    let side = if in_vehicle { 1.3 } else { 0.0 } + 0.9 * (n / 2 + 1) as f64;
    if n % 2 == 0 { side } else { -side }
}

struct Place {
    right: f64,
    front: f64,
    turn_deg: f64,
}

/// `add_ped` has no position: the person arrives beside the player and `move` counts along the axes of the camera.
fn arrival_move(n: usize, to: &Place, player_heading: f64, camera_yaw: f64, in_vehicle: bool) -> Value {
    let (right, front) = axes(player_heading);
    let side = to.right - arrival_side(n, in_vehicle);
    let d = [side * right[0] + to.front * front[0], side * right[1] + to.front * front[1]];
    let (cam_right, cam_front) = axes(camera_yaw);
    json!({
        "right_m": d[0] * cam_right[0] + d[1] * cam_right[1],
        "away_m": d[0] * cam_front[0] + d[1] * cam_front[1],
        "turn_deg": to.turn_deg,
    })
}

fn partner(model: &str, player_model: &str) -> String {
    match model {
        "partner" if player_model == "lucia" => "jason".into(),
        "partner" => "lucia".into(),
        other => other.into(),
    }
}

/// Everything that `apply` can change, read before it does.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Before {
    pub state: Value,
    pub lights: Value,
    pub stage: Value,
}

impl Engine<'_> {
    pub async fn call(&self, cmd: &str, args: Value) -> Result<Value, LinkError> {
        self.link.call(cmd, args, Patience::COMMAND).await
    }

    pub async fn before(&self) -> Result<Before, LinkError> {
        Ok(Before {
            state: self.call("get_state", json!({})).await?,
            lights: self.call("studio_lights", json!({ "action": "list" })).await?,
            stage: self.call("stage", json!({ "action": "list", "wait_ms": 0 })).await?,
        })
    }

    fn usable_marks(&self, wanted: &[String], report: &mut Report) -> Option<Vec<String>> {
        let Some(has) = &self.abilities.marks else {
            if !wanted.is_empty() {
                report.note("no_marks", "");
            }
            return None;
        };
        let (ok, missing): (Vec<_>, Vec<_>) = wanted.iter().cloned().partition(|m| has.contains(m));
        for m in missing {
            report.note("no_mark", m);
        }
        Some(ok)
    }

    /// The things in hands that this mod has. Says those it does not have: one unknown name and it refuses the rest.
    fn hands(&self, args: &mut Value, right: &Option<String>, left: &Option<String>, report: &mut Report) {
        for (key, id) in [("right_hand", right), ("left_hand", left)] {
            let Some(id) = id else { continue };
            match &self.abilities.hand_items {
                Some(list) if id == "none" || list.contains(id) => args[key] = json!(id),
                _ if id == "none" => {}
                _ => report.note("no_hand_item", id.clone()),
            }
        }
    }

    fn has_pose(&self, pose: &str, report: &mut Report) -> bool {
        // An empty list = the catalogue was not read yet: let the mod answer.
        let ok = self.abilities.poses.is_empty() || self.abilities.poses.iter().any(|p| p == pose);
        if !ok {
            report.note("no_pose", pose);
        }
        ok
    }

    pub async fn apply(&self, mix: &Mix, actor: i64, before: &Before) -> Result<Report, LinkError> {
        let mut report = Report::default();
        let state = &before.state;
        let Some(who) = subject(state, actor, mix.act.as_ref()) else {
            return Err(LinkError::Refused("nobody there".into()));
        };
        if state["camera"]["cutscene_playing"] == true {
            report.note("cutscene", "");
        }
        let some = |n: Option<usize>| n.is_some_and(|n| n > 0);
        let set = mix.light.as_ref().is_some_and(|l| some(l.lamps.as_ref().map(Vec::len)) || some(l.stage.as_ref().map(Vec::len)));
        let needs_photo = mix.act.is_some() || mix.cast.is_some() || set;
        let open = state["camera"]["active"] == true || state["camera"]["photo_mode_live"] == true;
        if mix.shot.is_some() || (needs_photo && !open) {
            // The mod lets poses go ten seconds after FreeCam and Photo Mode close.
            self.call("set_mode", json!({ "freecam": true, "hide_hud": true })).await?;
        }
        if let Some(sky) = mix.light.as_ref().and_then(sky_args) {
            self.call("set_atmosphere", sky).await?;
        }
        if let Some(shot) = &mix.shot {
            self.call("frame_subject", frame_args(shot, &who)).await?;
            report.done.push("shot");
        }
        if let Some(act) = &mix.act {
            self.act(act, actor, state, &mut report).await?;
        }
        if let Some(cast) = &mix.cast {
            if actor == PLAYER {
                self.cast(cast, state, &mut report).await?;
            } else {
                report.note("cast_kept", ""); // it would remove the subject
            }
        }
        if let Some(light) = &mix.light {
            self.stage(light, actor, before, &mut report).await?;
            if let Some(lamps) = &light.lamps {
                self.call("studio_lights", json!({ "action": "clear" })).await?;
                for lamp in lamps {
                    self.call("studio_lights", lamp_args(lamp, &who)).await?;
                }
            }
            report.done.push("light");
        }
        if let Some(shot) = &mix.shot {
            self.call("set_optics", optics_args(shot)).await?;
        }
        if let Some(light) = &mix.light {
            self.look(light, &mut report).await?;
        }
        let wants_reshade = mix.shot.as_ref().is_some_and(|s| s.aperture.is_some() || s.fisheye.is_some())
            || mix.light.as_ref().is_some_and(|l| l.lut.as_ref().is_some_and(|x| !x.is_empty()));
        if wants_reshade && state["pipe_active"] != true {
            report.note("no_reshade", ""); // the mod takes these values and nothing shows
        }
        if mix.act.is_some() || mix.cast.is_some() {
            self.verify(mix, actor, &mut report).await?;
        }
        Ok(report)
    }

    async fn act(&self, act: &Act, actor: i64, state: &Value, report: &mut Report) -> Result<(), LinkError> {
        let mut args = json!({ "actor": actor });
        if let Some(pose) = &act.pose {
            if actor == PLAYER && state["player"]["in_vehicle"] == true && pose != "none" {
                report.note("in_vehicle", "");
            } else if self.has_pose(pose, report) {
                args["pose"] = json!(pose);
                if catalog().poses.get(pose).is_some_and(|p| p.wall) {
                    report.note("needs_wall", "");
                }
            }
        }
        if let Some(face) = &act.face {
            args["face"] = json!(face);
        }
        if let Some(look) = act.look {
            args["look_at_camera"] = json!(look);
        }
        if let Some(marks) = act.marks.as_ref().and_then(|m| self.usable_marks(m, report)) {
            args["marks"] = json!(marks);
        }
        self.hands(&mut args, &act.right_hand, &act.left_hand, report);
        self.call("set_actor", args).await?;
        report.done.push("act");
        Ok(())
    }

    /// The argument that brings this person: the catalogue of the mod first, then any model by its name.
    pub fn add_key(&self, model: &str) -> Option<&'static str> {
        if catalog().people.iter().any(|p| p == model) {
            Some("add_ped")
        } else {
            self.abilities.add_ped_model.then_some("add_ped_model")
        }
    }

    async fn cast(&self, cast: &Cast, state: &Value, report: &mut Report) -> Result<(), LinkError> {
        if state["cast"].as_array().is_some_and(|c| !c.is_empty()) {
            self.call("set_actor", json!({ "clear_cast": true })).await?;
        }
        if !cast.people.is_empty() {
            // The camera moved since `state`. The mod counts along the yaw that it reports now.
            let now = self.call("get_state", json!({})).await?;
            let (heading, yaw) = (num(&now["player"]["heading_deg"]), num(&now["camera"]["yaw"]));
            let player_model = now["player"]["model"].as_str().unwrap_or("");
            let mut n = 0;
            for p in &cast.people {
                let model = partner(&p.model, player_model);
                let Some(add) = self.add_key(&model) else {
                    report.note("no_models", model);
                    continue;
                };
                let to = Place { right: p.right_m, front: p.front_m, turn_deg: p.turn_deg };
                let mut args = json!({
                    add: model, "at_camera": false, "actor": n,
                    "pose": if self.has_pose(&p.pose, report) { &p.pose } else { "none" }, "face": p.face,
                    "move": arrival_move(n, &to, heading, yaw, now["player"]["in_vehicle"] == true),
                });
                if p.look {
                    args["look_at_camera"] = json!(true);
                }
                if let Some(marks) = self.usable_marks(&p.marks, report).filter(|m| !m.is_empty()) {
                    args["marks"] = json!(marks);
                }
                self.hands(&mut args, &p.right_hand, &p.left_hand, report);
                match self.call("set_actor", args).await {
                    Err(LinkError::Refused(why)) => report.note("person_refused", format!("{}: {why}", p.model)),
                    other => {
                        other?;
                        n += 1;
                    }
                }
            }
        }
        report.done.push("cast");
        Ok(())
    }

    async fn empty_stage(&self) -> Result<(), LinkError> {
        self.call("stage", json!({ "action": "clear", "wait_ms": 60 })).await?;
        for _ in 0..20 {
            let now = self.call("stage", json!({ "action": "list", "wait_ms": 50 })).await?;
            if now["elements"].as_array().is_none_or(|e| e.is_empty()) {
                break;
            }
        }
        Ok(())
    }

    /// Adds a piece around someone. Gives the piece as the mod made it, or nothing when it said no.
    async fn add_piece(&self, preset: &str, actor: i64) -> Result<Option<Value>, LinkError> {
        let around = if actor == PLAYER { json!("character") } else { json!(actor) };
        let before = self.call("stage", json!({ "action": "list", "wait_ms": 0 })).await?;
        let had = before["elements"].as_array().map_or(0, Vec::len);
        let after = self.call("stage", json!({ "action": "add", "preset": preset, "around": around })).await?;
        Ok(after["elements"].as_array().filter(|e| e.len() > had).and_then(|e| e.last()).cloned())
    }

    async fn stage(&self, light: &Light, actor: i64, before: &Before, report: &mut Report) -> Result<(), LinkError> {
        let has = |b: &Before| b.stage["elements"].as_array().is_some_and(|e| !e.is_empty());
        if let Some(pieces) = &light.stage {
            if has(before) {
                self.empty_stage().await?;
            }
            for p in pieces {
                let Some(made) = self.add_piece(&p.preset, actor).await? else {
                    report.note("stage_refused", p.preset.clone());
                    continue;
                };
                let mut args = serde_json::to_value(p).unwrap_or_default();
                if let Some(map) = args.as_object_mut() {
                    map.remove("preset");
                    if !map.is_empty() {
                        map.insert("action".into(), json!("update"));
                        map.insert("index".into(), made["index"].clone());
                        self.call("stage", args).await?;
                    }
                }
            }
        }
        if let Some(dark) = light.dark_world {
            if dark || before.stage["dark_world"] == true {
                self.call("stage", json!({ "action": "update", "dark_world": dark, "visible": true })).await?;
            }
        }
        Ok(())
    }

    async fn look(&self, light: &Light, report: &mut Report) -> Result<(), LinkError> {
        let mut args = Map::new();
        if let Some(lut) = &light.lut {
            let found = if lut.is_empty() {
                Some(String::new())
            } else {
                // The mod takes any name in silence: a LUT that is not installed must be said here.
                let list = self.call("list_luts", json!({})).await?;
                let names = list["luts"].as_array().into_iter().flatten().filter_map(|l| l["name"].as_str());
                names.into_iter().find(|n| n.eq_ignore_ascii_case(lut)).map(String::from)
            };
            match found {
                Some(name) => drop(args.insert("lut_name".into(), json!(name))),
                None => report.note("no_lut", lut.clone()),
            }
        }
        for (key, v) in [("lut_intensity", light.lut_strength), ("grain", light.grain), ("vignette", light.vignette)] {
            if let Some(v) = v {
                args.insert(key.into(), json!(v));
            }
        }
        if !args.is_empty() {
            self.call("set_color", Value::Object(args)).await?;
        }
        Ok(())
    }

    /// The mod queues poses and people for the next frames and says no with a toast in the game only. So look, a few times:
    /// a slow frame is not a refusal.
    async fn verify(&self, mix: &Mix, actor: i64, report: &mut Report) -> Result<(), LinkError> {
        let said = |code: &str| report.notes.iter().any(|n| n.code == code);
        let (ask_pose, tries) = (!said("in_vehicle") && !said("no_pose"), if said("cutscene") { 1 } else { 4 });
        let mut missing = Vec::new();
        for i in 0..tries {
            tokio::time::sleep(Duration::from_millis(if i == 0 { 250 } else { 500 })).await;
            let now = self.call("get_state", json!({})).await?;
            let who = person(&now, actor).cloned().unwrap_or_default();
            missing.clear();
            if let Some(act) = &mix.act {
                let refused = |key: &str, wanted: &Option<String>| wanted.clone().filter(|w| who[key] != json!(w));
                missing.extend(refused("pose", &act.pose).filter(|_| ask_pose).map(|p| ("pose_refused", p)));
                missing.extend(refused("face", &act.face).map(|f| ("face_refused", f)));
            }
            if let Some(cast) = mix.cast.as_ref().filter(|_| actor == PLAYER) {
                let there = now["cast"].as_array().map_or(0, Vec::len);
                if there < cast.people.len() {
                    missing.push(("people_missing", format!("{there}/{}", cast.people.len())));
                }
            }
            if missing.is_empty() {
                break;
            }
        }
        for (code, detail) in missing {
            report.note(code, detail);
        }
        Ok(())
    }

    /// Puts back the last `Before`. It leaves the history only when the way back is complete: one that broke off can be tried again.
    pub async fn undo(&self, history: &Mutex<Vec<Before>>) -> Option<Result<Report, LinkError>> {
        let before = history.lock().unwrap().last().cloned()?;
        let result = self.restore(&before).await;
        if result.is_ok() {
            history.lock().unwrap().pop();
        }
        Some(result)
    }

    /// One step of the way back. The mod says no: that is noted under `code` and the other steps still come. False = refused.
    async fn put(&self, cmd: &str, args: Value, code: &'static str, report: &mut Report) -> Result<bool, LinkError> {
        match self.call(cmd, args).await {
            Err(LinkError::Refused(why)) => {
                report.note(code, why);
                Ok(false)
            }
            other => other.map(|_| true),
        }
    }

    /// Puts back what `before` saw. People and walls only when they changed: they take seconds to come.
    pub async fn restore(&self, before: &Before) -> Result<Report, LinkError> {
        let mut report = Report::default();
        let now = self.before().await?;
        let (old, cam) = (&before.state, &before.state["camera"]);
        let sky = if old["time"]["override_time"] == true {
            json!({ "time_of_day_hours": old["time"]["time_of_day_hours"], "cycle_hours_per_second": old["time"]["cycle_hours_per_second"] })
        } else {
            json!({ "override_time": false })
        };
        let mut sky = sky;
        sky["clock_paused"] = old["time"]["clock_paused"].clone();
        for key in ["weather", "wetness", "puddles"] {
            sky[key] = old["atmosphere"][key].clone();
        }
        self.call("set_atmosphere", sky).await?;
        // The camera first, also when FreeCam was off: the places below are counted along it.
        let pose = |k: &str| cam[k].clone();
        self.call("set_camera_pose", json!({
            "pos": pose("pos"), "pitch": pose("pitch"), "yaw": pose("yaw"), "roll": pose("roll"),
            "vfov_deg": pose("vfov_deg"), "near_clip": pose("near_clip"), "activate": true, "wait_ms": 80,
        })).await?;

        let mut actor = json!({ "actor": PLAYER, "pose": old["player"]["pose"], "face": old["player"]["face"] });
        if self.abilities.marks.is_some() && old["player"]["marks"].is_array() {
            actor["marks"] = old["player"]["marks"].clone();
        }
        self.hands_back(&mut actor, &old["player"]);
        self.put("set_actor", actor, "undo_refused", &mut report).await?;
        self.restore_cast(old, &now.state, &mut report).await?;
        self.restore_stage(&before.stage, &now.stage, &mut report).await?;

        if before.lights["lights"] != now.lights["lights"] {
            self.call("studio_lights", json!({ "action": "clear" })).await?;
            for light in before.lights["lights"].as_array().into_iter().flatten() {
                let mut args = light.clone();
                if let Some(map) = args.as_object_mut() {
                    // A kelvin value turns the colour off and the other way round: send the one in use.
                    let unused = if map.get("use_kelvin") == Some(&json!(true)) { "rgb" } else { "kelvin" };
                    for key in [unused, "use_kelvin", "index"] {
                        map.remove(key);
                    }
                    map.insert("action".into(), json!("add"));
                    self.call("studio_lights", args).await?;
                }
            }
        }
        let mut optics = json!({ "native_dof_disabled": cam["native_dof_disabled"] });
        for key in ["fisheye_mode", "fisheye_strength", "fisheye_circular", "fisheye_chromatic", "optical_dof_enabled",
                    "dof_aperture_fstop", "dof_focus_dist", "dof_focus_uv"] {
            optics[key] = old["optics"][key].clone();
        }
        self.call("set_optics", optics).await?;
        let mut look = json!({});
        for key in ["lut_name", "lut_intensity", "grain", "vignette"] {
            look[key] = old["color"][key].clone();
        }
        self.call("set_color", look).await?;
        self.call("set_mode", json!({ "freecam": cam["active"], "hide_hud": old["atmosphere"]["hud_hidden"] })).await?;
        Ok(report)
    }

    fn hands_back(&self, args: &mut Value, was: &Value) {
        for key in ["right_hand", "left_hand"] {
            if was[key].is_string() {
                args[key] = was[key].clone();
            }
        }
    }

    async fn restore_cast(&self, old: &Value, now: &Value, report: &mut Report) -> Result<(), LinkError> {
        let empty = Vec::new();
        let list = |s: &Value| s["cast"].as_array().cloned().unwrap_or_default();
        // Someone who plays a pose moves a little.
        let stayed = |(a, b): (&Value, &Value)| {
            let near = vec3(&a["pos"]).zip(vec3(&b["pos"])).is_some_and(|(p, q)| (p[0] - q[0]).hypot(p[1] - q[1]) < 0.3);
            a["model"] == b["model"] && near
        };
        if list(old).len() == list(now).len() && list(old).iter().zip(list(now).iter()).all(stayed) {
            for (i, (a, b)) in list(old).iter().zip(list(now).iter()).enumerate() {
                let mut args = json!({ "actor": i });
                for key in ["pose", "face", "marks", "right_hand", "left_hand"] {
                    if a[key] != b[key] {
                        args[key] = a[key].clone();
                    }
                }
                if args.as_object().is_some_and(|m| m.len() > 1) {
                    self.put("set_actor", args, "undo_refused", report).await?;
                }
            }
            return Ok(());
        }
        if !list(now).is_empty() {
            self.call("set_actor", json!({ "clear_cast": true })).await?;
        }
        let state = self.call("get_state", json!({})).await?;
        let (Some(player), Some(heading)) = (vec3(&state["player"]["pos"]), state["player"]["heading_deg"].as_f64()) else {
            return Ok(());
        };
        let (right, front) = axes(heading);
        let mut n = 0;
        for a in old["cast"].as_array().unwrap_or(&empty) {
            let (Some(model), Some(pos)) = (a["model"].as_str().filter(|m| !m.is_empty()), vec3(&a["pos"])) else {
                report.note("person_lost", "");
                continue;
            };
            let d = [pos[0] - player[0], pos[1] - player[1]];
            let to = Place {
                right: d[0] * right[0] + d[1] * right[1],
                front: d[0] * front[0] + d[1] * front[1],
                turn_deg: wrap(num(&a["heading_deg"]) - heading),
            };
            let Some(add) = self.add_key(model) else {
                report.note("person_lost", model);
                continue;
            };
            let mut args = json!({
                add: model, "at_camera": false, "actor": n, "pose": a["pose"], "face": a["face"],
                "move": arrival_move(n, &to, heading, num(&state["camera"]["yaw"]), state["player"]["in_vehicle"] == true),
            });
            if self.abilities.marks.is_some() && a["marks"].as_array().is_some_and(|m| !m.is_empty()) {
                args["marks"] = a["marks"].clone();
            }
            self.hands_back(&mut args, a);
            if self.put("set_actor", args, "person_lost", report).await? {
                n += 1;
            }
        }
        Ok(())
    }

    async fn restore_stage(&self, old: &Value, now: &Value, report: &mut Report) -> Result<(), LinkError> {
        if old["elements"] != now["elements"] {
            if now["elements"].as_array().is_some_and(|e| !e.is_empty()) {
                self.empty_stage().await?;
            }
            let yaw = num(&self.call("get_state", json!({})).await?["camera"]["yaw"]);
            for piece in old["elements"].as_array().into_iter().flatten() {
                let preset = piece["preset"].as_str().unwrap_or("");
                let Some(made) = self.add_piece(preset, PLAYER).await? else {
                    report.note("stage_refused", preset);
                    continue;
                };
                let mut args = piece.clone();
                if let Some(map) = args.as_object_mut() {
                    for key in ["preset", "pos", "heading_deg"] {
                        map.remove(key);
                    }
                }
                args["action"] = json!("update");
                args["index"] = made["index"].clone();
                self.call("stage", args).await?;
                if let (Some(from), Some(to)) = (vec3(&made["pos"]), vec3(&piece["pos"])) {
                    let (right, away) = axes(yaw);
                    let d = [to[0] - from[0], to[1] - from[1]];
                    self.call("stage", json!({
                        "action": "move", "index": made["index"],
                        "right_m": d[0] * right[0] + d[1] * right[1], "away_m": d[0] * away[0] + d[1] * away[1],
                        "up_m": to[2] - from[2], "turn_deg": wrap(num(&piece["heading_deg"]) - num(&made["heading_deg"])),
                    })).await?;
                }
            }
        }
        if old["dark_world"] != now["dark_world"] || old["visible"] != now["visible"] {
            self.call("stage", json!({ "action": "update", "dark_world": old["dark_world"], "visible": old["visible"] })).await?;
        }
        Ok(())
    }
}

/// The picture on screen as a preset with one variant of each layer.
pub fn capture(before: &Before, id: String, name: String) -> Result<Preset, Note> {
    let state = &before.state;
    let fail = |code| Note { code, detail: String::new() };
    let who = subject(state, PLAYER, None).ok_or(fail("no_character"))?;
    let cam = &state["camera"];
    let eye = vec3(&cam["pos"]).ok_or(fail("no_camera"))?;
    let round = |v: f64, step: f64| (v / step).round() * step;
    let tidy = |v: f64| (v * 1000.0).round() / 1000.0;

    let head = who.head();
    let (azimuth, elevation, distance) = around(head, who.heading_deg, eye);
    if !(0.3..=80.0).contains(&distance) {
        return Err(fail("too_far"));
    }
    let vfov = num(&cam["vfov_deg"]).clamp(1.0, 145.0);
    let tan_v = (vfov / 2.0).to_radians().tan();
    let aspect = num(&state["viewport"]["width"]) / num(&state["viewport"]["height"]);
    let aspect = if aspect.is_finite() && aspect > 0.1 { aspect } else { 16.0 / 9.0 };
    // What the camera does not look at straight is the place of the subject in the frame.
    let (pitch, yaw) = look(eye, head);
    let off = |deg: f64| deg.clamp(-89.0, 89.0).to_radians().tan();
    let thirds_x = off(wrap(num(&cam["yaw"]) - yaw)) / (tan_v * aspect);
    let thirds_y = -off(num(&cam["pitch"]) - pitch) / tan_v;
    let optics = &state["optics"];
    let fisheye = optics["fisheye_mode"].as_str().is_some_and(|m| m != "off");
    let shot = Shot {
        name: None,
        focal_mm: tidy((24.0 / (2.0 * tan_v)).clamp(8.0, 600.0)),
        distance_m: tidy(distance),
        azimuth_deg: tidy(azimuth),
        elevation_deg: tidy(elevation.clamp(-85.0, 85.0)),
        roll_deg: tidy(wrap(num(&cam["roll"]))),
        aim: Aim::Eyes,
        aim_up_m: 0.0,
        thirds_x: tidy(thirds_x.clamp(-0.8, 0.8)),
        thirds_y: tidy(thirds_y.clamp(-0.8, 0.8)),
        aperture: (optics["optical_dof_enabled"] == true).then(|| tidy(num(&optics["dof_aperture_fstop"]).clamp(1.2, 22.0))),
        fisheye: fisheye.then(|| Fisheye {
            strength: num(&optics["fisheye_strength"]).clamp(0.0, 1.0),
            circular: optics["fisheye_circular"] == true,
            chromatic: num(&optics["fisheye_chromatic"]).clamp(0.0, 1.0),
        }),
    };
    let strings = |v: &Value| -> Vec<String> {
        v.as_array().into_iter().flatten().filter_map(|m| m.as_str()).filter(|m| catalog().marks.iter().any(|x| x == m)).map(String::from).collect()
    };
    let known_pose = |v: &Value| v.as_str().filter(|p| catalog().poses.contains_key(*p)).unwrap_or("none").to_string();
    let known_face = |v: &Value| v.as_str().filter(|f| catalog().faces.iter().any(|x| x == f)).unwrap_or("none").to_string();
    let hand = |v: &Value| v.as_str().filter(|s| *s == "none" || catalog().hand_items.iter().any(|x| x == s)).map(String::from);
    let held = |v: &Value| hand(v).filter(|s| s != "none");
    let act = Act {
        name: None,
        pose: Some(known_pose(&state["player"]["pose"])),
        face: Some(known_face(&state["player"]["face"])),
        look: None, // the mod does not tell
        marks: state["player"]["marks"].is_array().then(|| strings(&state["player"]["marks"])),
        right_hand: hand(&state["player"]["right_hand"]),
        left_hand: hand(&state["player"]["left_hand"]),
    };
    let (right, front) = axes(who.heading_deg);
    let people = state["cast"].as_array().into_iter().flatten().filter_map(|a| {
        let (pos, model) = (vec3(&a["pos"])?, a["model"].as_str()?);
        let d = [pos[0] - who.pos[0], pos[1] - who.pos[1]];
        let person = Person {
            model: catalog().people.iter().find(|p| *p == model).or_else(|| catalog().models.get(model))?.clone(),
            right_m: tidy(d[0] * right[0] + d[1] * right[1]),
            front_m: tidy(d[0] * front[0] + d[1] * front[1]),
            turn_deg: tidy(wrap(num(&a["heading_deg"]) - who.heading_deg)),
            pose: known_pose(&a["pose"]),
            face: known_face(&a["face"]),
            look: false,
            marks: strings(&a["marks"]),
            right_hand: held(&a["right_hand"]),
            left_hand: held(&a["left_hand"]),
        };
        (person.right_m.hypot(person.front_m) <= 20.0).then_some(person)
    });
    let lamps = before.lights["lights"].as_array().into_iter().flatten().take(MAX_LAMPS).filter_map(|l| {
        if l["enabled"] != true {
            return None;
        }
        let pos = vec3(&l["pos"])?;
        let on_camera = l["attach"] == "camera";
        let (az, el, dist) = match l["attach"].as_str()? {
            "camera" => (0.0, 0.0, 0.0),
            "subject" => around([0.0, 0.0, who.eye_m - ORIGIN_UP_M], 0.0, pos),
            _ => around(head, who.heading_deg, pos),
        };
        let kelvin = l["use_kelvin"] == true;
        Some(Lamp {
            role: l["name"].as_str().unwrap_or("Light").chars().filter(|c| !c.is_control()).take(40).collect(),
            azimuth_deg: tidy(az),
            elevation_deg: tidy(el),
            distance_m: tidy(dist.clamp(if on_camera { 0.0 } else { 0.2 }, 80.0)),
            kelvin: kelvin.then(|| num(&l["kelvin"]).clamp(1800.0, 12_000.0)),
            rgb: if kelvin { None } else { vec3(&l["rgb"]).map(|c| c.map(|x| tidy(x.clamp(0.0, 1.0)))) },
            intensity: num(&l["intensity"]).clamp(0.0, 50_000.0),
            range_m: num(&l["range"]).clamp(0.5, 120.0),
            beam: l["type"] == "spot",
            on_camera,
        })
    });
    let opt = |v: &Value| v.as_f64().map(tidy);
    let stage = before.stage["elements"].as_array().into_iter().flatten().filter_map(|e| {
        Some(Piece {
            preset: crate::catalog::STAGES.iter().find(|s| e["preset"] == **s)?.to_string(),
            hue: opt(&e["hue"]),
            saturation: opt(&e["saturation"]),
            brightness: opt(&e["brightness"]),
            light_on: e["light_on"].as_bool(),
            intensity: opt(&e["intensity"]),
            range_m: opt(&e["range_m"]),
            tilt_deg: opt(&e["tilt_deg"]),
        })
    });
    let weather = state["atmosphere"]["weather"].as_str().unwrap_or("game");
    let light = Light {
        name: None,
        hour: Some(round(num(&state["time"]["time_of_day_hours"]).clamp(0.0, 24.0), 0.01)),
        weather: Some(weather.into()),
        wetness: opt(&state["atmosphere"]["wetness"]),
        puddles: opt(&state["atmosphere"]["puddles"]),
        stage: Some(stage.collect()),
        dark_world: before.stage["dark_world"].as_bool(),
        lamps: Some(lamps.collect()),
        lut: state["color"]["lut_name"].as_str().map(String::from),
        lut_strength: opt(&state["color"]["lut_intensity"]),
        grain: opt(&state["color"]["grain"]),
        vignette: opt(&state["color"]["vignette"]),
    };
    let preset = Preset {
        schema: SCHEMA,
        id,
        name: Text::One(name),
        note: None,
        tags: Vec::new(),
        layers: Layers { shot: vec![shot], cast: vec![Cast { name: None, people: people.take(MAX_CAST).collect() }], act: vec![act], light: vec![light] },
    };
    preset.check().map_err(|p| Note { code: "not_a_preset", detail: p.at })?;
    Ok(preset)
}
