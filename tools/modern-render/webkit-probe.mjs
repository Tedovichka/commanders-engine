// A look at the engine page in Playwright's WebKit: the page served by a server of
// this script, the game given as the lobby gives it (commanders.useFolder with the files of the game, which Playwright's
// WebKit cannot pick as a folder), what the page logs, its errors, its state, the result of its benchmark and a
// snapshot of the game. Run on the Linux test machine by tools/modern-render/webkit-bench.sh.
//   node webkit-probe.mjs <engine page dir> <out dir> [seconds to wait, 120] [more of the page's query, as modern=0]
//   ISOLATION=0     the page without COOP and COEP, as a browser of an iPhone has the lobby's: the engine without threads
//   DETAIL          the detail of the benchmark (veryhigh); BENCH_SECONDS its length (13); ZIP the phone's archive of the
//                   game, whose list of files is given from GAME_DIR
import { webkit } from 'playwright';
import { createReadStream, existsSync, statSync, writeFileSync, mkdirSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { createServer } from 'node:http';
import { join, extname } from 'node:path';

const HOME = process.env.HOME;
const [engineDir, outDir, seconds = '120', extra = ''] = process.argv.slice(2);
if (!engineDir || !outDir) {
  console.error('node webkit-probe.mjs <engine page dir> <out dir> [seconds] [query]');
  process.exit(2);
}
mkdirSync(outDir, { recursive: true });
const bench = 'bench-gfx-p17-v2';
const benchFile = `${HOME}/commanders-host/bench/${bench}.bin`;
const patchDir = process.env.PATCH_DIR || `${HOME}/commanders-host/staging/kit/site/patch`;
const gameDir = process.env.GAME_DIR || `${HOME}/commanders-host/zh`;
const zip = process.env.ZIP || `${HOME}/commanders-host/ipad/CommandersOnline-ZeroHour.zip`;
// The files of the game that a phone's archive has, taken from the folder of the game.
const names = execFileSync('unzip', ['-Z1', zip], { maxBuffer: 1 << 24 }).toString().split('\n')
  .filter((n) => n && !n.endsWith('/') && existsSync(join(gameDir, n)));
const isolated = process.env.ISOLATION !== '0';
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.json': 'application/json' };
const server = createServer((req, res) => {
  const path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  let file = null;
  if (path === `/benchmark/${bench}.bin`)
    file = benchFile;
  else if (path.startsWith('/patch/') && !path.includes('..'))
    file = join(patchDir, path.slice(7));
  else if (path.startsWith('/engine/probe/') && !path.includes('..'))
    file = join(engineDir, path.slice(14) || 'index.html');
  else if (path.startsWith('/gamefiles/') && !path.includes('..'))
    file = join(gameDir, path.slice(11));
  const headers = isolated ? { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp' } : {};
  if (!file || !existsSync(file) || !statSync(file).isFile()) {
    res.writeHead(404, headers);
    res.end();
    return;
  }
  res.writeHead(200, { ...headers, 'Content-Type': TYPES[extname(file)] || 'application/octet-stream', 'Content-Length': statSync(file).size });
  createReadStream(file).pipe(res);
});
await new Promise((done) => server.listen(0, '127.0.0.1', done));
const BASE = `http://localhost:${server.address().port}`;
const browser = await webkit.launch({ headless: true });
const context = await browser.newContext({ viewport: { width: 1280, height: 720 } });
// No routes here: WebKit then sends every load to Playwright first, the reads of the game's files (blob: addresses)
// too, which the engine's worker makes without waiting, and they fail ("Web Inspector blocked blob:..."). The page
// asks nobody but its own address: its lobby and its patch are this server's.
const page = await context.newPage();
const t0 = Date.now();
const say = (text) => console.log(`[${((Date.now() - t0) / 1000).toFixed(1)} s] ${text}`);
page.on('console', (m) => say('console.' + m.type() + ': ' + m.text().slice(0, 300)));
page.on('pageerror', (e) => say('PAGE ERROR: ' + e.message.slice(0, 400)));
page.on('crash', () => say('THE PAGE CRASHED'));
const query = new URLSearchParams({ benchmark: bench, renderer: 'webgl', detail: process.env.DETAIL || 'veryhigh', width: '1280', height: '720',
  autostart: '1', report: '0', seconds: process.env.BENCH_SECONDS || '13', mod: `${BASE}/patch/index.json`, lobby: BASE });
for (const [k, v] of new URLSearchParams(extra))
  query.set(k, v);
await page.goto(`${BASE}/engine/probe/index.html?${query}`);
say(`WebKit ${browser.version()}: the page is loaded; isolated ${await page.evaluate(() => self.crossOriginIsolated)}, ${names.length} files of the game to give`);
await page.evaluate(async (list) => {
  const entries = [];
  for (const n of list) {
    const r = await fetch('/gamefiles/' + n.split('/').map(encodeURIComponent).join('/'));
    if (r.ok)
      entries.push({ path: n, file: new File([await r.blob()], n.split('/').pop()) });
  }
  window.probeGiven = entries.length;
  commanders.useFolder(entries).then(() => { window.probeStarted = true; }, (e) => { window.probeStartError = String((e && e.message) || e); });
}, names);
say('the files are given: ' + await page.evaluate(() => window.probeGiven));
let last = '';
let shot = false;
let result = null;
for (let i = 0; i < Number(seconds); i++) {
  await page.waitForTimeout(1000);
  const s = await page.evaluate(() => ({ state: window.commanders && commanders.state, started: window.probeStarted || false, error: window.probeStartError || null,
    result: window.commandersBenchmarkResult || null, lines: document.getElementById('log')?.children.length || 0,
    log: Array.from(document.getElementById('log')?.children || [], (c) => c.textContent).slice(-2) }));
  const line = JSON.stringify({ ...s, result: s.result ? (s.result.text || s.result) : null }).slice(0, 600);
  if (line !== last)
    say(line);
  last = line;
  if (!shot && s.state === 'match' && s.lines > 0) {
    // A picture of the game some seconds into the recording.
    await page.waitForTimeout(Number(process.env.SHOT_AFTER_MS || 9000));
    try {
      const b64 = await page.evaluate(async () => {
        const bytes = new Uint8Array(await (await commanders.snapshot()).arrayBuffer());
        let text = '';
        for (let k = 0; k < bytes.length; k += 0x8000)
          text += String.fromCharCode(...bytes.subarray(k, k + 0x8000));
        return btoa(text);
      });
      writeFileSync(join(outDir, 'snapshot.png'), Buffer.from(b64, 'base64'));
      say('snapshot.png written');
    } catch (e) {
      say('no snapshot: ' + String(e).slice(0, 200));
    }
    shot = true;
  }
  if (s.result || s.state === 'crashed' || s.error) {
    result = s.result;
    break;
  }
}
const lines = await page.evaluate(() => Array.from(document.getElementById('log')?.children || [], (c) => c.textContent));
writeFileSync(join(outDir, 'page-log.txt'), lines.join('\n') + '\n');
if (result)
  writeFileSync(join(outDir, 'result.json'), JSON.stringify(result, null, 1) + '\n');
console.log(`the log of the page, its last 30 lines of ${lines.length}:`);
for (const l of lines.slice(-30))
  console.log('  | ' + l.slice(0, 260));
await page.screenshot({ path: join(outDir, 'page.png') }).catch(() => {});
await browser.close();
server.close();
