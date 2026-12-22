# Ponderosa

Walk or fly through all of Fort Collins in 3D, built only from open map, elevation and lidar data. Every building's
height and roof shape come from USGS lidar wherever a survey saw it.

**[Download it for Windows](https://github.com/Preponderous-Software/ponderosa/releases/latest/download/ponderosa-fort-collins-windows.zip)**:
unzip it (it will not run from inside the zip), then double-click `ponderosa.exe`. Windows may say "Windows
protected your PC" because the program is not code-signed: choose **More info**, then **Run anyway**. Nothing is sent
anywhere. It needs a graphics card with OpenGL 4.5. Prefer the browser? [Old Town
Walk](https://old-town-walk.play.danielstephenson.dev) is a smaller walk through Old Town that runs in one, with touch
controls.

The city loads as you walk or fly, in levels of detail (streetkit's tile format v2): the whole city is in view from the
air, and the street you stand on is in full. The browser build plays it that way (see [docs/browser.md](docs/browser.md)). The repository also holds
a small sample, 2 km by 2 km of Old Town, which is what the tests build. The same tile format is meant to carry a
county and then the state. It is rendered with [Strata](https://github.com/Preponderous-Software/strata).

![Fort Collins from 150 m: arterial roads, shops and neighbourhoods running out to the foothills](docs/images/city.png)

| | |
|---|---|
| ![Old Town from 60 m, with a tower and tree-lined streets](docs/images/downtown.png) | ![A tree-lined street in Old Town seen from a low flight](docs/images/street.png) |
| ![The start screen: a map of the city with landmarks pinned, a red cross where the last run ended, and the list of places](docs/images/start-screen.png) | ![The Places panel (G) listing thirteen landmarks over Old Town seen from the air](docs/images/places.png) |

![The status panel, the guided walk's next stop and the corner minimap over downtown, flying at 90 m](docs/images/guided-walk.png)

*Rendered by the real viewer from a citywide build. Map data © OpenStreetMap contributors (ODbL); elevation and lidar courtesy of the USGS.*

## In the browser

The whole city also plays in a browser, built locally (see [docs/browser.md](docs/browser.md#the-city)); it is not hosted
anywhere yet.

![The browser build from 150 m over Old Town: College Avenue running north past shops and offices to the river and beyond](docs/images/web-city-air.jpg)

| | |
|---|---|
| ![On foot in Old Town at noon, looking down a tree-lined College Avenue, with a street name sign](docs/images/web-city-street.jpg) | ![An Old Town street at night: a street lamp's pool of light and lit windows](docs/images/web-city-night.jpg) |

| | |
|---|---|
| ![On a phone, flying over Old Town with the minimap, a movement stick and a Jump button](docs/images/web-city-phone.jpg) | ![On a phone, the large map of the whole city with numbered landmarks](docs/images/web-city-phone-map.jpg) |

*Screenshots of a local build in headless Chromium with a software renderer. Map data © OpenStreetMap contributors
(ODbL); elevation and lidar courtesy of the USGS.*

## Start screen

Each launch opens on a map of the whole city, drawn from the overview, with the landmarks pinned on it and a red cross
where the last run ended. **Enter** continues from there, **S** starts at Old Town, **1** to **9** pick a landmark,
**Up** and **Down** move through the list (hovering a pin or a row chooses it too), and a click anywhere on the map
starts there. **Esc** quits. While playing, **N** brings the screen back (the first row, Continue, keeps you where you stand). The places are in `data/start-landmarks.csv` (name, latitude, longitude, kind, source), which
the download carries as `tiles/start-landmarks.csv`; start options such as `--east` or `--fly` skip the screen.
`--headless --start-screen --screenshot FILE` renders it without a window, `--east`/`--north` standing in for where the
last run ended and `--start-pick N` for the chosen row.

Street search: when the tiles carry street names, **/** opens a search on the start screen. Type part of a name, **Up**
and **Down** choose among the matches (pinned on the map), **Enter** starts at the middle of that street, facing along it, **Esc** goes back.
Names are street names only, kept apart from the rest of the map data, which is stripped of names. The Fort Collins
download carries them; the Old Town sample built in CI does not, so the search is offered only where the tiles have them
(see `docs/RELEASING.md` for how the city gets them). In play, **/** opens the same search over the view, and **K** lists the
bookmarks (see Controls).

![The street search open over the view in play, two Mulberry Street matches listed](docs/images/street-search-play.png)

Bookmarks (**B** while walking) are listed under the landmarks, named for the street they are on, in blue on the map. Choose one and press **Enter** to go there
facing the way it was saved, or **Delete** to remove it. They live in the settings file as `markN_east`, `markN_north` and
`markN_yaw` (metres from the map's start point, and the heading); a file without them reads as before.

## Controls

Press **H** in the window to see the controls at any time. This table is that list, word for word (a test keeps the two
the same):

<!-- controls:begin -->
| Key | What it does |
|---|---|
| WASD | move |
| mouse | look (arrows too) |
| Shift | go four times faster |
| wheel PgUp PgDn | slower / faster |
| - = | shorter / longer view |
| , . | mouse sensitivity |
| 9 0 | field of view |
| I Z | invert mouse / zoom |
| Space | jump (flying: up) |
| F | fly / land |
| E Q Ctrl | fly up / down |
| 1-4 [ ] | time of day |
| R | to start (again: undo) |
| N | start screen |
| P B | screenshot / bookmark |
| / K | streets / bookmarks |
| M | map (Shift: large map) |
| Tab | status panel on / off |
| Backspace | reset (again to undo) |
| G T | places / guided walk |
| H | hide this help |
| Esc | free mouse (2x: quit) |
| Pad sticks | move / look |
| Pad A Y X | jump / fly / places |
| Pad Start Back | help / large map |
<!-- controls:end -->

What the keys do in more detail:

| Key | |
|---|---|
| WASD | On foot you stop at walls; in the air you move the way you look. |
| Shift | Four times as fast flying (80 m/s at the default speed of 20); about three and a half times walking (5 m/s). |
| Mouse wheel, Page Up, Page Down | Set your speed: 5 to 800 m/s flying, 0.7 to 14 m/s on foot. |
| `-` and `=` | Shorten or lengthen the view: 200 to 1,500 m of detailed tiles in steps of 100, 700 m by default. |
| `,` and `.` | Mouse sensitivity. |
| 9 and 0 | Field of view, 40 to 110 degrees. |
| F | Fly, or land on the ground outside any building. Flying is limited to 400 m above the ground. |
| R | Back to where you started. R again straight away goes back to where you were. |
| 1, 2, 3, 4 | Jump to dawn, noon, dusk or night. Hold `[` or `]` to move the time of day on or back. |
| P | Save a screenshot as `ponderosa-000.png` (then 001, ...) in the folder the program was started from. |
| B | Save this spot as a bookmark (up to 20, named Bookmark 1, 2, ...). They are listed on the start screen. |
| / | Find a street without going back to the start screen (when the tiles carry street names). Type part of a name; Up and Down choose among the first six matches, Enter or a click goes to the middle of that street, facing along it, Esc closes. |
| K | Bookmarks: the first row, or S, saves this spot as B does; Up and Down choose, Enter or a click goes to a bookmark, X or Delete removes it, and U (or the Undo row that appears) puts the last one removed back until the panel closes. Esc or K closes. |
| M | Show or hide the minimap in the corner (remembered). |
| Shift+M, or a click on the minimap | Open the map large. Drag it or use the arrow keys to move it; the wheel, `=` and `-` zoom (`0` puts it back); a click on a spot, a click on a landmark's name, or its number key (1 to 9) takes you there, on foot and facing as you were. Esc or M closes it. |
| G | Places: the same numbered list of landmarks as the start screen. A number key (1 to 9, 0 for the tenth), a click, Enter or Space takes you to the one chosen; the arrow keys choose, T starts the guided walk, Esc or G closes. |
| N | The start screen again, without reloading the city: the street search (`/`), the landmarks, your bookmarks and the map. The first row, Continue, keeps you where you stood, facing as you were; settings and bookmarks are kept. Esc there quits. |
| T | Guided walk: visits every landmark, nearest first from where you stand, then each next-nearest. The panel says how far the next one is and which way ("Next: Library Park, 240 m ahead-left"); within 25 m it counts as reached and shows its name. T again skips to the next, Shift+T stops. Works on foot and flying. |
| Tab | Hide the status panel (speed, height, view, facing, clock, tiles loaded, frame rate). |
| Backspace | Put every setting back to its default. Press it again straight away to undo. |
| Esc | Free the mouse. A click takes it back, and Esc again quits. |

### Game controller

A game controller works as well as the keyboard and mouse (any one SDL3 knows as a gamepad: Xbox, PlayStation, Switch Pro and
the like). Plugging one in or out is noticed at once, and the status line says "Controller connected: NAME" for a moment. A
button does what its key does, so each rule is the same as above.

| Controller | What it does |
|---|---|
| Left stick | Walk and strafe: a half push is a slower walk, and a small wobble inside the dead zone does nothing |
| Right stick | Look (the mouse sensitivity and invert settings apply) |
| Left trigger, right trigger or left stick click | Run (Shift) |
| A | Jump. In the air, A climbs |
| Y | Fly, or land (F) |
| Right and left bumper | Climb and descend while flying |
| D-pad up and down | Faster and slower (Page Up, Page Down) |
| X | List the landmarks (G) |
| Start | Show or hide the controls (H) |
| Back (View) | Open the large map (Shift+M); Back or B closes it. On the map the d-pad pans and the bumpers zoom. |
| D-pad or left stick, A, B | In a list (the start screen, Places, street search results, bookmarks): move, choose, and back out. B closes Places and the street search; on the start screen X opens the street search. |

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
./build/app/ponderosa --headless --bench 120 --bench-walk --upload-budget 2    # frame stats while a walk streams tiles
./build/app/ponderosa --headless --hud --minimap --screenshot out.png          # the panel and corner map drawn on the frame
./build/app/ponderosa --headless --places --screenshot out.png                 # the Places panel (--guided starts the guided walk)
./build/app/ponderosa --headless --start-screen --start-pick 3 --screenshot out.png   # the start screen
./build/app/ponderosa --headless --big-map --width 800 --height 600 --screenshot out.png   # the large map; --help-panel draws the help
```

The size of the text and panels follows the window: 16 pixel text at 720 lines, smaller in a small window (so the help,
the lists and the map fit a 640x360 window) and larger on a big or high-resolution screen (twice as large at 4K), between
0.75 and 2 times. To choose a size, set `ui_scale 1.5` in the settings file (0.75 to 2; `ui_scale 0`, the default, follows
the window) or pass `--ui-scale 1.5` for one run. Panels that cannot share a small window give way: the minimap and the
status panel hide while the help is open, and a message wraps instead of running under the minimap.

`--pass-east` and `--pass-north` move straight through everything and fail if no tile unloaded. `--bench N` turns once
round over N frames and prints the mean, median, 95th percentile and worst frame time with the draw calls and tile
loads; `--bench-walk` walks ahead meanwhile, and `--upload-budget MS` sets how many milliseconds of a tile's upload one
frame may spend (2 by default; 0 uploads a whole tile at once). So that no single step is long, a tile's ground goes up
in up to `--terrain-bands N` pieces (6 by default; a longer view, which holds more tiles, cuts them in fewer, so that all fit in the
engine's 256 meshes: 6 up to a view of 800 m, 3 at 1200 m, 1 at 1500 m) and a building mesh of more than `--mesh-chunk T` triangles (8000 by default; 0 for
none) in pieces, one piece a step. `ponderosa --help` lists every option.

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

- Tiles are read and decoded on a worker thread, but each is uploaded to the graphics card on the main thread, a few
  milliseconds a frame and at most one tile at a time, so a heavy tile still shows as a short hitch.
- There is no level of detail for buildings and ground: a distant tile costs what a near one does. Only trees thin out with distance.
- Colorado spans UTM zones 12 and 13. One zone stretched across the state will need checking before the state stage.
- Multipolygon holes in buildings are ignored.
- Water is only a colour, and you can walk on it.
- Eye height follows bare-earth elevation, and bridges are not modelled.
