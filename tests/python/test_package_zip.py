"""The download is exactly what the manifest lists, and a partial or damaged tiles folder is refused."""

import hashlib
import importlib.util
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("package_zip", ROOT / "tools" / "package_zip.py")
package_zip = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_zip)


def make_tiles(tmp_path):
    tiles = tmp_path / "tiles"
    tiles.mkdir(parents=True)
    lines = ["streetkit-manifest 1", "name test", "overview overview.bin", "tiles 2"]
    for ix, iy in ((1, 2), (1, 3)):
        data = f"tile {ix} {iy}".encode() * 50
        (tiles / f"{ix}_{iy}.tile").write_bytes(data)
        lines.append(f"tile {ix} {iy} {len(data)} {hashlib.sha256(data).hexdigest()[:16]}")
    (tiles / "overview.bin").write_bytes(b"overview")
    (tiles / "manifest.txt").write_text("\n".join(lines) + "\n")
    exe = tmp_path / "ponderosa.exe"
    exe.write_bytes(b"MZ")
    return exe, tiles


def run(exe, tiles, out):
    return package_zip.main(["package_zip", str(exe), str(tiles), str(out)])


def test_the_zip_holds_the_program_the_docs_and_the_listed_tiles(tmp_path):
    exe, tiles = make_tiles(tmp_path)
    (tiles / "1_2.part123").write_bytes(b"a writer that was killed")
    out = tmp_path / "out.zip"
    assert run(exe, tiles, out) == 0
    with zipfile.ZipFile(out) as z:
        names = z.namelist()
        assert names == ["ponderosa/ponderosa.exe", "ponderosa/README.txt", "ponderosa/LICENSE.txt",
                         "ponderosa/NOTICE.txt", "ponderosa/tiles/manifest.txt", "ponderosa/tiles/overview.bin",
                         "ponderosa/tiles/1_2.tile", "ponderosa/tiles/1_3.tile", "ponderosa/tiles/start-landmarks.csv"]
        assert all(i.date_time == package_zip.STAMP for i in z.infolist())
        assert z.getinfo("ponderosa/ponderosa.exe").external_attr >> 16 == 0o755
    assert not out.with_name("out.zip.part").exists()


def test_two_runs_give_the_same_bytes(tmp_path):
    exe, tiles = make_tiles(tmp_path)
    assert run(exe, tiles, tmp_path / "a.zip") == 0 and run(exe, tiles, tmp_path / "b.zip") == 0
    assert (tmp_path / "a.zip").read_bytes() == (tmp_path / "b.zip").read_bytes()


def test_a_missing_or_damaged_tile_is_refused(tmp_path):
    for damage in ("missing", "short", "changed"):
        exe, tiles = make_tiles(tmp_path / damage)
        tile = tiles / "1_3.tile"
        if damage == "missing":
            tile.unlink()
        elif damage == "short":
            tile.write_bytes(tile.read_bytes()[:-1])
        else:
            tile.write_bytes(tile.read_bytes()[:-1] + b"!")
        out = tmp_path / damage / "out.zip"
        assert run(exe, tiles, out) == 1
        assert not out.exists()


def test_a_folder_without_a_manifest_is_refused(tmp_path):
    exe, tiles = make_tiles(tmp_path)
    (tiles / "manifest.txt").unlink()
    assert run(exe, tiles, tmp_path / "out.zip") == 1
