"""Assembles the site the browser plays, and refuses one that names the machine it was built on.

  python tools/build_site.py <build-web> <tiles> <out> [--streets FILE]

The city (build/fort-collins) is built the same way, with no --streets: its manifest names its streets and its overview,
and both go into the site. Only the tiles near the player are ever downloaded, so the site is large (about 400 MB) but a visit is not.

The tiles go up gzipped, at level 9, and the page unpacks them, so they stay small on any host and
nothing has to compress them on the way. `--streets` appends a file of `street`, `road` and `sign` lines to the manifest
(data/test-streets.txt names the streets of the small test area, which `ponderosa build` leaves unnamed). It uses only the
standard library.
"""

from __future__ import annotations

import gzip
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LEAKS = re.compile(rb"/home/(?!web_user)[a-z]|/Users/[A-Za-z]|/root/|/mnt/c|[A-Z]:\\\\?Users|gmail\.com")


def gzipped(data: bytes) -> bytes:
    return gzip.compress(data, compresslevel=9, mtime=0)


def strata_source(build: Path) -> Path:
    """Strata's checkout: the one CMake fetched, or the one a local build pointed FETCHCONTENT_SOURCE_DIR_STRATA at."""
    cache = (build / "CMakeCache.txt").read_text()
    found = re.search(r"^FETCHCONTENT_SOURCE_DIR_STRATA:[A-Z]+=(.+)$", cache, re.M)
    if found and found.group(1).strip():
        return Path(found.group(1).strip())
    return build / "_deps" / "strata-src"


def main(argv: list[str]) -> int:
    streets = None
    if len(argv) == 6 and argv[4] == "--streets":
        streets, argv = Path(argv[5]), argv[:4]
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    build, tiles, site = Path(argv[1]), Path(argv[2]), Path(argv[3])
    kit = strata_source(build) / "web" / "kit"
    # Built beside the site and moved into place only once it passes, so a refused build is never left to serve.
    out = site.with_name(site.name + ".part")
    if out.exists():
        shutil.rmtree(out)
    (out / "tiles").mkdir(parents=True)
    shutil.copy(ROOT / "web" / "index.html", out / "index.html")
    wasm = (build / "ponderosa.wasm").read_bytes()
    page = (ROOT / "web" / "page.js").read_text().replace("__WASM_BYTES__", str(len(wasm)))
    (out / "page.js").write_text(page)
    for name in ("ponderosa.js", "ponderosa.wasm"):
        shutil.copy(build / name, out / name)
    for name in ("strata-kit.js", "strata-loader.js"):
        shutil.copy(kit / name, out / name)
    shutil.copy(ROOT / "docs" / "images" / "street.png", out / "poster.png")
    manifest = (tiles / "manifest.txt").read_text()
    if streets:
        manifest = manifest.rstrip("\n") + "\n" + streets.read_text()
    (out / "tiles" / "manifest.txt").write_text(manifest)
    # The Places panel (G) and the guided walk (T): the tile set's own landmark list when it has one, else the repository's.
    landmarks = tiles / "start-landmarks.csv"
    shutil.copy(landmarks if landmarks.is_file() else ROOT / "data" / "start-landmarks.csv", out / "tiles" / "start-landmarks.csv")
    # The overview (far terrain, the start map) when the manifest names one: a city has it, the small test area does not.
    named = re.search(r"^overview\s+(\S+)", manifest, re.M)
    if named:
        overview = tiles / named.group(1)
        if not overview.is_file():
            print(f"the manifest names {named.group(1)}, which is not in {tiles}", file=sys.stderr)
            shutil.rmtree(out)
            return 1
        (out / "tiles" / (overview.name + ".gz")).write_bytes(gzipped(overview.read_bytes()))
    raw = packed = 0
    for tile in sorted(tiles.glob("*.tile")):
        data = tile.read_bytes()
        small = gzipped(data)
        (out / "tiles" / (tile.name + ".gz")).write_bytes(small)
        raw += len(data)
        packed += len(small)

    bad = []
    for path in sorted(out.rglob("*")):
        if path.is_file():
            if path.suffix == ".map":
                bad.append(f"{path.name}: a source map")
            elif path.suffix in (".wasm", ".js", ".html", ".txt") and LEAKS.search(path.read_bytes()):
                bad.append(f"{path.name}: {LEAKS.search(path.read_bytes()).group()!r}")
    if bad:
        print("site refused:", *bad, sep="\n  ", file=sys.stderr)
        shutil.rmtree(out)
        if site.exists():
            shutil.rmtree(site)
        return 1
    if site.exists():
        shutil.rmtree(site)
    out = out.rename(site)
    engine = len(gzipped(wasm)) + len(gzipped((out / "ponderosa.js").read_bytes()))
    shell = sum(len(gzipped((out / n).read_bytes())) for n in ("index.html", "page.js", "strata-kit.js", "strata-loader.js"))
    print(f"tiles: {raw} bytes, {packed} gzipped")
    print(f"engine: {len(wasm)} byte wasm, {engine} gzipped with its glue; page and kit {shell} gzipped")
    print(f"site: {sum(p.stat().st_size for p in out.rglob('*') if p.is_file())} bytes in {sum(1 for p in out.rglob('*') if p.is_file())} files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
