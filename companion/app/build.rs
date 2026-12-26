fn main() {
    // Only these commands exist for the page. Each one is granted in capabilities/main.json.
    let commands = &[
        "boot", "apply", "undo", "act", "preview", "from_game", "save_preset", "delete_preset", "put_back",
        "favourite", "settings", "import_presets", "export_presets", "close_choice",
    ];
    tauri_build::try_build(
        tauri_build::Attributes::new().app_manifest(tauri_build::AppManifest::new().commands(commands)),
    )
    .expect("tauri build");
}
