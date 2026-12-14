# Releasing

1. Bump the version in `pyproject.toml`, `CMakeLists.txt` and `uv.lock`, and merge.
2. Push a bare tag, such as `0.1.0`. The Release workflow builds the Windows program and attaches
   `ponderosa-old-town-sample-windows.zip`: the program with the Old Town sample that CI can build.
3. The whole city is too large to build in CI, so its download is assembled here. Write its street names first, for
   the start screen's street search (streetkit's `names` asks Overpass, which fails for a whole city):

   ```sh
   uv run --extra city python tools/street_names.py build/fort-collins-raw
   ```

   Build the city from the pinned sources (see the README; `--resume` keeps finished tiles and still rewrites the
   manifest with the names), take `ponderosa.exe` out of the sample zip, and package it with the city's tiles:

   ```sh
   gh release download 0.1.0 -p ponderosa-old-town-sample-windows.zip -D /tmp/rel
   unzip -o /tmp/rel/ponderosa-old-town-sample-windows.zip -d /tmp/rel
   uv run python tools/package_zip.py /tmp/rel/ponderosa/ponderosa.exe build/fort-collins ponderosa-fort-collins-windows.zip
   gh release upload 0.1.0 ponderosa-fort-collins-windows.zip
   ```

   `package_zip.py` packages only what `manifest.txt` lists and refuses the folder if a tile is missing or does not
   match its size and hash, so rebuild the missing tiles rather than working around it.
   It also adds `data/start-landmarks.csv` as `tiles/start-landmarks.csv`, the places the start screen offers; edit that file in the
   repository, not in the tiles folder.
   The README links to `releases/latest/download/ponderosa-fort-collins-windows.zip`, so keep that name.
4. Add notes with `gh release edit 0.1.0 --notes-file ... --latest`.
