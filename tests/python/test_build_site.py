"""The site assembly (tools/build_site.py): a city's overview goes in, gzipped, and a manifest naming a missing one is refused."""

import gzip
import importlib.util
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("build_site", Path(__file__).resolve().parents[2] / "tools" / "build_site.py")
build_site = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build_site)


def fixture(tmp: Path, overview: bool, named: bool):
    strata = tmp / "strata"
    (strata / "web" / "kit").mkdir(parents=True)
    for name in ("strata-kit.js", "strata-loader.js"):
        (strata / "web" / "kit" / name).write_text("//")
    build = tmp / "build-web"
    build.mkdir()
    (build / "CMakeCache.txt").write_text(f"FETCHCONTENT_SOURCE_DIR_STRATA:PATH={strata}\n")
    (build / "ponderosa.wasm").write_bytes(b"\0asm")
    (build / "ponderosa.js").write_text("//")
    tiles = tmp / "tiles"
    tiles.mkdir()
    (tiles / "manifest.txt").write_text("streetkit-manifest 1\n" + ("overview overview.bin\n" if named else "") + "tiles 1\ntile 0 0 3 ab\n")
    (tiles / "0_0.tile").write_bytes(b"abc")
    if overview:
        (tiles / "overview.bin").write_bytes(b"far terrain" * 100)
    return build, tiles


def test_overview_is_packed_and_served(tmp_path):
    build, tiles = fixture(tmp_path, overview=True, named=True)
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 0
    assert gzip.decompress((tmp_path / "site" / "tiles" / "overview.bin.gz").read_bytes()) == b"far terrain" * 100


def test_no_overview_line_means_none_in_the_site(tmp_path):
    build, tiles = fixture(tmp_path, overview=True, named=False)
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 0
    assert not (tmp_path / "site" / "tiles" / "overview.bin.gz").exists()


def test_a_named_overview_that_is_missing_is_refused(tmp_path):
    build, tiles = fixture(tmp_path, overview=False, named=True)
    assert build_site.main(["x", str(build), str(tiles), str(tmp_path / "site")]) == 1
    assert not (tmp_path / "site").exists()
