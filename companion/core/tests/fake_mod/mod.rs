//! A mod without a game: the answers and the arithmetic of src/mcp/mcp_bridge.cpp and src/freecam.cpp, nothing drawn.
#![allow(dead_code)]

use s6_core::geometry::*;
use s6_core::protocol::LinkError;
use s6_core::transport::{Patience, Reply, Transport};
use serde_json::{json, Value};
use std::sync::Mutex;

pub struct FakeMod {
    pub state: Mutex<Value>,
    pub log: Mutex<Vec<(String, Value)>>,
    /// So many looks at the state before the queue of the mod is done.
    pub late: Mutex<u32>,
    /// The next command with this name and these words in it fails, once.
    pub trouble: Mutex<Option<(&'static str, &'static str, LinkError)>>,
}

const LUTS: &str = include_str!("../../../ui/data/luts.json");
const PEOPLE: &str = include_str!("../../../ui/data/people.json");

fn ids(file: &str, key: &str) -> Vec<Value> {
    let file: Value = serde_json::from_str(file).unwrap();
    file[key].as_array().unwrap().iter().map(|x| x["id"].clone()).collect()
}

fn f(v: &Value) -> f64 {
    v.as_f64().unwrap_or(0.0)
}

fn p3(v: &Value) -> Vec3 {
    [f(&v[0]), f(&v[1]), f(&v[2])]
}

impl FakeMod {
    /// `next`: the mod with face marks, frozen poses, things in hands and any model by its name.
    pub fn new(next: bool) -> Self {
        let mut state = json!({
            "version": "0.10.0", "runtime": "Fake", "pipe_active": true, "depth_available": true,
            "camera": { "active": false, "photo_mode_live": false, "cutscene_playing": false, "pos": [100.0, 200.0, 31.6],
                        "pitch": 0.0, "yaw": 0.0, "roll": 0.0, "vfov_deg": 50.0, "near_clip": 0.05, "native_dof_disabled": false },
            "player": { "valid": true, "in_vehicle": false, "pos": [100.0, 203.0, 31.0], "heading_deg": 137.0, "model": "lucia",
                        "pose": "none", "face": "none" },
            "cast": [], "slots": [],
            "time": { "paused": false, "time_of_day_hours": 13.2, "override_time": false, "cycle_hours_per_second": 0.0, "clock_paused": false },
            "atmosphere": { "weather": "game", "wetness": -1.0, "puddles": -1.0, "hud_hidden": false },
            "optics": { "fisheye_mode": "off", "fisheye_strength": 0.5, "fisheye_circular": false, "fisheye_chromatic": 0.0,
                        "optical_dof_enabled": false, "dof_focus_dist": 0.05, "dof_aperture_fstop": 2.8, "dof_focus_uv": [0.5, 0.5] },
            "color": { "lut_name": "", "lut_intensity": 1.0, "grain": 0.0, "vignette": 0.0 },
            "viewport": { "width": 2560, "height": 1440 }, "capture": { "busy": false },
            "_lights": [], "_stage": { "visible": true, "dark_world": false, "elements": [] }, "_next": next,
        });
        if next {
            Self::extras(&mut state["player"]);
        }
        Self { state: Mutex::new(state), log: Mutex::new(Vec::new()), late: Mutex::new(0), trouble: Mutex::new(None) }
    }

    fn extras(who: &mut Value) {
        who["marks"] = json!([]);
        for key in ["right_hand", "left_hand"] {
            who[key] = json!("none");
        }
    }

    fn view(s: &Value) -> Value {
        let mut out = s.clone();
        out.as_object_mut().unwrap().retain(|k, _| !k.starts_with('_'));
        out["lights_count"] = json!(s["_lights"].as_array().unwrap().len());
        out
    }

    pub fn answer(&self, cmd: &str, a: &Value) -> Result<Value, String> {
        self.log.lock().unwrap().push((cmd.into(), a.clone()));
        let mut guard = self.state.lock().unwrap();
        let s = &mut *guard;
        let set = |to: &mut Value, keys: &[&str]| {
            for k in keys {
                if !a[*k].is_null() {
                    to[*k] = a[*k].clone();
                }
            }
        };
        match cmd {
            "ping" => Ok(json!({ "version": s["version"], "runtime": s["runtime"], "pipe_active": s["pipe_active"] })),
            "get_state" => {
                let mut view = Self::view(s);
                let mut late = self.late.lock().unwrap();
                if *late > 0 {
                    *late -= 1;
                    (view["player"]["pose"], view["cast"]) = (json!("none"), json!([]));
                }
                Ok(view)
            }
            "list_luts" => Ok(json!({ "luts": ids(LUTS, "luts").iter().map(|n| json!({ "name": n })).collect::<Vec<_>>() })),
            "set_mode" => {
                if let Some(on) = a["freecam"].as_bool() { s["camera"]["active"] = json!(on) }
                if let Some(on) = a["timestop"].as_bool() { s["time"]["paused"] = json!(on) }
                if let Some(on) = a["hide_hud"].as_bool() { s["atmosphere"]["hud_hidden"] = json!(on) }
                Ok(Self::view(s))
            }
            "set_camera_pose" => {
                set(&mut s["camera"], &["pos", "pitch", "yaw", "roll", "vfov_deg", "near_clip"]);
                s["camera"]["active"] = json!(true);
                Ok(json!({}))
            }
            "frame_subject" => {
                let own = a["target"].is_null();
                let (base, heading) = if own { (p3(&s["player"]["pos"]), f(&s["player"]["heading_deg"])) } else { (p3(&a["target"]), f(&a["heading_deg"])) };
                let up = a["height_offset_m"].as_f64().unwrap_or(if own { 0.55 } else { 0.0 });
                let target = [base[0], base[1], base[2] + up];
                let pos = orbit(target, heading, f(&a["azimuth_deg"]), f(&a["elevation_deg"]), f(&a["distance_m"]));
                let (pitch, yaw) = look(pos, target);
                let tan_v = (vfov_of(f(&a["focal_mm"])) / 2.0).to_radians().tan();
                let aspect = f(&s["viewport"]["width"]) / f(&s["viewport"]["height"]);
                s["camera"]["pos"] = json!(pos);
                s["camera"]["yaw"] = json!(wrap(yaw + (f(&a["rule_of_thirds_x"]) * tan_v * aspect).atan().to_degrees()));
                s["camera"]["pitch"] = json!(pitch - (f(&a["rule_of_thirds_y"]) * tan_v).atan().to_degrees());
                s["camera"]["roll"] = a["roll_deg"].clone();
                s["camera"]["vfov_deg"] = json!(vfov_of(f(&a["focal_mm"])));
                s["camera"]["near_clip"] = a["near_clip"].clone();
                s["camera"]["active"] = json!(true);
                Ok(json!({}))
            }
            "set_atmosphere" => {
                set(&mut s["atmosphere"], &["weather", "wetness", "puddles"]);
                set(&mut s["time"], &["time_of_day_hours", "override_time", "clock_paused"]);
                if !a["time_of_day_hours"].is_null() { s["time"]["override_time"] = json!(true) }
                Ok(json!({}))
            }
            "set_optics" => {
                let keys = ["fisheye_mode", "fisheye_strength", "fisheye_circular", "fisheye_chromatic", "optical_dof_enabled",
                            "dof_focus_dist", "dof_aperture_fstop", "dof_focus_uv"];
                set(&mut s["optics"], &keys);
                set(&mut s["camera"], &["native_dof_disabled"]);
                Ok(json!({}))
            }
            "set_color" => {
                set(&mut s["color"], &["lut_name", "lut_intensity", "grain", "vignette"]);
                Ok(json!({}))
            }
            "studio_lights" => {
                let lights = s["_lights"].as_array_mut().unwrap();
                match a["action"].as_str().unwrap_or("list") {
                    "clear" => lights.clear(),
                    "add" => {
                        let mut l = json!({ "name": "Light", "enabled": true, "type": "point", "attach": "world", "pos": [0, 0, 2],
                            "dir_pitch_deg": -25.0, "dir_yaw_deg": 0.0, "kelvin": 5600.0, "rgb": [1.0, 1.0, 1.0], "intensity": 2.0,
                            "range": 12.0, "inner_cone_deg": 18.0, "outer_cone_deg": 35.0, "cast_shadows": false });
                        for (k, v) in a.as_object().unwrap() {
                            if k != "action" { l[k] = v.clone() }
                        }
                        l["use_kelvin"] = json!(a["rgb"].is_null());
                        l["index"] = json!(lights.len());
                        lights.push(l);
                    }
                    _ => {}
                }
                Ok(json!({ "count": lights.len(), "lights": lights }))
            }
            "stage" => {
                let cam_yaw = f(&s["camera"]["yaw"]);
                let action = a["action"].as_str().unwrap_or("list");
                let player = p3(&s["player"]["pos"]);
                let stage = &mut s["_stage"];
                let i = a["index"].as_u64().unwrap_or(0) as usize;
                match action {
                    "clear" => stage["elements"] = json!([]),
                    "add" => {
                        let (_, away) = axes(cam_yaw);
                        let list = stage["elements"].as_array_mut().unwrap();
                        list.push(json!({ "preset": a["preset"], "enabled": true, "pos": [player[0] + 2.0 * away[0], player[1] + 2.0 * away[1], player[2] - 1.0],
                            "heading_deg": cam_yaw, "width_m": 6.0, "depth_m": 0.2, "height_m": 3.5, "hue": 0.0, "saturation": 0.0,
                            "brightness": 0.5, "light_on": true, "intensity": 2000.0, "range_m": 10.0, "tilt_deg": 0.0 }));
                        for (n, e) in list.iter_mut().enumerate() { e["index"] = json!(n) }
                    }
                    "update" => {
                        for k in ["visible", "dark_world"] {
                            if !a[k].is_null() { stage[k] = a[k].clone() }
                        }
                        if !a["index"].is_null() {
                            let e = stage["elements"].get_mut(i).ok_or("no element with this index")?;
                            set(e, &["hue", "saturation", "brightness", "light_on", "intensity", "range_m", "tilt_deg", "width_m", "depth_m", "height_m", "enabled"]);
                        }
                    }
                    "move" => {
                        let (right, away) = axes(cam_yaw);
                        let e = stage["elements"].get_mut(i).ok_or("no element with this index")?;
                        let p = p3(&e["pos"]);
                        let (r, w) = (f(&a["right_m"]), f(&a["away_m"]));
                        e["pos"] = json!([p[0] + r * right[0] + w * away[0], p[1] + r * right[1] + w * away[1], p[2] + f(&a["up_m"])]);
                        e["heading_deg"] = json!(wrap(f(&e["heading_deg"]) + f(&a["turn_deg"])));
                    }
                    _ => {}
                }
                Ok(stage.clone())
            }
            "set_actor" => {
                let mut hands = ids(include_str!("../../../ui/data/hands.json"), "hand_items");
                hands.insert(0, json!("none"));
                for key in ["right_hand", "left_hand"] {
                    if s["_next"] == true && !a[key].is_null() && !hands.contains(&a[key]) { return Err(format!("unknown {key}")) }
                }
                let marks = ids(include_str!("../../../ui/data/faces.json"), "marks");
                if a["marks"].as_array().is_some_and(|m| m.iter().any(|m| !marks.contains(m))) { return Err("unknown mark".into()) }
                if a["clear_cast"] == true { s["cast"] = json!([]) }
                let (player, heading, yaw) = (p3(&s["player"]["pos"]), f(&s["player"]["heading_deg"]), f(&s["camera"]["yaw"]));
                let by_name = a["add_ped_model"].as_str().filter(|_| s["_next"] == true);
                if let Some(model) = a["add_ped"].as_str().or(by_name) {
                    if by_name.is_none() && !ids(PEOPLE, "people").contains(&json!(model)) { return Err("unknown ped model".into()) }
                    let cast = s["cast"].as_array_mut().unwrap();
                    if cast.len() < 8 {
                        let n = cast.len();
                        let side = 0.9 * (n / 2 + 1) as f64 * if n % 2 == 0 { 1.0 } else { -1.0 };
                        let (right, _) = axes(heading);
                        let mut who = json!({ "index": n, "model": model, "ready": true, "pose": "none", "face": "none", "heading_deg": heading,
                            "pos": [player[0] + side * right[0], player[1] + side * right[1], player[2]] });
                        if s["_next"] == true { Self::extras(&mut who) }
                        s["cast"].as_array_mut().unwrap().push(who);
                    }
                }
                let actor = a["actor"].as_i64().unwrap_or(-1);
                let next = s["_next"] == true;
                let who = if actor < 0 { Some(&mut s["player"]) } else { s["cast"].get_mut(actor as usize) };
                if let Some(who) = who {
                    set(who, &["pose", "face"]);
                    if next { set(who, &["marks", "right_hand", "left_hand"]) }
                    if let Some(m) = a["move"].as_object() {
                        let (right, away) = axes(yaw);
                        let (r, w) = (m.get("right_m").map_or(0.0, f), m.get("away_m").map_or(0.0, f));
                        let p = p3(&who["pos"]);
                        who["pos"] = json!([p[0] + r * right[0] + w * away[0], p[1] + r * right[1] + w * away[1], p[2]]);
                        who["heading_deg"] = json!(wrap(f(&who["heading_deg"]) + m.get("turn_deg").map_or(0.0, f)));
                    }
                }
                if a["remove"] == true && actor >= 0 {
                    let cast = s["cast"].as_array_mut().unwrap();
                    if (actor as usize) < cast.len() { cast.remove(actor as usize); }
                }
                let mut out = json!({ "player": s["player"], "cast": s["cast"] });
                if a["catalog"] == true {
                    let poses: Value = serde_json::from_str(include_str!("../../../ui/data/poses.json")).unwrap();
                    let known = |p: &&Value| s["_next"] == true || p["later"] != true;
                    out["poses"] = poses["poses"].as_array().unwrap().iter().filter(known).map(|p| p["id"].clone()).collect();
                    out["faces"] = json!(ids(include_str!("../../../ui/data/faces.json"), "faces"));
                    out["ped_models"] = json!(ids(PEOPLE, "people"));
                    if s["_next"] == true {
                        out["marks"] = json!(ids(include_str!("../../../ui/data/faces.json"), "marks"));
                        out["hand_items"] = json!(hands);
                        out["add_ped_model"] = json!(true);
                    }
                }
                Ok(out)
            }
            "set_hotsampling" => Ok(json!({ "applied": true })),
            "capture_raw" => Ok(json!({ "ok": true, "base_name": "ShutterSix_0001", "files_written": ["C:\\Pictures\\ShutterSix\\ShutterSix_0001.png"] })),
            "request_preview" => Err("ReShade companion ShutterSix_Pipe.addon64 is not active; preview requires ReShade pipe.".into()),
            other => Err(format!("Unknown MCP command: {other}")),
        }
    }
}

impl Transport for FakeMod {
    fn call<'a>(&'a self, cmd: &'a str, args: Value, _: Patience) -> Reply<'a> {
        let mut trouble = self.trouble.lock().unwrap();
        let hit = trouble.as_ref().is_some_and(|(name, words, _)| *name == cmd && args.to_string().contains(words));
        let answer = match trouble.take_if(|_| hit) {
            Some((_, _, error)) => Err(error),
            None => self.answer(cmd, &args).map_err(LinkError::Refused),
        };
        Box::pin(async { answer })
    }
}
