# YP3 Companion (Rust)

egui GUI for batch BGMore analysis and wired YP3/SD sync. The layout
follows the y2down.cc style: pale lavender background, white rounded
cards, a purple format/Download bar integrated into the URL input card,
and a floating white header bar. The accent (theme) color can be changed
in the 設定 card — presets plus a free color picker — and is persisted
(along with folders, format, and checkboxes) in the app cache
`settings.txt`.

```powershell
cd companion-rust
cargo run --release
```

Everything is native Rust: GUI, file discovery, copying, audio decoding
(Symphonia: MP3/FLAC/WAV/Ogg Vorbis/AAC/ALAC), and the BGMore FFT loop
analyzer (rustfft). `cargo build --release` produces a single executable;
no Python or ffmpeg is needed at runtime.

## yt-dlp download

Paste one or more URLs (newline separated), pick the PC music folder and/or
the YP3 / SD card, choose a format in the purple bar (M4A / MP3 /
BEST AUDIO; M4A is the default), then press 「⬇ Download」:

1. Audio is downloaded with yt-dlp, preferring m4a/AAC so neither ffmpeg
   conversion nor extra decoding support is needed.
2. With a PC folder chosen it lands in `<PC folder>/Downloads`, gets BGMore
   analyzed there, and is copied to `<YP3>/Downloads` with its `.bgmore`
   sidecar. Without a PC folder it goes straight to `<YP3>/Downloads`.
3. Already-downloaded / already-analyzed / already-copied tracks are
   skipped, so re-running is cheap. Tick 「プレイリスト全部」 to fetch a
   whole playlist; otherwise only the single video is taken.

yt-dlp itself is looked up next to the executable, in the app cache, and on
`PATH` (or via the `YP3_YTDLP` / `YTDLP_PATH` environment variables). If it
is missing, the official release binary is downloaded once into the app
cache (`%LOCALAPPDATA%\YP3Companion` on Windows) after verifying its
SHA-256 against the release's `SHA2-256SUMS`.

## Sprite, build, and firmware

The 「スプライト / ビルド / ファームウェア」 card can:

- Replace the character sprite: pick a PNG sheet (140x140 recommended,
  35x35 frames), preview it, and press 「スプライト差し替え」. It is
  converted to `.ysp` natively in Rust, written to
  `assets/sprites/noctis.ysp` in the project folder (previous file kept as
  `noctis.ysp.bak`), and also placed at `.rockbox/yp3ff7/character.ysp`
  on the YP3/SD card when one is selected.
- Build automatically: 「自動でビルド」 runs the CMake simulator build, or
  a custom build command (`{project}` placeholder) when one is entered —
  point that at the Rockbox firmware build once it exists.
- Flash firmware: the button stays disabled until the device is confirmed
  as the target YP3, a recovery method is confirmed, a firmware file and
  a stock-firmware backup file both exist, and a flash command
  (`{firmware}` / `{backup}` / `{project}` placeholders) is entered.
  Pressing it once arms it; pressing again runs the command with output
  streamed to the log. There is no built-in flasher yet because the
  physical unit and its recovery path are not verified.

Headless checks:

```powershell
.\target\release\yp3-companion.exe --ytdlp-check
.\target\release\yp3-companion.exe --download <URL> <destination folder>
.\target\release\yp3-companion.exe --sprite <sheet.png> <out.ysp>
.\target\release\yp3-companion.exe --build <project folder>
```
