/* Ponderosa's page: boots the engine behind Strata's loading shell, downloads the map tiles the engine asks for
   (one gzipped file each, on demand, so a city is never fetched whole), and feeds it keys and mouse movement. */
(() => {
  "use strict";
  const MOUSE_DEG = 0.15, KEY_DEG = 90, MAX_MOUSE_STEP = 300, CONCURRENT = 3, RETRIES = 3, RETRY_MS = 5000, STARTUP_ROUNDS = 2;
  const $ = (id) => document.getElementById(id);
  const canvas = $("view"), statusEl = $("status"), noteEl = $("note");
  const search = new URLSearchParams(location.search);

  let mod = null, kit = null, shown = false, failed = false, tilesIn = 0, downloading = 0, noteUntil = 0;
  const queue = [], held = new Set(), missing = new Map();
  let dyaw = 0, dpitch = 0;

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

  function wireInput() {
    window.addEventListener("keydown", (e) => {
      if (e.ctrlKey || e.metaKey || e.altKey) return;
      held.add(e.code);
      if (e.repeat) return;
      if (e.code === "KeyF" && mod) note(mod._pon_toggle_fly() ? "Flying" : "Walking");
      if (e.code === "KeyR" && mod) { mod._pon_go_to_start(); note("Back at the start"); }
      if (e.code === "Space" && mod) mod._pon_jump();
      if (e.code === "Tab") { e.preventDefault(); document.body.classList.toggle("no-status"); }
      if (/^(Arrow|Space|Tab)/.test(e.code)) e.preventDefault();
    });
    window.addEventListener("keyup", (e) => held.delete(e.code));
    window.addEventListener("blur", () => held.clear());
    let drag = null;
    canvas.addEventListener("pointerdown", (e) => {
      canvas.focus();
      drag = {id: e.pointerId, x: e.clientX, y: e.clientY};
      try { canvas.setPointerCapture(e.pointerId); } catch (_) { /* not capturable */ }
    });
    canvas.addEventListener("pointerup", () => { drag = null; });
    canvas.addEventListener("pointermove", (e) => {
      let dx = 0, dy = 0;
      if (locked()) { dx = e.movementX; dy = e.movementY; }
      else if (drag && e.pointerId === drag.id) { dx = e.clientX - drag.x; dy = e.clientY - drag.y; drag.x = e.clientX; drag.y = e.clientY; }
      dx = Math.max(-MAX_MOUSE_STEP, Math.min(MAX_MOUSE_STEP, dx));
      dy = Math.max(-MAX_MOUSE_STEP, Math.min(MAX_MOUSE_STEP, dy));
      dyaw += dx * MOUSE_DEG;
      dpitch -= dy * MOUSE_DEG;
    });
  }

  /* ---------------------------------------------------------- frames */
  const status = () => JSON.parse(mod.UTF8ToString(mod._pon_status()));

  function showStatus() {
    const s = status();
    statusEl.textContent =
      `${s.flying ? "Flying" : "Walking"}  ${s.height.toFixed(1)} m up\n` +
      `${s.street ? s.street + "\n" : ""}` +
      `east ${s.east.toFixed(0)}  north ${s.north.toFixed(0)}  facing ${s.yaw.toFixed(0)}\n` +
      `${s.tiles} tiles, ${s.meshes} meshes${s.waiting ? ", " + s.waiting + " loading" : ""}`;
  }

  function frame(t, now, dt) {
    const ahead = keyed("KeyW", "KeyS"), right = keyed("KeyD", "KeyA");
    const up = keyed("KeyE", "KeyQ") + (held.has("Space") ? 1 : 0);
    const run = held.has("ShiftLeft") || held.has("ShiftRight");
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
    if (shown) showStatus();
    else {
      StrataLoader.progress(0.5 + 0.5 * Math.min(tilesIn / 4, 1), `${tilesIn} map tiles`);
      if (status().ready) { shown = true; StrataLoader.done(); showStatus(); }
    }
  }

  async function boot() {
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
    const lat = parseFloat((/^latitude\s+(\S+)/m.exec(manifest) || [])[1]) || 40.5877;
    kit = StrataKit.create({
      module: mod, canvas, idleOrbit: false, dprCap: 2,
      limits: {minPitch: -2, maxPitch: 2, minDist: 0.1, maxDist: 2},
      camera: {yaw: 0, pitch: 0, dist: 1, tx: 0, ty: 2, tz: 0},
      frame,
      onSlow: () => StrataLoader.slow(),
      onFatal: (code, message) => StrataLoader.fallback(code, message),
      onRestore: () => note("Reloading the map."),
    });
    kit.setSun(Date.UTC(2026, 6, 15, 21, 0) / 1000, lat, -105.08);  // a midsummer afternoon, local time
    const text = mod.stringToNewUTF8(manifest);
    // ?reach=<metres> narrows how far the map loads, and ?quality= sets the tier: a software renderer needs both.
    const started = mod._pon_start(text, parseFloat(search.get("reach")) || 400);
    mod._free(text);
    if (!started) throw Object.assign(new Error("The map could not be read."), {code: "engine"});
    window.ponderosa = {status, kit, travel: null};
    kit.start();
  }

  boot().catch((e) => {
    console.error(e);
    if (e && e.code && StrataLoader.state === "loading") StrataLoader.fallback(e.code, e.message);
  });
})();
