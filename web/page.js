/* Ponderosa's page: boots the engine behind Strata's loading shell, downloads the map tiles the engine asks for
   (one gzipped file each, on demand, so a city is never fetched whole), and feeds it keys and mouse movement. */
(() => {
  "use strict";
  const MOUSE_DEG = 0.15, TOUCH_DEG = 0.3, KEY_DEG = 90, MAX_MOUSE_STEP = 300, CONCURRENT = 3, RETRIES = 3, RETRY_MS = 5000, STARTUP_ROUNDS = 2;
  const $ = (id) => document.getElementById(id);
  const canvas = $("view"), statusEl = $("status"), noteEl = $("note");
  const search = new URLSearchParams(location.search);
  const coarse = matchMedia("(pointer: coarse)").matches || search.get("touch") === "1";
  const clamp = (v, [low, high]) => Math.min(high, Math.max(low, v));

  /* ---------------------------------------------------------- settings, kept in this browser */
  const VIEW = [100, 1200], VIEW_STEP = 50, SENSE = [0.03, 0.6], NOTCH = 1.25, STORE = "ponderosa.settings";
  // A phone holds fewer tiles in memory and draws them on a weaker GPU, so its view starts shorter than a computer's.
  const settings = {view: coarse ? 250 : 400, sensitivity: MOUSE_DEG, invert: false, hud: true, panel: false, lamps: true,
    map: !coarse || Math.min(innerWidth, innerHeight) >= 360};  // the smallest phones start with the view to themselves
  try {
    const saved = JSON.parse(localStorage.getItem(STORE) || "{}");
    const num = (v, fallback) => (typeof v === "number" && isFinite(v) ? v : fallback);
    settings.view = clamp(num(saved.view, settings.view), VIEW);
    settings.sensitivity = clamp(num(saved.sensitivity, settings.sensitivity), SENSE);
    for (const key of ["invert", "hud", "panel", "lamps", "map"]) if (typeof saved[key] === "boolean") settings[key] = saved[key];
  } catch (_) { /* no storage, or a damaged value: the defaults */ }
  function save() { try { localStorage.setItem(STORE, JSON.stringify(settings)); } catch (_) { /* private window */ } }
  // ?reach=<metres> overrides the saved view distance for this visit only.
  const reachParam = parseFloat(search.get("reach")) || 0;
  let radius = reachParam ? clamp(reachParam, VIEW) : settings.view;

  let mod = null, kit = null, shown = false, failed = false, tilesIn = 0, skipped = 0, hasStreets = false, downloading = 0, noteUntil = 0;
  const queue = [], held = new Set(), missing = new Map();
  let dyaw = 0, dpitch = 0, flying = false;
  const move = {ahead: 0, right: 0, run: false}, lift = {up: false, down: false};
  // The walk's midsummer afternoon, in Mountain Daylight Time (UTC-6): seconds since 1970.
  let sunTime = Date.UTC(2026, 6, 15, 21, 0) / 1000, latitude = 40.5877;
  const TIMES = [{name: "Dawn", minutes: 5 * 60 + 45}, {name: "Noon", minutes: 12 * 60}, {name: "Dusk", minutes: 20 * 60 + 15}, {name: "Night", minutes: 23 * 60}];

  /* ---------------------------------------------------------- tiles */
  async function unpack(buffer) {
    const b = new Uint8Array(buffer);
    if (b.length < 2 || b[0] !== 0x1f || b[1] !== 0x8b) return b;  // something on the way already unpacked it
    const stream = new Blob([b]).stream().pipeThrough(new DecompressionStream("gzip"));
    return new Uint8Array(await new Response(stream).arrayBuffer());
  }

  async function download(ix, iy) {
    for (let attempt = 0; attempt < RETRIES; attempt++) {
      try {
        const r = await fetch(`tiles/${ix}_${iy}.tile.gz`);
        if (!r.ok) throw new Error("HTTP " + r.status);
        const bytes = await unpack(await r.arrayBuffer());
        const at = mod._malloc(bytes.length);
        mod.HEAPU8.set(bytes, at);
        const ok = mod._pon_tile(ix, iy, at, bytes.length);
        mod._free(at);
        if (ok) { tilesIn++; return true; }
      } catch (e) {
        console.warn(`tile ${ix} ${iy}: ${e.message}`);
      }
      await new Promise((resolve) => setTimeout(resolve, 400 * (attempt + 1)));
    }
    return false;
  }

  function pump() {
    while (downloading < CONCURRENT && queue.length) {
      const [ix, iy] = queue.shift();
      if (!mod._pon_tile_wanted(ix, iy)) { skipped++; continue; }  // the player has moved on while it waited: never download it
      downloading++;
      download(ix, iy).then((ok) => { if (!ok) retryLater(ix, iy); }).finally(() => { downloading--; });
    }
  }

  // A tile that never arrives is an invisible wall, so keep asking, less often the longer it goes on.
  function retryLater(ix, iy) {
    const key = `${ix}_${iy}`, tries = missing.get(key) || 0;
    missing.set(key, tries + 1);
    if (!shown && tries >= STARTUP_ROUNDS) {
      if (!failed) { failed = true; StrataLoader.fallback("network", "The map did not download."); }
      return;
    }
    note("Part of the map did not download. Trying again.");
    setTimeout(() => { queue.push([ix, iy]); pump(); }, Math.min(RETRY_MS * 2 ** tries, 60000));
  }

  /* ---------------------------------------------------------- input */
  function note(text) {
    noteEl.textContent = text;
    noteEl.style.display = "block";
    noteUntil = performance.now() + 3000;
  }
  const keyed = (plus, minus) => (held.has(plus) ? 1 : 0) - (held.has(minus) ? 1 : 0);
  const locked = () => document.pointerLockElement === canvas;
  const touching = () => document.body.classList.contains("touch");
  const useTouch = () => document.body.classList.add("touch");
  const clockMinutes = () => ((Math.round(sunTime / 60) - 360) % 1440 + 1440) % 1440;
  const clockTime = () => `${String(Math.floor(clockMinutes() / 60)).padStart(2, "0")}:${String(clockMinutes() % 60).padStart(2, "0")}`;

  function shiftSun(hours) {
    sunTime += hours * 3600;
    if (kit) kit.setSun(sunTime, latitude, -105.08);
    $("clock").textContent = clockTime();
  }
  function setTimeOfDay(index) {
    const {name, minutes} = TIMES[index];
    shiftSun((minutes - clockMinutes()) / 60);
    note(`${name}, ${clockTime()}`);
  }
  function setFlying(on) {
    flying = !!on;
    document.body.classList.toggle("flying", flying);
    $("flyBtn").setAttribute("aria-pressed", String(flying));
  }
  function toggleFly() {
    if (!mod) return;
    setFlying(mod._pon_toggle_fly());
    note(flying ? (touching() ? "Flying: the arrows climb and descend, Fly lands" : "Flying: E climbs, Q descends, F lands") : "Walking");
  }
  function goToStart() { if (mod) { mod._pon_go_to_start(); setFlying(false); note("Back at the start"); } }

  /* ---------------------------------------------------------- places and the guided walk (the logic is in places_walk.h) */
  let places = [], placesMode = false, walkOn = false;
  const callText = (fn, ...args) => mod.UTF8ToString(fn(...args));
  function buildPlaces(csv, epsg) {
    const at = mod.stringToNewUTF8(csv);
    const n = mod._pon_set_landmarks(at, epsg);
    mod._free(at);
    places = n ? JSON.parse(callText(mod._pon_places)) : [];
    const list = $("placeList");
    list.textContent = "";
    places.forEach((p, i) => {
      const li = document.createElement("li"), b = document.createElement("button");
      const num = document.createElement("span"), name = document.createElement("span"), kind = document.createElement("span");
      num.className = "n"; num.textContent = i < 10 ? String((i + 1) % 10) : "";
      name.textContent = p.name;
      kind.className = "kind"; kind.textContent = p.kind;
      b.append(num, name, kind);
      b.addEventListener("click", () => goToPlace(i));
      li.append(b);
      list.append(li);
    });
    $("placesSection").classList.toggle("has", places.length > 0);
    // The large map's legend: the same numbers as the pins. A click goes (a finger picks first).
    const legend = $("mapLegend");
    legend.textContent = "";
    places.forEach((p, i) => {
      const li = document.createElement("li"), b = document.createElement("button");
      const num = document.createElement("span"), name = document.createElement("span");
      num.className = "n"; num.textContent = String(i + 1);
      name.textContent = p.name;
      b.append(num, name);
      b.addEventListener("pointerenter", (e) => { if (e.pointerType === "mouse") { hover = i; drawMap(false); } });
      b.addEventListener("pointerleave", (e) => { if (e.pointerType === "mouse" && hover === i) { hover = -1; drawMap(false); } });
      b.addEventListener("click", (e) => { pick(i); if (e.pointerType !== "touch" && e.pointerType !== "pen") goToPicked(); });
      li.append(b);
      legend.append(li);
    });
    legend.hidden = !places.length;
  }
  function goToPlace(i) {
    if (!mod || i < 0 || i >= places.length) return;
    note(callText(mod._pon_go_to_place, i));
    placesMode = false;
    setPanel(false);
    canvas.focus();
  }
  function togglePlaces() {
    if (!places.length) { note("There are no landmarks on this map"); return; }
    if (placesMode) { placesMode = false; setPanel(false); return; }
    placesMode = true;
    setPanel(true);
    $("placeList").firstChild.firstChild.scrollIntoView({block: "nearest"});
  }
  // Street search: the streets whose names hold every word typed, and a click goes to one. Needs the street names in the manifest.
  let searchTimer = 0;
  function searchStreets() {
    const list = $("streetList"), query = $("streetSearch").value.trim();
    list.textContent = "";
    if (!mod || !query) return;
    const at = mod.stringToNewUTF8(query);
    const names = JSON.parse(callText(mod._pon_search_streets, at));
    mod._free(at);
    names.forEach((name, k) => {
      const li = document.createElement("li"), b = document.createElement("button");
      b.textContent = name;
      b.addEventListener("click", () => {
        note(callText(mod._pon_go_to_street, k));
        setPanel(false);
        canvas.focus();
      });
      li.append(b);
      list.append(li);
    });
    if (!names.length) { const li = document.createElement("li"); li.className = "none"; li.textContent = "No street matches"; list.append(li); }
  }
  /* ---------------------------------------------------------- bookmarks */
  // Spots the player has named, kept in this browser only: where, which way, how high and whether flying, each believed
  // only in its range, with a name of at most 40 characters. Up to 20, so the list stays short enough to scan on a phone.
  const BOOKMARKS = "ponderosa.bookmarks", MAX_BOOKMARKS = 20, MAX_NAME = 40;
  const SPOT = {e: [-1e8, 1e8], n: [-1e8, 1e8], y: [0, 360], p: [-85, 85], h: [0, 2000], m: [0, 2]};
  let bookmarks = [], undoDelete = null;  // the last one deleted and where it was, while its Undo row stays
  function loadBookmarks() {
    let saved = [];
    try { saved = JSON.parse(localStorage.getItem(BOOKMARKS) || "[]"); } catch (_) { /* none, or damaged */ }
    bookmarks = (Array.isArray(saved) ? saved : []).filter((b) => b && typeof b === "object" && typeof b.name === "string" && b.name.trim() &&
      Object.keys(SPOT).every((k) => typeof b[k] === "number" && b[k] >= SPOT[k][0] && b[k] <= SPOT[k][1]) && Number.isInteger(b.m))
      .slice(0, MAX_BOOKMARKS).map((b) => ({...b, name: b.name.trim().slice(0, MAX_NAME)}));
  }
  function keepBookmarks() { try { localStorage.setItem(BOOKMARKS, JSON.stringify(bookmarks)); } catch (_) { /* private window */ } }
  function showBookmarks() {
    const rows = bookmarks.map((spot, i) => {
      const row = document.createElement("div"), go = document.createElement("button"), del = document.createElement("button");
      row.className = "bookmark";
      go.textContent = spot.name;
      go.addEventListener("click", () => goToBookmark(i));
      del.textContent = "\u00D7";
      del.setAttribute("aria-label", `Delete ${spot.name}`);
      del.addEventListener("click", () => deleteBookmark(i));
      row.append(go, del);
      return row;
    });
    if (undoDelete) {  // in the deleted one's place, so a slip of the finger on the small delete button costs nothing
      const undo = document.createElement("button");
      undo.className = "bookmarkUndo";
      undo.textContent = `Undo: put back ${undoDelete.spot.name}`;
      undo.addEventListener("click", restoreBookmark);
      rows.splice(Math.min(undoDelete.at, rows.length), 0, undo);
    }
    $("bookmarkList").replaceChildren(...rows);
    $("bookmarkSave").setAttribute("aria-disabled", String(bookmarks.length >= MAX_BOOKMARKS));
  }
  function saveBookmark() {
    if (!mod || !shown) return;
    if (bookmarks.length >= MAX_BOOKMARKS) { note(`${MAX_BOOKMARKS} bookmarks is the most: delete one to make room`); return; }
    const s = status();
    const typed = $("bookmarkName").value.replace(/\s+/g, " ").trim().slice(0, MAX_NAME);
    const name = typed || s.street || `Spot ${bookmarks.length + 1}`;
    bookmarks.push({name, e: Math.floor(s.east), n: Math.floor(s.north), y: Math.round(s.yaw) % 360, p: Math.round(s.pitch),
      h: clamp(Math.round(s.height), SPOT.h), m: s.flying ? 2 : 0});
    $("bookmarkName").value = "";
    undoDelete = null;
    keepBookmarks();
    showBookmarks();
    note(`Saved ${name}`);
  }
  function goToBookmark(i) {
    const b = bookmarks[i];
    if (!mod || !b) return;
    if (mod._pon_travel(b.e, b.n, b.y, b.p, b.m === 2 ? 1 : 0, b.h)) {
      setFlying(b.m === 2);
      setPanel(false);
      canvas.focus();
      note(`Back at ${b.name}`);
    } else {
      note("That spot is not on the map");
    }
  }
  function deleteBookmark(i) {
    const [gone] = bookmarks.splice(i, 1);
    undoDelete = {spot: gone, at: i};  // until the panel closes or another bookmark is saved: no timer to race on a slow phone
    keepBookmarks();
    showBookmarks();
    note(`Deleted ${gone.name}`);
  }
  function restoreBookmark() {
    if (!undoDelete) return;
    if (bookmarks.length >= MAX_BOOKMARKS) { note(`${MAX_BOOKMARKS} bookmarks is the most: delete one to make room`); return; }
    const {spot, at} = undoDelete;
    undoDelete = null;
    bookmarks.splice(Math.min(at, bookmarks.length), 0, spot);
    keepBookmarks();
    showBookmarks();
    note(`Put back ${spot.name}`);
  }
  /* ---------------------------------------------------------- a link to a spot, and carrying on */
  // A link names a spot with short keys (east, north, yaw, pitch, height, mode as for a bookmark), made only when asked for.
  // Only numbers are read back, each in its range or not at all. The last spot is kept in this browser only, so that a
  // returning visit can offer to carry on from there; it is never read while a link is being followed.
  const LAST = "ponderosa.spot", LAST_EVERY_MS = 5000, LAST_FAR_M = 25;
  let lastSaved = 0, lastSpot = null, offeredAt = {east: 0, north: 0};
  function currentSpot(s) {
    return {e: Math.floor(s.east), n: Math.floor(s.north), y: Math.round(s.yaw) % 360, p: Math.round(s.pitch), h: clamp(Math.round(s.height), SPOT.h), m: s.flying ? 2 : 0};
  }
  function spotLink(s) { return `${location.origin}${location.pathname}?${new URLSearchParams(currentSpot(s))}`; }
  function readLink() {  // null without a link, false for one that cannot be believed
    if (!search.has("e") && !search.has("n")) return null;
    const spot = {};
    for (const key of Object.keys(SPOT)) {
      const text = search.get(key);
      if (text === null) continue;
      const value = /^-?\d{1,8}(\.\d{1,3})?$/.test(text) ? Number(text) : NaN;
      if (!(value >= SPOT[key][0] && value <= SPOT[key][1])) return false;
      spot[key] = value;
    }
    return spot.e !== undefined && spot.n !== undefined && (spot.m === undefined || Number.isInteger(spot.m)) && spot;
  }
  function travel(spot) {  // a spot in bookmark form: false when it is off the map
    if (!mod || !mod._pon_travel(spot.e, spot.n, spot.y === undefined ? status().yaw : spot.y, spot.p || 0, spot.m === 2 ? 1 : 0, spot.h === undefined ? 60 : spot.h)) return false;
    setFlying(spot.m === 2);
    return true;
  }
  function arriveFromLink() {
    const spot = readLink();
    if (spot === null) return false;
    if (!spot) note("That link could not be read, so this is the usual start");
    else if (!travel(spot)) note("That link's spot is off the map, so this is the usual start");
    return true;
  }
  function keepSpot(force) {
    const now = performance.now();
    if (!shown || (force !== true && now - lastSaved < LAST_EVERY_MS)) return;
    const s = status();
    if (!$("continueBtn").hidden) {
      // While Continue is on offer the player is still at the start, and the saved spot is the one it offers: it is kept until
      // the player walks off (which declines it) or takes it.
      if (Math.hypot(s.east - offeredAt.east, s.north - offeredAt.north) < LAST_FAR_M) return;
      $("continueBtn").hidden = true;
      lastSpot = null;
    }
    lastSaved = now;
    try { localStorage.setItem(LAST, JSON.stringify(currentSpot(s))); } catch (_) { /* private window */ }
  }
  function readSpot() {
    let saved = null;
    try { saved = JSON.parse(localStorage.getItem(LAST) || "null"); } catch (_) { return null; }
    if (!saved || typeof saved !== "object") return null;
    return Object.keys(SPOT).every((k) => typeof saved[k] === "number" && saved[k] >= SPOT[k][0] && saved[k] <= SPOT[k][1]) && Number.isInteger(saved.m) ? saved : null;
  }
  // A returning visit that ended somewhere other than the start opens the panel with a way to carry on from there.
  function offerContinue() {
    const spot = readSpot(), here = status();
    if (!spot || Math.hypot(spot.e - here.east, spot.n - here.north) < LAST_FAR_M) return;
    lastSpot = spot;
    offeredAt = here;
    $("continueBtn").hidden = false;
    document.body.classList.add("panel");  // shown, not remembered: the panel's saved state is the player's choice
  }
  function carryOn() {
    const spot = lastSpot;
    $("continueBtn").hidden = true;
    lastSpot = null;
    if (spot && travel(spot)) {
      setPanel(false);
      canvas.focus();
      note("Back where you left off");
    } else {
      note("That spot is off the map, so this is the usual start");
    }
  }
  async function share() {
    if (!mod || !shown) return;
    const link = spotLink(status()), field = $("shareLink");
    field.value = link;
    field.hidden = false;
    let copied = false;
    try { await navigator.clipboard.writeText(link); copied = true; } catch (_) { /* no permission: the field is there to copy from */ }
    $("shareSaid").textContent = copied ? "Link copied" : "Copy this link";
    if (!copied) field.select();
  }
  function afterFirstFrame() {
    if (!arriveFromLink()) offerContinue();
  }
  addEventListener("pagehide", () => keepSpot(true));
  document.addEventListener("visibilitychange", () => { if (document.visibilityState === "hidden") keepSpot(true); });

  function walk(action) {
    if (!mod) return;
    const text = callText(mod._pon_walk, action);
    if (text) note(text);
    showWalk();
  }
  function showWalk() {
    const w = JSON.parse(callText(mod._pon_walk_state));
    walkOn = !!w.active;
    document.body.classList.toggle("walking", walkOn);
    $("walk").textContent = w.text;
    $("walkBtn").textContent = walkOn ? "Skip landmark" : "Guided walk";
    if (w.event) note(w.event);
    return w.text;
  }

  function setPanel(open) {
    if (!open) {
      placesMode = false;
      if (undoDelete) { undoDelete = null; showBookmarks(); }  // closing settles a delete
    }
    document.body.classList.toggle("panel", open);
    settings.panel = open;
    save();
  }
  function showSettings() {
    $("viewOut").textContent = `${radius} m`;
    $("senseOut").textContent = `${(settings.sensitivity / MOUSE_DEG).toFixed(2)}x`;
    $("invert").checked = settings.invert;
    $("lamps").checked = settings.lamps;
    $("clock").textContent = clockTime();
  }
  function changeView(steps) {
    radius = clamp((Math.round(radius / VIEW_STEP) + steps) * VIEW_STEP, VIEW);
    settings.view = radius;
    if (mod) mod._pon_set_radius(radius);
    save();
    showSettings();
  }
  function changeSensitivity(notches) {
    settings.sensitivity = clamp(settings.sensitivity * Math.pow(NOTCH, notches), SENSE);
    save();
    showSettings();
  }
  function setHud(on) {
    settings.hud = on;
    document.body.classList.toggle("no-status", !on);
    save();
  }

  function wireInput() {
    window.addEventListener("keydown", (e) => {
      if (e.ctrlKey || e.metaKey || e.altKey) return;
      if (mapBig()) {  // the large map takes the keys, so nothing moves behind it
        if (e.repeat && e.code !== "Equal" && e.code !== "Minus") return;
        const at = [mapView.clientWidth / 2, mapView.clientHeight / 2];
        if (e.code === "Escape" || e.code === "KeyM") setMapBig(false);
        else if (e.code === "Equal" || e.code === "NumpadAdd") mapZoom(MAP_ZOOM_STEP, ...at);
        else if (e.code === "Minus" || e.code === "NumpadSubtract") mapZoom(1 / MAP_ZOOM_STEP, ...at);
        else if (e.code === "Digit0" || e.code === "Numpad0") { mapCam = null; drawMap(false); }
        else if (/^Digit[1-9]$/.test(e.code) && places[Number(e.code.slice(5)) - 1]) { setMapBig(false); goToPlace(Number(e.code.slice(5)) - 1); }  // as the desktop: a landmark's number
        else if (e.code.startsWith("Arrow") && mapCam) {
          const step = 120 * mapCam.mpp, right = e.code === "ArrowRight" ? 1 : e.code === "ArrowLeft" ? -1 : 0, up = e.code === "ArrowUp" ? 1 : e.code === "ArrowDown" ? -1 : 0;
          mapCam.east += right * step;
          mapCam.north += up * step;
          mapCam.fitted = false;
          drawMap(false);
        }
        if (/^(Arrow|Space|Tab)/.test(e.code)) e.preventDefault();
        return;
      }
      if (e.target.tagName === "INPUT" || e.target.tagName === "BUTTON") { if (e.code !== "Escape") return; }
      held.add(e.code);
      if (e.repeat) return;
      if (e.code === "KeyF") toggleFly();
      if (e.code === "KeyR") goToStart();
      if (e.code === "Space" && mod) mod._pon_jump();
      if (e.code === "Tab") { e.preventDefault(); setHud(!settings.hud); }
      if (e.code === "KeyG") togglePlaces();
      if (e.code === "KeyM") { if (e.shiftKey && shown) setMapBig(true); else toggleMap(); }  // Shift+M: a mouse that is looking has no cursor to click the map with
      if (e.code === "KeyB" && !e.repeat) saveBookmark();
      if (e.code === "KeyL" && !e.repeat) share();
      if (e.code === "KeyT") walk(e.shiftKey ? 1 : 0);
      if (placesMode && /^Digit[0-9]$/.test(e.code)) { goToPlace((Number(e.code.slice(5)) + 9) % 10); return; }
      if (e.code === "KeyH" || e.code === "Slash") setPanel(!document.body.classList.contains("panel"));
      if (e.code === "Escape") setPanel(false);
      if (/^Digit[1-4]$/.test(e.code) && !placesMode) setTimeOfDay(Number(e.code.slice(5)) - 1);
      if (e.code === "BracketLeft" || e.code === "BracketRight") {
        shiftSun(e.code === "BracketLeft" ? -0.5 : 0.5);
        note(`Time of day ${clockTime()}`);
      }
      if (/^(Arrow|Space|Tab)/.test(e.code)) e.preventDefault();
    });
    window.addEventListener("keyup", (e) => held.delete(e.code));
    window.addEventListener("blur", () => { held.clear(); lift.up = lift.down = false; });
    let drag = null;
    canvas.addEventListener("pointerdown", (e) => {
      if (e.pointerType === "touch") useTouch();
      canvas.focus();
      if (document.body.classList.contains("panel")) setPanel(false);
      if (drag) return;  // a second finger: the first keeps the look
      drag = {id: e.pointerId, x: e.clientX, y: e.clientY, deg: e.pointerType === "touch" ? TOUCH_DEG : settings.sensitivity};
      try { canvas.setPointerCapture(e.pointerId); } catch (_) { /* not capturable */ }
    });
    const endLook = (e) => { if (drag && e.pointerId === drag.id) drag = null; };
    canvas.addEventListener("pointerup", endLook);
    canvas.addEventListener("pointercancel", endLook);
    canvas.addEventListener("pointermove", (e) => {
      let dx = 0, dy = 0, deg = settings.sensitivity;
      if (locked()) { dx = e.movementX; dy = e.movementY; }
      else if (drag && e.pointerId === drag.id) { dx = e.clientX - drag.x; dy = e.clientY - drag.y; drag.x = e.clientX; drag.y = e.clientY; deg = drag.deg; }
      dx = Math.max(-MAX_MOUSE_STEP, Math.min(MAX_MOUSE_STEP, dx));
      dy = Math.max(-MAX_MOUSE_STEP, Math.min(MAX_MOUSE_STEP, dy));
      dyaw += dx * deg;
      dpitch -= dy * deg * (settings.invert ? -1 : 1);
    });

    // The stick: its centre is still, and the further out, the faster; at the rim it runs.
    const stick = $("stick"), knob = $("knob");
    let stickId = null;
    const steer = (e) => {
      const r = stick.getBoundingClientRect(), reach = r.width / 2;
      let x = e.clientX - (r.left + reach), y = e.clientY - (r.top + reach);
      const d = Math.hypot(x, y) || 1, limit = Math.min(d, reach);
      x *= limit / d; y *= limit / d;
      knob.style.transform = `translate(${x}px, ${y}px)`;
      move.right = x / reach; move.ahead = -y / reach; move.run = d >= reach * 0.92;
    };
    stick.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      useTouch();
      stickId = e.pointerId;
      try { stick.setPointerCapture(stickId); } catch (_) { /* synthetic pointer */ }
      steer(e);
    });
    stick.addEventListener("pointermove", (e) => { if (e.pointerId === stickId) steer(e); });
    const release = (e) => {
      if (e.pointerId !== stickId) return;
      stickId = null;
      move.ahead = move.right = 0; move.run = false;
      knob.style.transform = "";
    };
    stick.addEventListener("pointerup", release);
    stick.addEventListener("pointercancel", release);

    const hold = (button, name) => {
      const set = (on) => (e) => { e.preventDefault(); lift[name] = on; };
      button.addEventListener("pointerdown", set(true));
      for (const ev of ["pointerup", "pointercancel", "pointerleave"]) button.addEventListener(ev, set(false));
    };
    hold($("upBtn"), "up");
    hold($("downBtn"), "down");
    $("jumpBtn").addEventListener("pointerdown", (e) => { e.preventDefault(); if (mod) mod._pon_jump(); });
    $("flyBtn").addEventListener("click", () => { toggleFly(); canvas.focus(); });
    $("panelBtn").addEventListener("click", () => setPanel(!document.body.classList.contains("panel")));
    $("panelClose").addEventListener("click", () => { setPanel(false); canvas.focus(); });
    for (const button of document.querySelectorAll("#timePresets button")) button.addEventListener("click", () => setTimeOfDay(Number(button.dataset.time)));
    $("continueBtn").addEventListener("click", carryOn);
    $("shareBtn").addEventListener("click", share);
    $("bookmarkSave").addEventListener("click", saveBookmark);
    $("bookmarkName").addEventListener("keydown", (e) => { if (e.code === "Enter" || e.code === "NumpadEnter") saveBookmark(); });
    $("streetSearch").addEventListener("input", () => { clearTimeout(searchTimer); searchTimer = setTimeout(searchStreets, 150); });
    $("walkBtn").addEventListener("click", () => { walk(0); });
    $("walkStopBtn").addEventListener("click", () => { walk(1); });
    $("earlierBtn").addEventListener("click", () => shiftSun(-1));
    $("laterBtn").addEventListener("click", () => shiftSun(1));
    $("viewLess").addEventListener("click", () => changeView(-1));
    $("viewMore").addEventListener("click", () => changeView(1));
    $("senseLess").addEventListener("click", () => changeSensitivity(-1));
    $("senseMore").addEventListener("click", () => changeSensitivity(1));
    $("invert").addEventListener("change", (e) => { settings.invert = e.target.checked; save(); });
    $("lamps").addEventListener("change", (e) => { settings.lamps = e.target.checked; if (mod) mod._pon_set_lamps(settings.lamps ? 1 : 0); save(); });
  }

  /* ---------------------------------------------------------- the map: a corner minimap and a large map */
  // As the desktop app: the minimap is the land 3 km around the player, north up, with the landmarks and an arrow for the
  // way they face (M shows or hides it); the large map (Shift+M, or a tap on the minimap) is the whole area, which can
  // be zoomed and dragged, and a tap on it goes there. The land is the overview's colours under the roads of the manifest.
  const MINIMAP_M = 3000, MAP_TICK = 0.1, MAP_SLOP = 10, MAP_SETTLE_MS = 350, MAP_MAX_DPR = 2, PIN_HIT = 16, PIN_HIT_TOUCH = 24, MAP_ZOOM_STEP = 1.5, MAP_FINEST = 3;
  const mapView = $("map"), mapPen = mapView.getContext("2d");
  let land = null, ground = null, mapCam = null, mapDrawn = "", mapOpened = 0, sinceMap = 1, hover = -1, picked = -1, lastPointer = "mouse";
  const mapBig = () => document.body.classList.contains("map-open");
  const token = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

  // The same lines of the manifest the engine reads: the tiles, and the roads (which run on past the tiles).
  function readLand(text) {
    const tiles = [], roads = [];
    let size = 0;
    for (const line of text.split("\n")) {
      const [word, ...rest] = line.trim().split(/\s+/);
      if (word === "tile_size") size = Number(rest[0]);
      else if (word === "tile") tiles.push([Number(rest[0]), Number(rest[1])]);
      else if (word === "road") {
        const pts = rest.slice(1).map(Number);
        let west = Infinity, east = -Infinity, south = Infinity, north = -Infinity;
        for (let i = 0; i + 1 < pts.length; i += 2) {
          west = Math.min(west, pts[i]); east = Math.max(east, pts[i]); south = Math.min(south, pts[i + 1]); north = Math.max(north, pts[i + 1]);
        }
        if (pts.length >= 4 && pts.every(isFinite)) roads.push({pts, west, east, south, north});
      }
    }
    if (!size || !tiles.length) return null;
    const across = tiles.map(([ix]) => ix), up = tiles.map(([, iy]) => iy);
    return {size, tiles, roads, have: new Set(tiles.map(String)),
      west: Math.min(...across) * size, east: (Math.max(...across) + 1) * size,
      south: Math.min(...up) * size, north: (Math.max(...up) + 1) * size};
  }
  const onTheMap = (east, north) => !!land && land.have.has(String([Math.floor(east / land.size), Math.floor(north / land.size)]));

  // overview.bin as streetkit writes it: "PDROVER1", version, cols, rows, cell, east, north, heights (floats), colours (3 bytes).
  // Only the colours are drawn, to a canvas of one pixel a sample.
  function readGround(bytes) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    if (bytes.length < 40 || String.fromCharCode(...bytes.subarray(0, 8)) !== "PDROVER1" || view.getUint32(8, true) !== 1) throw new Error("not an overview");
    const cols = view.getInt32(12, true), rows = view.getInt32(16, true), cell = view.getFloat32(20, true), east = view.getFloat64(24, true), north = view.getFloat64(32, true);
    const n = cols * rows, colours = 40 + n * 4;
    if (cols < 2 || rows < 2 || cols > 1025 || rows > 1025 || !(cell > 0) || bytes.length < colours + n * 3) throw new Error("bad overview");
    const image = document.createElement("canvas");
    image.width = cols;
    image.height = rows;
    const g = image.getContext("2d"), pixels = g.createImageData(cols, rows);
    for (let i = 0; i < n; i++) {
      pixels.data[i * 4] = bytes[colours + i * 3];
      pixels.data[i * 4 + 1] = bytes[colours + i * 3 + 1];
      pixels.data[i * 4 + 2] = bytes[colours + i * 3 + 2];
      pixels.data[i * 4 + 3] = 255;
    }
    g.putImageData(pixels, 0, 0);
    // A sample is the middle of its cell: the picture starts half a cell west and north of the first one.
    return {image, west: east - cell / 2, north: north + cell / 2, spanEast: cols * cell, spanNorth: rows * cell};
  }

  // The area the large map shows whole: the overview when there is one, else the tiles.
  const mapBox = () => ground ? {west: ground.west, east: ground.west + ground.spanEast, north: ground.north, south: ground.north - ground.spanNorth}
    : land ? {west: land.west, east: land.east, north: land.north, south: land.south} : null;

  // A camera: the world point at the middle of the canvas and the metres a pixel covers. North is always up.
  function mapFitCamera(width, height) {
    const box = mapBox();
    return {east: (box.west + box.east) / 2, north: (box.north + box.south) / 2, mpp: Math.max((box.east - box.west) / width, (box.north - box.south) / height) * 1.02};
  }
  function clampCamera(cam, width, height) {
    const box = mapBox(), fit = mapFitCamera(width, height).mpp;
    cam.mpp = Math.min(fit, Math.max(MAP_FINEST, cam.mpp));
    const halfX = width * cam.mpp / 2, halfY = height * cam.mpp / 2;  // the middle stays where the picture still fills most of the screen
    const room = (low, high, half) => (high - low > 2 * half ? [low + half, high - half] : [(low + high) / 2, (low + high) / 2]);
    const [e0, e1] = room(box.west, box.east, halfX), [n0, n1] = room(box.south, box.north, halfY);
    cam.east = Math.min(e1, Math.max(e0, cam.east));
    cam.north = Math.min(n1, Math.max(n0, cam.north));
  }
  const mapX = (cam, width, east) => width / 2 + (east - cam.east) / cam.mpp;
  const mapY = (cam, height, north) => height / 2 - (north - cam.north) / cam.mpp;

  function drawLand(g, cam, width, height, big) {
    g.fillStyle = token("--bg");
    g.fillRect(0, 0, width, height);
    const x = (east) => mapX(cam, width, east), y = (north) => mapY(cam, height, north), size = land.size / cam.mpp;
    if (ground) {
      g.imageSmoothingEnabled = cam.mpp > 8;  // zoomed in, the samples are squares; out, they average
      g.drawImage(ground.image, x(ground.west), y(ground.north), ground.spanEast / cam.mpp, ground.spanNorth / cam.mpp);
    } else {
      g.fillStyle = token("--btn");
      for (const [ix, iy] of land.tiles) g.fillRect(x(ix * land.size), y((iy + 1) * land.size), size + 0.5, size + 0.5);
    }
    // The roads, thinned to a point every pixel or so, and only those on the screen.
    const west = cam.east - width * cam.mpp / 2, east = cam.east + width * cam.mpp / 2, south = cam.north - height * cam.mpp / 2, north = cam.north + height * cam.mpp / 2;
    g.save();
    g.beginPath();  // roads run on past the land that is drawn
    if (ground) g.rect(x(ground.west), y(ground.north), ground.spanEast / cam.mpp, ground.spanNorth / cam.mpp);
    else for (const [ix, iy] of land.tiles) g.rect(x(ix * land.size), y((iy + 1) * land.size), size, size);
    g.clip();
    g.beginPath();
    for (const road of land.roads) {
      if (road.east < west || road.west > east || road.north < south || road.south > north) continue;
      let lx = 0, ly = 0;
      for (let i = 0; i + 1 < road.pts.length; i += 2) {
        const px = x(road.pts[i]), py = y(road.pts[i + 1]);
        if (i === 0) { g.moveTo(px, py); lx = px; ly = py; continue; }
        if (Math.abs(px - lx) < 1 && Math.abs(py - ly) < 1 && i + 3 < road.pts.length) continue;
        g.lineTo(px, py);
        lx = px; ly = py;
      }
    }
    g.strokeStyle = ground ? "rgba(255, 255, 255, 0.55)" : token("--dim");
    g.lineWidth = big ? 1.2 : 0.8;
    g.lineJoin = "round";
    g.stroke();
    g.restore();
    // The edge of the tiles, including any bite out of it where one is missing: past it, a tap goes nowhere.
    g.beginPath();
    for (const [ix, iy] of land.tiles) {
      const tx = x(ix * land.size), ty = y((iy + 1) * land.size);
      if (tx > width || ty > height || tx + size < 0 || ty + size < 0) continue;
      const edge = (dx, dy, x0, y0, x1, y1) => {
        if (land.have.has(String([ix + dx, iy + dy]))) return;
        g.moveTo(tx + x0 * size, ty + y0 * size);
        g.lineTo(tx + x1 * size, ty + y1 * size);
      };
      edge(0, 1, 0, 0, 1, 0);
      edge(0, -1, 0, 1, 1, 1);
      edge(-1, 0, 0, 0, 0, 1);
      edge(1, 0, 1, 0, 1, 1);
    }
    g.strokeStyle = token("--accent");
    g.lineWidth = 1.5;
    g.stroke();
  }

  // Which pins show a number, and the order to draw them in (plain ones first, so they never cover a number).
  // The picked and pointed-at pins always have theirs; the rest take one, in legend order, where there is room.
  function pinLayout(cam, width, height, big) {
    const all = places.map((_, i) => i), numbered = new Set();
    if (!big) return {numbered, order: all};
    const at = (i) => [mapX(cam, width, places[i].east), mapY(cam, height, places[i].north)], taken = [];
    const first = [picked, hover].filter((i, n, l) => i >= 0 && i < places.length && l.indexOf(i) === n);
    for (const i of [...first, ...all.filter((k) => !first.includes(k))]) {
      const [x, y] = at(i);
      if (!first.includes(i) && taken.some(([a, b]) => Math.abs(a - x) < 19 && Math.abs(b - y) < 19)) continue;
      taken.push([x, y]);
      numbered.add(i);
    }
    const rest = all.filter((i) => !first.includes(i));
    return {numbered, order: [...rest.filter((i) => !numbered.has(i)), ...rest.filter((i) => numbered.has(i)), ...first.reverse()]};
  }

  // Landmarks: small squares on the minimap; numbered squares on the large map (the numbers are the legend's and the keys 1 to 9),
  // the one picked or under the pointer drawn last with its name. A pin with no room for its number is a small plain square
  // under the numbered ones until zoomed in.
  function drawPins(g, cam, width, height, big) {
    const {numbered, order} = pinLayout(cam, width, height, big);
    g.font = "700 11px system-ui, -apple-system, 'Segoe UI', sans-serif";
    g.textAlign = "center";
    g.textBaseline = "middle";
    for (const i of order) {
      const half = !big ? 3 : numbered.has(i) ? 8 : 4;
      const p = places[i], px = mapX(cam, width, p.east), py = mapY(cam, height, p.north);
      if (px < half || py < half || px > width - half || py > height - half) continue;
      const lit = big && (i === hover || i === picked), h = lit ? half + 2 : half;
      if (lit) { g.fillStyle = i === picked ? "#fff" : "#ffe066"; g.fillRect(px - h - 3, py - h - 3, 2 * h + 6, 2 * h + 6); }
      g.fillStyle = "#050505";
      g.fillRect(px - h - 1.5, py - h - 1.5, 2 * h + 3, 2 * h + 3);
      g.fillStyle = lit ? "#ffe066" : "#e68c1a";
      g.fillRect(px - h, py - h, 2 * h, 2 * h);
      if (numbered.has(i)) { g.fillStyle = "#050505"; g.fillText(String(i + 1), px, py + 0.5); }
    }
    g.textAlign = "start";
    const named = picked >= 0 ? picked : hover;
    if (big && named >= 0 && places[named]) {
      const p = places[named], px = mapX(cam, width, p.east), py = mapY(cam, height, p.north);
      const text = `${named + 1}  ${p.name}`;
      g.font = "600 13px system-ui, -apple-system, 'Segoe UI', sans-serif";
      const w = g.measureText(text).width + 12, left = Math.min(width - w - 4, Math.max(4, px - w / 2)), top = py > 48 ? py - 40 : py + 16;
      g.fillStyle = "rgba(16, 24, 32, 0.94)";
      g.fillRect(left, top, w, 22);
      g.fillStyle = token("--text");
      g.textBaseline = "middle";
      g.fillText(text, left + 6, top + 11);
    }
  }

  function drawArrow(g, x, y, yaw, length) {
    g.save();
    g.translate(x, y);
    g.rotate(yaw * Math.PI / 180);
    g.beginPath();
    g.moveTo(0, -length);
    g.lineTo(length * 0.65, length * 0.8);
    g.lineTo(0, length * 0.4);
    g.lineTo(-length * 0.65, length * 0.8);
    g.closePath();
    g.fillStyle = "#ff3a3a";
    g.strokeStyle = "#fff";
    g.lineWidth = 2;
    g.lineJoin = "round";
    g.stroke();
    g.fill();
    g.restore();
  }

  // Asked at every tick, which catches a turned phone, a browser zoom and the first touch alike.
  function sizeMap() {
    const width = mapView.clientWidth, height = mapView.clientHeight, dpr = Math.min(devicePixelRatio || 1, MAP_MAX_DPR);
    if (!land || !width || !height) return null;
    if (mapView.width !== Math.round(width * dpr) || mapView.height !== Math.round(height * dpr)) {
      mapView.width = Math.round(width * dpr);
      mapView.height = Math.round(height * dpr);
      mapDrawn = "";
      if (mapBig() && mapCam) { const was = mapCam.fitted; if (was) mapCam = Object.assign(mapFitCamera(width, height), {fitted: true}); }
    }
    return {width, height, dpr};
  }

  function drawMap(force) {
    if (!shown) return;
    const fit = sizeMap();
    if (!fit) return;
    const {width, height, dpr} = fit, big = mapBig(), s = status();
    let cam;
    if (big) {
      if (!mapCam) mapCam = Object.assign(mapFitCamera(width, height), {fitted: true});
      clampCamera(mapCam, width, height);
      cam = mapCam;
    } else {
      cam = {east: s.east, north: s.north, mpp: MINIMAP_M / Math.min(width, height)};
    }
    const key = [width, height, !!ground, cam.east.toFixed(1), cam.north.toFixed(1), cam.mpp.toFixed(3), s.yaw.toFixed(0), s.east.toFixed(0), s.north.toFixed(0), hover, picked, places.length].join(" ");
    if (!force && key === mapDrawn) return;
    mapDrawn = key;
    const g = mapPen;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    drawLand(g, cam, width, height, big);
    drawPins(g, cam, width, height, big);
    const px = mapX(cam, width, s.east), py = mapY(cam, height, s.north);
    drawArrow(g, px, py, s.yaw, big ? 13 : 9);
    if (!big) {
      g.font = "700 11px system-ui, sans-serif";
      g.textAlign = "center";
      g.textBaseline = "top";
      g.lineWidth = 3;
      g.strokeStyle = "#000";
      g.fillStyle = "#fff";
      g.strokeText("N", width / 2, 3);
      g.fillText("N", width / 2, 3);
      g.textAlign = "start";
    }
  }

  function showMap(dt) {
    sinceMap += dt;
    if (sinceMap < MAP_TICK) return;
    sinceMap = 0;
    drawMap(false);
  }

  function setMapBig(on) {
    if (on === mapBig()) return;
    if (on) {
      if (!land) return;
      document.body.classList.remove("panel");  // a panel would cover the map
      settings.panel = false;
      held.clear();
      lift.up = lift.down = false;
      mapCam = null;
      hover = -1;
      pick(-1);
    }
    document.body.classList.toggle("map-open", on);
    mapView.setAttribute("aria-label", on ? "Large map. Tap a spot to go there" : "Map of where you are. Opens the large map");
    $("mapBtn").textContent = on ? "Close map" : "Map";  // the one button left above the large map is the way out
    $("mapBtn").setAttribute("aria-label", on ? "Close map" : "Map");
    mapOpened = performance.now();
    mapDrawn = "";
    if (on) note(touching() ? "Tap a spot to go there. Drag or pinch to move around. Close map goes back" : "Click a spot to go there. Drag and scroll to move around. Esc closes this");
    else canvas.focus();
    drawMap(true);
  }
  function applyMapSetting() {
    document.body.classList.toggle("map-on", settings.map && !!land);
    $("mapBtn").setAttribute("aria-pressed", String(settings.map));
    mapDrawn = "";
  }
  function toggleMap() {
    if (!land) { note("There is no map to show"); return; }
    if (mapBig()) { setMapBig(false); return; }
    settings.map = !settings.map;
    applyMapSetting();
    save();
    note(settings.map ? "Map on: M hides it, Shift+M opens it large" : "Map hidden: M brings it back");
  }

  function mapZoom(factor, atX, atY) {  // the point under (atX, atY) stays where it is
    const fit = sizeMap();
    if (!fit || !mapCam) return;
    const {width, height} = fit, east = mapCam.east + (atX - width / 2) * mapCam.mpp, north = mapCam.north - (atY - height / 2) * mapCam.mpp;
    mapCam.mpp /= factor;
    clampCamera(mapCam, width, height);
    mapCam.east = east - (atX - width / 2) * mapCam.mpp;
    mapCam.north = north + (atY - height / 2) * mapCam.mpp;
    mapCam.fitted = false;
    clampCamera(mapCam, width, height);
    drawMap(false);
  }
  // The landmarks under a point, nearest first. Pins that overlap (downtown, from far out) all come back, so a tap can step through them.
  const pinsAt = (x, y, cam, width, height, reach = PIN_HIT) => places.map((p, i) => ({i, d: Math.hypot(mapX(cam, width, p.east) - x, mapY(cam, height, p.north) - y)}))
    .filter((c) => c.d < reach).sort((a, b) => a.d - b.d || a.i - b.i).map((c) => c.i);
  const pinAt = (x, y, cam, width, height) => pinsAt(x, y, cam, width, height)[0] ?? -1;

  // Picking a landmark: its name and a Go button, so a touch is never taken somewhere by a tap that only meant to look.
  function pick(i) {
    picked = i;
    const bar = $("mapPick");
    bar.hidden = i < 0 || !places[i];
    if (!bar.hidden) $("mapPickName").textContent = `${i + 1}  ${places[i].name}`;
    document.querySelectorAll("#mapLegend button").forEach((b, k) => b.classList.toggle("on", k === i));
    mapDrawn = "";
    drawMap(false);
  }
  function goToPicked() {
    const i = picked;
    if (i < 0 || !places[i]) return;
    setMapBig(false);
    goToPlace(i);
  }
  // Only a tap that began on the map and stayed put counts. A drag pans the large map and two fingers zoom it.
  function wireMap() {
    const touches = new Map();
    let tap = null, pinch = 0;
    const local = (e) => { const r = mapView.getBoundingClientRect(); return {x: e.clientX - r.left, y: e.clientY - r.top}; };
    mapView.addEventListener("pointerdown", (e) => {
      if (e.pointerType === "touch") useTouch();
      lastPointer = e.pointerType === "touch" || e.pointerType === "pen" ? "touch" : "mouse";
      touches.set(e.pointerId, local(e));
      try { mapView.setPointerCapture(e.pointerId); } catch (_) { /* synthetic pointer */ }
      tap = touches.size === 1 ? {id: e.pointerId, x: e.clientX, y: e.clientY, moved: false} : null;
      if (touches.size === 2) { const [a, b] = [...touches.values()]; pinch = Math.hypot(a.x - b.x, a.y - b.y); }
    });
    mapView.addEventListener("pointermove", (e) => {
      const was = touches.get(e.pointerId), now = local(e);
      if (!mapBig()) return;
      if (!was) {  // a mouse with no button down: the landmark under it is named
        const fit = sizeMap();
        if (fit && mapCam) { const h = pinAt(now.x, now.y, mapCam, fit.width, fit.height); if (h !== hover) { hover = h; drawMap(false); } }
        return;
      }
      touches.set(e.pointerId, now);
      if (touches.size === 2) {
        const [a, b] = [...touches.values()], d = Math.hypot(a.x - b.x, a.y - b.y);
        if (pinch > 0 && d > 0) mapZoom(d / pinch, (a.x + b.x) / 2, (a.y + b.y) / 2);
        pinch = d;
        if (tap) tap.moved = true;
        return;
      }
      if (tap && !tap.moved && Math.hypot(e.clientX - tap.x, e.clientY - tap.y) > MAP_SLOP) tap.moved = true;
      if (tap && tap.moved && mapCam) {
        mapCam.east -= (now.x - was.x) * mapCam.mpp;
        mapCam.north += (now.y - was.y) * mapCam.mpp;
        mapCam.fitted = false;
        drawMap(false);
      }
    });
    const lift_ = (e) => { touches.delete(e.pointerId); pinch = 0; if (e.type === "pointercancel") tap = null; };
    mapView.addEventListener("pointercancel", lift_);
    mapView.addEventListener("pointerup", lift_);
    mapView.addEventListener("pointerleave", (e) => { if (e.pointerType === "mouse" && hover !== -1) { hover = -1; drawMap(false); } });
    mapView.addEventListener("wheel", (e) => {
      if (!mapBig()) return;
      e.preventDefault();
      const at = local(e);
      mapZoom(Math.pow(1.0015, -e.deltaY * (e.deltaMode === 1 ? 33 : 1)), at.x, at.y);
    }, {passive: false});
    mapView.addEventListener("click", (e) => {
      const from = tap;
      tap = null;
      if (!shown || !land || !from || from.moved || Math.hypot(e.clientX - from.x, e.clientY - from.y) > MAP_SLOP) return;
      if (!mapBig()) { setMapBig(true); return; }
      if (performance.now() - mapOpened < MAP_SETTLE_MS) return;
      const fit = sizeMap(), at = local(e);
      if (!fit || !mapCam) return;
      const near = pinsAt(at.x, at.y, mapCam, fit.width, fit.height, lastPointer === "touch" ? PIN_HIT_TOUCH : PIN_HIT);
      if (near.length) {
        // A mouse goes to a lone pin at once; a finger, or pins on top of each other, take a tap to pick and one to go.
        // Tapping the same spot again steps to the next pin under it.
        const next = near.includes(picked) ? near[(near.indexOf(picked) + 1) % near.length] : near[0];
        if (lastPointer !== "touch" && near.length === 1) { pick(near[0]); goToPicked(); return; }
        if (near.length === 1 && near[0] === picked) { goToPicked(); return; }
        pick(next);
        return;
      }
      if (picked >= 0) pick(-1);
      const east = mapCam.east + (at.x - fit.width / 2) * mapCam.mpp, north = mapCam.north - (at.y - fit.height / 2) * mapCam.mpp;
      if (onTheMap(east, north) && travel({e: east, n: north})) { setMapBig(false); note("Here"); }
      else note("That is off the map");
    });
    $("mapBtn").addEventListener("click", () => { if (mapBig()) setMapBig(false); else toggleMap(); canvas.focus(); });
    const centre = () => { const f = sizeMap(); return f ? [f.width / 2, f.height / 2] : [0, 0]; };
    $("mapIn").addEventListener("click", () => mapZoom(MAP_ZOOM_STEP, ...centre()));
    $("mapOut").addEventListener("click", () => mapZoom(1 / MAP_ZOOM_STEP, ...centre()));
    $("mapWhole").addEventListener("click", () => { mapCam = null; drawMap(false); });
    $("mapPickGo").addEventListener("click", goToPicked);
    $("mapPickClose").addEventListener("click", () => pick(-1));
  }

  /* ---------------------------------------------------------- frames */
  const status = () => JSON.parse(mod.UTF8ToString(mod._pon_status()));

  function showStatus() {
    const s = status();
    const next = showWalk();
    statusEl.textContent =
      `${s.flying ? "Flying" : "Walking"}  ${s.height.toFixed(1)} m up  ${clockTime()}\n` +
      `${s.street ? s.street + "\n" : ""}` +
      `east ${s.east.toFixed(0)}  north ${s.north.toFixed(0)}  facing ${s.yaw.toFixed(0)}\n` +
      `${s.tiles} tiles, ${s.meshes} meshes${s.waiting ? ", " + s.waiting + " loading" : ""}` +
      (next ? `\n${next}` : "");
  }

  function frame(t, now, dt) {
    const ahead = Math.max(-1, Math.min(1, keyed("KeyW", "KeyS") + move.ahead)), right = Math.max(-1, Math.min(1, keyed("KeyD", "KeyA") + move.right));
    const up = keyed("KeyE", "KeyQ") + (held.has("Space") ? 1 : 0) + (lift.up ? 1 : 0) - (lift.down ? 1 : 0);
    const run = held.has("ShiftLeft") || held.has("ShiftRight") || move.run;
    dyaw += keyed("ArrowRight", "ArrowLeft") * KEY_DEG * dt;
    dpitch += keyed("ArrowUp", "ArrowDown") * KEY_DEG * 0.66 * dt;
    const at = mod._pon_step(dt, ahead, right, up, run ? 1 : 0, dyaw, dpitch);
    dyaw = dpitch = 0;
    if (at) {
      const f = mod.HEAPF32, i = at >> 2, c = kit.cam;
      c.yaw = f[i]; c.pitch = f[i + 1]; c.dist = f[i + 2]; c.tx = f[i + 3]; c.ty = f[i + 4]; c.tz = f[i + 5];
    }
    pump();
    if (noteEl.style.display === "block" && performance.now() > noteUntil) noteEl.style.display = "none";
    if (shown) { showStatus(); keepSpot(); showMap(dt); }
    else {
      StrataLoader.progress(0.5 + 0.5 * Math.min(tilesIn / 4, 1), `${tilesIn} map tiles`);
      if (status().ready) { shown = true; StrataLoader.done(); showStatus(); afterFirstFrame(); }
    }
  }

  const overviewTimes = {};  // for the smoke and for measuring: what the overview cost the page
  async function loadOverview(name) {
    try {
      const began = performance.now();
      const r = await fetch(`tiles/${name}.gz`);
      if (!r.ok) throw new Error("HTTP " + r.status);
      const bytes = await unpack(await r.arrayBuffer());
      overviewTimes.fetchMs = performance.now() - began;
      const at = mod._malloc(bytes.length);
      mod.HEAPU8.set(bytes, at);
      const ok = mod._pon_overview(at, bytes.length);
      mod._free(at);
      if (!ok) throw new Error("not an overview");
      try { const t = performance.now(); ground = readGround(bytes); overviewTimes.mapMs = performance.now() - t; overviewTimes.bytes = bytes.length; mapDrawn = ""; if (shown) drawMap(true); } catch (e) { console.warn("map: " + e.message); }  // the map keeps its tiles and roads
    } catch (e) {
      console.warn("overview: " + e.message);  // only the far view is lost
    }
  }

  // What the loading screen shows when it gives up: a next step, and a button that starts over (the loader offers only a link).
  const HINTS = {
    "no-webgl2": "Try a newer browser, or turn on hardware acceleration in its settings.",
    "network": "Check your connection, then try again.",
    "engine": "Try again. If it keeps failing, try another browser.",
    "context-lost": "Try again. Closing other tabs can help.",
    "old-browser": "Update your browser or iOS (16.4 or newer), or open this on another device.",
    "slow": "Try again, or use a faster device.",
  };
  function offerRetry(code) {
    const box = document.querySelector(".sk-loader .sk-box");
    if (!box || box.querySelector(".pon-retry")) return;
    const hint = document.createElement("p");
    hint.textContent = HINTS[code] || HINTS.engine;
    hint.style.margin = "6px 0 10px";
    const after = (box.querySelector(".sk-msg") || box.firstChild || {}).nextSibling || null;  // under the reason, above the link
    box.insertBefore(hint, after);
    if (code === "old-browser" || code === "no-webgl2") return;  // trying again cannot help
    const again = document.createElement("button");
    again.type = "button"; again.className = "pon-retry"; again.textContent = "Try again";
    again.style.minHeight = "44px"; again.style.padding = "0 22px"; again.style.marginBottom = "8px";
    again.addEventListener("click", () => location.reload());
    box.insertBefore(again, after);
  }

  async function boot() {
    if (coarse) useTouch();
    document.body.classList.toggle("no-status", !settings.hud);
    if (settings.panel) document.body.classList.add("panel");
    showSettings();
    wireInput();
    mod = await StrataLoader.load({
      script: "ponderosa.js", factory: "createPonderosa", wasm: "ponderosa.wasm", bytes: __WASM_BYTES__,
      title: "Ponderosa", poster: "poster.png", fallback: {href: "https://github.com/Preponderous-Software/ponderosa", text: "About Ponderosa"}, onFallback: offerRetry,
    });
    // Tiles are gzip. Safari before 16.4 has no DecompressionStream, so every tile would fail.
    if (typeof DecompressionStream === "undefined") {
      throw Object.assign(new Error("This browser is too old to open the map."), {code: "old-browser"});
    }
    mod.onTileWanted = (ix, iy) => { queue.push([ix, iy]); };
    const answer = await fetch("tiles/manifest.txt").catch(() => ({ok: false}));
    if (!answer.ok) throw Object.assign(new Error("The map did not download."), {code: "network"});
    const manifest = await answer.text();
    land = readLand(manifest);
    applyMapSetting();
    wireMap();
    const epsg = parseInt((/^epsg\s+(\d+)/m.exec(manifest) || [])[1], 10) || 0;
    latitude = parseFloat((/^latitude\s+(\S+)/m.exec(manifest) || [])[1]) || 40.5877;
    kit = StrataKit.create({
      module: mod, canvas, idleOrbit: false, dprCap: coarse ? 1.5 : 2,
      limits: {minPitch: -2, maxPitch: 2, minDist: 0.1, maxDist: 2},
      camera: {yaw: 0, pitch: 0, dist: 1, tx: 0, ty: 2, tz: 0},
      frame,
      onSlow: () => StrataLoader.slow(),
      onFatal: (code, message) => StrataLoader.fallback(code, message),
      onRestore: () => note("Reloading the map."),
    });
    kit.setSun(sunTime, latitude, -105.08);  // a midsummer afternoon, local time
    const text = mod.stringToNewUTF8(manifest);
    // ?reach=<metres> narrows how far the map loads this visit, and ?quality= sets the tier: a software renderer needs both.
    const started = mod._pon_start(text, radius);
    mod._free(text);
    if (!started) throw Object.assign(new Error("The map could not be read."), {code: "engine"});
    mod._pon_set_lamps(settings.lamps ? 1 : 0);
    loadBookmarks();
    showBookmarks();
    hasStreets = /^street\s/m.test(manifest);
    $("streetSection").classList.toggle("has", hasStreets);
    // The overview is the far terrain and the start map, and a city has one: fetched once, off the critical path.
    const overviewName = (/^overview\s+(\S+)/m.exec(manifest) || [])[1];
    if (overviewName) loadOverview(overviewName);
    // The landmarks are optional: a site without the file has no Places panel and no walk.
    try {
      const csv = await fetch("tiles/start-landmarks.csv").then((r) => (r.ok ? r.text() : ""));
      if (csv && epsg) buildPlaces(csv, epsg);
    } catch (_) { /* no landmarks */ }
    window.ponderosa = {status, overviewTimes, mapPanTo: (east, north) => { if (mapCam) { mapCam.east = east; mapCam.north = north; mapCam.fitted = false; drawMap(false); } }, map: () => ({big: mapBig(), shown: document.body.classList.contains("map-on"), ground: !!ground, pins: places.length, picked, roads: land ? land.roads.length : 0, cam: mapCam && {...mapCam}}), mapPlaces: () => places.map((p) => ({...p})), mapNumbered: () => { const f = mapCam && sizeMap(); return f ? [...pinLayout(mapCam, f.width, f.height, mapBig()).numbered] : []; }, skipped: () => skipped, tilesIn: () => tilesIn, heap: () => mod.HEAPU8.length, kit, settings, night: () => JSON.parse(mod.UTF8ToString(mod._pon_night()))};
    kit.start();
  }

  boot().catch((e) => {
    console.error(e);
    if (e && e.code && StrataLoader.state === "loading") StrataLoader.fallback(e.code, e.message);
  });
})();
