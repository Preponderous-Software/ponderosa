# Ponderosa in the browser

A first browser build: the same Strata engine (WebGL 2 backend and web kit) and streetkit stream as the desktop
viewer, in a page with a canvas, keyboard and mouse look, touch controls for phones, and a status panel. It plays the small test-area tile
set that `ponderosa build` makes (`build/tiles`), or, built locally, the whole Fort Collins city (see "The city" below).

## Build and run locally

```sh
export EMSDK=/root/emsdk EM_CONFIG=/root/emsdk/.emscripten EMSDK_PYTHON=$(uv python find)
export PATH=$EMSDK/upstream/emscripten:$PATH        # emsdk 6.0.11, Strata's pin
uv run ponderosa build                              # the test-area tiles
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web -j4                         # ponderosa.js + ponderosa.wasm
python3 tools/build_site.py build-web build/tiles web-site --streets data/test-streets.txt
python3 -m http.server 8080 --directory web-site
```

`tools/build_site.py` gzips each tile, copies the page and the web kit, and refuses a site that contains a source map
or a build machine's path. `node web/smoke/smoke.cjs "http://127.0.0.1:8080/?quality=0&reach=250" out` plays it in
headless Chromium (after `npm ci` in `web/smoke`): first frame, W to walk, a mouse drag to turn, F and E to fly, R to
return, G for Places (the landmark list and travelling to one), T for the guided walk (start, skip, Shift+T to stop),
bookmarks (save under a name or with B, go back on foot or in the air, delete, undo, and that they are kept in the browser),
the last spot kept and offered as Continue on the next visit, and a shared link (made, followed, a bad one refused),
the time-of-day keys and lamps, the settings and their persistence, and the status panel's text. Add `--phone`
for an iPhone 13 profile with real touch events: the stick, a second finger looking, Jump, Fly and the climb arrows,
and that the controls fit at four phone sizes. The `Browser build` workflow runs the same steps on pull requests; it deploys
nothing.

## Layout

| Part | File |
| --- | --- |
| Engine entry (the `pon_*` exports) | `app/web_main.cpp`, built only under `EMSCRIPTEN` (`ponderosa-web` in `CMakeLists.txt`) |
| Page, input, downloads | `web/index.html`, `web/page.js` |
| Site assembly | `tools/build_site.py` |
| Smoke test | `web/smoke/smoke.cjs` |

The desktop `app/main.cpp` is untouched: the browser has its own small entry point, so the two do not share a
`#ifdef` maze. Shared behaviour lives in streetkit (walker, stream, signs).

## Tiles on demand (the city)

streetkit's `Stream` does not read files itself. It is given a `TileSource`, a function from a tile key to
`Ready`, `Pending` or `Failed`, and calls it for every tile inside the load radius each `update`. The desktop viewer's
source reads `<dir>/<ix>_<iy>.tile`. A `Pending` answer is already a first-class result: the stream goes on drawing
what it has and asks again next frame.

The browser build uses exactly that, so on-demand fetching already exists and is what the page does today:

1. `fetchTile` in `web_main.cpp` returns `Ready` if the page has handed the tile over, otherwise it calls
   `Module.onTileWanted(ix, iy)` once (an `EM_JS` hop) and returns `Pending`.
2. `page.js` queues the request and `fetch`es `tiles/<ix>_<iy>.tile.gz` (three at a time, retries with back-off),
   gunzips it with `DecompressionStream`, copies the bytes into the wasm heap and calls `pon_tile`.
3. `pon_tile` parses the tile into a `Tile` held in a map; the next `fetchTile` for that key returns it `Ready`.

No Emscripten `fetch` API, asyncify or threads are needed, because the network work stays in JavaScript and the C++
side never blocks. The browser's HTTP cache serves tiles a second time (and after a lost graphics context).

## The map

`M` shows or hides a minimap in the corner (kept in the browser): the land 3 km around the player, north up, with the
landmarks and an arrow for the way the player faces. `Shift+M`, or a click or tap on it, opens the large map over the
game: the whole area, with the landmarks as pins. Scroll or pinch to zoom, drag to move (the arrow keys, `=` and `-`, and
`0` for the whole area do the same), and a click or tap goes there, or to a landmark's pin (its number key 1 to 9 as well).
Esc or `M`, or Close map, goes back. The land is `overview.bin` (the same file the engine draws the far terrain from, read by
the page) under the manifest's roads; a site without an overview shows the tiles and any roads. The Map button does the
same on a phone, where the minimap sits under the status box on a narrow screen and the zoom buttons are on the large map.

## The city

The same path plays the full city: only tiles near the player are requested, so no visit downloads the city. The city
site is built from the tiles `ponderosa build` writes for Fort Collins (`build/fort-collins`, read only) and served locally:

```sh
python3 tools/build_site.py build-web build/fort-collins city-site      # no --streets: the manifest has its own
python3 -m http.server 8080 --directory city-site
node web/smoke/smoke.cjs "http://127.0.0.1:8080/?quality=0&reach=250" out --city   # add --phone for the iPhone profile
```

What the city site has beyond the test area:

- **Overview.** The manifest names `overview.bin` (5 MB, packed as `overview.bin.gz`). The page fetches it once, after
  the first tiles, and hands it to `Stream::showOverview`: terrain beyond the loaded tiles, and flight over it.
- **Street names and search.** The city manifest carries 3,197 named streets, so the page shows the street underfoot, and
  the Controls panel has a street search (type "mountain", click a match) as the desktop's start screen does.
- **Places** from the tile set's own `start-landmarks.csv`, and the guided walk.
- **Start:** Old Town, on Mountain Ave facing along it (the manifest's start). Places and street search travel anywhere.
- **Memory.** A tile that is queued in the page but out of reach by the time its turn comes is not downloaded
  (`pon_tile_wanted`), and a tile downloaded after the player left it is dropped, so a fast flight does not pile up
  tiles nothing will draw. The stream unloads tiles beyond the view distance plus 200 m, and streetkit caps resident
  tiles so Strata's 256-mesh limit holds. The view distance starts at 400 m on a computer and 250 m on a touch screen
  (`?reach=` and the settings change it). The status box shows what is resident.
- **Smoke `--city`** checks that the first frame needs only the tiles around the start, that the overview arrives, street search,
  and a fast flight over 2.5 km (`CITY_METRES`, and `CITY_SECONDS` as its time limit) that streams tiles in and out: tiles are requested on demand only
  (a quarter of the city at most), resident tiles and meshes stay under the caps, and the wasm heap stays bounded.
  The city does not fit in CI (about 400 MB gzipped), so CI keeps to the small set and `--city` runs locally.

Hosting is a separate decision: the site is about 400 MB of static files, each tile 0.4 MB gzipped on average. A tile can
be large for a phone on a mobile connection; coarser browser tiles or range requests into one packed archive (a change to
the tile writer) would cut it. Nothing here deploys or uploads the site.

- `build_site.py` gzips every tile (about a third of the raw size) and `tiles/manifest.txt` (tile list, hashes, streets) is fetched first;
  it is 1.5 MB, so the host should compress it.
- The load radius is what bounds the memory: `?reach=<metres>` sets it, and Strata's `?quality=` sets the tier.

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
- **Time of day:** 1 to 4 (Dawn, Noon, Dusk, Night), `[` and `]` for half an hour, and buttons in the Controls panel (H)
  for an hour. Lamps light at night through streetkit's `NightView`, and a checkbox in the panel turns them off.
- **Settings** (view distance, look sensitivity, invert, lamps, status box, panel) are kept in the browser's
  `localStorage`; the view distance is 100 to 1,200 m (400 m by default), changed in steps of 50 in the panel.
  `?reach=` overrides it for one visit.
- **When a tile does not download:** each tile is tried three times, then again after 5 s, 10 s, 20 s ... up to a minute,
  with the note "Part of the map did not download. Trying again." If the map cannot be fetched at all before the first
  frame (the first tiles still failing after a few rounds), the page says "The map did not download." and links to the project instead of showing an empty view.
  A browser without `DecompressionStream` (Safari before 16.4) gets "This browser is too old to open the map."

## Not in this build

The corner and large maps and the start screen are desktop-only for now (street search and bookmarks are in the Controls panel). Old Town
Walk's `web/page.js` has working versions of them on the same engine calls, and is the model for adding them.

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
