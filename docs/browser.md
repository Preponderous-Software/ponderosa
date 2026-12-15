# Ponderosa in the browser

A first browser build: the same Strata engine (WebGL 2 backend and web kit) and streetkit stream as the desktop
viewer, in a page with a canvas, keyboard and mouse look, touch controls for phones, and a status panel. It plays the small test-area tile
set that `ponderosa build` makes (`build/tiles`), not the Fort Collins city.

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

For the full city (889 tiles, 1.1 GB raw) the same path works unchanged: only tiles near the player are requested, so
no page ever downloads the city. What changes is hosting and size, which are decisions for later:

- `build_site.py` gzips every tile (about a third of the raw size, so roughly 400 MB for the city): a static host or
  object store with that much room is needed, and `tiles/manifest.txt` (tile list and hashes) is fetched first.
- A tile is about 0.8 MB gzipped on average (the test area: 16 tiles, 13 MB), which is heavy on a phone. A smaller browser tile (coarser terrain, no lidar detail) or
  HTTP range requests into one packed archive with an index are the two ways to cut it; either is a change to the
  tile writer, not to the page's flow.
- The overview (far terrain and the start map, `overview.bin`) is not loaded in the browser yet. It would be fetched
  once at start and passed to `Stream::showOverview`.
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

The corner and large maps, the start screen, street search and bookmarks are desktop-only for now. Old Town
Walk's `web/page.js` has working versions of most of them on the same engine calls, and is the model for adding them.
