// Smoke test for Ponderosa's browser build in headless Chromium (Playwright).
//
//   node web/smoke/smoke.cjs <url> <out-dir> [--phone] [--city]
//
// Plays the way a person does, with real key presses and mouse moves through the browser's input layer: waits for the
// first frame, checks the frame is not flat, walks forward and checks the player moved, looks around with the mouse,
// takes off and lands, and reads the status panel. Fails on any page error or failed download. Writes PNGs to <out-dir>.
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const { chromium, devices } = require('playwright');

const city = process.argv.includes('--city');  // the whole city site: streams and unloads tiles over a long flight (local only, see docs/browser.md)
const phone = process.argv.includes('--phone');  // an iPhone 13 with a touch screen, instead of a desktop with a mouse
const [url, outDir] = process.argv.slice(2).filter((a) => a !== '--phone' && a !== '--city');
if (!url || !outDir) {
  console.error('usage: smoke.cjs <url> <out-dir> [--phone] [--city]');
  process.exit(2);
}
fs.mkdirSync(outDir, { recursive: true });


// Minimal PNG decoder (8-bit RGB/RGBA, non-interlaced: what Chromium writes).
function decodePng(buf) {
  let pos = 8, width = 0, height = 0, channels = 0;
  const idat = [];
  while (pos < buf.length) {
    const len = buf.readUInt32BE(pos);
    const type = buf.toString('ascii', pos + 4, pos + 8);
    const data = buf.subarray(pos + 8, pos + 8 + len);
    if (type === 'IHDR') {
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      channels = { 2: 3, 6: 4 }[data[9]];
      if (data[8] !== 8 || !channels || data[12] !== 0) throw new Error('unsupported PNG');
    } else if (type === 'IDAT') idat.push(data);
    pos += 12 + len;
  }
  const raw = zlib.inflateSync(Buffer.concat(idat));
  const stride = width * channels, out = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    const line = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    const filter = raw[y * (stride + 1)];
    for (let x = 0; x < stride; x++) {
      const a = x >= channels ? out[y * stride + x - channels] : 0;
      const b = y ? out[(y - 1) * stride + x] : 0;
      const c = x >= channels && y ? out[(y - 1) * stride + x - channels] : 0;
      let p = 0;
      if (filter === 1) p = a;
      else if (filter === 2) p = b;
      else if (filter === 3) p = (a + b) >> 1;
      else if (filter === 4) {
        const q = a + b - c, pa = Math.abs(q - a), pb = Math.abs(q - b), pc = Math.abs(q - c);
        p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      }
      out[y * stride + x] = (line[x] + p) & 255;
    }
  }
  return { width, height, channels, data: out };
}


// Distinct coarse colours in a screenshot: a flat frame has a handful.
function colours(file) {
  const img = decodePng(fs.readFileSync(file));
  const seen = new Set();
  for (let i = 0; i < img.data.length; i += img.channels * 7) {
    seen.add((img.data[i] >> 3) << 10 | (img.data[i + 1] >> 3) << 5 | (img.data[i + 2] >> 3));
  }
  return seen.size;
}

const check = (ok, what) => {
  if (!ok) throw new Error('FAILED: ' + what);
  console.log('ok: ' + what);
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

(async () => {
  const browser = await chromium.launch({
    args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'],
  });
  const context = await browser.newContext(
    phone ? { ...devices['iPhone 13'], hasTouch: true } : { viewport: { width: 960, height: 540 } });
  const page = await context.newPage();
  const errors = [], tiles = [], fetched = { bytes: 0 };  // fetched.bytes: what the page has downloaded of the map so far
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  page.on('response', (r) => {
    if (r.url().includes('/tiles/')) { tiles.push(r.url()); fetched.bytes += Number(r.headers()['content-length'] || 0); }
    if (r.status() >= 400 && !r.url().endsWith('favicon.ico')) errors.push(`${r.status()} ${r.url()}`);
  });

  // A software renderer draws slower than headless Chromium queues frames, so each frame waits for the GPU and then
  // leaves a gap for input. Pictures come straight off the canvas, in the task that drew them.
  await context.addInitScript(() => {
    const getContext = HTMLCanvasElement.prototype.getContext;
    let gl = null;
    HTMLCanvasElement.prototype.getContext = function (kind, ...rest) {
      const made = getContext.call(this, kind, ...rest);
      if (kind === 'webgl2' && made) gl = made;
      return made;
    };
    const raf = window.requestAnimationFrame.bind(window);
    window.requestAnimationFrame = (draw) => setTimeout(() => raf((now) => {
      draw(now);
      if (gl) gl.finish();
      if (window.takeFrame) {
        window.takeFrame(document.getElementById('view').toDataURL('image/png'));
        window.takeFrame = null;
      }
    }), 100);
  });
  const began = Date.now();
  await page.goto(url);
  const status = () => page.evaluate(() => window.ponderosa.status());
  const frame = async (name) => {
    const file = path.join(outDir, name + '.png');
    const url64 = await page.evaluate(() => new Promise((done) => { window.takeFrame = done; }));
    fs.writeFileSync(file, Buffer.from(url64.split(',')[1], 'base64'));
    return file;
  };


  // The whole-city site (build_site.py on build/fort-collins): the first frame, the overview, street search, then a long
  // flight that streams tiles in and unloads them behind. Asserts the tiles come only on demand and memory stays bounded.
  async function cityRun(first, firstMs, named) {
    const total = await page.evaluate(() => fetch('tiles/map.txt.gz').then((r) => new Response(r.body.pipeThrough(new DecompressionStream('gzip'))).text()).then((t) => (t.match(/^tile /gm) || []).length));
    check(total > 500, `the map lists the city: ${total} level 0 tiles`);
    const atStart = tiles.filter((u) => u.endsWith('.tile')).length;
    const firstBytes = fetched.bytes;
    console.log(`first frame at ${(firstMs / 1000).toFixed(1)} s: ${first.tiles} tiles on the GPU, ${atStart} tile requests, ${first.meshes} meshes, ${(firstBytes / 1048576).toFixed(1)} MB downloaded (${first.bytes} of them tiles and subtrees)`);
    check(atStart <= 60, `only the tiles the first view needs are requested (${atStart})`);
    check(firstBytes < 40 * 1048576, `the first view downloads ${(firstBytes / 1048576).toFixed(1)} MB (the whole city is ${total} level 0 tiles)`);
    await page.waitForFunction(() => window.ponderosa.map().ground, null, { timeout: 120000 });
    check(tiles.some((u) => u.endsWith('overview.bin.gz')), 'the overview downloaded and colours the maps');
    const startShot = await frame('city-start');
    check(colours(startShot) > 30, `the start frame is not flat (${colours(startShot)} colours)`);

    // Street search: type part of a name, pick the first match, and end up on that street.
    if (!named) console.log('skipped: this city was built without street names, so there is no street search');
    else {
      const open = async () => { if (phone) await page.locator('#panelBtn').tap(); else await page.keyboard.press('KeyH'); };
      await open();
      await page.locator('#streetSection').waitFor({ state: 'visible' });
      await page.locator('#streetSearch').fill('mountain');
      await page.waitForFunction(() => document.querySelectorAll('#streetList button').length > 0, null, { timeout: 10000 });
      const found = await page.locator('#streetList button').evaluateAll((bs) => bs.map((b) => b.textContent));
      check(found.every((n) => /mountain/i.test(n)), `street search finds ${found.length}: ${found.slice(0, 3).join(', ')}`);
      const before = await status();
      if (phone) await page.locator('#streetList li:nth-child(1) button').tap(); else await page.locator('#streetList li:nth-child(1) button').click();
      await page.waitForFunction((n) => document.getElementById('note').textContent === 'On ' + n, found[0], { timeout: 10000 });
      await page.waitForFunction(() => { const s = window.ponderosa.status(); return s.waiting === 0 && Math.abs(s.height - 1.7) < 1.5; }, null, { timeout: 120000 });
      const there = await status();
      check(Math.hypot(there.east - before.east, there.north - before.north) > 20 && there.street.includes('Mountain'), `going to ${found[0]} moves the player there (on "${there.street}")`);
      check(await page.locator('#panel').isHidden(), 'and the panel closes');
    }
    await page.focus('#view');
    await page.keyboard.press('KeyR');  // back to Old Town, facing along Mountain Ave: the flight stays over the city
    await sleep(1000);
    await page.waitForFunction(() => { const s = window.ponderosa.status(); return s.waiting === 0 && Math.abs(s.height - 1.7) < 1.5; }, null, { timeout: 120000 });

    // A long flight across the city, east then back, sampled every second.
    const heap0 = await page.evaluate(() => window.ponderosa.heap());
    await page.keyboard.press('KeyF');
    await page.keyboard.down('KeyE');
    await sleep(1500);
    await page.keyboard.up('KeyE');
    // A software renderer flies slowly, so the flight runs until it has covered the distance (or the time is up).
    const metres = Number(process.env.CITY_METRES || 2500), seconds = Number(process.env.CITY_SECONDS || 300);
    let peakTiles = 0, peakMeshes = 0, peakHeap = heap0, peakJs = 0;
    const from = await status();
    await page.keyboard.down('ShiftLeft');
    await page.keyboard.down('KeyW');
    for (let t = 0; t < seconds; t++) {
      await sleep(1000);
      const s = await status();
      if (Math.hypot(s.east - from.east, s.north - from.north) >= metres) break;
      peakTiles = Math.max(peakTiles, s.tiles);
      peakMeshes = Math.max(peakMeshes, s.peakMeshes);
      peakHeap = Math.max(peakHeap, await page.evaluate(() => window.ponderosa.heap()));
      peakJs = Math.max(peakJs, await page.evaluate(() => (performance.memory ? performance.memory.usedJSHeapSize : 0)));
    }
    await page.keyboard.up('KeyW');
    await page.keyboard.up('ShiftLeft');
    const far = await status();
    const flown = Math.hypot(far.east - from.east, far.north - from.north);
    const farShot = await frame('city-flight');
    check(colours(farShot) > 30, `the frame in flight is not flat (${colours(farShot)} colours)`);
    const asked = tiles.filter((u) => u.endsWith('.tile'));
    const distinct = new Set(asked).size;
    console.log(`flew ${flown.toFixed(0)} m: ${far.loads} tiles fetched, ${distinct} distinct requested (${asked.length} requests), ${(far.bytes / 1048576).toFixed(1)} MB of tiles, ` +
      `peak ${peakTiles} tiles / ${peakMeshes} meshes resident, wasm heap ${(heap0 / 1048576).toFixed(0)} to ${(peakHeap / 1048576).toFixed(0)} MB, JS heap ${(peakJs / 1048576).toFixed(0)} MB`);
    check(flown >= metres * 0.9, `the flight crossed ${flown.toFixed(0)} m of the city`);
    check(far.loads > 15, `tiles streamed in on the way (${far.loads})`);
    check(distinct < total, `tiles were requested on demand: ${distinct} files for a city of ${total} level 0 tiles`);
    check(peakTiles <= 80 && peakMeshes <= 256, `resident tiles and meshes stay bounded (${peakTiles} tiles, ${peakMeshes} meshes)`);
    check(peakHeap < 1.5 * 1073741824, `the wasm heap stays under 1.5 GB (${(peakHeap / 1048576).toFixed(0)} MB)`);
    await page.keyboard.press('KeyF');
  }

  try {
    // First frame: the page reports ready once the start's surroundings are on the GPU.
    await page.waitForFunction(() => window.ponderosa && window.ponderosa.status().ready === 1, null, { timeout: 240000 });
    await page.waitForFunction(() => document.getElementById('status').textContent.includes('tiles'), null, { timeout: 60000 });
    const first = await status();
    check(first.tiles >= 1 && first.meshes >= 1, `first frame: ${first.tiles} tiles, ${first.meshes} meshes`);
    const startShot = await frame('start');
    check(colours(startShot) > 30, `the first frame is not flat (${colours(startShot)} colours)`);

    // The start is on a street, facing along it, not inside a building or a pole.
    // A city built without `ponderosa names` has no street names, so it has no street under the start and no search.
    const named = await page.evaluate(() => document.getElementById('streetSection').classList.contains('has'));
    check(first.street !== '' || (city && !named), `the start is on a street: ${JSON.stringify(first.street)}`);
    check(Math.abs(first.height - 1.7) < 1.5, `and on the ground (${first.height} m up)`);
    if (!city || named) {
      await page.waitForFunction(() => window.ponderosa.status().signs > 0, null, { timeout: 60000 });
      check(true, 'street signs stand near the start');
    }
    await page.focus('#view');
    if (city) {
      await cityRun(first, Date.now() - began, named);
      check(errors.length === 0, 'no page errors or failed downloads' + (errors.length ? ': ' + errors.slice(0, 5).join('; ') : ''));
      await browser.close();
      console.log('smoke passed');
      return;
    }
    if (!phone) {
      // Walk forward with the real key and read how far it went.
      await page.keyboard.down('KeyW');
      await sleep(4000);
      await page.keyboard.up('KeyW');
      const walked = await status();
      const moved = Math.hypot(walked.x - first.x, walked.z - first.z);
      check(moved > 1, `W walks forward (${moved.toFixed(1)} m)`);

      // Look with the mouse: a drag across the canvas turns the player.
      await page.mouse.move(480, 270);
      await page.mouse.down();
      await page.mouse.move(580, 270, { steps: 5 });
      await page.mouse.up();
      await sleep(500);
      const turned = await status();
      check(Math.abs(turned.yaw - walked.yaw) > 5, `the mouse turns the view (${walked.yaw} to ${turned.yaw})`);

      // F takes off, and flight climbs; F again lands.
      await page.keyboard.press('KeyF');
      await page.keyboard.down('KeyE');
      await sleep(2500);
      // A slow machine draws few frames, and each moves only so far: hold on until it has climbed, up to 20 s more.
      await page.waitForFunction(() => window.ponderosa.status().height > 5, null, { timeout: 20000 }).catch(() => {});
      await page.keyboard.up('KeyE');
      const up = await status();
      check(up.flying === 1 && up.height > 5, `F flies and E climbs (${up.height} m up)`);
      check(await page.locator('#flyBtn').getAttribute('aria-pressed') === 'true', 'the Fly button shows it');
      await page.keyboard.press('KeyF');
      await sleep(1500);
      check((await status()).flying === 0, 'F lands');
      await page.keyboard.press('KeyR');
      await page.waitForFunction(([x, z]) => { const s = window.ponderosa.status(); return Math.hypot(s.x - x, s.z - z) < 3; }, [first.x, first.z], { timeout: 30000 });
      const home = await status();
      check(home.yaw >= 0 && home.yaw < 360 && Math.abs(home.yaw - first.yaw) < 1, `the facing reads the same after R (${first.yaw} then ${home.yaw}, never negative)`);
      check(Math.hypot(home.x - first.x, home.z - first.z) < 3 && Math.abs(((home.yaw - first.yaw + 540) % 360 + 360) % 360 - 180) < 3, `R returns to the start, facing the same way (start ${first.x} ${first.z} facing ${first.yaw}; now ${home.x} ${home.z} facing ${home.yaw}, ${home.flying ? 'flying' : 'walking'} ${home.height} m up, ${home.tiles} tiles)`);
    } else {
      const cdp = await context.newCDPSession(page);
      const touch = (type, points) => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: points });
      const middle = async (sel) => {
        const b = await page.locator(sel).boundingBox();
        return { x: b.x + b.width / 2, y: b.y + b.height / 2 };
      };
      const view = page.viewportSize();
      check(await page.evaluate(() => document.body.classList.contains('touch')), 'a phone gets the touch controls');
      check(await page.locator('#hint').isHidden(), 'and no keyboard hint');
      for (const sel of ['#flyBtn', '#panelBtn', '#stick', '#jumpBtn']) {
        const b = await page.locator(sel).boundingBox();
        check(b && b.width >= 44 && b.height >= 44 && b.x >= 0 && b.y >= 0 && b.x + b.width <= view.width && b.y + b.height <= view.height,
          `${sel} is on screen and big enough`);
      }
      const canvas = await page.locator('#view').boundingBox();
      check(canvas.width === view.width && canvas.height === view.height, `the canvas fills the ${view.width}x${view.height} screen`);
      const dpr = await page.evaluate(() => ({ dpr: devicePixelRatio, w: document.getElementById('view').width, h: document.getElementById('view').height }));
      check(dpr.w <= Math.ceil(view.width * 1.5) + 1 && dpr.w >= view.width, `the drawing buffer is capped for a phone (${dpr.w}x${dpr.h} at ${dpr.dpr}x)`);
      // The stick walks while a second finger looks.
      const c = await middle('#stick');
      const before = await status();
      await touch('touchStart', [{ x: c.x, y: c.y, id: 1 }]);
      await touch('touchMove', [{ x: c.x, y: c.y - 40, id: 1 }]);
      await touch('touchStart', [{ x: c.x, y: c.y - 40, id: 1 }, { x: 300, y: 300, id: 2 }]);
      for (let i = 1; i <= 6; i++) {
        await touch('touchMove', [{ x: c.x, y: c.y - 40, id: 1 }, { x: 300 - i * 6, y: 300, id: 2 }]);
        await sleep(120);
      }
      await sleep(2500);
      await touch('touchEnd', []);
      const after = await status();
      const moved = Math.hypot(after.x - before.x, after.z - before.z);
      check(moved > 0.5, `the stick walks (${moved.toFixed(1)} m)`);
      check(Math.abs(after.yaw - before.yaw) > 3, `a second finger looks at the same time (${before.yaw} to ${after.yaw})`);
      await sleep(600);
      const stopped = await status();
      await sleep(800);
      const still = await status();
      check(Math.hypot(still.x - stopped.x, still.z - stopped.z) < 0.2, 'letting go of the stick stops');
      // The kit's "drawing slowly" bar must cover neither the Jump button nor the panel's Close button: the element hit at the middle of each is that button.
      const hitIs = (sel) => page.evaluate((s) => { const b = document.querySelector(s).getBoundingClientRect(); const t = document.elementFromPoint(b.x + b.width / 2, b.y + b.height / 2); return !!t && t.closest(s) !== null; }, sel);
      await page.evaluate(() => window.StrataLoader.slow());
      check(await page.locator('.sk-slow').count() === 1, 'the slow bar can be shown');
      check(await hitIs('#jumpBtn'), 'the slow bar does not cover the Jump button');
      await page.locator('#panelBtn').tap();
      await page.locator('#panelClose').waitFor({ state: 'visible' });
      await page.locator('#panelClose').scrollIntoViewIfNeeded();
      check(await hitIs('#panelClose'), "the slow bar does not cover the panel's Close button");
      await page.locator('#panelClose').tap();
      await page.evaluate(() => document.querySelector('.sk-slow').remove());
      // Jump.
      const leap = await middle('#jumpBtn');
      await touch('touchStart', [{ x: leap.x, y: leap.y, id: 5 }]);
      await touch('touchEnd', []);
      await page.waitForFunction(() => window.ponderosa.status().height > 1.9, null, { timeout: 30000 });
      check(true, 'the Jump button jumps');
      // Fly, climb with the arrow, land.
      await page.locator('#flyBtn').tap();
      await sleep(400);
      check((await status()).flying === 1 && await page.locator('#upBtn').isVisible() && await page.locator('#jumpBtn').isHidden(), 'the Fly button takes off and shows the climb arrows');
      const upBtn = await middle('#upBtn');
      await touch('touchStart', [{ x: upBtn.x, y: upBtn.y, id: 4 }]);
      await sleep(2500);
      await touch('touchEnd', []);
      const high = await status();
      check(high.height > 5, `the up arrow climbs (${high.height} m up)`);
      await page.locator('#flyBtn').tap();
      await sleep(1500);
      check((await status()).flying === 0, 'the Fly button lands');
      await page.locator('#panelBtn').tap();
      await page.locator('#panelClose').waitFor({ state: 'visible' });
      check(await page.locator('#senseLess').isHidden(), 'a touch screen is not offered mouse sensitivity');
      const pb = await page.locator('#panel').boundingBox();
      check(pb.x >= 0 && pb.y >= 0 && pb.x + pb.width <= view.width && pb.y + pb.height <= view.height, 'the controls panel fits the screen');
      await page.locator('#panelClose').tap();
      for (const [w, h] of [[390, 844], [320, 568], [844, 390], [568, 320]]) {
        await page.setViewportSize({ width: w, height: h });
        await sleep(400);
        const boxes = {};
        for (const sel of ['#stick', '#jumpBtn', '#flyBtn', '#panelBtn']) boxes[sel] = await page.locator(sel).boundingBox();
        const inside = Object.values(boxes).every((b) => b && b.x >= 0 && b.y >= 0 && b.x + b.width <= w && b.y + b.height <= h);
        const a = boxes['#stick'], b = boxes['#jumpBtn'];
        const apart = a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y;
        check(inside && apart, `at ${w}x${h} the controls fit and do not overlap`);
      }
      await page.setViewportSize(view);
      await sleep(400);
    }

    // Time of day: the keys and the buttons both move the sun, and night lights the lamps.
    const phoneTap = async (sel) => { if (phone) await page.locator(sel).tap(); else await page.locator(sel).click(); await sleep(300); };
    await phoneTap('#panelBtn');
    await page.locator('#timePresets').waitFor({ state: 'visible' });
    await phoneTap('#timePresets button[data-time="3"]');
    check(await page.textContent('#clock') === '23:00', `the Night button sets the clock (${await page.textContent('#clock')})`);
    await page.waitForFunction(() => window.ponderosa.night().level > 0.5, null, { timeout: 30000 });
    const night = await page.evaluate(() => window.ponderosa.night());
    check(night.level > 0.5, `night has come (level ${night.level}, ${night.lamps} lamps, ${night.points} lit)`);
    await page.waitForFunction(() => { const n = window.ponderosa.night(); return n.lamps > 0 && n.points > 0; }, null, { timeout: 60000 });
    check(true, 'the lamps are lit: posts, pools and lights');
    await phoneTap('#panelClose');
    const nightShot = await frame('night');
    check(colours(nightShot) > 30, `the night frame is not flat (${colours(nightShot)} colours)`);
    await page.waitForFunction(() => /23:00/.test(document.getElementById('status').textContent), null, { timeout: 30000 });
    check(true, 'the status panel shows the time');
    if (!phone) {
      await page.keyboard.press('Digit2');
      await page.waitForFunction(() => window.ponderosa.night().level < 0.05, null, { timeout: 30000 });
      check(true, '2 brings noon back and the lamps go out');
      await page.keyboard.press('BracketRight');
      await page.keyboard.press('BracketRight');
      await page.waitForFunction(() => /13:00/.test(document.getElementById('status').textContent), null, { timeout: 30000 });
      check(true, ']  moves the time on (13:00)');
      await page.keyboard.press('Digit1');
      await page.waitForFunction(() => /05:45/.test(document.getElementById('status').textContent), null, { timeout: 30000 });
      check(true, '1 is dawn (05:45)');
    } else {
      await phoneTap('#panelBtn');
      await phoneTap('#timePresets button[data-time="1"]');
      await page.waitForFunction(() => window.ponderosa.night().level < 0.05, null, { timeout: 30000 });
      check(await page.textContent('#clock') === '12:00', 'Noon brings the day back');
      await phoneTap('#panelClose');
    }

    // Places (G) and the guided walk (T): the landmarks the tiles cover, going to one, and the walk's next/skip/stop text.
    {
      const tap = async (sel) => { if (phone) await page.locator(sel).tap(); else await page.locator(sel).click(); await sleep(300); };
      const settled = () => page.waitForFunction(() => { const s = window.ponderosa.status(); return s.waiting === 0 && Math.abs(s.height - 1.7) < 1.5; }, null, { timeout: 120000 });
      if (phone) await tap('#panelBtn'); else await page.keyboard.press('KeyG');
      check(await page.locator('#panel').isVisible() && await page.locator('#placesSection').isVisible(), 'G (or Controls) shows the Places section');
      const names = await page.locator('#placeList button').evaluateAll((bs) => bs.map((b) => b.children[1].textContent));
      check(names.length >= 3, `Places lists the landmarks the map covers: ${names.slice(0, 4).join(', ')} (${names.length})`);
      const before = await status();
      if (phone) await tap('#placeList li:nth-child(2) button'); else await page.keyboard.press('Digit2');
      await page.waitForFunction(() => /^At /.test(document.getElementById('note').textContent), null, { timeout: 10000 });
      check((await page.textContent('#note')) === `At ${names[1]}`, `going to number 2 says "At ${names[1]}"`);
      check(await page.locator('#panel').isHidden(), 'and closes the panel');
      await settled();
      const there = await status();
      check(Math.hypot(there.east - before.east, there.north - before.north) > 20, `the player moved to the landmark (${before.east} ${before.north} to ${there.east} ${there.north})`);
      const nextRe = /Next: .+, (\d+ m|[\d.]+ km) (ahead|ahead-right|to your right|behind-right|behind you|behind-left|to your left|ahead-left)/;
      if (phone) { await tap('#panelBtn'); await tap('#walkBtn'); } else await page.keyboard.press('KeyT');
      await page.waitForFunction(() => document.body.classList.contains('walking'), null, { timeout: 10000 });
      const shown = phone ? '#walk' : '#status';
      // Started on a landmark, the walk reaches it at once and moves on, so wait for the one after.
      await page.waitForFunction(([sel, here]) => { const t = document.querySelector(sel).textContent; return /Next: /.test(t) && !t.includes('Next: ' + here + ','); }, [shown, names[1]], { timeout: 10000 });
      const first = (await page.textContent(shown)).match(nextRe);
      check(first, `T starts the walk: ${first && first[0]}`);
      if (phone) await tap('#walkBtn'); else await page.keyboard.press('KeyT');
      await page.waitForFunction((t) => document.getElementById('note').textContent.startsWith('Skipped to ') && document.getElementById('note').style.display === 'block', null, { timeout: 10000 });
      await page.waitForFunction(([sel, was]) => !document.querySelector(sel).textContent.includes(was), [shown, first[0].split(',')[0]], { timeout: 10000 });
      const second = (await page.textContent(shown)).match(nextRe);
      check(second && second[0].split(',')[0] !== first[0].split(',')[0], `T skips to the next landmark: ${second && second[0]}`);
      if (phone) { await tap('#walkStopBtn'); await tap('#panelClose'); } else await page.keyboard.press('Shift+KeyT');
      await page.waitForFunction(() => !document.body.classList.contains('walking'), null, { timeout: 10000 });
      await page.waitForFunction((sel) => !/Next: /.test(document.querySelector(sel).textContent), shown, { timeout: 10000 });
      check(true, 'Shift+T (or Stop walk) ends the walk and the text goes');
      check((await page.textContent('#note')) === 'Guided walk stopped', 'and says so');
      if (!phone) await page.keyboard.press('Escape');
      await page.focus('#view');
    }

    // The map: the corner minimap (M hides and shows it), the large map (Shift+M, or a tap on the minimap), zooming it,
    // and going to a spot or a landmark from it. Pictures of the map canvas come off the canvas itself.
    {
      const mapState = () => page.evaluate(() => window.ponderosa.map());
      const flat = (url64) => colours(Buffer.from(url64.split(',')[1], 'base64'));
      const mapShot = async (name) => {
        const url64 = await page.evaluate(() => document.getElementById('map').toDataURL('image/png'));
        const file = path.join(outDir, name + '.png');
        fs.writeFileSync(file, Buffer.from(url64.split(',')[1], 'base64'));
        return file;
      };
      const tapMap = async (sel) => { if (phone) await page.locator(sel).tap(); else await page.locator(sel).click(); await sleep(400); };
      await page.waitForFunction(() => window.ponderosa.map().roads > 0 || !document.body.classList.contains('map-on'), null, { timeout: 30000 });
      let m = await mapState();
      check(m.shown && await page.locator('#map').isVisible(), 'the minimap is in its corner');
      await sleep(400);
      check(colours(await mapShot('map-mini')) > 8, 'and shows land and roads, not a blank square');
      const mini = await page.locator('#map').boundingBox(), view = page.viewportSize();
      check(mini.x >= 0 && mini.y >= 0 && mini.x + mini.width <= view.width && mini.y + mini.height <= view.height, `it fits the ${view.width}x${view.height} screen (${mini.width.toFixed(0)} px square)`);
      for (const sel of ['#flyBtn', '#panelBtn', '#mapBtn']) {
        const b = await page.locator(sel).boundingBox();
        check(b.x + b.width <= mini.x || b.x >= mini.x + mini.width || b.y + b.height <= mini.y || b.y >= mini.y + mini.height, `and does not cover ${sel}`);
      }
      if (phone) { for (const sel of ['#stick', '#jumpBtn']) { const b = await page.locator(sel).boundingBox(); check(!b || b.x + b.width <= mini.x || b.x >= mini.x + mini.width || b.y + b.height <= mini.y || b.y >= mini.y + mini.height, `and does not cover ${sel}`); } }
      // M hides and shows it (a phone has the Map button).
      if (phone) await tapMap('#mapBtn'); else { await page.keyboard.press('KeyM'); await sleep(200); }
      check(await page.locator('#map').isHidden(), 'M (or the Map button) hides the minimap');
      if (phone) await tapMap('#mapBtn'); else { await page.keyboard.press('KeyM'); await sleep(200); }
      check(await page.locator('#map').isVisible(), 'and brings it back');
      // Large: the whole area, zoomed and moved, with a tap going there.
      const fromHere = await status();
      if (phone) await tapMap('#map'); else { await page.keyboard.press('Shift+KeyM'); await sleep(400); }
      m = await mapState();
      check(m.big && await page.evaluate(() => document.body.classList.contains('map-open')), 'Shift+M (or a tap on the minimap) opens the large map');
      check(await page.locator('#map').evaluate((c) => c.getBoundingClientRect().width >= innerWidth - 1), 'it takes the whole screen');
      check(colours(await mapShot('map-big')) > 8, 'and draws the area');
      const whole = (await mapState()).cam;
      const centre = {x: view.width / 2, y: view.height / 2};
      if (phone) { await page.locator('#mapIn').tap(); await sleep(200); await page.locator('#mapIn').tap(); await sleep(300); }
      else { await page.mouse.move(centre.x, centre.y); await page.mouse.wheel(0, -500); await sleep(300); }
      const closer = (await mapState()).cam;
      check(closer && (!whole || closer.mpp < (whole.mpp || Infinity)) && closer.fitted === false, `zooming in shows less ground to a pixel (${whole && whole.mpp.toFixed(1)} to ${closer && closer.mpp.toFixed(1)} m)`);
      check(colours(await mapShot('map-zoom')) > 8, 'the zoomed map is not blank');
      await tapMap('#mapWhole');
      check((await mapState()).cam === null || (await mapState()).cam.fitted !== false, 'All fits the whole area again');
      // While it is open the keys belong to it: W does not walk behind it.
      const parked = await status();
      if (!phone) { await page.keyboard.down('KeyW'); await sleep(500); await page.keyboard.up('KeyW'); }
      const still = await status();
      check(Math.hypot(still.x - parked.x, still.z - parked.z) < 0.3, 'nothing walks behind the open map');
      // A tap on a landmark's pin goes to that landmark; a tap on bare ground goes there. The map is zoomed in and centred first
      // (a test hook), so the tap lands to the metre.
      const pins = await page.evaluate(() => window.ponderosa.mapPlaces());
      check(pins.length >= 3 && pins.every((p) => Number.isFinite(p.east) && Number.isFinite(p.north)), `the landmarks have places on the map (${pins.length})`);
      // At the whole-city view most pins still show their number, or the legend would point at nothing.
      const numbered = await page.evaluate(() => window.ponderosa.mapNumbered());
      check(numbered.length * 2 >= pins.length, `the whole-city view numbers ${numbered.length} of ${pins.length} pins`);
      check(await page.evaluate(() => { const b = document.getElementById('mapBtn'); return b.scrollWidth <= b.clientWidth; }), '"Close map" fits its button');
      // The legend (where there is room) lists the same landmarks, and two pins on top of each other can each be picked.
      if (view.width >= 700 && view.height >= 480) {
        check(await page.locator('#mapLegend').isVisible() && (await page.locator('#mapLegend li').count()) === pins.length, `the legend lists the ${pins.length} landmarks by number`);
      } else check(await page.locator('#mapLegend').isHidden(), 'a narrow screen has no legend (the pins carry numbers)');
      {
        let best = null;
        for (let i = 0; i < pins.length; i++) for (let j = i + 1; j < pins.length; j++) {
          const d = Math.hypot(pins[i].east - pins[j].east, pins[i].north - pins[j].north);
          if (!best || d < best.d) best = {i, j, d};
        }
        const wholeCam = (await mapState()).cam;
        const mpp = wholeCam ? wholeCam.mpp : 1;
        // Only meaningful when they overlap at this zoom (within the hit radius): the whole city does, the small area may not.
        if (best.d / mpp < 14) {
          const mid = await page.evaluate(([e, n]) => { const b = document.getElementById('map').getBoundingClientRect(), c = window.ponderosa.map().cam; return {x: b.left + b.width / 2 + (e - c.east) / c.mpp, y: b.top + b.height / 2 - (n - c.north) / c.mpp}; }, [(pins[best.i].east + pins[best.j].east) / 2, (pins[best.i].north + pins[best.j].north) / 2]);
          const seen = new Set();
          for (let k = 0; k < 3; k++) { if (phone) await page.touchscreen.tap(mid.x, mid.y); else await page.mouse.click(mid.x, mid.y); await sleep(450); const st = await mapState(); if (st.big && st.picked >= 0) seen.add(st.picked); }
          check(seen.has(best.i) && seen.has(best.j), `overlapping pins ${best.i + 1} and ${best.j + 1} can each be picked by tapping the same spot again (${[...seen].map((n) => n + 1)})`);
          await page.evaluate(() => document.getElementById('mapPickClose').click());
        } else check(true, `the closest pins (${best.d.toFixed(0)} m) do not overlap at this zoom (skipped)`);
      }
      const press = async (x, y) => { if (phone) await page.touchscreen.tap(x, y); else await page.mouse.click(x, y); await sleep(500); };
      const closeIn = async (east, north) => {
        // All the way in: the library and Library Park are 49 m apart, so any further out their pins still overlap and a click only picks.
        for (let i = 0; i < 9; i++) { await page.evaluate(() => document.getElementById('mapIn').click()); await sleep(100); }
        await page.evaluate(([e, n]) => window.ponderosa.mapPanTo(e, n), [east, north]);
        await sleep(300);
      };
      // (a small area cannot be moved far from the middle, so the pin's place is worked out from the camera)
      const at = (east, north) => page.evaluate(([e, n]) => {
        const box = document.getElementById('map').getBoundingClientRect(), cam = window.ponderosa.map().cam;
        return {x: box.left + box.width / 2 + (e - cam.east) / cam.mpp, y: box.top + box.height / 2 - (n - cam.north) / cam.mpp};
      }, [east, north]);
      await closeIn(pins[2].east, pins[2].north);
      const pinAt = await at(pins[2].east, pins[2].north);
      check(pinAt.x > 0 && pinAt.y > 0 && pinAt.x < view.width && pinAt.y < view.height, `the pin is on the zoomed map (${pinAt.x.toFixed(0)}, ${pinAt.y.toFixed(0)})`);
      await press(pinAt.x, pinAt.y);
      if (phone) {  // a finger only picks: the name and a Go button come first
        check((await mapState()).picked === 2 && await page.locator('#mapPick').isVisible() && (await page.textContent('#mapPickName')).includes(pins[2].name), `a first tap on a pin names it and offers Go: ${await page.textContent('#mapPickName')}`);
        check((await mapState()).big, 'and has not left the map yet');
        await page.locator('#mapPickGo').tap();
      }
      await page.waitForFunction(() => /^At /.test(document.getElementById('note').textContent), null, { timeout: 10000 });
      check(!(await mapState()).big && /^At /.test(await page.textContent('#note')), `a tap on a landmark's pin goes there and closes the map: ${await page.textContent('#note')}`);
      await page.waitForFunction(() => window.ponderosa.status().waiting === 0, null, { timeout: 60000 });
      const atPin = await status();
      check(Math.hypot(atPin.east - pins[2].east, atPin.north - pins[2].north) < 60, `and the player is beside it (${Math.hypot(atPin.east - pins[2].east, atPin.north - pins[2].north).toFixed(0)} m)`);
      // Bare ground, 150 m from the pin and off any other landmark's pin.
      if (phone) await tapMap('#map'); else { await page.keyboard.press('Shift+KeyM'); await sleep(400); }
      const ground = {east: atPin.east + 90, north: atPin.north - 90};
      await closeIn(ground.east, ground.north);
      const groundAt = await at(ground.east, ground.north);
      await press(groundAt.x, groundAt.y);
      const goneTo = await status();
      check(!(await mapState()).big, 'a tap on bare ground closes the map');
      check(Math.hypot(goneTo.east - atPin.east, goneTo.north - atPin.north) > 20, `and goes there (moved ${Math.hypot(goneTo.east - atPin.east, goneTo.north - atPin.north).toFixed(0)} m)`);
      // Esc (or Close map) goes back without moving.
      if (phone) await tapMap('#map'); else { await page.keyboard.press('Shift+KeyM'); await sleep(400); }
      const beforeEsc = await status();
      if (!phone) await page.keyboard.press('Escape'); else await tapMap('#mapBtn');
      await sleep(300);
      const afterEsc = await status();
      check(!(await mapState()).big && await page.locator('#map').isVisible(), 'Esc (or Close map) goes back to the game with the minimap in its corner');
      check(Math.hypot(afterEsc.east - beforeEsc.east, afterEsc.north - beforeEsc.north) < 30, 'and does not move the player');
      if (!phone) await page.focus('#view');
    }

    // Bookmarks: save a spot (named, and with B), go back to it from elsewhere, delete and undo, and keep them in the browser.
    {
      const settled = () => page.waitForFunction(() => { const s = window.ponderosa.status(); return s.waiting === 0 && !s.flying && Math.abs(s.height - 1.7) < 1.5; }, null, { timeout: 120000 });
      const stored = () => page.evaluate(() => JSON.parse(localStorage.getItem('ponderosa.bookmarks') || '[]'));
      check((await stored()).length === 0, 'a new visitor has no bookmarks');
      const here = await status();
      await phoneTap('#panelBtn');
      await page.locator('#bookmarkSection').waitFor({ state: 'visible' });
      await page.locator('#bookmarkName').fill('  Corner   shop ');
      await phoneTap('#bookmarkSave');
      let marks = await stored();
      check(marks.length === 1 && marks[0].name === 'Corner shop' && Math.abs(marks[0].e - here.east) < 3 && Math.abs(marks[0].n - here.north) < 3 && marks[0].m === 0,
        `Save keeps the spot under its name, tidied: ${JSON.stringify(marks[0])}`);
      check((await page.textContent('#bookmarkList')).includes('Corner shop'), 'and the list shows it');
      check((await page.inputValue('#bookmarkName')) === '', 'and the name box is empty again');
      // From the air, with B: the name is the street or "Spot N", and the spot is flying.
      await phoneTap('#panelClose');
      await page.focus('#view');
      if (phone) await page.locator('#flyBtn').tap(); else await page.keyboard.press('KeyF');
      await page.waitForFunction(() => window.ponderosa.status().flying === 1, null, { timeout: 10000 });
      if (!phone) {
        await page.keyboard.press('KeyB');
        marks = await stored();
        check(marks.length === 2 && marks[1].m === 2, `B saves where the player flies (${JSON.stringify(marks[1])})`);
        check((await page.textContent('#note')).startsWith('Saved '), 'and says so');
      } else {
        await phoneTap('#panelBtn');
        await phoneTap('#bookmarkSave');
        await phoneTap('#panelClose');
        marks = await stored();
        check(marks.length === 2 && marks[1].m === 2, 'Save keeps the flying spot');
      }
      // Away from both: back to the start on the ground, then go to the first bookmark.
      await page.keyboard.press('KeyR');
      await settled();
      await phoneTap('#panelBtn');
      await phoneTap('#bookmarkList .bookmark:nth-child(1) button:first-child');
      await page.waitForFunction(() => /^Back at /.test(document.getElementById('note').textContent), null, { timeout: 10000 });
      await settled();
      const back = await status();
      check(Math.hypot(back.east - marks[0].e, back.north - marks[0].n) < 6, `a bookmark takes the player back to it (${back.east} ${back.north} vs ${marks[0].e} ${marks[0].n})`);
      check(await page.locator('#panel').isHidden(), 'and closes the panel');
      // The flying one puts the player in the air again, as high as saved.
      await phoneTap('#panelBtn');
      await phoneTap('#bookmarkList .bookmark:nth-child(2) button:first-child');
      await page.waitForFunction((h) => { const s = window.ponderosa.status(); return s.flying === 1 && s.waiting === 0 && Math.abs(s.height - h) < 1; }, marks[1].h, { timeout: 120000 });
      const up = await status();
      check(up.flying === 1 && Math.hypot(up.east - marks[1].e, up.north - marks[1].n) < 6, `the flying bookmark returns to the air, as high as saved (${up.height} m up, saved at ${marks[1].h})`);
      if (phone) await page.locator('#flyBtn').tap(); else await page.keyboard.press('KeyF');
      await sleep(500);
      // Delete one: the row turns into an Undo row, and Undo puts it back in place.
      await phoneTap('#panelBtn');
      await phoneTap('#bookmarkList .bookmark:nth-child(1) button:last-child');
      check((await stored()).length === 1 && (await page.textContent('#bookmarkList')).includes('Undo: put back Corner shop'), 'x deletes a bookmark and offers Undo');
      await phoneTap('#bookmarkList .bookmarkUndo');
      marks = await stored();
      check(marks.length === 2 && marks[0].name === 'Corner shop', 'Undo puts it back where it was');
      // Closing the panel settles a delete.
      await phoneTap('#bookmarkList .bookmark:nth-child(2) button:last-child');
      await phoneTap('#panelClose');
      await phoneTap('#panelBtn');
      check((await stored()).length === 1 && !(await page.textContent('#bookmarkList')).includes('Undo'), 'closing the panel keeps the delete, and the Undo row is gone');
      await phoneTap('#panelClose');
      await page.focus('#view');
    }

    // Settings: change them, and they are still changed after a reload.
    await phoneTap('#panelBtn');
    const viewBefore = await page.textContent('#viewOut');
    await phoneTap('#viewMore');
    const viewAfter = await page.textContent('#viewOut');
    check(viewBefore !== viewAfter, `the view distance changes (${viewBefore} to ${viewAfter})`);
    await page.locator('#invert').check();
    if (!phone) {
      await phoneTap('#senseMore');
      check(await page.textContent('#senseOut') === '1.25x', 'look sensitivity steps up');
    }
    const stored = await page.evaluate(() => JSON.parse(localStorage.getItem('ponderosa.settings')));
    check(stored.invert === true && stored.panel === true && stored.view === Number.parseInt(viewAfter), `the settings are kept in the browser: ${JSON.stringify(stored)}`);
    if (!phone) {
      // Inverted: dragging down now looks up (the pitch rises), where it looked down before.
      await page.keyboard.press('Escape');
      check(await page.locator('#panel').isHidden(), 'Escape closes the panel');
      const p0 = (await status()).pitch;
      await page.mouse.move(480, 270);
      await page.mouse.down();
      await page.mouse.move(480, 330, { steps: 5 });
      await page.mouse.up();
      await sleep(500);
      const p1 = (await status()).pitch;
      check(p1 > p0 + 2, `inverted: dragging down looks up (${p0} to ${p1})`);
      await page.keyboard.press('KeyH');  // leave the panel open: that is kept too
      check(await page.locator('#panel').isVisible(), 'H opens the panel');
    }
    await page.reload({ waitUntil: 'commit', timeout: 60000 });
    await page.waitForFunction(() => window.ponderosa && window.ponderosa.status().ready === 1, null, { timeout: 240000 });
    await page.waitForFunction(() => document.getElementById('status').textContent.includes('tiles'), null, { timeout: 60000 });
    check(await page.locator('#invert').isChecked(), 'after a reload, invert is still on');
    if (!phone) check(await page.textContent('#senseOut') === '1.25x', 'and so is the sensitivity');
    check(await page.locator('#panel').isVisible(), 'and the panel is open, as it was left');
    if (!phone) {
      await page.keyboard.press('Escape');
      await page.keyboard.press('Tab');
      check(await page.locator('#status').isHidden(), 'Tab hides the status box');
      await page.reload({ waitUntil: 'commit', timeout: 60000 });
      await page.waitForFunction(() => window.ponderosa && window.ponderosa.status().ready === 1, null, { timeout: 240000 });
      check(await page.locator('#status').isHidden(), 'and it stays hidden after a reload');
    }
    await page.evaluate(() => localStorage.clear());

    // Carrying on and sharing: the last spot is kept and offered on the next visit, and a link opens at the spot it names.
    {
      const phoneTapHere = async (sel) => { if (phone) await page.locator(sel).tap(); else await page.locator(sel).click(); await sleep(300); };
      const panelOpen = () => page.locator('#panel').isVisible();
      const closePanel = async () => { if (await panelOpen()) await phoneTapHere('#panelClose'); };
      const settled = () => page.waitForFunction(() => { const s = window.ponderosa.status(); return s.waiting === 0 && !s.flying && Math.abs(s.height - 1.7) < 1.5; }, null, { timeout: 120000 });
      const ready = async () => {
        await page.waitForFunction(() => window.ponderosa && window.ponderosa.status().ready === 1, null, { timeout: 240000 });
        await page.waitForFunction(() => document.getElementById('status').textContent.includes('tiles'), null, { timeout: 60000 });
      };
      await closePanel();
      const start = await status();
      await phoneTapHere('#panelBtn');
      await phoneTapHere('#placeList li:nth-child(2) button');
      await settled();
      const A = await status();
      check(Math.hypot(A.east - start.east, A.north - start.north) > 30, 'a landmark is far enough from the start to tell the two apart');
      await page.waitForFunction((a) => { const k = JSON.parse(localStorage.getItem('ponderosa.spot') || 'null'); return k && Math.abs(k.e - a.east) < 3 && Math.abs(k.n - a.north) < 3; }, A, { timeout: 30000 });
      check(true, 'the last spot is kept in the browser while the player moves');
      await page.reload({ waitUntil: 'commit', timeout: 60000 });
      await ready();
      await page.locator('#continueBtn').waitFor({ state: 'visible', timeout: 10000 });
      check(await panelOpen(), 'a returning visit that ended elsewhere opens the panel with a Continue button');
      await phoneTapHere('#continueBtn');
      await settled();
      const back = await status();
      check(Math.hypot(back.east - A.east, back.north - A.north) < 6, `Continue goes back to where the last visit ended (${back.east} ${back.north} vs ${A.east} ${A.north})`);
      check(await page.locator('#continueBtn').isHidden() && !(await panelOpen()), 'and the button goes, with the panel');
      // A link: made on request, and followed on the next load instead of the last spot.
      await phoneTapHere('#panelBtn');
      await phoneTapHere('#shareBtn');
      const link = await page.inputValue('#shareLink');
      const spot = new URL(link).searchParams;
      check(new URL(link).pathname === new URL(url).pathname && ['e', 'n', 'y', 'p', 'h', 'm'].every((k) => spot.has(k)), `Share makes a link to the spot: ${link}`);
      check(Math.abs(Number(spot.get('e')) - A.east) < 6 && Number(spot.get('m')) === 0, 'and it names where the player is, on foot');
      await closePanel();
      await page.goto(link + '&quality=0&reach=250', { waitUntil: 'commit', timeout: 60000 });
      await ready();
      await settled();
      const linked = await status();
      check(Math.hypot(linked.east - A.east, linked.north - A.north) < 6, `following the link opens at the spot (${linked.east} ${linked.north})`);
      check(await page.locator('#continueBtn').isHidden(), 'and a link wins over Continue');
      await page.goto(url.split('?')[0] + '?e=abc&n=1&quality=0&reach=250', { waitUntil: 'commit', timeout: 60000 });
      await ready();
      await page.waitForFunction(() => /could not be read/.test(document.getElementById('note').textContent), null, { timeout: 10000 });
      check(true, 'a link that cannot be read is said so, and the usual start is used');
    }

    // The status panel shows where the player is.
    await page.waitForFunction(() => /Walking/.test(document.getElementById('status').textContent), null, { timeout: 30000 });
    const text = await page.textContent('#status');
    check(/Walking/.test(text) && /east \d+/.test(text) && /\d+ tiles/.test(text), `status panel: ${JSON.stringify(text)}`);
    check(tiles.length >= 2, `${tiles.length} requests for the map, made on demand`);
    check(errors.length === 0, 'no page errors or failed downloads' + (errors.length ? ': ' + errors.join('; ') : ''));
  } catch (e) {
    console.error(String(e));
    try { await page.screenshot({ path: path.join(outDir, 'failure.png'), timeout: 20000 }); } catch (_) { /* no picture */ }
    if (errors.length) console.error('page errors:', errors.join('; '));
    await browser.close();
    process.exit(1);
  }
  await browser.close();
  console.log('smoke passed');
})();
