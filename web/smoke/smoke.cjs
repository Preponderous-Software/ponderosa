// Smoke test for Ponderosa's browser build in headless Chromium (Playwright).
//
//   node web/smoke/smoke.cjs <url> <out-dir>
//
// Plays the way a person does, with real key presses and mouse moves through the browser's input layer: waits for the
// first frame, checks the frame is not flat, walks forward and checks the player moved, looks around with the mouse,
// takes off and lands, and reads the status panel. Fails on any page error or failed download. Writes PNGs to <out-dir>.
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const { chromium } = require('playwright');

const [url, outDir] = process.argv.slice(2);
if (!url || !outDir) {
  console.error('usage: smoke.cjs <url> <out-dir>');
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
  const context = await browser.newContext({ viewport: { width: 960, height: 540 } });
  const page = await context.newPage();
  const errors = [], tiles = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  page.on('response', (r) => {
    if (r.url().includes('/tiles/')) tiles.push(r.url());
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
  await page.goto(url);
  const status = () => page.evaluate(() => window.ponderosa.status());
  const frame = async (name) => {
    const file = path.join(outDir, name + '.png');
    const url64 = await page.evaluate(() => new Promise((done) => { window.takeFrame = done; }));
    fs.writeFileSync(file, Buffer.from(url64.split(',')[1], 'base64'));
    return file;
  };

  try {
    // First frame: the page reports ready once the start's surroundings are on the GPU.
    await page.waitForFunction(() => window.ponderosa && window.ponderosa.status().ready === 1, null, { timeout: 240000 });
    await page.waitForFunction(() => document.getElementById('status').textContent.includes('tiles'), null, { timeout: 60000 });
    const first = await status();
    check(first.tiles >= 1 && first.meshes >= 1, `first frame: ${first.tiles} tiles, ${first.meshes} meshes`);
    const startShot = await frame('start');
    check(colours(startShot) > 30, `the first frame is not flat (${colours(startShot)} colours)`);

    // Walk forward with the real key and read how far it went.
    await page.focus('#view');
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
    await page.keyboard.up('KeyE');
    const up = await status();
    check(up.flying === 1 && up.height > 5, `F flies and E climbs (${up.height} m up)`);
    await page.keyboard.press('KeyF');
    await sleep(1500);
    check((await status()).flying === 0, 'F lands');
    await page.keyboard.press('KeyR');
    await sleep(500);
    const home = await status();
    check(Math.hypot(home.x - first.x, home.z - first.z) < 3, 'R returns to the start');

    // The status panel shows where the player is.
    await page.waitForFunction(() => /Walking/.test(document.getElementById('status').textContent), null, { timeout: 30000 });
    const text = await page.textContent('#status');
    check(/Walking/.test(text) && /east \d+/.test(text) && /\d+ tiles/.test(text), `status panel: ${JSON.stringify(text)}`);
    check(tiles.length >= 2, `${tiles.length} tile requests, made on demand`);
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
