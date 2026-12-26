//! What the page can ask. Every value is checked here again: the page is not trusted more than a file.

use crate::{App, Seen};
use s6_core::catalog::catalog;
use s6_core::engine::{self, Before, Engine, Note, Report};
use s6_core::preset::{builtins, read_file, Mix, Preset, Problem, MAX_FILE};
use s6_core::protocol::LinkError;
use s6_core::store::{write_whole, Settings};
use s6_core::transport::Patience;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::fmt;
use std::time::{SystemTime, UNIX_EPOCH};
use tauri::{AppHandle, Manager, State};
use tauri_plugin_dialog::DialogExt;

/// `code` chooses the sentence in the page, `detail` completes it.
#[derive(Debug, Serialize)]
pub struct Failure {
    code: &'static str,
    detail: String,
}

impl fmt::Display for Failure {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} {}", self.code, self.detail)
    }
}
impl From<LinkError> for Failure {
    fn from(e: LinkError) -> Self {
        let detail = match &e {
            LinkError::Broken(why) | LinkError::Refused(why) => why.clone(),
            _ => String::new(),
        };
        Self { code: e.code(), detail }
    }
}
impl From<Problem> for Failure {
    fn from(p: Problem) -> Self {
        Self { code: p.code, detail: p.at }
    }
}
impl From<Note> for Failure {
    fn from(n: Note) -> Self {
        Self { code: n.code, detail: n.detail }
    }
}
impl From<std::io::Error> for Failure {
    fn from(e: std::io::Error) -> Self {
        Self { code: "disk", detail: e.to_string() }
    }
}

type Answer<T> = Result<T, Failure>;

pub fn link_view(seen: &Seen) -> Value {
    json!({ "link": seen.link, "state": seen.state, "abilities": seen.abilities })
}

fn save(app: &App, change: impl FnOnce(&mut s6_core::store::Library)) -> Answer<()> {
    let mut library = app.library.lock().unwrap();
    let mut next = library.clone();
    change(&mut next);
    app.store.save(&next).inspect_err(|e| app.log(&format!("not saved: {e}")))?;
    *library = next;
    Ok(())
}

#[tauri::command]
pub fn boot(handle: AppHandle, app: State<'_, App>, language: String) -> Value {
    let french = {
        let mut library = app.library.lock().unwrap();
        if library.settings.language.is_empty() {
            library.settings.language = if language == "fr" { "fr" } else { "en" }.into();
        }
        library.settings.language == "fr"
    };
    crate::tray_words(&handle, french);
    let library = app.library.lock().unwrap();
    json!({
        "version": handle.package_info().version.to_string(),
        "platform": std::env::consts::OS,
        "folder": app.dir.display().to_string(),
        "tray": app.tray.lock().unwrap().is_some(),
        "presets": library.presets,
        "favourites": library.favourites,
        "settings": library.settings,
        "aside": app.aside.lock().unwrap().take(),
        "seen": link_view(&app.seen()),
    })
}

fn remember(app: &App, before: Before) {
    let mut history = app.history.lock().unwrap();
    if history.len() == 20 {
        history.remove(0);
    }
    history.push(before);
}

#[tauri::command]
pub async fn apply(app: State<'_, App>, mix: Mix, actor: i64) -> Answer<Report> {
    mix.check()?;
    let _turn = app.work.lock().await;
    let abilities = app.seen().abilities;
    let engine = Engine { link: app.link.as_ref(), abilities: &abilities };
    let result = async {
        let before = engine.before().await?;
        remember(&app, before.clone());
        engine.apply(&mix, actor, &before).await
    }
    .await;
    app.log(&match &result {
        Ok(r) => format!("apply {:?} to {actor}: {:?}", r.done, r.notes),
        Err(e) => format!("apply to {actor}: {e}"),
    });
    Ok(result?)
}

#[tauri::command]
pub async fn undo(app: State<'_, App>) -> Answer<Report> {
    let _turn = app.work.lock().await;
    let abilities = app.seen().abilities;
    let Some(result) = (Engine { link: app.link.as_ref(), abilities: &abilities }).undo(&app.history).await else {
        return Err(Failure { code: "nothing_to_undo", detail: String::new() });
    };
    app.log(&match &result {
        Ok(r) => format!("undo: {:?}", r.notes),
        Err(e) => format!("undo: {e}"),
    });
    Ok(result?)
}

/// The direct controls.
#[derive(Debug, Deserialize)]
#[serde(tag = "do", rename_all = "snake_case", deny_unknown_fields)]
pub enum Action {
    Freecam { on: bool },
    Timestop { on: bool },
    Capture,
    AddPerson { model: String },
    RemovePerson { actor: usize },
    ClearCast,
    Face { actor: i64 },
    Move { actor: i64, right_m: f64, away_m: f64, turn_deg: f64 },
    Format { preset: String },
}

pub async fn run(app: &App, action: Action) -> Answer<Value> {
    let _turn = app.work.lock().await;
    let engine = Engine { link: app.link.as_ref(), abilities: &app.seen().abilities };
    // People who leave can come back.
    if matches!(action, Action::RemovePerson { .. } | Action::ClearCast | Action::AddPerson { .. }) {
        remember(app, engine.before().await?);
    }
    let answer = match action {
        Action::Freecam { on } => engine.call("set_mode", json!({ "freecam": on })).await?,
        // Not the hard pause: the lights, the sky and the lens would wait for it to end.
        Action::Timestop { on } => engine.call("set_mode", json!({ "timestop": on, "hard_pause": false })).await?,
        Action::Capture => {
            let shot = app.link.call("capture_raw", json!({ "timeout_ms": 15000 }), Patience::CAPTURE).await?;
            app.log(&format!("capture: {}", shot["base_name"]));
            json!({ "files": shot["files_written"] })
        }
        Action::AddPerson { model } => {
            let open = app.seen().state["camera"]["active"] == true;
            let known = catalog().people.contains(&model) || catalog().models.contains(&model);
            let Some(add) = engine.add_key(&model).filter(|_| known) else {
                return Err(Failure { code: "no_models", detail: model });
            };
            // In front of the camera when there is one, beside the character otherwise.
            engine.call("set_actor", json!({ add: model, "at_camera": open })).await?
        }
        Action::RemovePerson { actor } => engine.call("set_actor", json!({ "actor": actor, "remove": true })).await?,
        Action::ClearCast => engine.call("set_actor", json!({ "clear_cast": true })).await?,
        Action::Face { actor } => engine.call("set_actor", json!({ "actor": actor, "turn_to_camera": true })).await?,
        Action::Move { actor, right_m, away_m, turn_deg } => {
            let ok = right_m.abs() <= 5.0 && away_m.abs() <= 5.0 && turn_deg.abs() <= 360.0;
            if !ok {
                return Err(Failure { code: "range", detail: "move".into() });
            }
            engine.call("set_actor", json!({ "actor": actor, "move": { "right_m": right_m, "away_m": away_m, "turn_deg": turn_deg } })).await?
        }
        Action::Format { preset } => {
            let args = if preset == "native" { json!({ "restore_native": true }) } else { json!({ "preset": preset }) };
            engine.call("set_hotsampling", args).await?
        }
    };
    Ok(answer)
}

#[tauri::command]
pub async fn act(handle: AppHandle, app: State<'_, App>, action: Action) -> Answer<Value> {
    let name = format!("{action:?}");
    let answer = run(&app, action).await.inspect_err(|e| app.log(&format!("{name}: {e}")))?;
    crate::watch_once(&handle).await;
    Ok(answer)
}

/// The picture on screen as a small JPEG.
#[tauri::command]
pub async fn preview(app: State<'_, App>) -> Answer<tauri::ipc::Response> {
    let _turn = app.work.lock().await;
    let args = json!({ "settle_ms": 150, "timeout_ms": 4000 });
    let answer = app.link.call("request_preview", args, Patience::COMMAND).await?;
    let path = std::path::PathBuf::from(answer["preview_path"].as_str().unwrap_or(""));
    let fail = |detail: &str| Failure { code: "no_preview", detail: detail.into() };
    if path.file_name().is_none_or(|n| n != "mcp_preview.jpg") {
        return Err(fail("unexpected file"));
    }
    if std::fs::metadata(&path)?.len() > 20_000_000 {
        return Err(fail("too big"));
    }
    let bytes = std::fs::read(&path)?;
    if !bytes.starts_with(&[0xFF, 0xD8]) {
        return Err(fail("not a JPEG"));
    }
    Ok(tauri::ipc::Response::new(bytes))
}

fn new_id() -> String {
    format!("mine-{:x}", SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_millis()))
}

/// The picture on screen as a preset. The page shows it before it is saved.
#[tauri::command]
pub async fn from_game(app: State<'_, App>, name: String) -> Answer<Preset> {
    let _turn = app.work.lock().await;
    let abilities = app.seen().abilities;
    let before = Engine { link: app.link.as_ref(), abilities: &abilities }.before().await?;
    Ok(engine::capture(&before, new_id(), name)?)
}

#[tauri::command]
pub fn save_preset(app: State<'_, App>, mut preset: Preset) -> Answer<Preset> {
    if preset.id.is_empty() {
        preset.id = new_id();
    }
    preset.check()?;
    if builtins().iter().any(|b| b.id == preset.id) {
        return Err(Failure { code: "id", detail: preset.id });
    }
    let mut kept = true;
    save(&app, |l| kept = l.put(preset.clone()))?;
    if kept { Ok(preset) } else { Err(Failure { code: "too_many", detail: "presets".into() }) }
}

/// Gives back what was deleted and where it was, for the undo of the page.
#[tauri::command]
pub fn delete_preset(app: State<'_, App>, id: String) -> Answer<Option<(usize, Preset)>> {
    let mut gone = None;
    save(&app, |l| gone = l.remove(&id))?;
    Ok(gone)
}

#[tauri::command]
pub fn put_back(app: State<'_, App>, at: usize, preset: Preset) -> Answer<()> {
    preset.check()?;
    save(&app, |l| {
        if !l.presets.iter().any(|p| p.id == preset.id) {
            l.presets.insert(at.min(l.presets.len()), preset);
        }
    })
}

#[tauri::command]
pub fn favourite(app: State<'_, App>, key: String, on: bool) -> Answer<()> {
    if key.len() > 120 || key.chars().any(char::is_control) {
        return Err(Failure { code: "id", detail: "favourite".into() });
    }
    save(&app, |l| {
        if on { l.favourites.insert(key); } else { l.favourites.remove(&key); }
    })
}

#[tauri::command]
pub fn settings(handle: AppHandle, app: State<'_, App>, settings: Settings) -> Answer<()> {
    if !["fr", "en"].contains(&settings.language.as_str()) {
        return Err(Failure { code: "unknown", detail: settings.language });
    }
    if let Some(window) = handle.get_webview_window("main") {
        let _ = window.set_always_on_top(settings.always_on_top);
    }
    let french = settings.language == "fr";
    save(&app, |l| l.settings = settings)?;
    crate::tray_words(&handle, french);
    crate::tray_icon(&handle, app.seen().link == "connected");
    Ok(())
}

/// The first close of the window: hide in the tray from now on, or quit.
#[tauri::command]
pub fn close_choice(handle: AppHandle, app: State<'_, App>, tray: bool) -> Answer<()> {
    save(&app, |l| {
        l.settings.tray_told = true;
        l.settings.close_to_tray = tray;
    })?;
    if !tray {
        crate::quit(&handle);
    } else if let Some(window) = handle.get_webview_window("main") {
        let _ = window.hide();
    }
    Ok(())
}

#[tauri::command]
pub async fn import_presets(handle: AppHandle, app: State<'_, App>) -> Answer<Option<Value>> {
    let (send, picked) = tokio::sync::oneshot::channel();
    handle.dialog().file().add_filter("ShutterSix", &["json"]).pick_files(move |files| drop(send.send(files)));
    let Some(files) = picked.await.ok().flatten() else { return Ok(None) };
    let (mut ids, mut bad) = (Vec::new(), Vec::new());
    for file in files.into_iter().take(50) {
        let Ok(path) = file.into_path() else { continue };
        let name = path.file_name().unwrap_or_default().to_string_lossy().into_owned();
        let read = || -> Answer<Vec<Preset>> {
            if std::fs::metadata(&path)?.len() > MAX_FILE as u64 {
                return Err(Failure { code: "too_big", detail: String::new() });
            }
            Ok(read_file(&std::fs::read(&path)?)?)
        };
        match read() {
            Ok(presets) => save(&app, |l| ids.extend(l.import(presets, |id| builtins().iter().any(|b| b.id == id))))?,
            Err(e) => {
                app.log(&format!("import {name}: {e}"));
                bad.push(json!({ "file": name, "code": e.code, "detail": e.detail }));
            }
        }
    }
    Ok(Some(json!({ "ids": ids, "bad": bad, "presets": app.library.lock().unwrap().presets })))
}

#[tauri::command]
pub async fn export_presets(handle: AppHandle, app: State<'_, App>, ids: Vec<String>, name: String) -> Answer<Option<String>> {
    let presets: Vec<Preset> = {
        let library = app.library.lock().unwrap();
        ids.iter().filter_map(|id| library.presets.iter().chain(builtins()).find(|p| p.id == *id).cloned()).collect()
    };
    if presets.is_empty() {
        return Err(Failure { code: "empty", detail: String::new() });
    }
    let bytes = if let [one] = &presets[..] { serde_json::to_vec_pretty(one) } else { serde_json::to_vec_pretty(&presets) };
    let bytes = bytes.map_err(std::io::Error::from)?;
    let safe: String = name.chars().map(|c| if c.is_alphanumeric() || " -_".contains(c) { c } else { '_' }).take(60).collect();
    let (send, picked) = tokio::sync::oneshot::channel();
    handle
        .dialog()
        .file()
        .add_filter("ShutterSix", &["json"])
        .set_file_name(format!("{}.s6preset.json", safe.trim()))
        .save_file(move |file| drop(send.send(file)));
    let Some(path) = picked.await.ok().flatten().and_then(|f| f.into_path().ok()) else { return Ok(None) };
    write_whole(&path, &bytes)?;
    app.log(&format!("exported {} presets", presets.len()));
    Ok(Some(path.display().to_string()))
}

