"""Writes the tile format v2 set the browser plays, from the v1 tiles `ponderosa build` makes.

  uv run --extra zstd python tools/build_v2.py <v1 tiles> <out> [--streets FILE]

<out> gets streetkit's v2 pyramid (manifest2.txt, t/, m/ and w/: levels of detail, zstd, files named by their hash; see
streetkit's docs/TILES-v2.md) and three side files the page reads:

  map.txt              what the minimap and the large map draw (tile size, tile list, street names and roads)
  overview.bin         the land the maps colour, when the v1 manifest names one (a city has it)
  start-landmarks.csv  the Places panel and the guided walk

`--streets` appends a file of `street`, `road` and `sign` lines to the v1 manifest first (data/test-streets.txt names the
streets of the small test area, which `ponderosa build` leaves unnamed), so the world file and map.txt carry them.
Version 1 tiles are only read, never changed.
"""

from __future__ import annotations

import re
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAP_LINES = ("epsg", "latitude", "tile_size", "tile", "street", "road")   # what the maps need; the world file has the rest


def with_streets(tiles: Path, streets: Path | None, scratch: Path) -> Path:
    """`tiles` itself, or a folder of links to it whose manifest also holds the streets file."""
    if streets is None:
        return tiles
    for entry in tiles.iterdir():
        if entry.name != "manifest.txt":
            (scratch / entry.name).symlink_to(entry.resolve())
    manifest = (tiles / "manifest.txt").read_text().rstrip("\n") + "\n" + streets.read_text()
    (scratch / "manifest.txt").write_text(manifest)
    return scratch


def map_text(manifest: str) -> str:
    kept = [line for line in manifest.splitlines() if line.split(" ", 1)[0] in MAP_LINES]
    return "\n".join(kept) + "\n"


def write(tiles: Path, out: Path, streets: Path | None, convert) -> None:
    with tempfile.TemporaryDirectory() as scratch:
        source = with_streets(tiles, streets, Path(scratch))
        manifest = (source / "manifest.txt").read_text()
        convert(source, out, "zstd")
    (out / "map.txt").write_text(map_text(manifest), newline="\n")   # the same bytes on Windows
    named = re.search(r"^overview\s+(\S+)", manifest, re.M)
    if named:
        overview = tiles / named.group(1)
        if not overview.is_file():
            raise SystemExit(f"the manifest names {named.group(1)}, which is not in {tiles}")
        shutil.copy(overview, out / "overview.bin")
    landmarks = tiles / "start-landmarks.csv"
    shutil.copy(landmarks if landmarks.is_file() else ROOT / "data" / "start-landmarks.csv", out / "start-landmarks.csv")


def convert(v1: Path, out: Path, compression: str) -> None:
    from streetkit.tiles_v2 import convert as write_pyramid   # needs the zstd extra
    write_pyramid(v1, out, lambda text: print(text, flush=True), compression=compression)


def main(argv: list[str]) -> int:
    streets = None
    if len(argv) == 5 and argv[3] == "--streets":
        streets, argv = Path(argv[4]), argv[:3]
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    tiles, out = Path(argv[1]), Path(argv[2])
    if out.exists():
        shutil.rmtree(out)
    write(tiles, out, streets, convert)
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
