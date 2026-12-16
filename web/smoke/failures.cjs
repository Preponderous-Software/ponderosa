// Loading failures say what to try and offer a way to start over.
//   node web/smoke/failures.cjs <url>
// A page that cannot get its map (no network) offers Try again, with a hint; one with no WebGL 2 gives a hint and no button.
const { chromium } = require('playwright');
const url = process.argv[2];
if (!url) { console.error('usage: failures.cjs <url>'); process.exit(2); }
let failed = 0;
const check = (ok, what) => { console.log(`${ok ? 'ok' : 'FAIL'}  ${what}`); if (!ok) failed++; };
async function run(name, setup, wanted) {
  const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
  const page = await browser.newPage();
  await setup(page);
  await page.goto(url);
  await page.waitForSelector('.sk-loader .sk-box a, .sk-loader .sk-box button', { timeout: 60000 });
  await page.waitForTimeout(500);
  const box = await page.evaluate(() => document.querySelector('.sk-loader .sk-box').innerText.replace(/\s+/g, ' '));
  const retry = await page.locator('.pon-retry').count();
  check(wanted.text.test(box), `${name}: says ${wanted.text}  (${box})`);
  check(retry === wanted.retry, `${name}: ${wanted.retry ? 'offers' : 'does not offer'} Try again`);
  await browser.close();
}
(async () => {
  await run('no network', (p) => p.route('**/tiles/**', (r) => r.abort()), { text: /did not download.*Check your connection/, retry: 1 });
  await run('no WebGL 2', (p) => p.addInitScript(() => { const g = HTMLCanvasElement.prototype.getContext; HTMLCanvasElement.prototype.getContext = function (t, ...a) { return /webgl/.test(t) ? null : g.call(this, t, ...a); }; }), { text: /WebGL 2.*hardware acceleration/, retry: 0 });
  process.exit(failed ? 1 : 0);
})();
