"""Assembles the download: python tools/package_zip.py path/to/ponderosa.exe build/tiles out.zip

It packages exactly what the tiles' manifest lists (the manifest, the overview and every tile) plus the landmarks
file, data/start-landmarks.csv, which the viewer reads from the tiles folder, and refuses a
folder whose tiles are missing or do not match the manifest's sizes and hashes, so a partial build never ships.
"""

from __future__ import annotations

import hashlib
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOP = "ponderosa"
STAMP = (2026, 1, 1, 0, 0, 0)   # fixed, so a zip says nothing about when or where it was built


def add(z: zipfile.ZipFile, source: Path, name: str, executable: bool = False) -> None:
    info = zipfile.ZipInfo(f"{TOP}/{name}", STAMP)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = (0o755 if executable else 0o644) << 16
    z.writestr(info, source.read_bytes())


def tile_files(tiles: Path) -> tuple[list[str], list[str]]:
    """The files the manifest lists, in order, and what is wrong with the folder (empty when it is whole)."""
    manifest = tiles / "manifest.txt"
    if not manifest.is_file():
        return [], [f"{manifest}: missing"]
    names, problems = ["manifest.txt"], []
    for line in manifest.read_text().splitlines():
        word, _, rest = line.partition(" ")
        if word == "overview" and rest:
            names.append(rest)
            if not (tiles / rest).is_file():
                problems.append(f"{rest}: missing")
        elif word == "tile":
            ix, iy, size, digest = rest.split()
            name = f"{ix}_{iy}.tile"
            names.append(name)
            path = tiles / name
            if not path.is_file():
                problems.append(f"{name}: missing")
            elif path.stat().st_size != int(size):
                problems.append(f"{name}: {path.stat().st_size} bytes, the manifest says {size}")
            elif hashlib.sha256(path.read_bytes()).hexdigest()[:len(digest)] != digest:
                problems.append(f"{name}: does not match its hash in the manifest")
    return names, problems


def main(argv: list[str]) -> int:
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    exe, tiles, out = Path(argv[1]), Path(argv[2]), Path(argv[3])
    names, problems = tile_files(tiles)
    if problems:
        print(f"{tiles} refused:", *problems[:20], sep="\n  ", file=sys.stderr)
        if len(problems) > 20:
            print(f"  ... and {len(problems) - 20} more", file=sys.stderr)
        return 1
    part = out.with_name(out.name + ".part")
    with zipfile.ZipFile(part, "w") as z:
        add(z, exe, "ponderosa.exe", executable=True)
        add(z, ROOT / "docs" / "README-download.txt", "README.txt")
        add(z, ROOT / "LICENSE", "LICENSE.txt")
        add(z, ROOT / "NOTICE.md", "NOTICE.txt")
        for name in names:
            add(z, tiles / name, f"tiles/{name}")
        add(z, ROOT / "data" / "start-landmarks.csv", "tiles/start-landmarks.csv")
    part.replace(out)
    print(f"{out}: {out.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
