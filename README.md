# Ponderosa

Walk or fly through all of Fort Collins in 3D, built only from open map, elevation and lidar data. Every building's
height and roof shape come from USGS lidar wherever a survey saw it.

**[Download it for Windows](https://github.com/Preponderous-Software/ponderosa/releases/latest/download/ponderosa-fort-collins-windows.zip)**:
unzip it (it will not run from inside the zip), then double-click `ponderosa.exe`. Windows may say "Windows
protected your PC" because the program is not code-signed: choose **More info**, then **Run anyway**. Nothing is sent
anywhere. It needs a graphics card with OpenGL 4.5. Prefer the browser? [Old Town
Walk](https://old-town-walk.play.danielstephenson.dev) is a smaller walk through Old Town that runs in one, with touch
controls.

The city loads in 500 m tiles as you walk or fly, over a coarse overview of the whole city. The repository also holds
a small sample, 2 km by 2 km of Old Town, which is what the tests build. The same tile format is meant to carry a
county and then the state. It is rendered with [Strata](https://github.com/Preponderous-Software/strata).

![Fort Collins from 150 m: arterial roads, shops and neighbourhoods running out to the foothills](docs/images/city.png)

| | |
|---|---|
| ![Old Town from 60 m, with a tower and tree-lined streets](docs/images/downtown.png) | ![A tree-lined street in Old Town seen from a low flight](docs/images/street.png) |
| ![Blocks of houses in a grid from 80 m](docs/images/neighbourhoods.png) | ![The status panel over a park and lakes, flying at 300 m](docs/images/panel.png) |

*Rendered by the real viewer from a citywide build, with the view at 1,500 m. Map data © OpenStreetMap contributors (ODbL); elevation and lidar courtesy of the USGS.*

## Start screen

Each launch opens on a map of the whole city, drawn from the overview, with the landmarks pinned on it and a red cross
where the last run ended. **Enter** continues from there, **S** starts at Old Town, **1** to **9** pick a landmark,
**Up** and **Down** move through the list (hovering a pin or a row chooses it too), and a click anywhere on the map
starts there. **Esc** quits. The places are in `data/start-landmarks.csv` (name, latitude, longitude, kind, source), which
the download carries as `tiles/start-landmarks.csv`; start options such as `--east` or `--fly` skip the screen.
`--headless --start-screen --screenshot FILE` renders it without a window, `--east`/`--north` standing in for where the
last run ended and `--start-pick N` for the chosen row.

Street search: when the tiles carry street names, **/** opens a search on the start screen. Type part of a name, **Up**
and **Down** choose among the matches (pinned on the map), **Enter** starts at the middle of that street, facing along it, **Esc** goes back.
Names are street names only, kept apart from the rest of the map data, which is stripped of names. The Fort Collins
download carries them; the Old Town sample built in CI does not, so the search is offered only where the tiles have them
(see `docs/RELEASING.md` for how the city gets them).

Bookmarks (**B** while walking) are listed under the landmarks, named for the street they are on, in blue on the map. Choose one and press **Enter** to go there
facing the way it was saved, or **Delete** to remove it. They live in the settings file as `markN_east`, `markN_north` and
`markN_yaw` (metres from the map's start point, and the heading); a file without them reads as before.

## Controls

Press **H** in the window to see the controls at any time.

| Key | What it does |
|---|---|
| WASD | Move. On foot you stop at walls; in the air you follow your view. |
| Mouse or arrow keys | Look |
| Shift | Go four times faster |
| Mouse wheel, or Page Up and Page Down | Set your speed: 5 to 800 m/s flying, 0.7 to 14 m/s on foot |
| `-` and `=` | Shorten or lengthen the view: 200 to 1,500 m of detailed tiles, 700 m by default |
| `,` and `.` | Mouse sensitivity |
| 9 and 0 | Field of view, 40 to 110 degrees |
| I | Invert the mouse's up and down |
| Z | Hold to zoom in on something far away |
| Space | Jump. In the air, Space climbs. |
| F | Fly, or land on the ground outside any building |
| E or Space, Q or Ctrl | Climb and descend while flying |
| R | Back to where you started. R again straight away goes back to where you were |
| G | List the landmarks (the same numbered list as the start screen). A number key (1 to 9, 0 for the tenth), a click or Enter takes you to one, on foot or flying; the arrow keys choose, T starts the guided walk, Esc or G closes. |
| T | Guided walk: visits every landmark, nearest first from where you stand, then each next-nearest. The panel says how far the next one is and which way ("Next: Library Park, 240 m ahead-left"); within 25 m it counts as reached and shows its name. T again skips to the next, Shift+T stops. Works on foot and flying. |
| 1, 2, 3, 4 | Jump to dawn, noon, dusk or night |
| `[` and `]` | Move the time of day |
| P | Save a screenshot |
| M | Show or hide the minimap in the corner (remembered). Shift+M, or a click on the minimap, opens the map large, where a click on a spot or on a numbered landmark takes you there, on foot and facing as you were. Esc or M closes it |
| B | Save this spot as a bookmark (up to 20, named Bookmark 1, 2, ...) |
| Tab | Hide the status panel |
| Backspace | Put every setting back to its default. Press it again straight away to undo |
| Esc | Free the mouse. A click takes it back, and Esc again quits. |

Flying stops at the edge of the overview, up to 400 m above the ground, and you can only land where there are tiles.
A longer view costs frames, and the panel in the corner shows the frame rate as you change it.

Speed, view, sensitivity, field of view, the panel, the minimap, whether the mouse is inverted, and where you stopped (the next
launch continues from there; R still returns to the start point) are remembered between runs, in
`%APPDATA%\ponderosa\settings.txt` on Windows (`$XDG_CONFIG_HOME/ponderosa/settings.txt`, else
`~/.config/ponderosa/settings.txt`, elsewhere). `ponderosa --help` lists the command-line
options.

## Building it

The map pipeline and the C++ that loads, streams and walks the tiles are
[streetkit](https://github.com/Preponderous-Software/streetkit), which grew out of this project and Old Town Walk.
It is pinned to a commit in `streetkit.ref` and `pyproject.toml`, and `ponderosa` is its command, run from this folder.
This repository holds the areas, the pinned city sources and the viewer.

Needs Python 3.12 via [uv](https://docs.astral.sh/uv/), CMake ≥ 3.24, a C++17 compiler and OpenGL 4.5.

The Old Town sample builds offline from what is committed:

```sh
uv run ponderosa verify     # the raw data matches data/raw/SOURCES.json
uv run ponderosa build      # -> build/tiles/
cmake -S . -B build/app && cmake --build build/app -j4
./build/app/ponderosa
```

To refresh the sample, `uv run ponderosa fetch` downloads it into `build/fetched`, which is never committed, because a
full OpenStreetMap download carries contributor names and business contact details. `uv run ponderosa sanitize` then
reduces it to the geometry and the few tags the build reads.

The whole city's raw data is too large to commit, so `city/SOURCES.json` pins its URLs and checksums instead:

```sh
uv run --extra city ponderosa fetch --area city.json    # -> build/fort-collins-raw/, about 870 MB
uv run --extra city --group lidar ponderosa lidar --area city.json    # 16 lidar squares, about 270 MB (14 GB downloaded)
uv run --extra city ponderosa verify --area city.json
uv run --extra city ponderosa build --area city.json    # -> build/fort-collins/; --resume keeps finished tiles
./build/app/ponderosa --tiles build/fort-collins
```

`lidar` grids USGS 3DEP lidar over the city in 5 km squares, the newest survey wherever it saw anything (surveys
flown in 2013, 2020 and 2021 cover Fort Collins), so every building's height and roof are measured where a survey saw
it. Like the rest of the city's raw data, the squares are pinned by hash in `city/SOURCES.json` and not committed.

`city.json` names an OSM boundary relation, and the tiles are the ones within its margin, so the grid is not a
rectangle. Only the tags the build reads are taken from the regional extract, so names and addresses do not reach a
tile.

Headless:

```sh
LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe ./build/app/ponderosa --headless --yaw 90 --walk-ahead 30 --screenshot out.png
./build/app/ponderosa --headless --radius 300 --pass-east -900 --bench 20
```

`--pass-east` and `--pass-north` move straight through everything and fail if no tile unloaded.

Scripted input: `ponderosa --script FILE` plays key presses and clicks into the real event loop with no window, checks
`expect` lines and prints the final state as JSON, so the start screen, street search, bookmarks, the large map, Places,
the guided walk and the undo windows are tested as a player uses them. `ctest --test-dir build/app` runs the scripts in
`tests/script/`; the format is in [docs/scripted-input.md](docs/scripted-input.md).

## How the tiles work

- **The grid is global.** A tile is a 500 m square of UTM zone 13N, named by `floor(east / 500)` and
  `floor(north / 500)`. Its name never depends on which area was built, so areas can grow without renaming.
- **Tiles are self-contained.** Positions are relative to the tile's north-west corner, and the viewer adds the offset
  on load. Precision stays the same wherever the tile is, which is what a state-sized map needs from 32-bit floats.
- **No seams.** Neighbours share their edge samples, and each height grid has one extra row all round so normals match
  across the edge. A feature belongs to the tile holding its centre, and may overhang into the next tile.
- **Streaming is a pure function.** streetkit's `streaming.h` takes the position and what is loaded, and returns what to load
  and unload. A tile loads within the load radius, stays until 200 m beyond it, and the budget keeps Strata under its
  limit of 256 meshes at four meshes a tile.
- **Terrain is a static mesh per tile**, not `strata_set_terrain`, because Strata holds one terrain tile at a time.
- **The overview is that one terrain tile.** It covers the whole area at about 20 m, with colours tinted by how much
  of each sample is roof or road. Every sample sits a metre below the lowest detailed ground in reach, so the loaded
  tiles always cover it, and the camera's near plane lifts with height to keep the two apart at a distance.

The layout is documented at the top of `streetkit/tiles.py` in [streetkit](https://github.com/Preponderous-Software/streetkit). `manifest.txt` lists every tile with its size and hash.

## Measurements

From the whole-city build on 2026-12-12: 889 tiles, about 222 km².

| | |
|---|---|
| Disk | 1.17 GB of tiles plus a 5.5 MB overview, about 5.2 MB per km² |
| Buildings | 71,971. Height measured by lidar for 58,650 (81%), taken from map tags for 485, guessed for the rest |
| Roofs | 36,165 flat, 18,634 hipped, 17,228 gabled, 230 more complex; 179 stepped flat roofs and 152 towers |
| Trees | 709,007, nearly all found and measured in the lidar |
| Build time | About 40 minutes on 20 cores, most of it planning on one core. With 24 GB of memory the 16 writers ran out near the end; `--resume` finished the last tiles |
| Load time per tile | 10 to 12 ms read, 13 to 17 ms mesh upload, 45 ms at worst, on the main thread with llvmpipe |
| Held at once | 14 tiles and 70 of 256 meshes at the default 700 m view, in Old Town |
| Frame time | About 3 s on llvmpipe (software) for a full turn in Old Town, which says nothing about a real GPU |

## Limits of this spike

- Everything loads on the main thread, one tile a frame.
- There is no level of detail, so a distant tile costs what a near one does.
- Colorado spans UTM zones 12 and 13. One zone stretched across the state will need checking before the state stage.
- Multipolygon holes in buildings are ignored.
- Water is only a colour, and you can walk on it.
- Eye height follows bare-earth elevation, and bridges are not modelled.
