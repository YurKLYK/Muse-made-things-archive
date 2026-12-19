//! Read-only access to a Prism Launcher data directory.
//!
//! Everything here only *reads* Prism's files:
//! - `prismlauncher.cfg`        global settings (instance/icon dir overrides)
//! - `instances/<id>/instance.cfg`  name, iconKey, playtime counters
//! - `instances/<id>/mmc-pack.json` Minecraft / mod-loader components
//! - `instances/instgroups.json`    group membership
//! - `icons/<iconKey>.<ext>`        custom instance icons
//! - `accounts.json`                only the active profile *name* is extracted;
//!                                  tokens are never deserialized or returned.
//!
//! Launching and editing are delegated to the Prism binary by the app layer
//! (`prismlauncher --launch <id>` / `--show <id>`), so authentication, Java
//! management and mod installation stay Prism's job.

use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Instance {
    /// Folder name under `instances/`; this is the ID Prism's CLI expects.
    pub id: String,
    pub name: String,
    pub icon_key: String,
    /// `data:` URL when a custom icon file exists, otherwise `None`
    /// (the frontend draws a placeholder based on `icon_key` / loader).
    pub icon_data_url: Option<String>,
    pub mc_version: Option<String>,
    pub loader: Option<String>,
    pub loader_version: Option<String>,
    /// e.g. "Minecraft 1.20.1 · Forge"
    pub version_label: String,
    /// Epoch milliseconds, 0 if never launched.
    pub last_launch_ms: i64,
    pub last_session_sec: i64,
    pub total_sec: i64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Group {
    pub name: String,
    pub hidden: bool,
    pub instances: Vec<Instance>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct PrismState {
    pub data_dir: String,
    pub binary: Option<String>,
    pub account_name: Option<String>,
    /// Ungrouped first (when non-empty), then groups in `instgroups.json` order.
    pub groups: Vec<Group>,
    pub total_playtime_sec: i64,
    pub warnings: Vec<String>,
}

#[derive(Debug, Clone)]
pub struct PrismPaths {
    pub data_dir: PathBuf,
    pub instances_dir: PathBuf,
    pub icons_dir: PathBuf,
    pub binary: Option<PathBuf>,
}

impl PrismPaths {
    /// Locate the Prism data directory and binary.
    ///
    /// Overrides: `PRISM_DATA_DIR` and `PRISM_BIN` environment variables
    /// (needed for portable installs or custom locations).
    pub fn discover() -> Result<Self, String> {
        let data_dir = match std::env::var_os("PRISM_DATA_DIR") {
            Some(p) if !p.is_empty() => PathBuf::from(p),
            _ => data_dir_candidates()
                .into_iter()
                .find(|p| p.join("instances").is_dir() || p.join("prismlauncher.cfg").is_file())
                .ok_or_else(|| {
                    let tried = data_dir_candidates()
                        .iter()
                        .map(|p| p.display().to_string())
                        .collect::<Vec<_>>()
                        .join("\n  ");
                    format!(
                        "Prism Launcher のデータフォルダが見つかりませんでした。\n探した場所:\n  {tried}\n\
                         ポータブル版など別の場所にある場合は、環境変数 PRISM_DATA_DIR にそのフォルダを指定してください。"
                    )
                })?,
        };
        if !data_dir.is_dir() {
            return Err(format!(
                "PRISM_DATA_DIR が指すフォルダが存在しません: {}",
                data_dir.display()
            ));
        }

        // prismlauncher.cfg may relocate the instances/icons folders.
        let global = read_ini(&data_dir.join("prismlauncher.cfg"));
        let instances_dir = resolve_subdir(&data_dir, global.get("InstanceDir"), "instances");
        let icons_dir = resolve_subdir(&data_dir, global.get("IconsDir"), "icons");

        Ok(Self {
            data_dir,
            instances_dir,
            icons_dir,
            binary: discover_binary(),
        })
    }

    /// Resolve an instance ID to its folder, rejecting anything that would
    /// escape the instances directory.
    pub fn instance_dir(&self, id: &str) -> Result<PathBuf, String> {
        if id.is_empty()
            || id.contains('/')
            || id.contains('\\')
            || id == "."
            || id == ".."
            || id.contains('\0')
        {
            return Err(format!("不正なインスタンスIDです: {id}"));
        }
        let dir = self.instances_dir.join(id);
        if !dir.join("instance.cfg").is_file() {
            return Err(format!("インスタンスが見つかりません: {id}"));
        }
        Ok(dir)
    }

    pub fn load_state(&self) -> Result<PrismState, String> {
        let mut warnings = Vec::new();
        let mut by_id: HashMap<String, Instance> = HashMap::new();

        let entries = std::fs::read_dir(&self.instances_dir).map_err(|e| {
            format!(
                "インスタンスフォルダを読めません ({}): {e}",
                self.instances_dir.display()
            )
        })?;
        for entry in entries.flatten() {
            let path = entry.path();
            if !path.is_dir() {
                continue;
            }
            let id = entry.file_name().to_string_lossy().into_owned();
            if id.starts_with('.') {
                continue; // e.g. .tmp
            }
            if !path.join("instance.cfg").is_file() {
                warnings.push(format!("instance.cfg がないためスキップ: {id}"));
                continue;
            }
            match self.load_instance(&id, &path) {
                Ok(inst) => {
                    by_id.insert(id, inst);
                }
                Err(e) => warnings.push(format!("{id}: {e}")),
            }
        }

        // Group membership from instgroups.json:
        // { "formatVersion": "1", "groups": { "<name>": { "hidden": false, "instances": ["<id>", ...] } } }
        let mut groups: Vec<Group> = Vec::new();
        let groups_path = self.instances_dir.join("instgroups.json");
        if let Ok(text) = std::fs::read_to_string(&groups_path) {
            match serde_json::from_str::<InstGroups>(&text) {
                Ok(parsed) => {
                    for (name, value) in parsed.groups {
                        let g: GroupEntry = match serde_json::from_value(value) {
                            Ok(g) => g,
                            Err(e) => {
                                warnings.push(format!("グループ {name} を解析できません: {e}"));
                                continue;
                            }
                        };
                        let mut instances = Vec::new();
                        for id in &g.instances {
                            if let Some(inst) = by_id.remove(id) {
                                instances.push(inst);
                            }
                        }
                        if !instances.is_empty() {
                            groups.push(Group {
                                name,
                                hidden: g.hidden,
                                instances,
                            });
                        }
                    }
                }
                Err(e) => warnings.push(format!("instgroups.json を解析できません: {e}")),
            }
        }

        let mut ungrouped: Vec<Instance> = by_id.into_values().collect();
        ungrouped.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
        if !ungrouped.is_empty() {
            groups.insert(
                0,
                Group {
                    name: "Ungrouped".to_string(),
                    hidden: false,
                    instances: ungrouped,
                },
            );
        }

        let total_playtime_sec = groups
            .iter()
            .flat_map(|g| &g.instances)
            .map(|i| i.total_sec.max(0))
            .sum();

        Ok(PrismState {
            data_dir: self.data_dir.display().to_string(),
            binary: self.binary.as_ref().map(|p| p.display().to_string()),
            account_name: self.account_name(),
            groups,
            total_playtime_sec,
            warnings,
        })
    }

    fn load_instance(&self, id: &str, dir: &Path) -> Result<Instance, String> {
        let cfg = read_ini(&dir.join("instance.cfg"));
        let name = cfg
            .get("name")
            .filter(|s| !s.is_empty())
            .cloned()
            .unwrap_or_else(|| id.to_string());
        let icon_key = cfg
            .get("iconKey")
            .filter(|s| !s.is_empty())
            .cloned()
            .unwrap_or_else(|| "default".to_string());
        let parse_i64 = |key: &str| {
            cfg.get(key)
                .and_then(|v| v.trim().parse::<i64>().ok())
                .unwrap_or(0)
        };

        let (mc_version, loader, loader_version) = read_pack(dir);
        let version_label = match (&mc_version, &loader) {
            (Some(mc), Some(loader)) => format!("Minecraft {mc} · {loader}"),
            (Some(mc), None) => format!("Minecraft {mc}"),
            (None, Some(loader)) => loader.clone(),
            (None, None) => "Minecraft".to_string(),
        };

        Ok(Instance {
            id: id.to_string(),
            name,
            icon_data_url: self.icon_data_url(&icon_key),
            icon_key,
            mc_version,
            loader,
            loader_version,
            version_label,
            last_launch_ms: parse_i64("lastLaunchTime"),
            last_session_sec: parse_i64("lastTimePlayed"),
            total_sec: parse_i64("totalTimePlayed"),
        })
    }

    fn icon_data_url(&self, icon_key: &str) -> Option<String> {
        // Built-in icon keys ("grass", "default", ...) have no file in the
        // icons folder; the frontend maps those to drawn placeholders.
        if icon_key.contains('/') || icon_key.contains('\\') || icon_key.contains("..") {
            return None;
        }
        const EXTS: &[(&str, &str)] = &[
            ("png", "image/png"),
            ("jpg", "image/jpeg"),
            ("jpeg", "image/jpeg"),
            ("gif", "image/gif"),
            ("webp", "image/webp"),
            ("svg", "image/svg+xml"),
            ("ico", "image/x-icon"),
        ];
        for (ext, mime) in EXTS {
            let path = self.icons_dir.join(format!("{icon_key}.{ext}"));
            if let Ok(bytes) = std::fs::read(&path) {
                if bytes.len() > 2 * 1024 * 1024 {
                    return None; // absurdly large for an icon; skip
                }
                return Some(format!("data:{mime};base64,{}", base64_encode(&bytes)));
            }
        }
        None
    }

    /// Active account's profile name. The deserialization structs below only
    /// declare `active` and `profile.name`, so tokens/UUIDs in accounts.json
    /// are never materialized, logged, or sent to the frontend.
    fn account_name(&self) -> Option<String> {
        #[derive(Deserialize)]
        struct Accounts {
            #[serde(default)]
            accounts: Vec<Account>,
        }
        #[derive(Deserialize)]
        struct Account {
            #[serde(default)]
            active: bool,
            profile: Option<Profile>,
        }
        #[derive(Deserialize)]
        struct Profile {
            name: Option<String>,
        }
        let text = std::fs::read_to_string(self.data_dir.join("accounts.json")).ok()?;
        let parsed: Accounts = serde_json::from_str(&text).ok()?;
        parsed
            .accounts
            .iter()
            .find(|a| a.active)
            .or_else(|| parsed.accounts.first())
            .and_then(|a| a.profile.as_ref())
            .and_then(|p| p.name.clone())
            .filter(|n| !n.is_empty())
    }
}

#[derive(Deserialize)]
struct InstGroups {
    #[serde(default)]
    groups: serde_json::Map<String, serde_json::Value>,
}

#[derive(Deserialize)]
struct GroupEntry {
    #[serde(default)]
    hidden: bool,
    #[serde(default)]
    instances: Vec<String>,
}

/// Parse `mmc-pack.json` components into (minecraft, loader name, loader version).
fn read_pack(dir: &Path) -> (Option<String>, Option<String>, Option<String>) {
    #[derive(Deserialize)]
    struct Pack {
        #[serde(default)]
        components: Vec<Component>,
    }
    #[derive(Deserialize)]
    struct Component {
        uid: String,
        version: Option<String>,
        #[serde(default, rename = "dependencyOnly")]
        dependency_only: bool,
    }
    const LOADERS: &[(&str, &str)] = &[
        ("net.fabricmc.fabric-loader", "Fabric"),
        ("org.quiltmc.quilt-loader", "Quilt"),
        ("net.minecraftforge", "Forge"),
        ("net.neoforged", "NeoForge"),
        ("com.mumfrey.liteloader", "LiteLoader"),
    ];
    let Ok(text) = std::fs::read_to_string(dir.join("mmc-pack.json")) else {
        return (None, None, None);
    };
    let Ok(pack) = serde_json::from_str::<Pack>(&text) else {
        return (None, None, None);
    };
    let mut mc = None;
    let mut loader = None;
    let mut loader_version = None;
    for c in pack.components {
        if c.uid == "net.minecraft" {
            mc = c.version;
        } else if !c.dependency_only {
            if let Some((_, name)) = LOADERS.iter().find(|(uid, _)| *uid == c.uid) {
                loader = Some(name.to_string());
                loader_version = c.version;
            }
        }
    }
    (mc, loader, loader_version)
}

/// Minimal INI reader for Qt-style settings files (`key=value`, `[General]`
/// sections, `;`/`#` comments). Later keys win, matching Qt behaviour for
/// the flat files Prism writes.
pub fn read_ini(path: &Path) -> HashMap<String, String> {
    let mut map = HashMap::new();
    let Ok(text) = std::fs::read_to_string(path) else {
        return map;
    };
    for line in text.lines() {
        let line = line.trim();
        if line.is_empty()
            || line.starts_with('[')
            || line.starts_with(';')
            || line.starts_with('#')
        {
            continue;
        }
        if let Some((key, value)) = line.split_once('=') {
            let value = value.trim();
            let value = value
                .strip_prefix('"')
                .and_then(|v| v.strip_suffix('"'))
                .unwrap_or(value);
            map.insert(key.trim().to_string(), value.to_string());
        }
    }
    map
}

fn resolve_subdir(data_dir: &Path, configured: Option<&String>, default: &str) -> PathBuf {
    match configured {
        Some(p) if !p.trim().is_empty() => {
            let p = PathBuf::from(p.trim());
            if p.is_absolute() {
                p
            } else {
                data_dir.join(p)
            }
        }
        _ => data_dir.join(default),
    }
}

fn data_dir_candidates() -> Vec<PathBuf> {
    let mut out = Vec::new();
    #[cfg(target_os = "windows")]
    {
        if let Some(appdata) = std::env::var_os("APPDATA") {
            out.push(PathBuf::from(appdata).join("PrismLauncher"));
        }
    }
    #[cfg(target_os = "macos")]
    {
        if let Some(home) = std::env::var_os("HOME") {
            out.push(
                PathBuf::from(home)
                    .join("Library/Application Support/PrismLauncher"),
            );
        }
    }
    #[cfg(all(unix, not(target_os = "macos")))]
    {
        if let Some(xdg) = std::env::var_os("XDG_DATA_HOME") {
            out.push(PathBuf::from(xdg).join("PrismLauncher"));
        }
        if let Some(home) = std::env::var_os("HOME") {
            let home = PathBuf::from(home);
            out.push(home.join(".local/share/PrismLauncher"));
            out.push(home.join(".var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher"));
        }
    }
    out
}

fn discover_binary() -> Option<PathBuf> {
    if let Some(p) = std::env::var_os("PRISM_BIN") {
        if !p.is_empty() {
            return Some(PathBuf::from(p));
        }
    }
    #[allow(unused_mut)] // mutated only on Windows/macOS
    let mut candidates: Vec<PathBuf> = Vec::new();
    #[cfg(target_os = "windows")]
    {
        if let Some(local) = std::env::var_os("LOCALAPPDATA") {
            candidates.push(
                PathBuf::from(local).join("Programs/PrismLauncher/prismlauncher.exe"),
            );
        }
        if let Some(pf) = std::env::var_os("ProgramFiles") {
            candidates.push(PathBuf::from(pf).join("PrismLauncher/prismlauncher.exe"));
        }
    }
    #[cfg(target_os = "macos")]
    {
        candidates.push(PathBuf::from(
            "/Applications/Prism Launcher.app/Contents/MacOS/prismlauncher",
        ));
    }
    if let Some(found) = candidates.into_iter().find(|p| p.is_file()) {
        return Some(found);
    }
    // Fall back to PATH lookup.
    let exe = if cfg!(target_os = "windows") {
        "prismlauncher.exe"
    } else {
        "prismlauncher"
    };
    std::env::var_os("PATH").and_then(|paths| {
        std::env::split_paths(&paths)
            .map(|d| d.join(exe))
            .find(|p| p.is_file())
    })
}

fn base64_encode(data: &[u8]) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(data.len().div_ceil(3) * 4);
    for chunk in data.chunks(3) {
        let b = [chunk[0], *chunk.get(1).unwrap_or(&0), *chunk.get(2).unwrap_or(&0)];
        let n = ((b[0] as u32) << 16) | ((b[1] as u32) << 8) | b[2] as u32;
        out.push(TABLE[(n >> 18) as usize & 63] as char);
        out.push(TABLE[(n >> 12) as usize & 63] as char);
        out.push(if chunk.len() > 1 {
            TABLE[(n >> 6) as usize & 63] as char
        } else {
            '='
        });
        out.push(if chunk.len() > 2 {
            TABLE[n as usize & 63] as char
        } else {
            '='
        });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn fixture() -> (PathBuf, PrismPaths) {
        let root = std::env::temp_dir().join(format!(
            "prism-core-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let instances = root.join("instances");
        let icons = root.join("icons");
        fs::create_dir_all(&instances).unwrap();
        fs::create_dir_all(&icons).unwrap();

        // Grouped instance with a custom icon and a loader.
        let avenue = instances.join("Avenue");
        fs::create_dir_all(&avenue).unwrap();
        fs::write(
            avenue.join("instance.cfg"),
            "[General]\nname=Avenue\niconKey=bricks\nlastLaunchTime=1765288440000\nlastTimePlayed=722\ntotalTimePlayed=761\n",
        )
        .unwrap();
        fs::write(
            avenue.join("mmc-pack.json"),
            r#"{"formatVersion":1,"components":[
                {"uid":"net.minecraft","version":"1.20.1"},
                {"uid":"net.minecraftforge","version":"47.2.0"}
            ]}"#,
        )
        .unwrap();
        fs::write(icons.join("bricks.png"), [0x89, b'P', b'N', b'G']).unwrap();

        // Ungrouped vanilla instance, built-in icon.
        let vanilla = instances.join("Vanilla 26.4");
        fs::create_dir_all(&vanilla).unwrap();
        fs::write(
            vanilla.join("instance.cfg"),
            "name=Vanilla 26.4\niconKey=grass\ntotalTimePlayed=11520\n",
        )
        .unwrap();
        fs::write(
            vanilla.join("mmc-pack.json"),
            r#"{"formatVersion":1,"components":[{"uid":"net.minecraft","version":"26.4"}]}"#,
        )
        .unwrap();

        // Junk that must be skipped.
        fs::create_dir_all(instances.join(".tmp")).unwrap();
        fs::create_dir_all(instances.join("not-an-instance")).unwrap();

        fs::write(
            instances.join("instgroups.json"),
            r#"{"formatVersion":"1","groups":{"Modpacks":{"hidden":false,"instances":["Avenue","ghost"]}}}"#,
        )
        .unwrap();

        // accounts.json with secrets that must never leak into the state.
        fs::write(
            root.join("accounts.json"),
            r#"{"formatVersion":3,"accounts":[
                {"active":false,"profile":{"name":"Other","id":"uuid-1"},"ygg":{"token":"SECRET-1"}},
                {"active":true,"profile":{"name":"kdcMC","id":"uuid-2"},"msa":{"refresh_token":"SECRET-2"}}
            ]}"#,
        )
        .unwrap();

        let paths = PrismPaths {
            data_dir: root.clone(),
            instances_dir: instances,
            icons_dir: icons,
            binary: None,
        };
        (root, paths)
    }

    #[test]
    fn loads_groups_instances_and_playtime() {
        let (root, paths) = fixture();
        let state = paths.load_state().unwrap();

        assert_eq!(state.groups.len(), 2);
        assert_eq!(state.groups[0].name, "Ungrouped");
        assert_eq!(state.groups[0].instances[0].name, "Vanilla 26.4");
        assert_eq!(state.groups[0].instances[0].version_label, "Minecraft 26.4");
        assert!(state.groups[0].instances[0].icon_data_url.is_none());

        assert_eq!(state.groups[1].name, "Modpacks");
        let avenue = &state.groups[1].instances[0];
        assert_eq!(avenue.version_label, "Minecraft 1.20.1 · Forge");
        assert_eq!(avenue.loader_version.as_deref(), Some("47.2.0"));
        assert_eq!(avenue.last_launch_ms, 1765288440000);
        assert_eq!(avenue.last_session_sec, 722);
        assert!(avenue
            .icon_data_url
            .as_deref()
            .unwrap()
            .starts_with("data:image/png;base64,"));

        assert_eq!(state.total_playtime_sec, 11520 + 761);
        assert_eq!(state.account_name.as_deref(), Some("kdcMC"));
        assert_eq!(state.warnings.len(), 1); // not-an-instance

        let json = serde_json::to_string(&state).unwrap();
        assert!(!json.contains("SECRET"), "tokens must never be serialized");
        assert!(!json.contains("uuid-"), "UUIDs must never be serialized");

        fs::remove_dir_all(root).ok();
    }

    #[test]
    fn instance_dir_rejects_traversal() {
        let (root, paths) = fixture();
        assert!(paths.instance_dir("Avenue").is_ok());
        assert!(paths.instance_dir("../Avenue").is_err());
        assert!(paths.instance_dir("..").is_err());
        assert!(paths.instance_dir("a/b").is_err());
        assert!(paths.instance_dir("missing").is_err());
        fs::remove_dir_all(root).ok();
    }

    #[test]
    fn base64_matches_rfc4648_vectors() {
        assert_eq!(base64_encode(b""), "");
        assert_eq!(base64_encode(b"f"), "Zg==");
        assert_eq!(base64_encode(b"fo"), "Zm8=");
        assert_eq!(base64_encode(b"foo"), "Zm9v");
        assert_eq!(base64_encode(b"foobar"), "Zm9vYmFy");
    }
}
