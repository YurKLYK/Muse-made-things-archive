"""Stage only files needed by Materia playback and USB media access."""
from pathlib import Path
from shutil import copy2
import sys

build = Path(sys.argv[1])
card = build / "materia-card" / ".rockbox"
codecs = card / "codecs"
codecs.mkdir(parents=True, exist_ok=True)
available = sorted((build / "lib/rbcodec/codecs").glob("*.codec"))
required = {"wav.codec", "flac.codec"}
missing = required - {path.name for path in available}
if missing:
    raise SystemExit("Missing card codecs: " + ", ".join(sorted(missing)))
for origin in available:
    copy2(origin, codecs / origin.name)
(card / "materia-version.txt").write_text(
    "Materia-UI for YP3\nNative 128 x 160 RGB565 firmware preview.\n",
    encoding="ascii"
)
print(f"Staged {len(available)} card codecs in {codecs}")
