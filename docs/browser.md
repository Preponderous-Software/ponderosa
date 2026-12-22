# Ponderosa in the browser

The Strata engine (WebGL 2 backend and web kit) and streetkit's streaming of tile format v2, in a page with a canvas,
keyboard and mouse look, touch controls for phones, and a status panel. It plays the small test-area tile set that
`ponderosa build` makes (`build/tiles`), or, built locally, the whole Fort Collins city (see "The city" below), as levels
of detail: the whole city from the air, the street you stand on in full.

## Build and run locally

```sh
export EMSDK=/root/emsdk EM_CONFIG=/root/emsdk/.emscripten EMSDK_PYTHON=$(uv python find)
export PATH=$EMSDK/upstream/emscripten:$PATH        # emsdk 6.0.11, Strata's pin
uv run ponderosa build                              # the test-area tiles (format v1)
uv run --extra zstd python tools/build_v2.py build/tiles build/tiles-v2 --streets data/test-streets.txt   # format v2
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web -j4                         # ponderosa.js + ponderosa.wasm
python3 tools/build_site.py build-web build/tiles-v2 web-site
python3 -m http.server 8080 --directory web-site
```

`ponderosa build` still writes format v1 (one level of 500 m tiles); `tools/build_v2.py` turns that into streetkit's
format v2 (see streetkit's `docs/TILES-v2.md`): a pyramid of levels of detail, every file zstd-compressed and named by its
hash (`t/`, `m/`, `w/`, `manifest2.txt`), plus the three small side files the page reads (`map.txt`, `overview.bin`,
`start-landmarks.csv`). `tools/build_site.py` copies that set as it is (no gzip over zstd), gzips the side files, copies the
page and the web kit, and refuses a site that contains a source map or a build machine's path. v1 is kept as the build
format only, because the desktop viewer still reads it and the v2 writer starts from it; the browser reads v2 only.
`node web/smoke/smoke.cjs "http://127.0.0.1:8080/?quality=0&reach=250" out` plays it in
headless Chromium (after `npm ci` in `web/smoke`): first frame, W to walk, a mouse drag to turn, F and E to fly, R to
return, G for Places (the landmark list and travelling to one), T for the guided walk (start, skip, Shift+T to stop),
bookmarks (save under a name or with B, go back on foot or in the air, delete, undo, and that they are kept in the browser),
the last spot kept and offered as Continue on the next visit, and a shared link (made, followed, a bad one refused),
the time-of-day keys, the settings and their persistence, and the status panel's text. Add `--phone`
for an iPhone 13 profile with real touch events: the stick, a second finger looking, Jump, Fly and the climb arrows,
and that the controls fit at four phone sizes. The `Browser build` workflow runs the same steps on pull requests; it deploys
nothing.

## Layout

| Part | File |
| --- | --- |
| Engine entry (the `pon_*` exports) | `app/web_main.cpp`, built only under `EMSCRIPTEN` (`ponderosa-web` in `CMakeLists.txt`) |
| Page, input, downloads | `web/index.html`, `web/page.js` |
| Format v2 set | `tools/build_v2.py` |
| Site assembly | `tools/build_site.py` |
| Smoke test | `web/smoke/smoke.cjs` |

The browser has its own small entry point, so the desktop `app/main.cpp` and it do not share a `#ifdef` maze. Shared
behaviour lives in streetkit (walker, streams, sources, signs). The desktop viewer still streams format v1 (see "Not in
this build").

## Tiles on demand (the city)

streetkit's `StreamV2` draws what a `planLod` says the camera needs: the top tile of the pyramid first (the whole city,
about 130 KB of zstd), then finer tiles as the camera comes near, a coarse tile staying drawn until its four children are
in, so there are no holes. Each frame it fetches the subtree manifests and tiles the plan asks for through a `TileSource`,
uploads one mesh at a time inside a time budget (3 ms here), and drops what the cut no longer needs. The walker's ground
height comes from the finest tile loaded under it, and its walls from the level 0 tiles.

The browser's source is streetkit's `HttpTileSource` over `EmscriptenFetchTransport`, which hands each request to the
page's own `fetch`, so the browser's HTTP cache keeps the files (they are named by their hash and never change). That is
less code than the page doing the downloads, as v1 did, and still needs no asyncify or threads: a request answers
`Pending` until it is in.

1. `pon_start` creates the game; on the next frames `loadSet` asks for `manifest2.txt` (a few hundred bytes) and then the
   world file (streets, signs, start), and starts the stream when both are in.
2. The page reads `map.txt.gz` itself, for the minimap and the large map, and hands the engine its `tile` lines
   (`pon_set_coverage`): which places have map under them, for Places, street search and travel.
3. Until the first frame is shown the stream asks for the nearest tiles first (`LoadOrder::NearestFirst`): the start's own
   street arrives in full, and the coarse ancestors whose children all arrive first are never fetched. The far view has
   holes meanwhile, which the loading screen hides; from the first frame on the order is coarsest first, which never leaves a hole.
4. Each frame `pon_step` tells the stream the camera and the lens; the stream does the rest. If the root manifest or the
   world file cannot be had, the page says "The map did not download."

The page's view distance (`?reach=` and the settings panel) is the detail the stream refines to: 400 m is streetkit's
default 16 px screen-space error, and a larger distance refines further (`setSseThreshold`, live). Every frame the
page also tells the stream where the camera looks (`setLook`), so tiles out of sight stay coarse.

## The map

`M` shows or hides a minimap in the corner (kept in the browser): the land 3 km around the player, north up, with the
landmarks and an arrow for the way the player faces. `Shift+M`, or a click or tap on it, opens the large map over the
game: the whole area, with the landmarks as pins. Scroll or pinch to zoom, drag to move (the arrow keys, `=` and `-`, and
`0` for the whole area do the same), and a click or tap goes there, or to a landmark's pin (its number key 1 to 9 as well).
Esc or `M`, or Close map, goes back. The land is `overview.bin` (the same file the engine draws the far terrain from, read by
the page) under the manifest's roads; a site without an overview shows the tiles and any roads. The Map button does the
same on a phone, where the minimap sits under the status box on a narrow screen and the zoom buttons are on the large map.

## The city

The same path plays the full city: a visit downloads the top tile and the tiles under the view, never the city. The city
site is built from the tiles `ponderosa build` writes for Fort Collins (`build/fort-collins`, read only) and served locally:

```sh
uv run --extra zstd python tools/build_v2.py build/fort-collins build/fort-collins-v2    # 10 levels, about 450 MB
python3 tools/build_site.py build-web build/fort-collins-v2 city-site
python3 -m http.server 8080 --directory city-site
node web/smoke/smoke.cjs "http://127.0.0.1:8080/?quality=0&reach=250" out --city   # add --phone for the iPhone profile
```

What the city site has beyond the test area:

- **Levels of detail.** Level 0 is the 500 m tile; each level above is twice as wide with the same bytes per tile
  (terrain every other sample, boxes for far buildings, no windows, fewer trees). From the air the whole city is in view,
  and the far plane is 9 km.
- **Overview.** `overview.bin` (5 MB, packed as `overview.bin.gz`) is no longer the engine's far terrain (the top tiles are);
  the page fetches it once, after the first frame, and colours the minimap and the large map with it.
- **Street names and search.** The world file carries 3,197 named streets, so the page shows the street underfoot, and
  the Controls panel has a street search (type "mountain", click a match).
- **Places** from the tile set's own `start-landmarks.csv`, and the guided walk.
- **Start:** Old Town, on Mountain Ave facing along it (the world file's start). Places and street search travel anywhere.
- **Memory.** The stream holds the cut it draws plus a few tiles of margin, and keeps to Strata's 256 meshes by merging
  the farthest tiles into coarser ones (`mesh_budget.h`). The status box shows what is resident.
- **Smoke `--city`** checks that the first view downloads a few MB and requests only the tiles it needs, that the overview
  arrives, street search, and a fast flight over 2.5 km (`CITY_METRES`, and `CITY_SECONDS` as its time limit): tiles are
  requested on demand only, resident tiles and meshes stay under the caps, and the wasm heap stays bounded.
  The city does not fit in CI (about 450 MB), so CI keeps to the small set and `--city` runs locally.

Measured on a local server in headless Chromium with a software renderer (`?quality=0&reach=250`, 960 x 540): the first view of
the city (the start on foot) is 23 tiles, 33 requests and 11.4 MB of tiles and subtrees (13.3 MB with the page's side files)
and is on screen after 34 to 84 s (software GL on a shared core: the downloads are a small part); a 2.5 km flight over the
city fetches 74 tiles (25.2 MB), holds at most 31 tiles and 144 meshes, and the wasm heap stays at 96 MB. The test
area is on screen after 2.5 s. Headless software rendering runs at about 1 frame a second, so frame rates are not
comparable with a GPU.

Hosting is a separate decision: the site is about 450 MB of static files. Serve `t/`, `m/` and `w/` with
`Cache-Control: public, max-age=31536000, immutable` and `manifest2.txt` with `max-age=60`, and do not compress them again
(streetkit's `docs/TILES-v2.md`, Serving). A rebuild uploads only the files whose names are new, then `manifest2.txt`.
Nothing here deploys or uploads the site.

## Page features

- **Start:** the map's start point can be inside a building, so the walk begins 20 m down the nearest street, facing
  along it (`startAlongStreet`, unit-tested). That needs street names in the manifest: `data/test-streets.txt` is the
  public street data for the small test area, appended by `build_site.py --streets`.
- **Phones:** a stick (the rim runs), drag anywhere else to look, Jump, Fly with climb and descend arrows; the drawing
  buffer is capped at 1.5x on a touch screen.
- **Keys:** W A S D move (Shift runs), Space jumps, F flies with E up and Q down, R returns to the start, Tab hides the
  status box, H (or `/`) opens the Controls panel and Esc closes it. Dragging with the mouse looks around.
- **Places (G) and the guided walk (T):** G lists the landmarks from `tiles/start-landmarks.csv` (a number key, 1 to 9 and
  0 for the tenth, or a click, travels to one); T starts the guided walk (nearest landmark first), T again skips to the
  next one, Shift+T stops it. A site without the landmarks file has neither. The same list and buttons are in the Controls panel.
- **Time of day:** 1 to 4 (Dawn, Noon, Dusk, Night), `[` and `]` for half an hour, and buttons in the Controls panel (H). Dusk (20:15): the lamps coming on, with an ambient lift so the ground is not black
  for an hour. Lamps and lit windows come on at night (streetkit's `NightView`, with `StreamV2`'s night meshes for the nearest tiles), and a checkbox in the panel turns the lamps off.
- **Settings** (view distance, look sensitivity, invert, lamps, status box, panel) are kept in the browser's
  `localStorage`; the view distance is 100 to 1,200 m (400 m by default), changed in steps of 50 in the panel.
  `?reach=` overrides it for one visit.
- **When the map does not download:** if the root manifest, the world file or `map.txt.gz` cannot be had, the page says
  "The map did not download." and links to the project instead of showing an empty view. A tile that fails is asked for
  again after 120, 240 and 480 frames (2, 4 and 8 s at 60 fps), then given up on (`failed` in the status). A browser without `DecompressionStream`
  (Safari before 16.4), which the side files need, gets "This browser is too old to open the map."

## Not in this build

- **The desktop viewer** (`app/main.cpp`) reads format v1 through streetkit's `Stream`. Moving it to `StreamV2` means
  replacing its overview start screen, lamps and benchmark paths together with the stream, and is not done.
## Bookmarks

The Bookmarks section of the Controls panel (and **B**, which saves without opening it) keeps up to 20 spots in this browser's
`localStorage` (`ponderosa.bookmarks`): a name of at most 40 characters (the street, or `Spot N`, when none is typed), where, which
way, how high, and whether the player was flying. A click goes back there through `pon_travel`, which sets the player down on the
ground once that tile has arrived. The x at the end of a row deletes it and an Undo row takes its place until the panel closes or
another is saved. They are not shared between browsers or with the desktop viewer.

## Carrying on, and sharing a spot

The last spot is kept in this browser (`ponderosa.spot`, every five seconds while the player moves, and when the page is hidden
or closed). A later visit that finds the player at the start, with that spot elsewhere, opens the Controls panel with a
**Continue where you left off** button; walking off instead declines it. **L**, or Share this spot in the panel, makes a link
(`?e=..&n=..&y=..&p=..&h=..&m=..`: east, north, heading, pitch, height, and 0 on foot or 2 flying) and copies it, or shows it to copy
where the browser forbids that. A link is made only on request, nothing about it is kept, and only numbers in range are read
back: opening one goes to that spot in place of Continue, and a link that cannot be read says so and starts at the usual start.

![The Controls panel with two bookmarks, one just deleted and its Undo row showing](images/browser-bookmarks.png)
