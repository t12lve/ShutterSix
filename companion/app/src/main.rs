// SPDX-License-Identifier: GPL-3.0-or-later
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

//! The window, the tray and the watch on the mod. What the page can ask is in commands.rs.

mod commands;

use s6_core::engine::{Abilities, Before};
use s6_core::protocol::LinkError;
use s6_core::store::{Aside, Library, Store};
use s6_core::transport::{self, Patience, Transport};
use serde_json::{json, Value};
use std::io::Write;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use tauri::menu::{CheckMenuItem, Menu, MenuItem, PredefinedMenuItem};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Emitter, Manager, WebviewUrl, WebviewWindowBuilder, WindowEvent, Wry};
use tauri_plugin_window_state::StateFlags;

const NAME: &str = "ShutterSix Companion";

#[derive(Clone)]
struct TrayMenu {
    open: MenuItem<Wry>,
    freecam: CheckMenuItem<Wry>,
    capture: MenuItem<Wry>,
    quit: MenuItem<Wry>,
}

/// Last thing that the watch saw.
#[derive(Default, Clone)]
struct Seen {
    link: &'static str,
    state: Value,
    abilities: Abilities,
}

struct App {
    dir: PathBuf,
    link: Box<dyn Transport>,
    store: Store,
    library: Mutex<Library>,
    aside: Mutex<Option<Aside>>,
    seen: Mutex<Seen>,
    history: Mutex<Vec<Before>>,
    /// Held during a series of commands: the watch waits, and two series never mix.
    work: tokio::sync::Mutex<()>,
    tray: Mutex<Option<TrayMenu>>,
    close_asked: AtomicBool,
}

impl App {
    /// companion.log, for the day when something goes wrong. One old file is kept.
    fn log(&self, line: &str) {
        let path = self.dir.join("companion.log");
        if std::fs::metadata(&path).is_ok_and(|m| m.len() > 1_000_000) {
            let _ = std::fs::rename(&path, self.dir.join("companion.old.log"));
        }
        let t = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs());
        let clock = format!("{:02}:{:02}:{:02}Z", t / 3600 % 24, t / 60 % 60, t % 60);
        if let Ok(mut file) = std::fs::OpenOptions::new().create(true).append(true).open(path) {
            let _ = writeln!(file, "{t} {clock} {line}");
        }
    }

    fn seen(&self) -> Seen {
        self.seen.lock().unwrap().clone()
    }
}

fn show(app: &AppHandle) {
    if let Some(window) = app.get_webview_window("main") {
        let _ = window.show();
        let _ = window.unminimize();
        let _ = window.set_focus();
    }
}

fn quit(app: &AppHandle) {
    app.state::<App>().log("quit");
    app.exit(0);
}

/// A copy, and the lock is free again: a change of the menu waits for the main thread, which may want the lock too.
fn tray_menu(app: &AppHandle) -> Option<TrayMenu> {
    let state = app.state::<App>();
    let menu = state.tray.lock().unwrap().clone();
    menu
}

fn tray_words(app: &AppHandle, french: bool) {
    let Some(menu) = tray_menu(app) else { return };
    let word = |fr: &'static str, en: &'static str| if french { fr } else { en };
    let _ = menu.open.set_text(word("Ouvrir", "Open"));
    let _ = menu.freecam.set_text(word("FreeCam", "FreeCam"));
    let _ = menu.capture.set_text(word("Prendre la photo", "Take the picture"));
    let _ = menu.quit.set_text(word("Quitter", "Quit"));
}

fn tray_state(app: &AppHandle, seen: &Seen) {
    let on = seen.link == "connected" || seen.link == "busy";
    let Some(menu) = tray_menu(app) else { return };
    let _ = menu.freecam.set_enabled(on);
    let _ = menu.capture.set_enabled(on && seen.state["pipe_active"] == true);
    let _ = menu.freecam.set_checked(seen.state["camera"]["active"] == true);
}

fn tray_icon(app: &AppHandle, on: bool) {
    if let Some(tray) = app.tray_by_id("tray") {
        let icon = if on { tauri::include_image!("icons/tray_on.png") } else { tauri::include_image!("icons/tray_off.png") };
        let _ = tray.set_icon(Some(icon));
        let french = app.state::<App>().library.lock().unwrap().settings.language == "fr";
        let word = match (on, french) {
            (true, true) => "connecté au jeu",
            (true, false) => "connected to the game",
            (false, true) => "jeu non connecté",
            (false, false) => "game not connected",
        };
        let _ = tray.set_tooltip(Some(format!("{NAME}, {word}")));
    }
}

fn build_tray(app: &tauri::App) -> tauri::Result<()> {
    let menu = TrayMenu {
        open: MenuItem::with_id(app, "open", "Open", true, None::<&str>)?,
        freecam: CheckMenuItem::with_id(app, "freecam", "FreeCam", false, false, None::<&str>)?,
        capture: MenuItem::with_id(app, "capture", "Take the picture", false, None::<&str>)?,
        quit: MenuItem::with_id(app, "quit", "Quit", true, None::<&str>)?,
    };
    let line = || PredefinedMenuItem::separator(app);
    let items = Menu::with_items(app, &[&menu.open, &line()?, &menu.freecam, &menu.capture, &line()?, &menu.quit])?;
    TrayIconBuilder::with_id("tray")
        .icon(tauri::include_image!("icons/tray_off.png"))
        .tooltip(NAME)
        .menu(&items)
        .show_menu_on_left_click(false)
        .on_menu_event(|app, event| match event.id().as_ref() {
            "open" => show(app),
            "quit" => quit(app),
            other => {
                let (app, freecam) = (app.clone(), other == "freecam");
                tauri::async_runtime::spawn(async move {
                    let state = app.state::<App>();
                    let on = state.seen().state["camera"]["active"] == true;
                    let action = if freecam { commands::Action::Freecam { on: !on } } else { commands::Action::Capture };
                    let result = commands::run(&state, action).await;
                    state.log(&format!("tray {}: {}", if freecam { "freecam" } else { "capture" }, result.map_or_else(|e| e.to_string(), |_| "ok".into())));
                    watch_once(&app).await;
                });
            }
        })
        .on_tray_icon_event(|tray, event| {
            if let TrayIconEvent::Click { button: MouseButton::Left, button_state: MouseButtonState::Up, .. } = event {
                show(tray.app_handle());
            }
        })
        .build(app)?;
    *app.state::<App>().tray.lock().unwrap() = Some(menu);
    Ok(())
}

/// Asks the mod for its state and tells the page and the tray.
async fn watch_once(app: &AppHandle) {
    let state = app.state::<App>();
    let Ok(_turn) = state.work.try_lock() else { return };
    let before = state.seen();
    let mut now = before.clone();
    match state.link.call("get_state", json!({}), Patience::POLL).await {
        Ok(game) => {
            let known = !before.abilities.poses.is_empty() && before.state["version"] == game["version"] && before.link != "offline";
            if !known {
                if let Ok(catalog) = state.link.call("set_actor", json!({ "catalog": true, "wait_ms": 0 }), Patience::COMMAND).await {
                    now.abilities = Abilities::read(&catalog);
                }
            }
            now.state = game;
            now.link = "connected";
        }
        Err(LinkError::Busy) if !before.state.is_null() => now.link = "busy",
        Err(e) => {
            now.link = e.code();
            if e == LinkError::Offline {
                now.state = Value::Null; // the game was closed: nothing of it is true any more
                state.history.lock().unwrap().clear();
            }
        }
    }
    let on = |s: &Seen| s.link == "connected" || s.link == "busy";
    if before.link != now.link {
        state.log(&format!("link: {} (mod {})", now.link, now.state["version"].as_str().unwrap_or("-")));
        if on(&before) != on(&now) {
            tray_icon(app, on(&now));
        }
    }
    tray_state(app, &now);
    *state.seen.lock().unwrap() = now.clone();
    let _ = app.emit("link", commands::link_view(&now));
}

async fn watch(app: AppHandle) {
    loop {
        watch_once(&app).await;
        let looked_at = app
            .get_webview_window("main")
            .is_some_and(|w| w.is_visible().unwrap_or(false) && !w.is_minimized().unwrap_or(false));
        // The mod serves one client at a time: ask rarely when nobody looks.
        for _ in 0..if looked_at { 1 } else { 5 } {
            tokio::time::sleep(Duration::from_secs(1)).await;
            let shown = app.get_webview_window("main").is_some_and(|w| w.is_visible().unwrap_or(false) && !w.is_minimized().unwrap_or(false));
            if shown && !looked_at {
                break;
            }
        }
    }
}

fn main() {
    tauri::Builder::default()
        // First: a second start only shows the window of the first one, or closes it with --quit (for an installer).
        .plugin(tauri_plugin_single_instance::init(|app, args, _| {
            if args.iter().any(|a| a == "--quit") { quit(app) } else { show(app) }
        }))
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![
            commands::boot, commands::apply, commands::undo, commands::act, commands::preview, commands::from_game,
            commands::save_preset, commands::delete_preset, commands::put_back, commands::favourite, commands::settings,
            commands::import_presets, commands::export_presets, commands::close_choice,
        ])
        .setup(|app| {
            if std::env::args().any(|a| a == "--quit") {
                std::process::exit(0); // nothing was running
            }
            let own = std::env::var_os("S6_COMPANION_DATA_DIR").map(PathBuf::from);
            let dir = own.clone().unwrap_or(app.path().data_dir()?.join(NAME));
            let cache = own.map_or(app.path().app_local_data_dir()?, |d| d.join("webview"));
            let store = Store::new(&dir)?;
            let (library, aside) = store.load()?;
            let on_top = library.settings.always_on_top;
            app.manage(App {
                dir: dir.clone(),
                link: transport::system(),
                store,
                library: Mutex::new(library),
                aside: Mutex::new(aside),
                seen: Mutex::new(Seen { link: "offline", ..Seen::default() }),
                history: Mutex::new(Vec::new()),
                work: tokio::sync::Mutex::new(()),
                tray: Mutex::new(None),
                close_asked: AtomicBool::new(false),
            });
            let state = app.state::<App>();
            state.log(&format!("start {} on {}", app.package_info().version, std::env::consts::OS));
            if let Some(aside) = state.aside.lock().unwrap().as_ref() {
                state.log(&format!("library {}: kept as {}", aside.why, aside.path));
            }
            // Size and place, in the folder of the app.
            app.handle().plugin(
                tauri_plugin_window_state::Builder::default()
                    .with_filename(dir.join("window.json").to_string_lossy())
                    .with_state_flags(StateFlags::SIZE | StateFlags::POSITION | StateFlags::MAXIMIZED)
                    .build(),
            )?;
            WebviewWindowBuilder::new(app, "main", WebviewUrl::default())
                .title(NAME)
                .inner_size(1280.0, 800.0)
                .min_inner_size(900.0, 600.0)
                .background_color(tauri::window::Color(23, 24, 28, 255))
                .always_on_top(on_top)
                .data_directory(cache)
                .on_navigation(|url| url.scheme() == "tauri" || url.host_str() == Some("tauri.localhost"))
                .build()?;
            if let Err(e) = build_tray(app) {
                state.log(&format!("no tray here: {e}")); // some Linux desktops: closing then quits
            }
            tauri::async_runtime::spawn(watch(app.handle().clone()));
            Ok(())
        })
        .on_window_event(|window, event| {
            let WindowEvent::CloseRequested { api, .. } = event else { return };
            let state = window.state::<App>();
            let settings = state.library.lock().unwrap().settings.clone();
            if state.tray.lock().unwrap().is_none() || !settings.close_to_tray {
                state.log("closed: quit");
                window.app_handle().exit(0);
                return;
            }
            api.prevent_close();
            if !settings.tray_told && !state.close_asked.swap(true, Ordering::Relaxed) {
                let _ = window.emit("close-asked", ()); // the page explains once, a second click hides at once
                return;
            }
            let _ = window.hide();
        })
        .run(tauri::generate_context!())
        .expect("the window could not open");
}
