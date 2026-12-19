// Prism Front: a prettier face for Prism Launcher.
//
// The frontend never touches the filesystem or processes directly; it calls
// the commands below. Reading Prism's data is prism-core's job, and anything
// that changes state (launching, editing, creating instances) is delegated
// to the Prism binary itself.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use prism_core::{PrismPaths, PrismState};
use std::collections::HashMap;
use std::process::{Child, Command};
use std::sync::Mutex;
use tauri::State;

#[derive(Default)]
struct Running {
    /// Instance ID -> the `prismlauncher --launch` child process.
    /// The child normally stays alive while the game runs; when it exits we
    /// drop it and the frontend refreshes playtime from disk.
    children: Mutex<HashMap<String, Child>>,
}

fn paths() -> Result<PrismPaths, String> {
    PrismPaths::discover()
}

fn binary(paths: &PrismPaths) -> Result<std::path::PathBuf, String> {
    paths.binary.clone().ok_or_else(|| {
        "prismlauncher の実行ファイルが見つかりませんでした。\
         ポータブル版などの場合は環境変数 PRISM_BIN に prismlauncher.exe のパスを指定してください。"
            .to_string()
    })
}

fn spawn_prism(paths: &PrismPaths, args: &[&str]) -> Result<Child, String> {
    let bin = binary(paths)?;
    Command::new(&bin)
        // -d pins Prism to the same data directory we read from.
        .arg("-d")
        .arg(&paths.data_dir)
        .args(args)
        .spawn()
        .map_err(|e| format!("Prism を起動できません ({}): {e}", bin.display()))
}

#[tauri::command]
fn get_state() -> Result<PrismState, String> {
    paths()?.load_state()
}

#[tauri::command]
fn launch_instance(id: String, running: State<'_, Running>) -> Result<(), String> {
    let paths = paths()?;
    paths.instance_dir(&id)?; // validate before handing the ID to Prism
    let mut children = running.children.lock().unwrap();
    if let Some(child) = children.get_mut(&id) {
        if child.try_wait().ok().flatten().is_none() {
            return Err("このインスタンスは既に起動中です".to_string());
        }
    }
    let child = spawn_prism(&paths, &["--launch", &id])?;
    children.insert(id, child);
    Ok(())
}

/// IDs whose launch child is still alive. Finished children are reaped here.
#[tauri::command]
fn running_instances(running: State<'_, Running>) -> Vec<String> {
    let mut children = running.children.lock().unwrap();
    children.retain(|_, child| child.try_wait().ok().flatten().is_none());
    children.keys().cloned().collect()
}

/// Open Prism's own instance settings window (`--show`).
#[tauri::command]
fn show_instance(id: String) -> Result<(), String> {
    let paths = paths()?;
    paths.instance_dir(&id)?;
    spawn_prism(&paths, &["--show", &id]).map(|_| ())
}

/// Open the Prism main window (for adding instances, accounts, settings...).
#[tauri::command]
fn open_prism() -> Result<(), String> {
    let paths = paths()?;
    spawn_prism(&paths, &[]).map(|_| ())
}

#[tauri::command]
fn open_instance_folder(id: String) -> Result<(), String> {
    let paths = paths()?;
    let dir = paths.instance_dir(&id)?;
    open_in_file_manager(&dir)
}

#[tauri::command]
fn open_data_folder() -> Result<(), String> {
    let paths = paths()?;
    open_in_file_manager(&paths.data_dir)
}

fn open_in_file_manager(dir: &std::path::Path) -> Result<(), String> {
    #[cfg(target_os = "windows")]
    let mut cmd = {
        let mut c = Command::new("explorer");
        c.arg(dir);
        c
    };
    #[cfg(target_os = "macos")]
    let mut cmd = {
        let mut c = Command::new("open");
        c.arg(dir);
        c
    };
    #[cfg(all(unix, not(target_os = "macos")))]
    let mut cmd = {
        let mut c = Command::new("xdg-open");
        c.arg(dir);
        c
    };
    cmd.spawn()
        .map(|_| ())
        .map_err(|e| format!("フォルダを開けません: {e}"))
}

fn main() {
    tauri::Builder::default()
        .manage(Running::default())
        .invoke_handler(tauri::generate_handler![
            get_state,
            launch_instance,
            running_instances,
            show_instance,
            open_prism,
            open_instance_folder,
            open_data_folder
        ])
        .run(tauri::generate_context!())
        .expect("error while running Prism Front");
}
