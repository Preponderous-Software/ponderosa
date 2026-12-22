"""The site assembly (tools/build_site.py): a v2 set goes in as it is, the side files gzipped, and a set without its root manifest is refused."""

import gzip
import importlib.util
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("build_site", Path(__file__).resolve().parents[2] / "tools" / "build_site.py")
build_site = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build_site)

TILE = b"\x28\xb5\x2f\xfd zstd frame"


def fixture(tmp: Path, root: bool = True):
    strata = tmp / "strata"
    (strata / "web" / "kit").mkdir(parents=True)
    for name in ("strata-kit.js", "strata-loader.js"):
        (strata / "web" / "kit" / name).write_text("//")
    build = tmp / "build-web"
    build.mkdir()
    (build / "CMakeCache.txt").write_text(f"FETCHCONTENT_SOURCE_DIR_STRATA:PATH={strata}\n")
    (build / "ponderosa.wasm").write_bytes(b"\0asm")
    (build / "ponderosa.js").write_text("//")
    tiles = tmp / "tiles-v2"
    (tiles / "t" / "ab").mkdir(parents=True)
    (tiles / "t" / "ab" / ("ab" * 16 + ".tile")).write_bytes(TILE)
    if root:
        (tiles / "manifest2.txt").write_text("streetkit-manifest 2\n")
    (tiles / "map.txt").write_bytes(b"tile_size 500\ntile 0 0\n")
    (tiles / "overview.bin").write_bytes(b"far terrain" * 100)
    (tiles / "start-landmarks.csv").write_text("name,lat,lon,kind,source\n")
    return build, tiles


def test_tiles_are_served_as_they_are_and_the_side_files_gzipped(tmp_path):
    build, tiles = fixture(tmp_path)
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 0
    served = tmp_path / "site" / "tiles"
    assert (served / "t" / "ab" / ("ab" * 16 + ".tile")).read_bytes() == TILE   # zstd already: no gzip over it
    assert gzip.decompress((served / "overview.bin.gz").read_bytes()) == b"far terrain" * 100
    assert gzip.decompress((served / "map.txt.gz").read_bytes()) == b"tile_size 500\ntile 0 0\n"
    assert (served / "manifest2.txt").is_file() and (served / "start-landmarks.csv").is_file()
    assert not (served / "map.txt").exists() and not (served / "overview.bin").exists()


def test_a_set_without_a_root_manifest_is_refused(tmp_path):
    build, tiles = fixture(tmp_path, root=False)
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 1
    assert not (tmp_path / "site").exists()


def test_a_build_path_in_the_page_refuses_the_site(tmp_path):
    build, tiles = fixture(tmp_path)
    (build / "ponderosa.js").write_text("//  /root/secret")
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 1
