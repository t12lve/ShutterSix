//! What the user keeps: presets, favourites, settings. One JSON file, written whole or not at all.
//! A file that cannot be read is never overwritten: it is moved aside, and the copy of the time before is used.

use crate::preset::{Preset, SCHEMA};
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;
use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

pub const MAX_PRESETS: usize = 2000;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    /// "fr", "en", or empty for the language of the system.
    pub language: String,
    pub always_on_top: bool,
    /// The close button hides the window in the tray.
    pub close_to_tray: bool,
    /// Said once: the app is still there.
    pub tray_told: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Self { language: String::new(), always_on_top: false, close_to_tray: true, tray_told: false }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Library {
    pub schema: u32,
    #[serde(default)]
    pub presets: Vec<Preset>,
    /// Presets with something that this version does not know. They stay in the file as they are.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub unreadable: Vec<serde_json::Value>,
    /// "preset:rembrandt", "person:dj", "pose:yoga", "face:smirk"...
    #[serde(default)]
    pub favourites: BTreeSet<String>,
    #[serde(default)]
    pub settings: Settings,
}

impl Default for Library {
    fn default() -> Self {
        Self { schema: SCHEMA, presets: Vec::new(), unreadable: Vec::new(), favourites: BTreeSet::new(), settings: Settings::default() }
    }
}

/// A file that was moved aside, for the page to tell.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Aside {
    /// "corrupt" or "newer".
    pub why: &'static str,
    pub path: String,
    /// The app went on with the copy of the time before.
    pub from_backup: bool,
}

pub struct Store {
    file: PathBuf,
}

enum Read {
    Ok(Library),
    Absent,
    Bad(&'static str),
}

impl Store {
    pub fn new(dir: &Path) -> io::Result<Self> {
        fs::create_dir_all(dir)?;
        Ok(Self { file: dir.join("library.json") })
    }

    fn backup(&self) -> PathBuf {
        self.file.with_extension("backup.json")
    }

    fn read(path: &Path) -> io::Result<Read> {
        let bytes = match fs::read(path) {
            Ok(b) => b,
            Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(Read::Absent),
            Err(e) => return Err(e), // locked or forbidden: not a reason to start again from nothing
        };
        let Ok(mut value) = serde_json::from_slice::<serde_json::Value>(&bytes) else {
            return Ok(Read::Bad("corrupt"));
        };
        if !value.is_object() {
            return Ok(Read::Bad("corrupt"));
        }
        if value["schema"].as_u64().is_some_and(|s| s > SCHEMA.into()) {
            return Ok(Read::Bad("newer"));
        }
        let list = |v: serde_json::Value| if let serde_json::Value::Array(a) = v { a } else { Vec::new() };
        let (known, unknown): (Vec<_>, Vec<_>) = list(value["presets"].take())
            .into_iter()
            .chain(list(value["unreadable"].take()))
            .partition(|p| Preset::deserialize(p).is_ok_and(|p| p.check().is_ok()));
        value["presets"] = known.into();
        value["unreadable"] = unknown.into();
        Ok(serde_json::from_value(value).map_or(Read::Bad("corrupt"), Read::Ok))
    }

    pub fn load(&self) -> io::Result<(Library, Option<Aside>)> {
        let why = match Self::read(&self.file)? {
            Read::Ok(library) => return Ok((library, None)),
            Read::Absent => return Ok((self.from_backup()?.unwrap_or_default(), None)),
            Read::Bad(why) => why,
        };
        let stamp = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_millis());
        let aside = self.file.with_extension(format!("{why}-{stamp}.json"));
        fs::rename(&self.file, &aside)?;
        let old = self.from_backup()?;
        let from_backup = old.is_some();
        Ok((old.unwrap_or_default(), Some(Aside { why, path: aside.display().to_string(), from_backup })))
    }

    /// The copy becomes the file again at once: a start that saves nothing must not lose it for the next one.
    fn from_backup(&self) -> io::Result<Option<Library>> {
        let Read::Ok(library) = Self::read(&self.backup())? else { return Ok(None) };
        let _ = self.save(&library); // if the disk says no, the copy is still there for the next start
        Ok(Some(library))
    }

    pub fn save(&self, library: &Library) -> io::Result<()> {
        let bytes = serde_json::to_vec_pretty(library)?;
        if self.file.exists() {
            fs::copy(&self.file, self.backup())?;
        }
        write_whole(&self.file, &bytes)
    }
}

/// The new content is complete on the disk before it takes the place of the old one.
pub fn write_whole(path: &Path, bytes: &[u8]) -> io::Result<()> {
    let mut temporary = path.as_os_str().to_owned();
    temporary.push(".part");
    let temporary = PathBuf::from(temporary);
    let written = (|| {
        let mut file = fs::File::create(&temporary)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        fs::rename(&temporary, path)
    })();
    if written.is_err() {
        let _ = fs::remove_file(&temporary);
    }
    written
}

impl Library {
    /// Adds or replaces. The id of a built-in preset is never taken.
    pub fn put(&mut self, preset: Preset) -> bool {
        if let Some(old) = self.presets.iter_mut().find(|p| p.id == preset.id) {
            *old = preset;
            return true;
        }
        if self.presets.len() >= MAX_PRESETS {
            return false;
        }
        self.presets.push(preset);
        true
    }

    /// Adds the presets of a file. One that is already there under another content gets a new id: nothing is lost.
    pub fn import(&mut self, presets: Vec<Preset>, taken: impl Fn(&str) -> bool) -> Vec<String> {
        let mut ids = Vec::new();
        for mut p in presets {
            if self.presets.iter().any(|q| *q == p) {
                ids.push(p.id);
                continue;
            }
            let base: String = p.id.chars().take(70).collect();
            let mut n = 2;
            while taken(&p.id) || self.presets.iter().any(|q| q.id == p.id) {
                p.id = format!("{base}-{n}");
                n += 1;
            }
            let id = p.id.clone();
            if self.put(p) {
                ids.push(id);
            }
        }
        ids
    }

    pub fn remove(&mut self, id: &str) -> Option<(usize, Preset)> {
        let at = self.presets.iter().position(|p| p.id == id)?;
        Some((at, self.presets.remove(at)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::preset::{Act, Layers, Text};

    fn folder(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("s6-companion-{}-{name}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        dir
    }

    fn preset(id: &str, name: &str) -> Preset {
        Preset {
            schema: SCHEMA,
            id: id.into(),
            name: Text::One(name.into()),
            note: None,
            tags: vec![],
            layers: Layers { act: vec![Act { pose: Some("yoga".into()), ..Act::default() }], ..Layers::default() },
        }
    }

    #[test]
    fn keeps_everything_between_two_starts() {
        let dir = folder("keeps");
        let store = Store::new(&dir).unwrap();
        assert_eq!(store.load().unwrap(), (Library::default(), None));
        let mut library = Library::default();
        library.put(preset("a", "Été à Vice"));
        library.favourites.insert("pose:yoga".into());
        library.settings.language = "fr".into();
        store.save(&library).unwrap();
        assert_eq!(store.load().unwrap(), (library, None));
        assert!(!dir.join("library.json.part").exists());
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn a_broken_file_is_kept_aside_and_the_backup_serves() {
        let dir = folder("broken");
        let store = Store::new(&dir).unwrap();
        let mut library = Library::default();
        library.put(preset("a", "First"));
        store.save(&library).unwrap();
        let first = library.clone();
        library.put(preset("b", "Second"));
        store.save(&library).unwrap();
        fs::write(dir.join("library.json"), b"{\"schema\":1,\"pres").unwrap();

        let (loaded, aside) = store.load().unwrap();
        let aside = aside.unwrap();
        assert_eq!((aside.why, aside.from_backup), ("corrupt", true));
        assert_eq!(loaded, first);
        assert_eq!(fs::read(&aside.path).unwrap(), b"{\"schema\":1,\"pres");
        // The next save does not touch it.
        store.save(&loaded).unwrap();
        assert!(Path::new(&aside.path).exists());
        fs::remove_dir_all(dir).unwrap();
    }

    /// Two starts after the damage, and a file that is gone: the copy serves, and it is never replaced by nothing.
    #[test]
    fn what_the_backup_gave_is_still_there_at_the_next_start() {
        let dir = folder("again");
        let store = Store::new(&dir).unwrap();
        let mut library = Library::default();
        library.put(preset("a", "First"));
        store.save(&library).unwrap();
        store.save(&library).unwrap(); // the copy has it too
        for broken in ["{\"schema\":1,\"pres", "[]", "null", "7", "\"x\""] {
            fs::write(dir.join("library.json"), broken).unwrap();
            let (loaded, aside) = store.load().unwrap();
            assert_eq!((loaded, aside.unwrap().from_backup), (library.clone(), true), "{broken}");
            assert_eq!(store.load().unwrap(), (library.clone(), None), "{broken}");
        }
        fs::remove_file(dir.join("library.json")).unwrap();
        assert_eq!(store.load().unwrap(), (library, None));
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn a_file_of_a_later_version_is_not_overwritten() {
        let dir = folder("newer");
        let store = Store::new(&dir).unwrap();
        fs::write(dir.join("library.json"), b"{\"schema\":2,\"presets\":[],\"clouds\":true}").unwrap();
        let (loaded, aside) = store.load().unwrap();
        assert_eq!(loaded, Library::default());
        assert_eq!(aside.unwrap().why, "newer");
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn a_preset_from_the_future_stays_in_the_file() {
        let dir = folder("future");
        let store = Store::new(&dir).unwrap();
        let mut file = serde_json::to_value(Library::default()).unwrap();
        file["presets"] = serde_json::json!([preset("a", "Mine"), { "schema": 1, "id": "b", "weapon": "bow" }]);
        fs::write(dir.join("library.json"), file.to_string()).unwrap();
        let (library, aside) = store.load().unwrap();
        assert_eq!((library.presets.len(), library.unreadable.len(), aside), (1, 1, None));
        store.save(&library).unwrap();
        assert!(fs::read_to_string(dir.join("library.json")).unwrap().contains("\"bow\""));
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn a_write_that_fails_leaves_the_old_file() {
        let dir = folder("fails");
        let store = Store::new(&dir).unwrap();
        store.save(&Library::default()).unwrap();
        fs::create_dir(dir.join("library.json.part")).unwrap(); // the temporary file cannot be made
        let mut library = Library::default();
        library.put(preset("a", "Lost"));
        assert!(store.save(&library).is_err());
        assert_eq!(store.load().unwrap().0, Library::default());
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn an_import_never_replaces_a_preset() {
        let mut library = Library::default();
        library.put(preset("a", "Mine"));
        let ids = library.import(vec![preset("a", "Mine"), preset("a", "Theirs"), preset("rembrandt", "Fake")], |id| id == "rembrandt");
        assert_eq!(ids, ["a", "a-2", "rembrandt-2"]);
        assert_eq!(library.presets.len(), 3);
        assert_eq!(library.presets[0].name, Text::One("Mine".into()));
    }
}
