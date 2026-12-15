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
  const settings = {view: coarse ? 250 : 400, sensitivity: MOUSE_DEG, invert: false, hud: true, panel: false, lamps: true};
  try {
    const saved = JSON.parse(localStorage.getItem(STORE) || "{}");
    const num = (v, fallback) => (typeof v === "number" && isFinite(v) ? v : fallback);
    settings.view = clamp(num(saved.view, settings.view), VIEW);
    settings.sensitivity = clamp(num(saved.sensitivity, settings.sensitivity), SENSE);
    for (const key of ["invert", "hud", "panel", "lamps"]) if (typeof saved[key] === "boolean") settings[key] = saved[key];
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
      if (e.target.tagName === "INPUT" || e.target.tagName === "BUTTON") { if (e.code !== "Escape") return; }
      held.add(e.code);
      if (e.repeat) return;
      if (e.code === "KeyF") toggleFly();
      if (e.code === "KeyR") goToStart();
      if (e.code === "Space" && mod) mod._pon_jump();
      if (e.code === "Tab") { e.preventDefault(); setHud(!settings.hud); }
      if (e.code === "KeyG") togglePlaces();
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
    if (shown) { showStatus(); keepSpot(); }
    else {
      StrataLoader.progress(0.5 + 0.5 * Math.min(tilesIn / 4, 1), `${tilesIn} map tiles`);
      if (status().ready) { shown = true; StrataLoader.done(); showStatus(); afterFirstFrame(); }
    }
  }

  async function loadOverview(name) {
    try {
      const r = await fetch(`tiles/${name}.gz`);
      if (!r.ok) throw new Error("HTTP " + r.status);
      const bytes = await unpack(await r.arrayBuffer());
      const at = mod._malloc(bytes.length);
      mod.HEAPU8.set(bytes, at);
      const ok = mod._pon_overview(at, bytes.length);
      mod._free(at);
      if (!ok) throw new Error("not an overview");
    } catch (e) {
      console.warn("overview: " + e.message);  // only the far view is lost
    }
  }

  async function boot() {
    if (coarse) useTouch();
    document.body.classList.toggle("no-status", !settings.hud);
    if (settings.panel) document.body.classList.add("panel");
    showSettings();
    wireInput();
    mod = await StrataLoader.load({
      script: "ponderosa.js", factory: "createPonderosa", wasm: "ponderosa.wasm", bytes: __WASM_BYTES__,
      title: "Ponderosa", poster: "poster.png", fallback: {href: "https://github.com/Preponderous-Software/ponderosa", text: "About Ponderosa"},
    });
    // Tiles are gzip. Safari before 16.4 has no DecompressionStream, so every tile would fail.
    if (typeof DecompressionStream === "undefined") {
      throw Object.assign(new Error("This browser is too old to open the map."), {code: "old-browser"});
    }
    mod.onTileWanted = (ix, iy) => { queue.push([ix, iy]); };
    const answer = await fetch("tiles/manifest.txt").catch(() => ({ok: false}));
    if (!answer.ok) throw Object.assign(new Error("The map did not download."), {code: "network"});
    const manifest = await answer.text();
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
    window.ponderosa = {status, skipped: () => skipped, tilesIn: () => tilesIn, heap: () => mod.HEAPU8.length, kit, settings, night: () => JSON.parse(mod.UTF8ToString(mod._pon_night()))};
    kit.start();
  }

  boot().catch((e) => {
    console.error(e);
    if (e && e.code && StrataLoader.state === "loading") StrataLoader.fallback(e.code, e.message);
  });
})();
