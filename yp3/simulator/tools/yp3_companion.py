#!/usr/bin/env python3
"""YP3 Companion: batch-analyze PC music and sync it to a wired YP3/SD card.

The heavy BGMore analysis runs on the PC. The player only receives music
files plus tiny .bgmore sidecars, so playback on the SL6801 stays cheap.
"""
from __future__ import annotations

import argparse
import os
import shutil
import string
import sys
import threading
from dataclasses import dataclass
from pathlib import Path

MUSIC_EXTENSIONS = {".mp3", ".wav", ".flac", ".ogg", ".oga", ".opus",
                    ".m4a", ".aac", ".wma", ".aiff", ".aif"}


@dataclass
class SyncStats:
    scanned: int = 0
    analyzed: int = 0
    loops_found: int = 0
    copied: int = 0
    skipped: int = 0
    failed: int = 0


def find_music(source: Path) -> list[Path]:
    if source.is_file():
        return [source] if source.suffix.lower() in MUSIC_EXTENSIONS else []
    return sorted(p for p in source.rglob("*")
                  if p.is_file() and p.suffix.lower() in MUSIC_EXTENSIONS)


def candidate_drives() -> list[Path]:
    """Likely wired-player/SD destinations (Windows drive letters)."""
    if os.name == "nt":
        return [Path(f"{letter}:\\") for letter in string.ascii_uppercase
                if Path(f"{letter}:\\").exists()]
    roots = [Path("/media"), Path("/run/media"), Path("/Volumes")]
    found: list[Path] = []
    for root in roots:
        if root.exists():
            found.extend(p for p in root.iterdir() if p.is_dir())
    return found


def _same_file(src: Path, dst: Path) -> bool:
    try:
        a, b = src.stat(), dst.stat()
    except OSError:
        return False
    return a.st_size == b.st_size and int(a.st_mtime) == int(b.st_mtime)


def sync_music(source: Path, destination: Path, *, analyze: bool = True,
               copy: bool = True, overwrite: bool = False,
               dry_run: bool = False, log=print,
               progress=None, cancelled=None) -> SyncStats:
    """Analyze and/or copy music, preserving the folder structure."""
    # Imported lazily so --help and copy-only use need neither numpy nor ffmpeg.
    analyze_file = None
    if analyze and not dry_run:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from bgmore_analyze import analyze_file as _analyze_file
        analyze_file = _analyze_file

    stats = SyncStats()
    files = find_music(source)
    stats.scanned = len(files)
    base = source if source.is_dir() else source.parent
    log(f"{len(files)} track(s) found")
    for index, path in enumerate(files, 1):
        if cancelled is not None and cancelled():
            log("cancelled")
            break
        if progress is not None:
            progress(index - 1, len(files), path.name)
        relative = path.relative_to(base)
        target = destination / relative
        sidecar = Path(str(path) + ".bgmore")
        try:
            if analyze and (overwrite or not sidecar.exists()):
                if dry_run:
                    log(f"[dry-run] analyze {relative}")
                else:
                    stats.analyzed += 1
                    loop = analyze_file(path)
                    if loop:
                        start, end = loop
                        sidecar.write_text(
                            f"loop_start_ms={round(start * 1000)}\n"
                            f"loop_end_ms={round(end * 1000)}\n",
                            encoding="utf-8")
                        stats.loops_found += 1
                        log(f"loop {relative}: {start:.3f}s -> {end:.3f}s")
                    else:
                        log(f"no loop {relative}")
            if copy:
                for src, dst in ((path, target),
                                 (sidecar, Path(str(target) + ".bgmore"))):
                    if not src.exists():
                        continue
                    if not overwrite and dst.exists() and _same_file(src, dst):
                        stats.skipped += 1
                        continue
                    if dry_run:
                        log(f"[dry-run] copy {src.name} -> {dst}")
                    else:
                        dst.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(src, dst)
                    stats.copied += 1
        except Exception as error:  # keep the batch going
            stats.failed += 1
            log(f"failed {relative}: {error}")
    if progress is not None:
        progress(len(files), len(files), "")
    log(f"done: scanned={stats.scanned} analyzed={stats.analyzed} "
        f"loops={stats.loops_found} copied={stats.copied} "
        f"skipped={stats.skipped} failed={stats.failed}")
    return stats


def run_gui() -> int:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk

    root = tk.Tk()
    root.title("YP3 Companion")
    root.geometry("720x520")
    source = tk.StringVar()
    destination = tk.StringVar()
    analyze = tk.BooleanVar(value=True)
    copy = tk.BooleanVar(value=True)
    overwrite = tk.BooleanVar(value=False)
    cancel_event = threading.Event()

    frame = ttk.Frame(root, padding=12)
    frame.pack(fill="both", expand=True)
    ttk.Label(frame, text="PCの音楽フォルダ").grid(row=0, column=0, sticky="w")
    ttk.Entry(frame, textvariable=source).grid(row=1, column=0, sticky="ew")
    ttk.Button(frame, text="選択", command=lambda: source.set(
        filedialog.askdirectory() or source.get())).grid(row=1, column=1)
    ttk.Label(frame, text="有線接続したYP3 / SDカード").grid(
        row=2, column=0, sticky="w", pady=(10, 0))
    drives = [str(p) for p in candidate_drives()]
    dest_box = ttk.Combobox(frame, textvariable=destination, values=drives)
    dest_box.grid(row=3, column=0, sticky="ew")
    ttk.Button(frame, text="選択", command=lambda: destination.set(
        filedialog.askdirectory() or destination.get())).grid(row=3, column=1)
    options = ttk.Frame(frame)
    options.grid(row=4, column=0, columnspan=2, sticky="w", pady=10)
    ttk.Checkbutton(options, text="BGMore解析", variable=analyze).pack(side="left")
    ttk.Checkbutton(options, text="YP3へコピー", variable=copy).pack(side="left")
    ttk.Checkbutton(options, text="上書き・再解析", variable=overwrite).pack(side="left")
    bar = ttk.Progressbar(frame, mode="determinate")
    bar.grid(row=5, column=0, columnspan=2, sticky="ew")
    log_box = tk.Text(frame, height=16, state="disabled")
    log_box.grid(row=6, column=0, columnspan=2, sticky="nsew", pady=(10, 0))
    frame.columnconfigure(0, weight=1)
    frame.rowconfigure(6, weight=1)

    def log(message: str) -> None:
        root.after(0, lambda: (log_box.configure(state="normal"),
                               log_box.insert("end", message + "\n"),
                               log_box.see("end"),
                               log_box.configure(state="disabled")))

    def progress(done: int, total: int, name: str) -> None:
        root.after(0, lambda: bar.configure(maximum=max(total, 1), value=done))

    def start() -> None:
        if not source.get() or (copy.get() and not destination.get()):
            messagebox.showwarning("YP3 Companion", "フォルダを選んでください")
            return
        cancel_event.clear()
        threading.Thread(
            target=sync_music,
            args=(Path(source.get()), Path(destination.get() or ".")),
            kwargs=dict(analyze=analyze.get(), copy=copy.get(),
                        overwrite=overwrite.get(), log=log,
                        progress=progress, cancelled=cancel_event.is_set),
            daemon=True).start()

    buttons = ttk.Frame(frame)
    buttons.grid(row=7, column=0, columnspan=2, sticky="e", pady=(10, 0))
    ttk.Button(buttons, text="キャンセル",
               command=cancel_event.set).pack(side="left")
    ttk.Button(buttons, text="まとめて処理", command=start).pack(side="left")
    root.mainloop()
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", help="PC music file/folder")
    parser.add_argument("--dest", help="wired YP3/SD destination folder")
    parser.add_argument("--no-analyze", action="store_true")
    parser.add_argument("--no-copy", action="store_true")
    parser.add_argument("--overwrite", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args(argv)
    if not args.source:
        return run_gui()
    stats = sync_music(
        Path(args.source), Path(args.dest or "."),
        analyze=not args.no_analyze, copy=not args.no_copy,
        overwrite=args.overwrite, dry_run=args.dry_run)
    return 1 if stats.failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
