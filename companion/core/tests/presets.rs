//! Presets: the built-in ones, the files of other people, and the way to the game and back.

mod fake_mod;

use fake_mod::FakeMod;
use s6_core::catalog::{catalog, eye_of};
use s6_core::engine::{capture, Abilities, Before, Engine, PLAYER};
use s6_core::preset::*;
use s6_core::protocol::LinkError;
use serde_json::{json, Value};
use std::collections::BTreeSet;

async fn abilities(game: &FakeMod) -> Abilities {
    Abilities::read(&game.answer("set_actor", &json!({ "catalog": true })).unwrap())
}

fn mix(p: &Preset, v: usize) -> Mix {
    let l = &p.layers;
    let pick = |n: usize| v % n.max(1);
    Mix {
        shot: l.shot.get(pick(l.shot.len())).cloned(),
        cast: l.cast.get(pick(l.cast.len())).cloned(),
        act: l.act.get(pick(l.act.len())).cloned(),
        light: l.light.get(pick(l.light.len())).cloned(),
    }
}

fn codes(notes: &[s6_core::engine::Note]) -> Vec<&'static str> {
    notes.iter().map(|n| n.code).collect()
}

#[test]
fn built_in_presets_are_valid_varied_and_use_what_exists() {
    let all = builtins();
    let luts: Value = serde_json::from_str(include_str!("../../ui/data/luts.json")).unwrap();
    let luts: BTreeSet<&str> = luts["luts"].as_array().unwrap().iter().filter_map(|l| l["id"].as_str()).collect();
    let mut ids = BTreeSet::new();
    let mut poses = BTreeSet::new();
    for p in all {
        assert_eq!(p.check(), Ok(()), "{}", p.id);
        assert!(ids.insert(&p.id), "{} twice", p.id);
        assert!(matches!(p.name, Text::Both { .. }) && p.note.is_some() && !p.tags.is_empty(), "{}", p.id);
        assert!(p.layers.shot.len() >= 2 && p.layers.act.len() >= 3 && p.layers.light.len() >= 2, "{}", p.id);
        poses.extend(p.layers.act.iter().filter_map(|a| a.pose.as_deref()));
        for l in &p.layers.light {
            let lut = l.lut.as_deref().unwrap_or("");
            assert!(lut.is_empty() || luts.contains(lut), "{}: {lut}", p.id);
        }
        for s in &p.layers.shot {
            // The subject fits: at least a face, at most a person lost in the frame.
            let high = 24.0 * s.distance_m / s.focal_mm;
            assert!((0.3..=5.0).contains(&high), "{}: {high:.2} m high", p.id);
            if s.aim == Aim::Body && p.id != "overhead" {
                let act = p.layers.act.iter().filter_map(|a| a.pose.as_deref());
                assert!(act.map(eye_of).any(|eye| high >= eye - 0.1), "{}: feet or head cut, {high:.2} m", p.id);
            }
        }
    }
    let today = |a: &Act| {
        let later = a.pose.as_ref().is_some_and(|p| catalog().poses[p].later);
        !later && a.right_hand.is_none() && a.left_hand.is_none() && a.marks.as_ref().is_none_or(Vec::is_empty)
    };
    let ready = all.iter().filter(|p| p.layers.act.iter().all(today)).count();
    assert!(ready >= 16, "{ready} presets without anything from a later mod");
    assert_eq!(poses.len(), catalog().poses.len(), "every pose has a preset");
}

#[test]
fn files_of_other_people_are_checked() {
    let good = serde_json::to_value(&builtins()[0]).unwrap();
    let read = |v: &Value| read_file(v.to_string().as_bytes());
    assert_eq!(read(&good).unwrap().len(), 1);
    assert_eq!(read(&json!([good, good])).unwrap().len(), 2);
    let with = |path: &str, v: Value| {
        let mut bad = good.clone();
        *bad.pointer_mut(path).unwrap_or_else(|| panic!("{path}")) = v;
        read(&bad).unwrap_err().code
    };
    assert_eq!(with("/schema", json!(2)), "newer");
    assert_eq!(with("/id", json!("../../evil")), "id");
    assert_eq!(with("/layers/shot/0/focal_mm", json!(4000)), "range");
    assert_eq!(with("/layers/shot/0/focal_mm", json!("85")), "not_preset");
    assert_eq!(with("/layers/act/0/pose", json!("backflip")), "unknown");
    assert_eq!(with("/layers/light/0/lut", json!("..\\x")), "id");
    assert_eq!(with("/layers/light/0/lamps/0/intensity", json!(1e9)), "range");
    assert_eq!(with("/layers/light/0/stage/0/preset", json!("castle")), "unknown");
    assert_eq!(with("/layers", json!({})), "empty");
    // A command hidden in a preset is an unknown field.
    let mut bad = good.clone();
    bad["layers"]["act"][0]["cmd"] = json!("teleport_player_here");
    assert_eq!(read(&bad).unwrap_err().code, "not_preset");
    assert_eq!(read_file(b"{oops").unwrap_err().code, "not_json");
    assert_eq!(read_file(&vec![b' '; MAX_FILE + 1]).unwrap_err().code, "too_big");
    let mut many = good.clone();
    many["layers"]["shot"] = json!(vec![good["layers"]["shot"][0].clone(); 7]);
    assert_eq!(read(&many).unwrap_err().code, "too_many");
}

#[tokio::test(start_paused = true)]
async fn every_preset_and_variant_goes_to_the_game_and_comes_back() {
    for preset in builtins() {
        for v in 0..4 {
            let game = FakeMod::new(true);
            let abilities = abilities(&game).await;
            let engine = Engine { link: &game, abilities: &abilities };
            let mix = mix(preset, v);
            let before = engine.before().await.unwrap();
            let report = engine.apply(&mix, PLAYER, &before).await.unwrap();
            let odd: Vec<_> = codes(&report.notes).into_iter().filter(|c| *c != "needs_wall").collect();
            assert!(odd.is_empty(), "{} {v}: {odd:?}", preset.id);
            assert_eq!(report.done.len(), 4);

            // What the camera and the cast give back is what the preset asked for.
            let seen = capture(&engine.before().await.unwrap(), "copy".into(), "Copy".into()).unwrap();
            let (asked, got) = (mix.shot.as_ref().unwrap(), &seen.layers.shot[0]);
            let near = |a: f64, b: f64, tol: f64, what: &str| assert!((a - b).abs() < tol, "{} {v} {what}: {a} != {b}", preset.id);
            near(asked.focal_mm, got.focal_mm, 0.01, "focal");
            near(asked.roll_deg, got.roll_deg, 0.01, "roll");
            if asked.aim == Aim::Eyes && asked.aim_up_m == 0.0 {
                near(asked.distance_m, got.distance_m, 0.01, "distance");
                near(asked.azimuth_deg, got.azimuth_deg, 0.05, "azimuth");
                near(asked.elevation_deg, got.elevation_deg, 0.05, "elevation");
                near(asked.thirds_x, got.thirds_x, 0.01, "thirds x");
                near(asked.thirds_y, got.thirds_y, 0.01, "thirds y");
            }
            for (a, b) in mix.cast.as_ref().unwrap().people.iter().zip(&seen.layers.cast[0].people) {
                near(a.right_m, b.right_m, 0.01, "right");
                near(a.front_m, b.front_m, 0.01, "front");
                near(s6_core::geometry::wrap(a.turn_deg - b.turn_deg), 0.0, 0.01, "turn");
                assert_eq!((&a.pose, &a.face), (&b.pose, &b.face));
            }
            let (lamps, back) = (mix.light.as_ref().unwrap().lamps.as_ref().unwrap(), seen.layers.light[0].lamps.as_ref().unwrap());
            assert_eq!(lamps.len(), back.len());
            for (a, b) in lamps.iter().zip(back) {
                near(a.azimuth_deg, b.azimuth_deg, 0.05, "lamp azimuth");
                near(a.elevation_deg, b.elevation_deg, 0.05, "lamp elevation");
                near(a.distance_m, b.distance_m, 0.01, "lamp distance");
                assert_eq!((a.intensity, a.beam, a.on_camera), (b.intensity, b.beam, b.on_camera));
            }
            assert_eq!(seen.layers.act[0].pose, mix.act.as_ref().unwrap().pose);
            assert_eq!(seen.layers.act[0].marks, mix.act.as_ref().unwrap().marks);
            assert_eq!(seen.layers.light[0].lut, mix.light.as_ref().unwrap().lut);
        }
    }
}

fn same(a: &Before, b: &Before) {
    fn close(a: &Value, b: &Value, at: String) {
        match (a, b) {
            (Value::Object(x), Value::Object(y)) => x.keys().chain(y.keys()).for_each(|k| close(&a[k], &b[k], format!("{at}.{k}"))),
            (Value::Array(x), Value::Array(y)) if x.len() == y.len() => x.iter().zip(y).enumerate().for_each(|(i, (p, q))| close(p, q, format!("{at}[{i}]"))),
            (Value::Number(x), Value::Number(y)) => assert!((x.as_f64().unwrap() - y.as_f64().unwrap()).abs() < 1e-6, "{at}: {x} != {y}"),
            _ => assert_eq!(a, b, "{at}"),
        }
    }
    close(&a.state, &b.state, "state".into());
    close(&a.lights["lights"], &b.lights["lights"], "lights".into());
    close(&a.stage, &b.stage, "stage".into());
}

#[tokio::test(start_paused = true)]
async fn undo_puts_everything_back() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let presets = builtins();
    let start = engine.before().await.unwrap();
    let mut history = vec![start];
    for (i, p) in presets.iter().enumerate() {
        engine.apply(&mix(p, i), PLAYER, history.last().unwrap()).await.unwrap();
        history.push(engine.before().await.unwrap());
    }
    history.pop();
    while let Some(before) = history.pop() {
        let report = engine.restore(&before).await.unwrap();
        assert!(report.notes.is_empty(), "{:?}", report.notes);
        let mut expected = before.clone();
        if expected.state["time"]["override_time"] == false {
            // The game gives its own hour back. This fake one has no clock.
            expected.state["time"]["time_of_day_hours"] = engine.before().await.unwrap().state["time"]["time_of_day_hours"].clone();
        }
        same(&expected, &engine.before().await.unwrap());
    }
}

#[tokio::test(start_paused = true)]
async fn a_locked_layer_does_not_move() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let before = engine.before().await.unwrap();
    let only_light = Mix { light: Some(builtins()[0].layers.light[0].clone()), ..Mix::default() };
    engine.apply(&only_light, PLAYER, &before).await.unwrap();
    let after = engine.before().await.unwrap();
    assert_eq!(before.state["player"], after.state["player"]);
    assert_eq!(before.state["cast"], after.state["cast"]);
    for key in ["pos", "pitch", "yaw", "vfov_deg"] {
        assert_eq!(before.state["camera"][key], after.state["camera"][key]);
    }
    assert_eq!(before.state["optics"], after.state["optics"]);
    assert_eq!(after.lights["count"], 3);
}

#[tokio::test(start_paused = true)]
async fn says_what_the_game_cannot_do() {
    let game = FakeMod::new(false); // the mod v0.10.0: no face marks
    let abilities = abilities(&game).await;
    assert_eq!(abilities.marks, None);
    let engine = Engine { link: &game, abilities: &abilities };
    {
        let mut s = game.state.lock().unwrap();
        s["player"]["in_vehicle"] = json!(true);
        s["pipe_active"] = json!(false);
    }
    let before = engine.before().await.unwrap();
    let fight = builtins().iter().find(|p| p.id == "aftermath").unwrap();
    let mut wanted = mix(fight, 1);
    wanted.light.as_mut().unwrap().lut = Some("Not_Installed".into());
    let report = engine.apply(&wanted, PLAYER, &before).await.unwrap();
    let mut got = codes(&report.notes);
    got.sort();
    assert_eq!(got, ["in_vehicle", "no_lut", "no_marks", "no_reshade"]);
    assert!(game.log.lock().unwrap().iter().all(|(_, a)| a.get("marks").is_none()), "marks went to a mod that has none");
}

/// Lucia in a dive with a pistol in each hand, and a character that only the game names.
#[tokio::test(start_paused = true)]
async fn frozen_poses_hands_and_models_go_only_to_a_mod_that_has_them() {
    let dive: Mix = serde_json::from_value(json!({
        "act": { "pose": "dive_side", "right_hand": "pistol", "left_hand": "pistol", "face": "angry" },
        "cast": { "people": [{ "model": "cs_abe_gonzales", "right_m": 1.0, "front_m": 2.0 }, { "model": "dj", "right_m": -1.0, "front_m": 2.0 }] },
    }))
    .unwrap();
    assert_eq!(dive.check(), Ok(()));
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let start = engine.before().await.unwrap();
    assert!(engine.apply(&dive, PLAYER, &start).await.unwrap().notes.is_empty());
    let after = engine.before().await.unwrap();
    assert_eq!((&after.state["player"]["pose"], &after.state["player"]["left_hand"]), (&json!("dive_side"), &json!("pistol")));
    assert_eq!(after.state["cast"][0]["model"], "cs_abe_gonzales");
    let copy = capture(&after, "copy".into(), "Copy".into()).unwrap();
    assert_eq!(copy.layers.act[0].left_hand.as_deref(), Some("pistol"));
    assert_eq!(copy.layers.cast[0].people[0].model, "cs_abe_gonzales");
    engine.restore(&start).await.unwrap();
    assert_eq!(engine.before().await.unwrap().state["player"]["left_hand"], "none");

    let old = FakeMod::new(false);
    let abilities = Abilities::read(&old.answer("set_actor", &json!({ "catalog": true })).unwrap());
    let engine = Engine { link: &old, abilities: &abilities };
    let start = engine.before().await.unwrap();
    let mut got = codes(&engine.apply(&dive, PLAYER, &start).await.unwrap().notes);
    got.sort();
    assert_eq!(got, ["no_hand_item", "no_models", "no_pose", "people_missing"]);
    let sent = old.log.lock().unwrap().clone();
    let actors = sent.iter().filter(|(cmd, _)| cmd == "set_actor");
    assert!(actors.into_iter().all(|(_, a)| ["pose", "right_hand", "left_hand", "add_ped_model"].iter().all(|k| a.get(k).is_none_or(|v| v == "none"))));
    // The one that this mod knows came to the right place all the same.
    let dj = &engine.before().await.unwrap().state["cast"][0];
    assert_eq!(dj["model"], "dj");
}

#[tokio::test(start_paused = true)]
async fn a_cast_member_can_be_the_subject() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    game.answer("set_actor", &json!({ "add_ped": "dj", "actor": 0, "move": { "right_m": 2.0, "turn_deg": 70.0 } })).unwrap();
    let before = engine.before().await.unwrap();
    let rembrandt = mix(&builtins()[0], 0);
    let report = engine.apply(&rembrandt, 0, &before).await.unwrap();
    assert_eq!(codes(&report.notes), ["cast_kept"]);
    let now = engine.before().await.unwrap();
    assert_eq!(now.state["player"], before.state["player"]);
    let at = |v: &Value| [v[0].as_f64().unwrap(), v[1].as_f64().unwrap(), v[2].as_f64().unwrap()];
    let (dj, cam) = (at(&now.state["cast"][0]["pos"]), at(&now.state["camera"]["pos"]));
    let level = (dj[0] - cam[0]).hypot(dj[1] - cam[1]);
    assert!((level - 2.4).abs() < 0.01, "{level} m from the DJ");
    // The lamps stand around the DJ in the world, not around the player.
    let key = &now.lights["lights"][0];
    assert_eq!(key["attach"], "world");
    let p = at(&key["pos"]);
    assert!((p[0] - dj[0]).hypot(p[1] - dj[1]) < 2.0);
    assert!(engine.apply(&rembrandt, 5, &before).await.is_err());
}

/// The mod does what it is asked on its next frames: late is not refused, never is.
#[tokio::test(start_paused = true)]
async fn a_slow_mod_is_not_a_refusal() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let before = engine.before().await.unwrap();
    let dive = mix(builtins().iter().find(|p| p.id == "dive").unwrap(), 1);
    *game.late.lock().unwrap() = 3;
    assert_eq!(codes(&engine.apply(&dive, PLAYER, &before).await.unwrap().notes), [""; 0]);
    *game.late.lock().unwrap() = 99;
    assert_eq!(codes(&engine.apply(&dive, PLAYER, &before).await.unwrap().notes), ["pose_refused", "people_missing"]);
}

/// A person that the mod refuses on the way back is said. The next one takes the right place, and the light comes back too.
#[tokio::test(start_paused = true)]
async fn a_refusal_does_not_stop_the_way_back() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let by = |id: &str| mix(builtins().iter().find(|p| p.id == id).unwrap(), 0);
    engine.apply(&by("crew"), PLAYER, &engine.before().await.unwrap()).await.unwrap();
    let crew = engine.before().await.unwrap();
    engine.apply(&by("dive"), PLAYER, &crew).await.unwrap();
    *game.trouble.lock().unwrap() = Some(("set_actor", "man_street", LinkError::Refused("unknown pose".into())));
    let report = engine.restore(&crew).await.unwrap();
    assert_eq!(codes(&report.notes), ["person_lost"]);
    let mut expected = crew.clone();
    let people = expected.state["cast"].as_array_mut().unwrap();
    assert_eq!(people.remove(0)["model"], "man_street");
    people.iter_mut().enumerate().for_each(|(i, p)| p["index"] = json!(i));
    same(&expected, &engine.before().await.unwrap());

    *game.trouble.lock().unwrap() = Some(("set_actor", "\"actor\":-1", LinkError::Refused("unknown mark".into())));
    let report = engine.restore(&crew).await.unwrap();
    assert_eq!(codes(&report.notes), ["undo_refused"]);
}

/// The link breaks in the middle of an undo: the second try does the whole of it.
#[tokio::test(start_paused = true)]
async fn an_undo_that_broke_off_can_be_tried_again() {
    let game = FakeMod::new(true);
    let abilities = abilities(&game).await;
    let engine = Engine { link: &game, abilities: &abilities };
    let start = engine.before().await.unwrap();
    engine.apply(&mix(&builtins()[0], 0), PLAYER, &start).await.unwrap();
    let history = std::sync::Mutex::new(vec![start.clone()]);
    for error in [LinkError::Timeout, LinkError::Busy, LinkError::Broken("half an answer".into())] {
        *game.trouble.lock().unwrap() = Some(("set_optics", "", error.clone()));
        assert_eq!(engine.undo(&history).await.unwrap().unwrap_err(), error);
        assert_eq!(history.lock().unwrap().len(), 1, "{error:?}");
    }
    assert!(engine.undo(&history).await.unwrap().is_ok());
    assert!(engine.undo(&history).await.is_none());
    let now = engine.before().await.unwrap();
    assert_eq!((&now.state["optics"], &now.state["player"], &now.lights), (&start.state["optics"], &start.state["player"], &start.lights));
}
