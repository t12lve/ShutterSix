//! A preset: four layers, each with up to six variants. It says what the picture is, never which command to send:
//! a file from someone else can only choose a pose, a light or a frame.

use crate::catalog::{catalog, STAGES, WEATHERS};
use serde::{Deserialize, Serialize};

pub const SCHEMA: u32 = 1;
pub const MAX_FILE: usize = 512 * 1024;
pub const MAX_VARIANTS: usize = 6;
pub const MAX_CAST: usize = 8;
pub const MAX_LAMPS: usize = 12;
pub const MAX_STAGE: usize = 8;

/// One text for every language, or one for each.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(untagged)]
pub enum Text {
    One(String),
    Both { fr: String, en: String },
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Preset {
    pub schema: u32,
    pub id: String,
    pub name: Text,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub note: Option<Text>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub tags: Vec<String>,
    pub layers: Layers,
}

#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct Layers {
    pub shot: Vec<Shot>,
    pub cast: Vec<Cast>,
    pub act: Vec<Act>,
    pub light: Vec<Light>,
}

/// One variant of each layer to apply. An absent layer stays as it is in the game: that is what a lock does.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct Mix {
    pub shot: Option<Shot>,
    pub cast: Option<Cast>,
    pub act: Option<Act>,
    pub light: Option<Light>,
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Aim {
    #[default]
    Eyes,
    Chest,
    Body,
}

/// The camera turns around the subject. Azimuth: 0 = in front of them, 90 = on their right.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Shot {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub name: Option<Text>,
    pub focal_mm: f64,
    pub distance_m: f64,
    pub azimuth_deg: f64,
    #[serde(default)]
    pub elevation_deg: f64,
    #[serde(default)]
    pub roll_deg: f64,
    #[serde(default)]
    pub aim: Aim,
    /// Added to the height that `aim` gives.
    #[serde(default)]
    pub aim_up_m: f64,
    /// Place of the subject in the frame: -0.33 = left third, 0.33 = right third.
    #[serde(default)]
    pub thirds_x: f64,
    #[serde(default)]
    pub thirds_y: f64,
    /// Absent = everything sharp.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub aperture: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub fisheye: Option<Fisheye>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Fisheye {
    pub strength: f64,
    #[serde(default)]
    pub circular: bool,
    #[serde(default)]
    pub chromatic: f64,
}

/// The people around the subject. An empty list = alone.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Cast {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub name: Option<Text>,
    pub people: Vec<Person>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Person {
    /// A person of the catalogue, a model of the game by its name, or "partner": Jason next to Lucia and Lucia next to anyone else.
    pub model: String,
    pub right_m: f64,
    pub front_m: f64,
    /// 0 = looks the same way as the subject, positive = turned to their left.
    #[serde(default)]
    pub turn_deg: f64,
    #[serde(default = "none")]
    pub pose: String,
    #[serde(default = "none")]
    pub face: String,
    #[serde(default)]
    pub look: bool,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub marks: Vec<String>,
    /// What each hand holds, "none" for nothing. Needs a mod that has `hand_items`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub right_hand: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub left_hand: Option<String>,
}

fn none() -> String {
    "none".into()
}

/// What the subject does. An absent field stays as it is.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct Act {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub name: Option<Text>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub pose: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub face: Option<String>,
    /// Looks at the camera.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub look: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub marks: Option<Vec<String>>,
    /// What each hand holds, "none" for nothing. Needs a mod that has `hand_items`.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub right_hand: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub left_hand: Option<String>,
}

/// The sky, the set, the lamps and the look. An absent field stays as it is.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct Light {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub name: Option<Text>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub hour: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub weather: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub wetness: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub puddles: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub stage: Option<Vec<Piece>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub dark_world: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub lamps: Option<Vec<Lamp>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub lut: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub lut_strength: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub grain: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub vignette: Option<f64>,
}

/// A wall, a room or a panel of the Stage. An absent field keeps the value of the mod.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields, default)]
pub struct Piece {
    pub preset: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub hue: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub saturation: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub brightness: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub light_on: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub intensity: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub range_m: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub tilt_deg: Option<f64>,
}

/// A lamp around the head of the subject. Same azimuth as the camera: 0 = in front, 90 = on their right, 180 = behind.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Lamp {
    pub role: String,
    #[serde(default)]
    pub azimuth_deg: f64,
    #[serde(default)]
    pub elevation_deg: f64,
    #[serde(default)]
    pub distance_m: f64,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub kelvin: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub rgb: Option<[f64; 3]>,
    /// 500 = dim, 5 000 = a well exposed key at night, 50 000 = a hard backlight.
    pub intensity: f64,
    #[serde(default = "ten")]
    pub range_m: f64,
    /// A beam towards the head, with shadows.
    #[serde(default)]
    pub beam: bool,
    /// A flash on the camera: no azimuth, elevation or distance.
    #[serde(default)]
    pub on_camera: bool,
}

fn ten() -> f64 {
    10.0
}

// ---------------------------------------------------------------------------------------------------------------------

/// Where the file is wrong and why: `code` is for the page, `at` is the place in the file.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Problem {
    pub code: &'static str,
    pub at: String,
}

type Check = Result<(), Problem>;

fn bad(code: &'static str, at: &str) -> Check {
    Err(Problem { code, at: at.chars().take(120).collect() })
}

fn range(v: f64, lo: f64, hi: f64, at: &str) -> Check {
    if v.is_finite() && (lo..=hi).contains(&v) { Ok(()) } else { bad("range", at) }
}

fn maybe(v: Option<f64>, lo: f64, hi: f64, at: &str) -> Check {
    v.map_or(Ok(()), |v| range(v, lo, hi, at))
}

fn count(n: usize, max: usize, at: &str) -> Check {
    if n <= max { Ok(()) } else { bad("too_many", at) }
}

fn known(id: &str, list: &[impl AsRef<str>], at: &str) -> Check {
    if list.iter().any(|x| x.as_ref() == id) { Ok(()) } else { bad("unknown", &format!("{at} = {id}")) }
}

fn words(text: &str, max: usize, at: &str) -> Check {
    let ok = !text.trim().is_empty() && text.chars().count() <= max && !text.chars().any(char::is_control);
    if ok { Ok(()) } else { bad("text", at) }
}

/// Letters, digits and `_ . -`: goes into a file or a list of the mod.
fn plain_id(id: &str, max: usize, at: &str) -> Check {
    let ok = !id.is_empty() && id.len() <= max && id.bytes().all(|b| b.is_ascii_alphanumeric() || b"_.-".contains(&b));
    if ok { Ok(()) } else { bad("id", at) }
}

impl Text {
    fn check(&self, max: usize, at: &str) -> Check {
        match self {
            Text::One(t) => words(t, max, at),
            Text::Both { fr, en } => words(fr, max, at).and(words(en, max, at)),
        }
    }
}

fn name(t: &Option<Text>, at: &str) -> Check {
    t.as_ref().map_or(Ok(()), |t| t.check(60, &format!("{at}.name")))
}

fn pose(id: &str, at: &str) -> Check {
    if catalog().poses.contains_key(id) { Ok(()) } else { bad("unknown", &format!("{at}.pose = {id}")) }
}

fn hands(right: &Option<String>, left: &Option<String>, at: &str) -> Check {
    [(right, "right_hand"), (left, "left_hand")].into_iter().try_for_each(|(id, key)| match id.as_deref() {
        None | Some("none") => Ok(()),
        Some(id) => known(id, &catalog().hand_items, &format!("{at}.{key}")),
    })
}

fn marks(list: &[String], at: &str) -> Check {
    count(list.len(), 10, &format!("{at}.marks"))?;
    list.iter().try_for_each(|m| known(m, &catalog().marks, &format!("{at}.marks")))
}

impl Shot {
    pub fn check(&self, at: &str) -> Check {
        name(&self.name, at)?;
        range(self.focal_mm, 8.0, 600.0, &format!("{at}.focal_mm"))?;
        range(self.distance_m, 0.3, 80.0, &format!("{at}.distance_m"))?;
        range(self.azimuth_deg, -180.0, 180.0, &format!("{at}.azimuth_deg"))?;
        range(self.elevation_deg, -85.0, 85.0, &format!("{at}.elevation_deg"))?;
        range(self.roll_deg, -180.0, 180.0, &format!("{at}.roll_deg"))?;
        range(self.aim_up_m, -3.0, 3.0, &format!("{at}.aim_up_m"))?;
        range(self.thirds_x, -0.8, 0.8, &format!("{at}.thirds_x"))?;
        range(self.thirds_y, -0.8, 0.8, &format!("{at}.thirds_y"))?;
        maybe(self.aperture, 1.2, 22.0, &format!("{at}.aperture"))?;
        if let Some(f) = &self.fisheye {
            range(f.strength, 0.0, 1.0, &format!("{at}.fisheye.strength"))?;
            range(f.chromatic, 0.0, 1.0, &format!("{at}.fisheye.chromatic"))?;
        }
        Ok(())
    }
}

impl Cast {
    pub fn check(&self, at: &str) -> Check {
        name(&self.name, at)?;
        count(self.people.len(), MAX_CAST, &format!("{at}.people"))?;
        self.people.iter().enumerate().try_for_each(|(i, p)| {
            let at = format!("{at}.people[{i}]");
            if p.model != "partner" && !catalog().models.contains(&p.model) {
                known(&p.model, &catalog().people, &format!("{at}.model"))?;
            }
            range(p.right_m, -20.0, 20.0, &format!("{at}.right_m"))?;
            range(p.front_m, -20.0, 20.0, &format!("{at}.front_m"))?;
            range(p.turn_deg, -360.0, 360.0, &format!("{at}.turn_deg"))?;
            pose(&p.pose, &at)?;
            known(&p.face, &catalog().faces, &format!("{at}.face"))?;
            hands(&p.right_hand, &p.left_hand, &at)?;
            marks(&p.marks, &at)
        })
    }
}

impl Act {
    pub fn check(&self, at: &str) -> Check {
        name(&self.name, at)?;
        self.pose.as_ref().map_or(Ok(()), |p| pose(p, at))?;
        self.face.as_ref().map_or(Ok(()), |f| known(f, &catalog().faces, &format!("{at}.face")))?;
        hands(&self.right_hand, &self.left_hand, at)?;
        self.marks.as_ref().map_or(Ok(()), |m| marks(m, at))
    }
}

impl Light {
    pub fn check(&self, at: &str) -> Check {
        name(&self.name, at)?;
        maybe(self.hour, 0.0, 24.0, &format!("{at}.hour"))?;
        self.weather.as_ref().map_or(Ok(()), |w| known(w, &WEATHERS, &format!("{at}.weather")))?;
        // -1 gives the value back to the game.
        maybe(self.wetness, -1.0, 1.0, &format!("{at}.wetness"))?;
        maybe(self.puddles, -1.0, 1.0, &format!("{at}.puddles"))?;
        let stage = self.stage.as_deref().unwrap_or_default();
        count(stage.len(), MAX_STAGE, &format!("{at}.stage"))?;
        for (i, p) in stage.iter().enumerate() {
            let at = format!("{at}.stage[{i}]");
            known(&p.preset, &STAGES, &format!("{at}.preset"))?;
            maybe(p.hue, 0.0, 360.0, &format!("{at}.hue"))?;
            maybe(p.saturation, 0.0, 1.0, &format!("{at}.saturation"))?;
            maybe(p.brightness, 0.0, 1.0, &format!("{at}.brightness"))?;
            maybe(p.intensity, 0.0, 50_000.0, &format!("{at}.intensity"))?;
            maybe(p.range_m, 1.0, 50.0, &format!("{at}.range_m"))?;
            maybe(p.tilt_deg, -90.0, 90.0, &format!("{at}.tilt_deg"))?;
        }
        let lamps = self.lamps.as_deref().unwrap_or_default();
        count(lamps.len(), MAX_LAMPS, &format!("{at}.lamps"))?;
        for (i, l) in lamps.iter().enumerate() {
            let at = format!("{at}.lamps[{i}]");
            words(&l.role, 40, &format!("{at}.role"))?;
            range(l.azimuth_deg, -180.0, 180.0, &format!("{at}.azimuth_deg"))?;
            range(l.elevation_deg, -90.0, 90.0, &format!("{at}.elevation_deg"))?;
            range(l.distance_m, if l.on_camera { 0.0 } else { 0.2 }, 80.0, &format!("{at}.distance_m"))?;
            maybe(l.kelvin, 1800.0, 12_000.0, &format!("{at}.kelvin"))?;
            l.rgb.iter().flatten().try_for_each(|c| range(*c, 0.0, 1.0, &format!("{at}.rgb")))?;
            range(l.intensity, 0.0, 50_000.0, &format!("{at}.intensity"))?;
            range(l.range_m, 0.5, 120.0, &format!("{at}.range_m"))?;
        }
        if let Some(lut) = self.lut.as_ref().filter(|l| !l.is_empty()) {
            // The mod keeps 63 bytes. A LUT of the user can have spaces.
            let ok = lut.len() < 64 && !lut.chars().any(|c| c.is_control() || "/\\:".contains(c));
            if !ok {
                return bad("id", &format!("{at}.lut"));
            }
        }
        maybe(self.lut_strength, 0.0, 1.0, &format!("{at}.lut_strength"))?;
        maybe(self.grain, 0.0, 0.25, &format!("{at}.grain"))?;
        maybe(self.vignette, 0.0, 1.0, &format!("{at}.vignette"))
    }
}

impl Mix {
    pub fn check(&self) -> Check {
        self.shot.as_ref().map_or(Ok(()), |x| x.check("shot"))?;
        self.cast.as_ref().map_or(Ok(()), |x| x.check("cast"))?;
        self.act.as_ref().map_or(Ok(()), |x| x.check("act"))?;
        self.light.as_ref().map_or(Ok(()), |x| x.check("light"))
    }
}

impl Preset {
    pub fn check(&self) -> Check {
        if self.schema != SCHEMA {
            return bad("newer", &format!("schema = {}", self.schema));
        }
        plain_id(&self.id, 80, "id")?;
        self.name.check(60, "name")?;
        self.note.as_ref().map_or(Ok(()), |n| n.check(240, "note"))?;
        count(self.tags.len(), 12, "tags")?;
        self.tags.iter().try_for_each(|t| plain_id(t, 24, "tags"))?;
        let l = &self.layers;
        if l.shot.is_empty() && l.cast.is_empty() && l.act.is_empty() && l.light.is_empty() {
            return bad("empty", "layers");
        }
        count(l.shot.len().max(l.cast.len()).max(l.act.len()).max(l.light.len()), MAX_VARIANTS, "layers")?;
        l.shot.iter().enumerate().try_for_each(|(i, x)| x.check(&format!("shot[{i}]")))?;
        l.cast.iter().enumerate().try_for_each(|(i, x)| x.check(&format!("cast[{i}]")))?;
        l.act.iter().enumerate().try_for_each(|(i, x)| x.check(&format!("act[{i}]")))?;
        l.light.iter().enumerate().try_for_each(|(i, x)| x.check(&format!("light[{i}]")))
    }
}

/// The presets of a `.s6preset.json` file: one preset or a list of them.
pub fn read_file(bytes: &[u8]) -> Result<Vec<Preset>, Problem> {
    let fail = |code, at: String| Problem { code, at };
    if bytes.len() > MAX_FILE {
        return Err(fail("too_big", String::new()));
    }
    let text = bytes.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(bytes);
    let value: serde_json::Value =
        serde_json::from_slice(text).map_err(|e| fail("not_json", format!("line {}", e.line())))?;
    let items = match value {
        serde_json::Value::Array(items) => items,
        one => vec![one],
    };
    if items.is_empty() {
        return Err(fail("empty", String::new()));
    }
    count(items.len(), 200, "presets")?;
    items
        .into_iter()
        .map(|item| {
            // Read before the rest: a file of a later version can have fields that this one does not know.
            if item["schema"].as_u64().is_some_and(|s| s > SCHEMA.into()) {
                return Err(fail("newer", format!("schema = {}", item["schema"])));
            }
            let preset: Preset = serde_json::from_value(item)
                .map_err(|e| fail("not_preset", e.to_string().chars().take(160).collect()))?;
            preset.check()?;
            Ok(preset)
        })
        .collect()
}

/// The presets that come with the app.
pub fn builtins() -> &'static [Preset] {
    static BUILTINS: std::sync::OnceLock<Vec<Preset>> = std::sync::OnceLock::new();
    BUILTINS.get_or_init(|| serde_json::from_str(include_str!("../../ui/data/presets.json")).expect("presets.json"))
}
