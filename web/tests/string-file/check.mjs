// A string file of a mod in the engine page, in headless Chromium: the same table with CRLF and blank lines between
// its entries, with LF, and one whose last label has no END, each the only mod (a .big with Data\Generals.str).
// The engine logs how many labels it read, or where it stopped and that it took the CSF instead.
// The archives come from make.py beside it; the page dir is a build's build/web/page, on a machine with the folder of
// the game (GAME_DIR) and Playwright:
//   python3 web/tests/string-file/make.py <dir>
//   node web/tests/string-file/check.mjs <engine page dir> <label> <dir>
import { chromium } from 'playwright';
import { existsSync, readFileSync } from 'node:fs';
import { homedir } from 'node:os';
import { join } from 'node:path';

const [engineDir, label, bigDir] = process.argv.slice(2);
const gameDir = process.env.GAME_DIR || join(homedir(), 'commanders-host/zh');
const BASE = 'http://bench.localhost';
const serve = (route, path) => (existsSync(path) ? route.fulfill({ path }) : route.fulfill({ status: 404, body: '' }));
const started = Date.now();
const step = (text) => console.log(`[+${((Date.now() - started) / 1000).toFixed(1)}s] ${text}`);
let failures = 0;
const check = (ok, text) => { if (!ok) ++failures; step(`${ok ? 'ok' : 'FAILED'}: ${text}`); };

const browser = await chromium.launch({ channel: 'chromium', headless: true, args: ['--ignore-gpu-blocklist', '--use-gl=angle', '--use-angle=gl-egl'] });
const context = await browser.newContext({ viewport: { width: 1280, height: 720 } });
await context.route((url) => !url.href.startsWith(BASE), (route) => route.abort());
await context.route(`${BASE}/**`, (route) => {
  const path = decodeURIComponent(new URL(route.request().url()).pathname);
  const engine = `/engine/${label}/`;
  if (path.startsWith(engine) && !path.includes('..'))
    return serve(route, join(engineDir, path.slice(engine.length) || 'index.html'));
  return route.fulfill({ status: 404, body: '' });
});
const page = await context.newPage();
await page.addInitScript(() => { delete window.showDirectoryPicker; });
page.on('pageerror', (e) => step('page error: ' + e.message));
await page.goto(`${BASE}/engine/${label}/index.html?${new URLSearchParams({ gpu: 'webgl', lobby: BASE })}`);
await page.setInputFiles('#pickInput', gameDir);
const ready = async () => {
  for (let i = 0; i < 480 && !(await page.evaluate(() => commanders.state === 'ready')); i++)
    await page.waitForTimeout(250);
};
await ready();
const results = {};
for (const kind of ['crlf', 'lf', 'broken']) {
  const bytes = Array.from(readFileSync(join(bigDir, `str-${kind}.big`)));
  const from = await page.evaluate(() => document.getElementById('log').children.length);
  await page.evaluate((bytes) => commanders.useMod([{ name: 'strings.big', data: new Blob([new Uint8Array(bytes)]) }]), bytes);
  await ready();
  const lines = await page.evaluate((from) => Array.from(document.getElementById('log').children, (c) => c.textContent).slice(from).filter((t) => /string file/i.test(t)), from);
  results[kind] = lines;
  lines.forEach((l) => step(`  ${kind}: ${l}`));
}
check(results.crlf.some((l) => /: 12 labels/.test(l)), 'CRLF with blank lines: 12 labels');
check(results.lf.some((l) => /: 12 labels/.test(l)), 'LF: 12 labels');
check(results.broken.some((l) => /ends inside its 13-th label 'GUI:NoEnd'/.test(l)) && results.broken.some((l) => /the text of .*\.csf instead/i.test(l)),
  'no END: says where, and takes the CSF');
await browser.close();
step(failures ? `${failures} FAILED` : 'all ok');
process.exit(failures ? 1 : 0);
