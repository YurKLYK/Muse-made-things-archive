mod bgmore;
mod sprite;

use eframe::egui;
use sha2::{Digest, Sha256};
use std::fs;
use std::io::{BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, Arc};
use std::thread;
use std::time::Duration;

const MUSIC_EXTENSIONS: &[&str] = &[
    "mp3", "wav", "flac", "ogg", "oga", "opus", "m4a", "aac", "wma", "aiff", "aif",
];

const DOWNLOAD_FORMATS: &[(&str, &str)] = &[
    (
        "M4A",
        "bestaudio[ext=m4a]/bestaudio[acodec^=mp4a]/bestaudio[ext=mp3]/bestaudio",
    ),
    ("MP3", "bestaudio[ext=mp3]/bestaudio[ext=m4a]/bestaudio"),
    ("BEST AUDIO", "bestaudio/best"),
];

const THEME_PRESETS: &[(&str, [u8; 3])] = &[
    ("y2down紫", [0x6C, 0x5C, 0xE7]),
    ("FFVII青", [0x00, 0x00, 0xB0]),
    ("マテリア緑", [0x1E, 0xB8, 0x6E]),
    ("桜ピンク", [0xE8, 0x5C, 0x9E]),
    ("夕焼け橙", [0xF0, 0x7D, 0x1A]),
    ("クリムゾン", [0xD9, 0x2B, 0x3A]),
    ("ティール", [0x0E, 0x9B, 0xA8]),
    ("チャコール", [0x2E, 0x34, 0x40]),
];

enum Message {
    Log(String),
    Progress(usize, usize),
    Done,
}

struct App {
    source: String,
    destination: String,
    url: String,
    playlist: bool,
    format: usize,
    accent: [u8; 3],
    sprite_png: String,
    project_dir: String,
    firmware_file: String,
    backup_file: String,
    build_command: String,
    flash_command: String,
    device_identified: bool,
    recovery_confirmed: bool,
    flash_armed: bool,
    sprite_texture: Option<egui::TextureHandle>,
    sprite_texture_path: String,
    analyze: bool,
    copy: bool,
    overwrite: bool,
    running: bool,
    progress: (usize, usize),
    log: Vec<String>,
    receiver: Option<mpsc::Receiver<Message>>,
    cancel: Arc<AtomicBool>,
}

impl Default for App {
    fn default() -> Self {
        let mut app = Self {
            source: String::new(),
            destination: String::new(),
            url: String::new(),
            playlist: false,
            format: 0,
            accent: THEME_PRESETS[0].1,
            sprite_png: String::new(),
            project_dir: String::new(),
            firmware_file: String::new(),
            backup_file: String::new(),
            build_command: String::new(),
            flash_command: String::new(),
            device_identified: false,
            recovery_confirmed: false,
            flash_armed: false,
            sprite_texture: None,
            sprite_texture_path: String::new(),
            analyze: true,
            copy: true,
            overwrite: false,
            running: false,
            progress: (0, 0),
            log: vec!["PCの音楽フォルダと、有線接続したYP3 / SDカードを選んでください。".into()],
            receiver: None,
            cancel: Arc::new(AtomicBool::new(false)),
        };
        app.load_settings();
        if app.project_dir.is_empty() {
            if let Some(dir) = detect_project_dir() {
                app.project_dir = dir.display().to_string();
            }
        }
        app
    }
}

fn find_music(root: &Path, out: &mut Vec<PathBuf>) {
    if root.is_file() {
        if is_music(root) {
            out.push(root.to_path_buf());
        }
        return;
    }
    if let Ok(entries) = fs::read_dir(root) {
        let mut paths: Vec<_> = entries.flatten().map(|e| e.path()).collect();
        paths.sort();
        for path in paths {
            if path.is_dir() {
                find_music(&path, out);
            } else if is_music(&path) {
                out.push(path);
            }
        }
    }
}

fn is_music(path: &Path) -> bool {
    path.extension()
        .and_then(|e| e.to_str())
        .map(|e| MUSIC_EXTENSIONS.contains(&e.to_ascii_lowercase().as_str()))
        .unwrap_or(false)
}

fn same_file(src: &Path, dst: &Path) -> bool {
    match (fs::metadata(src), fs::metadata(dst)) {
        (Ok(a), Ok(b)) => a.len() == b.len(),
        _ => false,
    }
}

fn same_path(a: &Path, b: &Path) -> bool {
    match (fs::canonicalize(a), fs::canonicalize(b)) {
        (Ok(a), Ok(b)) => a == b,
        _ => a == b,
    }
}

fn process_files(
    files: &[PathBuf],
    base: &Path,
    destination: &Path,
    analyze: bool,
    copy: bool,
    overwrite: bool,
    tx: &mpsc::Sender<Message>,
    cancel: &Arc<AtomicBool>,
) {
    let _ = tx.send(Message::Log(format!("{} track(s) found", files.len())));
    for (index, path) in files.iter().enumerate() {
        if cancel.load(Ordering::Relaxed) {
            let _ = tx.send(Message::Log("cancelled".into()));
            break;
        }
        let _ = tx.send(Message::Progress(index, files.len()));
        let relative = path.strip_prefix(base).unwrap_or(path);
        let sidecar = PathBuf::from(format!("{}.bgmore", path.display()));
        if analyze && (overwrite || !sidecar.exists()) {
            match bgmore::find_loop(path) {
                Ok(Some((start, end))) => {
                    let text = format!(
                        "loop_start_ms={}\nloop_end_ms={}\n",
                        (start * 1000.0).round() as i64,
                        (end * 1000.0).round() as i64
                    );
                    match fs::write(&sidecar, text) {
                        Ok(_) => {
                            let _ = tx.send(Message::Log(format!(
                                "loop {}: {start:.3}s -> {end:.3}s",
                                relative.display()
                            )));
                        }
                        Err(error) => {
                            let _ = tx.send(Message::Log(format!("sidecar failed: {error}")));
                        }
                    }
                }
                Ok(None) => {
                    let _ = tx.send(Message::Log(format!("no loop {}", relative.display())));
                }
                Err(error) => {
                    let _ = tx.send(Message::Log(format!(
                        "analyze failed {}: {error}",
                        relative.display()
                    )));
                }
            }
        }
        if copy {
            let target = destination.join(relative);
            let target_sidecar = PathBuf::from(format!("{}.bgmore", target.display()));
            for (src, dst) in [(path, &target), (&sidecar, &target_sidecar)] {
                if !src.exists()
                    || same_path(src, dst)
                    || (!overwrite && dst.exists() && same_file(src, dst))
                {
                    continue;
                }
                if let Some(parent) = dst.parent() {
                    let _ = fs::create_dir_all(parent);
                }
                match fs::copy(src, dst) {
                    Ok(_) => {
                        let _ = tx.send(Message::Log(format!("copied {}", dst.display())));
                    }
                    Err(error) => {
                        let _ = tx.send(Message::Log(format!("copy failed: {error}")));
                    }
                }
            }
        }
    }
    let _ = tx.send(Message::Progress(files.len(), files.len()));
}

fn run_job(
    source: PathBuf,
    destination: PathBuf,
    analyze: bool,
    copy: bool,
    overwrite: bool,
    tx: mpsc::Sender<Message>,
    cancel: Arc<AtomicBool>,
) {
    let mut files = Vec::new();
    find_music(&source, &mut files);
    let base = if source.is_dir() {
        source.clone()
    } else {
        source.parent().unwrap_or(Path::new(".")).to_path_buf()
    };
    process_files(
        &files,
        &base,
        &destination,
        analyze,
        copy,
        overwrite,
        &tx,
        &cancel,
    );
    let _ = tx.send(Message::Log("done".into()));
    let _ = tx.send(Message::Done);
}

// ---- yt-dlp ----

fn ytdlp_file_name() -> &'static str {
    if cfg!(windows) {
        "yt-dlp.exe"
    } else {
        "yt-dlp"
    }
}

fn ytdlp_asset_name() -> &'static str {
    if cfg!(windows) {
        "yt-dlp.exe"
    } else if cfg!(target_os = "macos") {
        "yt-dlp_macos"
    } else if cfg!(target_arch = "aarch64") {
        "yt-dlp_linux_aarch64"
    } else {
        "yt-dlp_linux"
    }
}

fn app_cache_dir() -> PathBuf {
    if let Ok(dir) = std::env::var("LOCALAPPDATA") {
        return PathBuf::from(dir).join("YP3Companion");
    }
    if let Ok(dir) = std::env::var("XDG_CACHE_HOME") {
        return PathBuf::from(dir).join("yp3-companion");
    }
    if let Ok(home) = std::env::var("HOME") {
        return PathBuf::from(home).join(".cache").join("yp3-companion");
    }
    std::env::temp_dir().join("yp3-companion")
}

fn find_ytdlp() -> Option<PathBuf> {
    for var in ["YP3_YTDLP", "YTDLP_PATH"] {
        if let Ok(path) = std::env::var(var) {
            let path = PathBuf::from(path);
            if path.is_file() {
                return Some(path);
            }
        }
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            let candidate = dir.join(ytdlp_file_name());
            if candidate.is_file() {
                return Some(candidate);
            }
        }
    }
    let cached = app_cache_dir().join(ytdlp_file_name());
    if cached.is_file() {
        return Some(cached);
    }
    if let Some(paths) = std::env::var_os("PATH") {
        for dir in std::env::split_paths(&paths) {
            let candidate = dir.join(ytdlp_file_name());
            if candidate.is_file() {
                return Some(candidate);
            }
        }
    }
    None
}

fn curl_command() -> Command {
    // Windows ships curl.exe; using it when present picks up the OS trust
    // store and proxy environment. ureq is the fallback.
    #[allow(unused_mut)]
    let mut command = Command::new(if cfg!(windows) { "curl.exe" } else { "curl" });
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    command
}

fn http_get_string(agent: &ureq::Agent, url: &str) -> Result<String, String> {
    if let Ok(output) = curl_command().args(["-fsSL", url]).output() {
        if output.status.success() {
            return Ok(String::from_utf8_lossy(&output.stdout).into_owned());
        }
    }
    agent
        .get(url)
        .call()
        .map_err(|e| e.to_string())?
        .into_string()
        .map_err(|e| e.to_string())
}

fn http_download(agent: &ureq::Agent, url: &str, part: &Path) -> Result<(), String> {
    if let Ok(status) = curl_command()
        .args(["-fsSL", "--retry", "2", "-o"])
        .arg(part)
        .arg(url)
        .status()
    {
        if status.success() {
            return Ok(());
        }
    }
    let mut reader = agent
        .get(url)
        .call()
        .map_err(|e| e.to_string())?
        .into_reader();
    let mut file = fs::File::create(part).map_err(|e| e.to_string())?;
    let mut buffer = [0u8; 64 * 1024];
    loop {
        let read = reader.read(&mut buffer).map_err(|e| e.to_string())?;
        if read == 0 {
            break;
        }
        file.write_all(&buffer[..read])
            .map_err(|e| e.to_string())?;
    }
    Ok(())
}

fn sha256_hex(path: &Path) -> Result<String, String> {
    let mut file = fs::File::open(path).map_err(|e| e.to_string())?;
    let mut hasher = Sha256::new();
    let mut buffer = [0u8; 64 * 1024];
    loop {
        let read = file.read(&mut buffer).map_err(|e| e.to_string())?;
        if read == 0 {
            break;
        }
        hasher.update(&buffer[..read]);
    }
    Ok(hasher
        .finalize()
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect())
}

/// Use an installed yt-dlp if there is one; otherwise fetch the official
/// release binary into the app cache (SHA-256 checked against the release's
/// SHA2-256SUMS) so the companion itself stays a single executable.
fn ensure_ytdlp(tx: &mpsc::Sender<Message>) -> Result<PathBuf, String> {
    if let Some(path) = find_ytdlp() {
        let _ = tx.send(Message::Log(format!("yt-dlp: {}", path.display())));
        return Ok(path);
    }
    let asset = ytdlp_asset_name();
    let base = "https://github.com/yt-dlp/yt-dlp/releases/latest/download";
    let _ = tx.send(Message::Log(
        "yt-dlpが見つからないので公式リリースを取得します…".into(),
    ));
    let agent = ureq::AgentBuilder::new().try_proxy_from_env(true).build();
    let sums = http_get_string(&agent, &format!("{base}/SHA2-256SUMS"))
        .map_err(|e| format!("yt-dlp checksum download failed: {e}"))?;
    let expected = sums
        .lines()
        .filter_map(|line| {
            let mut parts = line.split_whitespace();
            let hash = parts.next()?;
            let name = parts.next()?.trim_start_matches('*');
            (name == asset).then(|| hash.to_ascii_lowercase())
        })
        .next()
        .ok_or_else(|| format!("{asset} not listed in SHA2-256SUMS"))?;

    let dir = app_cache_dir();
    fs::create_dir_all(&dir).map_err(|e| format!("cache dir failed: {e}"))?;
    let part = dir.join(format!("{}.part", ytdlp_file_name()));
    http_download(&agent, &format!("{base}/{asset}"), &part)
        .map_err(|e| format!("yt-dlp download failed: {e}"))?;
    let actual = sha256_hex(&part).map_err(|e| format!("yt-dlp checksum failed: {e}"))?;
    if actual != expected {
        let _ = fs::remove_file(&part);
        return Err("yt-dlp checksum mismatch; download discarded".into());
    }
    let target = dir.join(ytdlp_file_name());
    fs::rename(&part, &target).map_err(|e| format!("yt-dlp install failed: {e}"))?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        let _ = fs::set_permissions(&target, fs::Permissions::from_mode(0o755));
    }
    let _ = tx.send(Message::Log(format!(
        "yt-dlpを取得しました: {}",
        target.display()
    )));
    Ok(target)
}

#[allow(clippy::too_many_arguments)]
fn run_download_job(
    urls: Vec<String>,
    source: Option<PathBuf>,
    destination: PathBuf,
    analyze: bool,
    copy: bool,
    overwrite: bool,
    playlist: bool,
    format_selector: String,
    tx: mpsc::Sender<Message>,
    cancel: Arc<AtomicBool>,
) {
    // With a PC folder chosen, downloads land in <source>/Downloads and are
    // then analyzed and copied to the YP3 like any other track. Without one,
    // they go straight into <destination>/Downloads.
    let (download_dir, base, do_copy) = match &source {
        Some(source) => (source.join("Downloads"), source.clone(), copy),
        None => (destination.join("Downloads"), destination.clone(), false),
    };
    if let Err(error) = fs::create_dir_all(&download_dir) {
        let _ = tx.send(Message::Log(format!("download folder failed: {error}")));
        let _ = tx.send(Message::Done);
        return;
    }
    let ytdlp = match ensure_ytdlp(&tx) {
        Ok(path) => path,
        Err(error) => {
            let _ = tx.send(Message::Log(error));
            let _ = tx.send(Message::Done);
            return;
        }
    };

    let mut command = Command::new(&ytdlp);
    command
        .arg("--ignore-errors")
        .arg("--no-overwrites")
        .arg("--newline")
        .arg("--windows-filenames")
        // Default prefers m4a/AAC: the BGMore analyzer decodes it natively
        // and the YP3 plays it, so no ffmpeg conversion step is needed.
        .arg("-f")
        .arg(&format_selector)
        .arg("-o")
        .arg(download_dir.join("%(title)s [%(id)s].%(ext)s"))
        .arg("--download-archive")
        .arg(download_dir.join(".yt-dlp-archive.txt"));
    if !playlist {
        command.arg("--no-playlist");
    }
    command
        .args(&urls)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let _ = tx.send(Message::Log(format!(
        "downloading {} URL(s) -> {}",
        urls.len(),
        download_dir.display()
    )));
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            let _ = tx.send(Message::Log(format!("yt-dlp start failed: {error}")));
            let _ = tx.send(Message::Done);
            return;
        }
    };
    let mut readers = Vec::new();
    if let Some(stdout) = child.stdout.take() {
        let tx = tx.clone();
        readers.push(thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                let _ = tx.send(Message::Log(format!("yt-dlp: {line}")));
            }
        }));
    }
    if let Some(stderr) = child.stderr.take() {
        let tx = tx.clone();
        readers.push(thread::spawn(move || {
            for line in BufReader::new(stderr).lines().map_while(Result::ok) {
                let _ = tx.send(Message::Log(format!("yt-dlp: {line}")));
            }
        }));
    }
    let status = loop {
        match child.try_wait() {
            Ok(Some(status)) => break Some(status),
            Ok(None) => {
                if cancel.load(Ordering::Relaxed) {
                    let _ = child.kill();
                    let _ = child.wait();
                    let _ = tx.send(Message::Log("cancelled".into()));
                    break None;
                }
                thread::sleep(Duration::from_millis(200));
            }
            Err(error) => {
                let _ = tx.send(Message::Log(format!("yt-dlp wait failed: {error}")));
                break None;
            }
        }
    };
    for reader in readers {
        let _ = reader.join();
    }
    if status.is_none() {
        let _ = tx.send(Message::Done);
        return;
    }

    // Process everything in Downloads: already-analyzed/copied tracks are
    // skipped, so re-running a URL also picks up anything missed last time.
    let mut files = Vec::new();
    find_music(&download_dir, &mut files);
    if files.is_empty() {
        let _ = tx.send(Message::Log(
            "ダウンロードできた音声がありませんでした。URLとログを確認してください。".into(),
        ));
        let _ = tx.send(Message::Done);
        return;
    }
    if let Some(status) = status {
        if !status.success() {
            let _ = tx.send(Message::Log(
                "yt-dlpで一部失敗しましたが、取得できた分を処理します。".into(),
            ));
        }
    }
    process_files(
        &files,
        &base,
        &destination,
        analyze,
        do_copy,
        overwrite,
        &tx,
        &cancel,
    );
    let _ = tx.send(Message::Log("done".into()));
    let _ = tx.send(Message::Done);
}


fn settings_path() -> PathBuf {
    app_cache_dir().join("settings.txt")
}

impl App {
    fn load_settings(&mut self) {
        let Ok(text) = fs::read_to_string(settings_path()) else {
            return;
        };
        for line in text.lines() {
            let Some((key, value)) = line.split_once('=') else {
                continue;
            };
            match key {
                "accent" if value.len() == 6 => {
                    if let Ok(n) = u32::from_str_radix(value, 16) {
                        self.accent = [(n >> 16) as u8, (n >> 8) as u8, n as u8];
                    }
                }
                "source" => self.source = value.to_owned(),
                "destination" => self.destination = value.to_owned(),
                "format" => {
                    if let Ok(n) = value.parse::<usize>() {
                        self.format = n.min(DOWNLOAD_FORMATS.len() - 1);
                    }
                }
                "analyze" => self.analyze = value == "1",
                "copy" => self.copy = value == "1",
                "overwrite" => self.overwrite = value == "1",
                "playlist" => self.playlist = value == "1",
                "sprite_png" => self.sprite_png = value.to_owned(),
                "project_dir" => self.project_dir = value.to_owned(),
                "firmware_file" => self.firmware_file = value.to_owned(),
                "backup_file" => self.backup_file = value.to_owned(),
                "build_command" => self.build_command = value.to_owned(),
                "flash_command" => self.flash_command = value.to_owned(),
                _ => {}
            }
        }
    }

    fn save_settings(&self) {
        let dir = app_cache_dir();
        let _ = fs::create_dir_all(&dir);
        let text = format!(
            "accent={:02X}{:02X}{:02X}\nsource={}\ndestination={}\nformat={}\nanalyze={}\ncopy={}\noverwrite={}\nplaylist={}\n",
            self.accent[0],
            self.accent[1],
            self.accent[2],
            self.source,
            self.destination,
            self.format,
            self.analyze as u8,
            self.copy as u8,
            self.overwrite as u8,
            self.playlist as u8,
        ) + &format!(
            "sprite_png={}\nproject_dir={}\nfirmware_file={}\nbackup_file={}\nbuild_command={}\nflash_command={}\n",
            self.sprite_png,
            self.project_dir,
            self.firmware_file,
            self.backup_file,
            self.build_command,
            self.flash_command,
        );
        let _ = fs::write(settings_path(), text);
    }
}


fn detect_project_dir() -> Option<PathBuf> {
    let mut starts = Vec::new();
    if let Ok(dir) = std::env::var("YP3_PROJECT") {
        starts.push(PathBuf::from(dir));
    }
    if let Ok(dir) = std::env::current_dir() {
        starts.push(dir);
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            starts.push(dir.to_path_buf());
        }
    }
    for start in starts {
        for ancestor in start.ancestors() {
            if ancestor.join("CMakeLists.txt").is_file()
                && ancestor.join("assets").join("sprites").is_dir()
            {
                return Some(ancestor.to_path_buf());
            }
        }
    }
    None
}

fn shell_command(command_line: &str) -> Command {
    #[allow(unused_mut)]
    let mut command = if cfg!(windows) {
        let mut c = Command::new("cmd");
        c.args(["/C", command_line]);
        c
    } else {
        let mut c = Command::new("sh");
        c.args(["-c", command_line]);
        c
    };
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    command
}

/// Run a command, streaming output to the log; cancel kills it.
fn run_command_streaming(
    label: &str,
    mut command: Command,
    tx: &mpsc::Sender<Message>,
    cancel: &Arc<AtomicBool>,
) -> bool {
    let _ = tx.send(Message::Log(format!("$ {label}")));
    command
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(error) => {
            let _ = tx.send(Message::Log(format!("起動失敗: {error}")));
            return false;
        }
    };
    let mut readers = Vec::new();
    if let Some(stdout) = child.stdout.take() {
        let tx = tx.clone();
        readers.push(thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                let _ = tx.send(Message::Log(line));
            }
        }));
    }
    if let Some(stderr) = child.stderr.take() {
        let tx = tx.clone();
        readers.push(thread::spawn(move || {
            for line in BufReader::new(stderr).lines().map_while(Result::ok) {
                let _ = tx.send(Message::Log(line));
            }
        }));
    }
    let success = loop {
        match child.try_wait() {
            Ok(Some(status)) => break status.success(),
            Ok(None) => {
                if cancel.load(Ordering::Relaxed) {
                    let _ = child.kill();
                    let _ = child.wait();
                    let _ = tx.send(Message::Log("cancelled".into()));
                    break false;
                }
                thread::sleep(Duration::from_millis(200));
            }
            Err(error) => {
                let _ = tx.send(Message::Log(format!("wait failed: {error}")));
                break false;
            }
        }
    };
    for reader in readers {
        let _ = reader.join();
    }
    let _ = tx.send(Message::Log(if success {
        format!("{label}: 成功")
    } else {
        format!("{label}: 失敗")
    }));
    success
}

fn run_build_job(
    project: PathBuf,
    build_command: String,
    tx: mpsc::Sender<Message>,
    cancel: Arc<AtomicBool>,
) {
    if build_command.trim().is_empty() {
        // Default: build the PC simulator with CMake.
        let build_dir = project.join("build");
        let mut configure = Command::new("cmake");
        configure
            .arg("-S")
            .arg(&project)
            .arg("-B")
            .arg(&build_dir);
        if run_command_streaming("cmake configure", configure, &tx, &cancel) {
            let mut build = Command::new("cmake");
            build
                .arg("--build")
                .arg(&build_dir)
                .args(["--config", "Release"]);
            run_command_streaming("cmake build (simulator)", build, &tx, &cancel);
        }
    } else {
        let line = build_command.replace("{project}", &project.display().to_string());
        let mut command = shell_command(&line);
        command.current_dir(&project);
        run_command_streaming(&line, command, &tx, &cancel);
    }
    let _ = tx.send(Message::Done);
}

fn run_flash_job(
    command_line: String,
    tx: mpsc::Sender<Message>,
    cancel: Arc<AtomicBool>,
) {
    let command = shell_command(&command_line);
    run_command_streaming(&command_line, command, &tx, &cancel);
    let _ = tx.send(Message::Done);
}

impl App {
    fn start(&mut self) {
        if self.source.is_empty() || (self.copy && self.destination.is_empty()) {
            self.log.push("フォルダを選んでください。".into());
            return;
        }
        self.cancel.store(false, Ordering::Relaxed);
        self.running = true;
        let (tx, rx) = mpsc::channel();
        self.receiver = Some(rx);
        let cancel = self.cancel.clone();
        let source = PathBuf::from(&self.source);
        let destination = PathBuf::from(&self.destination);
        let (analyze, copy, overwrite) = (self.analyze, self.copy, self.overwrite);
        thread::spawn(move || {
            run_job(source, destination, analyze, copy, overwrite, tx, cancel)
        });
    }


    fn replace_sprite(&mut self) {
        if self.sprite_png.is_empty() {
            self.log.push("スプライトPNGを選んでください。".into());
            return;
        }
        if self.project_dir.is_empty() {
            self.log.push("プロジェクトフォルダを選んでください。".into());
            return;
        }
        let input = PathBuf::from(&self.sprite_png);
        let sprites = PathBuf::from(&self.project_dir)
            .join("assets")
            .join("sprites");
        let target_ysp = sprites.join("noctis.ysp");
        if target_ysp.exists() {
            let _ = fs::copy(&target_ysp, sprites.join("noctis.ysp.bak"));
        }
        match sprite::convert_png_to_ysp(&input, &target_ysp) {
            Ok(info) => {
                let _ = fs::copy(&input, sprites.join("noctis.png"));
                self.log.push(format!(
                    "スプライト差し替え完了: {}x{}フレーム, {}色, {} bytes -> {}",
                    info.frames_x,
                    info.frames_y,
                    info.palette_count,
                    info.bytes,
                    target_ysp.display()
                ));
                if !self.destination.is_empty() {
                    let device_ysp = PathBuf::from(&self.destination)
                        .join(".rockbox")
                        .join("yp3ff7")
                        .join("character.ysp");
                    if let Some(parent) = device_ysp.parent() {
                        let _ = fs::create_dir_all(parent);
                    }
                    match fs::copy(&target_ysp, &device_ysp) {
                        Ok(_) => self
                            .log
                            .push(format!("YP3/SDへも配置: {}", device_ysp.display())),
                        Err(error) => {
                            self.log.push(format!("YP3/SDへの配置失敗: {error}"))
                        }
                    }
                }
                self.sprite_texture = None;
                self.sprite_texture_path.clear();
            }
            Err(error) => self.log.push(format!("スプライト変換失敗: {error}")),
        }
    }

    fn start_build(&mut self) {
        if self.project_dir.is_empty() {
            self.log.push("プロジェクトフォルダを選んでください。".into());
            return;
        }
        self.cancel.store(false, Ordering::Relaxed);
        self.running = true;
        let (tx, rx) = mpsc::channel();
        self.receiver = Some(rx);
        let cancel = self.cancel.clone();
        let project = PathBuf::from(&self.project_dir);
        let build_command = self.build_command.clone();
        thread::spawn(move || run_build_job(project, build_command, tx, cancel));
    }

    fn flash_ready(&self) -> bool {
        self.device_identified
            && self.recovery_confirmed
            && !self.flash_command.trim().is_empty()
            && Path::new(&self.firmware_file).is_file()
            && Path::new(&self.backup_file).is_file()
    }

    fn start_flash(&mut self) {
        if !self.flash_ready() {
            self.log.push(
                "書き換え条件が揃っていません（実機確認・復旧確認・ファームウェア・バックアップ・コマンド）。".into(),
            );
            return;
        }
        if !self.flash_armed {
            self.flash_armed = true;
            self.log
                .push("本当に書き換える場合は、もう一度「ファームウェア書き換え」を押してください。".into());
            return;
        }
        self.flash_armed = false;
        self.cancel.store(false, Ordering::Relaxed);
        self.running = true;
        let (tx, rx) = mpsc::channel();
        self.receiver = Some(rx);
        let cancel = self.cancel.clone();
        let command_line = self
            .flash_command
            .replace("{firmware}", &self.firmware_file)
            .replace("{backup}", &self.backup_file)
            .replace("{project}", &self.project_dir);
        thread::spawn(move || run_flash_job(command_line, tx, cancel));
    }

    fn start_download(&mut self) {
        let urls: Vec<String> = self
            .url
            .split_whitespace()
            .filter(|url| url.starts_with("http://") || url.starts_with("https://"))
            .map(str::to_owned)
            .collect();
        if urls.is_empty() {
            self.log.push("URLを貼ってください。".into());
            return;
        }
        if self.source.is_empty() && self.destination.is_empty() {
            self.log
                .push("保存先としてPCフォルダかYP3 / SDカードを選んでください。".into());
            return;
        }
        if self.copy && !self.source.is_empty() && self.destination.is_empty() {
            self.log
                .push("コピー先のYP3 / SDカードを選んでください。".into());
            return;
        }
        self.cancel.store(false, Ordering::Relaxed);
        self.running = true;
        self.progress = (0, 0);
        let (tx, rx) = mpsc::channel();
        self.receiver = Some(rx);
        let cancel = self.cancel.clone();
        let source = (!self.source.is_empty()).then(|| PathBuf::from(&self.source));
        let destination = PathBuf::from(&self.destination);
        let (analyze, copy, overwrite, playlist) =
            (self.analyze, self.copy, self.overwrite, self.playlist);
        let format_selector = DOWNLOAD_FORMATS[self.format.min(DOWNLOAD_FORMATS.len() - 1)]
            .1
            .to_owned();
        thread::spawn(move || {
            run_download_job(
                urls,
                source,
                destination,
                analyze,
                copy,
                overwrite,
                playlist,
                format_selector,
                tx,
                cancel,
            )
        });
    }
}

impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        if let Some(receiver) = &self.receiver {
            while let Ok(message) = receiver.try_recv() {
                match message {
                    Message::Log(line) => self.log.push(line),
                    Message::Progress(done, total) => self.progress = (done, total),
                    Message::Done => self.running = false,
                }
            }
        }
        if self.running {
            ctx.request_repaint();
        }

        // y2down-style light theme: pale lavender ground, white rounded
        // cards, one purple accent, dark slate text.
        const BG: egui::Color32 = egui::Color32::from_rgb(0xF0, 0xF1, 0xF7);
        let purple = egui::Color32::from_rgb(self.accent[0], self.accent[1], self.accent[2]);
        const SLATE: egui::Color32 = egui::Color32::from_rgb(0x26, 0x32, 0x38);
        const MUTED: egui::Color32 = egui::Color32::from_rgb(0x6B, 0x72, 0x80);

        let mut visuals = egui::Visuals::light();
        visuals.panel_fill = BG;
        visuals.window_fill = egui::Color32::WHITE;
        visuals.override_text_color = Some(SLATE);
        visuals.selection.bg_fill = purple;
        visuals.widgets.inactive.bg_fill = egui::Color32::from_rgb(0xEE, 0xEE, 0xF4);
        visuals.widgets.inactive.rounding = egui::Rounding::same(12.0);
        visuals.widgets.hovered.rounding = egui::Rounding::same(12.0);
        visuals.widgets.active.rounding = egui::Rounding::same(12.0);
        ctx.set_visuals(visuals);

        let mut style = (*ctx.style()).clone();
        style.text_styles.insert(
            egui::TextStyle::Body,
            egui::FontId::new(16.0, egui::FontFamily::Proportional),
        );
        style.text_styles.insert(
            egui::TextStyle::Button,
            egui::FontId::new(17.0, egui::FontFamily::Proportional),
        );
        style.spacing.button_padding = egui::vec2(18.0, 12.0);
        style.spacing.item_spacing = egui::vec2(10.0, 10.0);
        ctx.set_style(style);

        let card = |ui: &mut egui::Ui, add: &mut dyn FnMut(&mut egui::Ui)| {
            egui::Frame::none()
                .fill(egui::Color32::WHITE)
                .rounding(egui::Rounding::same(20.0))
                .inner_margin(egui::Margin::same(18.0))
                .shadow(egui::epaint::Shadow {
                    offset: egui::vec2(0.0, 4.0),
                    blur: 18.0,
                    spread: 0.0,
                    color: egui::Color32::from_black_alpha(18),
                })
                .show(ui, |ui| add(ui));
        };

        egui::CentralPanel::default()
            .frame(egui::Frame::none().fill(BG).inner_margin(egui::Margin::same(18.0)))
            .show(ctx, |ui| {
                egui::ScrollArea::vertical().show(ui, |ui| {
                    // Floating white header bar with logo + nav.
                    card(ui, &mut |ui| {
                        ui.horizontal(|ui| {
                            ui.label(
                                egui::RichText::new("yp3down")
                                    .size(30.0)
                                    .strong()
                                    .color(purple),
                            );
                            ui.label(
                                egui::RichText::new(".companion")
                                    .size(30.0)
                                    .strong()
                                    .color(SLATE),
                            );
                            ui.add_space(28.0);
                            ui.label(
                                egui::RichText::new("YouTube Downloader")
                                    .size(15.0)
                                    .underline()
                                    .color(SLATE),
                            );
                            ui.label(egui::RichText::new("BGMore").size(15.0).color(MUTED));
                            ui.label(
                                egui::RichText::new("YP3 Transfer").size(15.0).color(MUTED),
                            );
                        });
                    });

                    ui.add_space(34.0);
                    ui.vertical_centered(|ui| {
                        ui.label(
                            egui::RichText::new("YouTube Downloader")
                                .size(46.0)
                                .strong()
                                .color(SLATE),
                        );
                        ui.label(
                            egui::RichText::new(
                                "URLを貼って、BGMore解析して、そのままYP3へ。",
                            )
                            .size(16.0)
                            .color(MUTED),
                        );
                    });
                    ui.add_space(18.0);

                    // White input card: borderless URL field + purple bar
                    // holding the format selector and Download button.
                    card(ui, &mut |ui| {
                        ui.horizontal(|ui| {
                            let bar_width = 330.0;
                            ui.add_sized(
                                [ui.available_width() - bar_width - 12.0, 58.0],
                                egui::TextEdit::multiline(&mut self.url)
                                    .frame(false)
                                    .hint_text("Paste Your URL..."),
                            );
                            egui::Frame::none()
                                .fill(purple)
                                .rounding(egui::Rounding::same(14.0))
                                .inner_margin(egui::Margin::symmetric(14.0, 8.0))
                                .show(ui, |ui| {
                                    ui.set_width(bar_width - 28.0);
                                    ui.horizontal(|ui| {
                                        ui.menu_button(
                                            egui::RichText::new(format!(
                                                "{}  ⌄",
                                                DOWNLOAD_FORMATS[self.format].0
                                            ))
                                            .size(17.0)
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                            |ui| {
                                                for (index, (name, _)) in
                                                    DOWNLOAD_FORMATS.iter().enumerate()
                                                {
                                                    if ui
                                                        .selectable_label(
                                                            self.format == index,
                                                            *name,
                                                        )
                                                        .clicked()
                                                    {
                                                        self.format = index;
                                                        self.save_settings();
                                                        ui.close_menu();
                                                    }
                                                }
                                            },
                                        );
                                        ui.separator();
                                        if ui
                                            .add_enabled(
                                                !self.running,
                                                egui::Button::new(
                                                    egui::RichText::new("⬇ Download")
                                                        .size(18.0)
                                                        .strong()
                                                        .color(egui::Color32::WHITE),
                                                )
                                                .fill(egui::Color32::TRANSPARENT)
                                                .stroke(egui::Stroke::NONE),
                                            )
                                            .clicked()
                                        {
                                            self.start_download();
                                        }
                                    });
                                });
                        });
                    });
                    ui.add_space(10.0);
                    ui.vertical_centered(|ui| {
                        ui.label(
                            egui::RichText::new(
                                "ⓘ 自分が権利を持つ動画・許可のある動画だけダウンロードしてね",
                            )
                            .size(13.0)
                            .color(MUTED),
                        );
                    });
                    ui.add_space(22.0);

                    // Folder / options card.
                    card(ui, &mut |ui| {
                        ui.label(
                            egui::RichText::new("PCの音楽フォルダ")
                                .size(15.0)
                                .strong()
                                .color(SLATE),
                        );
                        ui.horizontal(|ui| {
                            ui.add_sized(
                                [ui.available_width() - 122.0, 44.0],
                                egui::TextEdit::singleline(&mut self.source),
                            );
                            if ui
                                .add_sized([112.0, 44.0], egui::Button::new("選択"))
                                .clicked()
                            {
                                if let Some(path) = rfd::FileDialog::new().pick_folder() {
                                    self.source = path.display().to_string();
                                    self.save_settings();
                                }
                            }
                        });
                        ui.label(
                            egui::RichText::new("有線接続したYP3 / SDカード")
                                .size(15.0)
                                .strong()
                                .color(SLATE),
                        );
                        ui.horizontal(|ui| {
                            ui.add_sized(
                                [ui.available_width() - 122.0, 44.0],
                                egui::TextEdit::singleline(&mut self.destination),
                            );
                            if ui
                                .add_sized([112.0, 44.0], egui::Button::new("選択"))
                                .clicked()
                            {
                                if let Some(path) = rfd::FileDialog::new().pick_folder() {
                                    self.destination = path.display().to_string();
                                    self.save_settings();
                                }
                            }
                        });
                        ui.horizontal(|ui| {
                            let mut changed = false;
                            changed |= ui.checkbox(&mut self.analyze, "BGMore解析").changed();
                            changed |= ui.checkbox(&mut self.copy, "YP3へコピー").changed();
                            changed |= ui.checkbox(&mut self.overwrite, "上書き・再解析").changed();
                            changed |= ui.checkbox(&mut self.playlist, "プレイリスト全部").changed();
                            if changed {
                                self.save_settings();
                            }
                        });
                        let fraction = if self.progress.1 == 0 {
                            0.0
                        } else {
                            self.progress.0 as f32 / self.progress.1 as f32
                        };
                        ui.add(
                            egui::ProgressBar::new(fraction)
                                .desired_height(14.0)
                                .fill(purple),
                        );
                        ui.horizontal(|ui| {
                            if ui
                                .add_enabled(
                                    !self.running,
                                    egui::Button::new(
                                        egui::RichText::new("まとめて処理")
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                    )
                                    .fill(purple)
                                    .min_size(egui::vec2(200.0, 52.0)),
                                )
                                .clicked()
                            {
                                self.start();
                            }
                            if ui
                                .add_enabled(
                                    self.running,
                                    egui::Button::new("キャンセル")
                                        .min_size(egui::vec2(160.0, 52.0)),
                                )
                                .clicked()
                            {
                                self.cancel.store(true, Ordering::Relaxed);
                            }
                        });
                        ui.label(
                            egui::RichText::new(
                                "yt-dlpが無ければ初回に公式リリースを自動取得します。M4A優先ならffmpeg不要。",
                            )
                            .size(13.0)
                            .color(MUTED),
                        );
                    });
                    ui.add_space(16.0);

                    // Log card.
                    card(ui, &mut |ui| {
                        ui.label(
                            egui::RichText::new("ログ").size(15.0).strong().color(SLATE),
                        );
                        egui::ScrollArea::vertical()
                            .max_height(180.0)
                            .stick_to_bottom(true)
                            .show(ui, |ui| {
                                for line in &self.log {
                                    ui.label(
                                        egui::RichText::new(line)
                                            .size(13.0)
                                            .monospace()
                                            .color(MUTED),
                                    );
                                }
                            });
                    });
                    ui.add_space(16.0);

                    // Settings card: theme color.
                    card(ui, &mut |ui| {
                        ui.label(
                            egui::RichText::new("設定").size(15.0).strong().color(SLATE),
                        );
                        ui.label(
                            egui::RichText::new("テーマカラー")
                                .size(14.0)
                                .color(MUTED),
                        );
                        ui.horizontal_wrapped(|ui| {
                            for (name, rgb) in THEME_PRESETS {
                                let color = egui::Color32::from_rgb(rgb[0], rgb[1], rgb[2]);
                                let selected = self.accent == *rgb;
                                let label = if selected {
                                    egui::RichText::new("✓")
                                        .size(18.0)
                                        .strong()
                                        .color(egui::Color32::WHITE)
                                } else {
                                    egui::RichText::new(" ").size(18.0)
                                };
                                if ui
                                    .add(
                                        egui::Button::new(label)
                                            .fill(color)
                                            .min_size(egui::vec2(48.0, 48.0)),
                                    )
                                    .on_hover_text(*name)
                                    .clicked()
                                {
                                    self.accent = *rgb;
                                    self.save_settings();
                                }
                            }
                            ui.add_space(8.0);
                            ui.label(egui::RichText::new("自由に選ぶ").size(14.0).color(MUTED));
                            if ui.color_edit_button_srgb(&mut self.accent).changed() {
                                self.save_settings();
                            }
                            ui.label(
                                egui::RichText::new(format!(
                                    "#{:02X}{:02X}{:02X}",
                                    self.accent[0], self.accent[1], self.accent[2]
                                ))
                                .size(14.0)
                                .monospace()
                                .color(MUTED),
                            );
                        });
                        ui.label(
                            egui::RichText::new(
                                "ロゴ・Downloadバー・ボタン・進捗バーに反映され、次回起動時も保持されます。",
                            )
                            .size(13.0)
                            .color(MUTED),
                        );
                    });
                    ui.add_space(16.0);

                    // Sprite / build / firmware card.
                    card(ui, &mut |ui| {
                        ui.label(
                            egui::RichText::new("スプライト / ビルド / ファームウェア")
                                .size(15.0)
                                .strong()
                                .color(SLATE),
                        );
                        // Sprite preview (nearest-neighbour, pixel art).
                        if !self.sprite_png.is_empty()
                            && self.sprite_texture_path != self.sprite_png
                        {
                            if let Ok(img) = image::open(&self.sprite_png) {
                                let rgba = img.to_rgba8();
                                let size = [rgba.width() as usize, rgba.height() as usize];
                                let color_image = egui::ColorImage::from_rgba_unmultiplied(
                                    size,
                                    rgba.as_raw(),
                                );
                                self.sprite_texture = Some(ui.ctx().load_texture(
                                    "sprite-preview",
                                    color_image,
                                    egui::TextureOptions::NEAREST,
                                ));
                                self.sprite_texture_path = self.sprite_png.clone();
                            }
                        }
                        if let Some(texture) = &self.sprite_texture {
                            ui.add(
                                egui::Image::new(texture)
                                    .max_size(egui::vec2(140.0, 140.0)),
                            );
                        }
                        let path_row = |ui: &mut egui::Ui,
                                            label: &str,
                                            value: &mut String,
                                            folder: bool|
                         -> bool {
                            ui.label(
                                egui::RichText::new(label).size(14.0).color(MUTED),
                            );
                            let mut picked = false;
                            ui.horizontal(|ui| {
                                ui.add_sized(
                                    [ui.available_width() - 122.0, 40.0],
                                    egui::TextEdit::singleline(value),
                                );
                                if ui
                                    .add_sized([112.0, 40.0], egui::Button::new("選択"))
                                    .clicked()
                                {
                                    let dialog = rfd::FileDialog::new();
                                    let chosen = if folder {
                                        dialog.pick_folder()
                                    } else {
                                        dialog.pick_file()
                                    };
                                    if let Some(path) = chosen {
                                        *value = path.display().to_string();
                                        picked = true;
                                    }
                                }
                            });
                            picked
                        };
                        let mut changed = false;
                        changed |= path_row(
                            ui,
                            "スプライトPNG（140x140 / 70x35の2枚でも可）",
                            &mut self.sprite_png,
                            false,
                        );
                        changed |= path_row(
                            ui,
                            "プロジェクトフォルダ",
                            &mut self.project_dir,
                            true,
                        );
                        ui.horizontal(|ui| {
                            if ui
                                .add_enabled(
                                    !self.running,
                                    egui::Button::new(
                                        egui::RichText::new("スプライト差し替え")
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                    )
                                    .fill(purple)
                                    .min_size(egui::vec2(200.0, 48.0)),
                                )
                                .clicked()
                            {
                                self.replace_sprite();
                            }
                            if ui
                                .add_enabled(
                                    !self.running,
                                    egui::Button::new("自動でビルド")
                                        .min_size(egui::vec2(180.0, 48.0)),
                                )
                                .clicked()
                            {
                                self.start_build();
                            }
                        });
                        ui.label(
                            egui::RichText::new(
                                "差し替えは assets/sprites/noctis.ysp を更新し、YP3/SD選択時は .rockbox/yp3ff7/character.ysp にも置きます。ビルドは既定でCMakeシミュレーター。",
                            )
                            .size(13.0)
                            .color(MUTED),
                        );
                        ui.label(
                            egui::RichText::new("ビルドコマンド（任意・{project}可、空ならCMake）")
                                .size(14.0)
                                .color(MUTED),
                        );
                        if ui
                            .add_sized(
                                [ui.available_width(), 40.0],
                                egui::TextEdit::singleline(&mut self.build_command),
                            )
                            .changed()
                        {
                            changed = true;
                        }
                        ui.separator();
                        changed |= path_row(
                            ui,
                            "ファームウェアファイル",
                            &mut self.firmware_file,
                            false,
                        );
                        changed |= path_row(
                            ui,
                            "純正ファームウェアのバックアップ",
                            &mut self.backup_file,
                            false,
                        );
                        ui.label(
                            egui::RichText::new(
                                "書き換えコマンド（{firmware} {backup} {project}可）",
                            )
                            .size(14.0)
                            .color(MUTED),
                        );
                        if ui
                            .add_sized(
                                [ui.available_width(), 40.0],
                                egui::TextEdit::singleline(&mut self.flash_command),
                            )
                            .changed()
                        {
                            changed = true;
                        }
                        ui.checkbox(
                            &mut self.device_identified,
                            "実機がYP3（対象機種）だと確認済み",
                        );
                        ui.checkbox(
                            &mut self.recovery_confirmed,
                            "復旧方法を確認済み（バックアップから戻せる）",
                        );
                        let ready = self.flash_ready();
                        if ui
                            .add_enabled(
                                ready && !self.running,
                                egui::Button::new(
                                    egui::RichText::new(if self.flash_armed {
                                        "本当に書き換える"
                                    } else {
                                        "ファームウェア書き換え"
                                    })
                                    .strong()
                                    .color(egui::Color32::WHITE),
                                )
                                .fill(egui::Color32::from_rgb(0xD9, 0x2B, 0x3A))
                                .min_size(egui::vec2(240.0, 52.0)),
                            )
                            .clicked()
                        {
                            self.start_flash();
                        }
                        if !ready {
                            ui.label(
                                egui::RichText::new(
                                    "実機確認・復旧確認・ファームウェア・バックアップ・書き換えコマンドが揃うまで書き換えは無効です。",
                                )
                                .size(13.0)
                                .color(egui::Color32::from_rgb(0xB0, 0x5A, 0x00)),
                            );
                        }
                        if changed {
                            self.save_settings();
                        }
                    });
                });
            });
    }
}

fn install_japanese_font(ctx: &egui::Context) {
    // egui's bundled font has no Japanese glyphs (tofu boxes), so load a
    // system CJK font when one is available.
    let candidates = [
        r"C:\Windows\Fonts\YuGothM.ttc",
        r"C:\Windows\Fonts\YuGothR.ttc",
        r"C:\Windows\Fonts\meiryo.ttc",
        r"C:\Windows\Fonts\msgothic.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
    ];
    for candidate in candidates {
        if let Ok(bytes) = fs::read(candidate) {
            let mut fonts = egui::FontDefinitions::default();
            fonts.font_data.insert(
                "cjk".to_owned(),
                egui::FontData::from_owned(bytes).into(),
            );
            for family in [egui::FontFamily::Proportional, egui::FontFamily::Monospace] {
                fonts
                    .families
                    .entry(family)
                    .or_default()
                    .insert(0, "cjk".to_owned());
            }
            ctx.set_fonts(fonts);
            return;
        }
    }
}

fn main() -> eframe::Result {
    let args: Vec<String> = std::env::args().collect();
    if args.len() == 3 && args[1] == "--analyze" {
        match bgmore::find_loop(Path::new(&args[2])) {
            Ok(Some((start, end))) => println!("{start:.3} {end:.3}"),
            Ok(None) => println!("no loop"),
            Err(error) => {
                eprintln!("{error}");
                std::process::exit(1);
            }
        }
        return Ok(());
    }

    if args.len() == 4 && args[1] == "--sprite" {
        match sprite::convert_png_to_ysp(Path::new(&args[2]), Path::new(&args[3])) {
            Ok(info) => println!(
                "{}x{} frames, {} palette entries, {} bytes",
                info.frames_x, info.frames_y, info.palette_count, info.bytes
            ),
            Err(error) => {
                eprintln!("{error}");
                std::process::exit(1);
            }
        }
        return Ok(());
    }
    if args.len() == 3 && args[1] == "--build" {
        let (tx, rx) = mpsc::channel();
        let cancel = Arc::new(AtomicBool::new(false));
        let project = PathBuf::from(&args[2]);
        let handle = thread::spawn(move || {
            run_build_job(project, String::new(), tx, cancel)
        });
        for message in rx {
            match message {
                Message::Log(line) => println!("{line}"),
                Message::Progress(_, _) => {}
                Message::Done => break,
            }
        }
        let _ = handle.join();
        return Ok(());
    }
    if args.len() == 2 && args[1] == "--ytdlp-check" {
        let (tx, _rx) = mpsc::channel();
        match ensure_ytdlp(&tx) {
            Ok(path) => {
                println!("{}", path.display());
                match Command::new(&path).arg("--version").output() {
                    Ok(output) => print!("{}", String::from_utf8_lossy(&output.stdout)),
                    Err(error) => {
                        eprintln!("{error}");
                        std::process::exit(1);
                    }
                }
            }
            Err(error) => {
                eprintln!("{error}");
                std::process::exit(1);
            }
        }
        return Ok(());
    }
    if args.len() == 4 && args[1] == "--download" {
        // Headless: download straight into <destination>/Downloads, analyze.
        let (tx, rx) = mpsc::channel();
        let cancel = Arc::new(AtomicBool::new(false));
        let urls = vec![args[2].clone()];
        let destination = PathBuf::from(&args[3]);
        let handle = thread::spawn(move || {
            run_download_job(
                urls,
                None,
                destination,
                true,
                false,
                false,
                false,
                DOWNLOAD_FORMATS[0].1.to_owned(),
                tx,
                cancel,
            )
        });
        for message in rx {
            match message {
                Message::Log(line) => println!("{line}"),
                Message::Progress(_, _) => {}
                Message::Done => break,
            }
        }
        let _ = handle.join();
        return Ok(());
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([900.0, 760.0])
            .with_min_inner_size([680.0, 600.0]),
        ..Default::default()
    };
    eframe::run_native(
        "YP3 Companion",
        options,
        Box::new(|cc| {
            install_japanese_font(&cc.egui_ctx);
            Ok(Box::new(App::default()))
        }),
    )
}
