"""Assembles the site the browser plays, and refuses one that names the machine it was built on.

  python tools/build_site.py <build-web> <v2 set> <out>

<v2 set> is what tools/build_v2.py wrote: streetkit's tile format v2 (manifest2.txt, t/, m/, w/) and the side files the
maps and Places read. The tiles go up as they are: they are zstd already, and a gzip over them would only cost time. The
page reads only the root manifest, the subtrees it needs and the tiles the view needs, so a visit downloads a few MB of a
site that is about 450 MB for the whole city. The small side files (map.txt, overview.bin) are gzipped, and the page
unpacks them. Uses only the standard library.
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


def copy_set(tiles: Path, out: Path) -> None:
    """The v2 set as it is, except that the side files the page reads whole are gzipped."""
    out.mkdir()
    for entry in sorted(tiles.iterdir()):
        if entry.name in ("map.txt", "overview.bin"):
            (out / (entry.name + ".gz")).write_bytes(gzipped(entry.read_bytes()))
        elif entry.is_dir():
            shutil.copytree(entry, out / entry.name)
        else:
            shutil.copy(entry, out / entry.name)


def main(argv: list[str]) -> int:
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    build, tiles, site = Path(argv[1]), Path(argv[2]), Path(argv[3])
    if not (tiles / "manifest2.txt").is_file():
        print(f"{tiles} has no manifest2.txt: run tools/build_v2.py first", file=sys.stderr)
        return 1
    kit = strata_source(build) / "web" / "kit"
    # Built beside the site and moved into place only once it passes, so a refused build is never left to serve.
    out = site.with_name(site.name + ".part")
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    shutil.copy(ROOT / "web" / "index.html", out / "index.html")
    wasm = (build / "ponderosa.wasm").read_bytes()
    page = (ROOT / "web" / "page.js").read_text().replace("__WASM_BYTES__", str(len(wasm)))
    (out / "page.js").write_text(page)
    for name in ("ponderosa.js", "ponderosa.wasm"):
        shutil.copy(build / name, out / name)
    for name in ("strata-kit.js", "strata-loader.js"):
        shutil.copy(kit / name, out / name)
    shutil.copy(ROOT / "docs" / "images" / "street.png", out / "poster.png")
    copy_set(tiles, out / "tiles")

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
    served = list((out / "tiles").rglob("*.tile"))
    print(f"tiles: {len(served)} files, {sum(f.stat().st_size for f in served)} bytes as served (zstd, not gzipped again)")
    print(f"engine: {len(wasm)} byte wasm, {engine} gzipped with its glue; page and kit {shell} gzipped")
    print(f"site: {sum(p.stat().st_size for p in out.rglob('*') if p.is_file())} bytes in {sum(1 for p in out.rglob('*') if p.is_file())} files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
