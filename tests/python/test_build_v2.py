"""The format v2 writer's wrapper (tools/build_v2.py): the streets file goes into what the world file is made from, and the
side files the page reads are written. The pyramid itself is streetkit's, and is replaced by a fake here."""

import importlib.util
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("build_v2", Path(__file__).resolve().parents[2] / "tools" / "build_v2.py")
build_v2 = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build_v2)

MANIFEST = "streetkit-manifest 1\nepsg 32613\nlatitude 40.5\ntile_size 500\noverview overview.bin\ntiles 1\ntile 3 4 10 ab\nsign 1 2 3 4\nplace 1 2 x|y\n"


def v1_tiles(tmp: Path, overview=True):
    tiles = tmp / "tiles"
    tiles.mkdir()
    (tiles / "manifest.txt").write_text(MANIFEST)
    (tiles / "3_4.tile").write_bytes(b"abc")
    if overview:
        (tiles / "overview.bin").write_bytes(b"land")
    return tiles


def test_map_text_keeps_only_what_the_maps_read():
    kept = build_v2.map_text(MANIFEST).splitlines()
    assert kept == ["epsg 32613", "latitude 40.5", "tile_size 500", "tile 3 4 10 ab"]


def test_streets_reach_the_world_file_and_the_map(tmp_path):
    tiles = v1_tiles(tmp_path)
    streets = tmp_path / "streets.txt"
    streets.write_text("street 0 Mountain Ave\nroad 0 1 2 3 4\n")
    seen = {}

    def fake_convert(source: Path, out: Path, compression: str):
        seen["manifest"] = (source / "manifest.txt").read_text()
        seen["tile"] = (source / "3_4.tile").read_bytes()
        seen["compression"] = compression

    out = tmp_path / "out"
    out.mkdir()
    build_v2.write(tiles, out, streets, fake_convert)
    assert "street 0 Mountain Ave" in seen["manifest"] and seen["tile"] == b"abc" and seen["compression"] == "zstd"
    assert (tiles / "manifest.txt").read_text() == MANIFEST   # v1 is only read
    assert "road 0 1 2 3 4" in (out / "map.txt").read_text()
    assert (out / "overview.bin").read_bytes() == b"land"
    assert (out / "start-landmarks.csv").is_file()


def test_a_named_overview_that_is_missing_is_refused(tmp_path):
    tiles = v1_tiles(tmp_path, overview=False)
    out = tmp_path / "out"
    out.mkdir()
    try:
        build_v2.write(tiles, out, None, lambda *args: None)
    except SystemExit as stop:
        assert "overview.bin" in str(stop)
    else:
        raise AssertionError("a missing overview was accepted")
