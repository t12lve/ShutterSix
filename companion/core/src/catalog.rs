//! What the app knows without the game. The page reads the same files (ui/data), so the two cannot disagree.

use serde::Deserialize;
use std::collections::{BTreeMap, BTreeSet};
use std::sync::OnceLock;

#[derive(Deserialize)]
pub struct Pose {
    pub id: String,
    /// Height of the eyes above the ground in metres, for the framing.
    pub eye: f64,
    /// Height of the middle of the body when it is not under the eyes: a dive, a slide.
    pub mid: Option<f64>,
    #[serde(default)]
    pub wall: bool,
    /// Only in a mod whose catalogue names it.
    #[serde(default)]
    pub later: bool,
}

#[derive(Deserialize)]
struct Id {
    id: String,
}

#[derive(Deserialize)]
struct Poses {
    poses: Vec<Pose>,
}
#[derive(Deserialize)]
struct Faces {
    faces: Vec<Id>,
    marks: Vec<Id>,
}
#[derive(Deserialize)]
struct People {
    people: Vec<Id>,
}

/// model, en, fr, group, gender, variants
#[derive(Deserialize)]
struct Character(String, #[allow(dead_code)] String, #[allow(dead_code)] String, #[allow(dead_code)] String, #[allow(dead_code)] String, Vec<String>);
#[derive(Deserialize)]
struct Characters {
    characters: Vec<Character>,
}
#[derive(Deserialize)]
struct Hands {
    hand_items: Vec<Id>,
}

pub struct Catalog {
    pub poses: BTreeMap<String, Pose>,
    pub faces: Vec<String>,
    pub marks: Vec<String>,
    pub people: Vec<String>,
    /// Models of the game that nobody tried, for the mods that take a model by its name.
    pub models: BTreeSet<String>,
    pub hand_items: Vec<String>,
}

pub const WEATHERS: [&str; 10] =
    ["game", "sun", "clouds", "overcast", "mist", "fog", "drizzle", "rain", "thunder", "hurricane"];
pub const STAGES: [&str; 19] = [
    "plain_wall", "led_wall", "studio_cove", "black_box", "colour_box", "tunnel", "cylinder", "dome", "real_box",
    "obsidian_box", "light_wall", "backlight", "led_rectangle", "led_square", "led_ring", "shadow_blinds",
    "shadow_window", "shadow_leaves", "light_tubes",
];
pub const STANDING_EYE: f64 = 1.57;

pub fn catalog() -> &'static Catalog {
    static CATALOG: OnceLock<Catalog> = OnceLock::new();
    CATALOG.get_or_init(|| {
        let ids = |list: Vec<Id>| list.into_iter().map(|x| x.id).collect();
        let poses: Poses = serde_json::from_str(include_str!("../../ui/data/poses.json")).expect("poses.json");
        let faces: Faces = serde_json::from_str(include_str!("../../ui/data/faces.json")).expect("faces.json");
        let people: People = serde_json::from_str(include_str!("../../ui/data/people.json")).expect("people.json");
        let all: Characters = serde_json::from_str(include_str!("../../ui/data/characters.json")).expect("characters.json");
        let hands: Hands = serde_json::from_str(include_str!("../../ui/data/hands.json")).expect("hands.json");
        Catalog {
            poses: poses.poses.into_iter().map(|p| (p.id.clone(), p)).collect(),
            faces: ids(faces.faces),
            marks: ids(faces.marks),
            people: ids(people.people),
            models: all.characters.into_iter().flat_map(|c| [vec![c.0], c.5].concat()).collect(),
            hand_items: ids(hands.hand_items),
        }
    })
}

/// Height of the eyes for a pose, that of someone who stands for a pose this app does not know.
pub fn eye_of(pose: &str) -> f64 {
    catalog().poses.get(pose).map_or(STANDING_EYE, |p| p.eye)
}

/// Height of the middle of the body for a pose.
pub fn mid_of(pose: &str) -> Option<f64> {
    catalog().poses.get(pose).and_then(|p| p.mid)
}
