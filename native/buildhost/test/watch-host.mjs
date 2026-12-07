// The match that the native client WATCHes in native-mvp.sh's W: a player in a headless browser (Playwright's Chromium,
// the stand-in of a game folder in the site's private storage, as coord-watch-contra.mjs of the suite has it) signs up,
// makes a room of the game with a bot, starts it and stays in it. Once its match shows it prints "HOST-MATCH <login>",
// then plays on until the stop file is there or its seconds are over, and goes.
//   node watch-host.mjs <lobby url> <seconds> <stop file> [game id: its room is of that game, from /api/games]
import { chromium } from 'playwright';
import { existsSync } from 'node:fs';

const [lobby, seconds, stopFile, gameId] = process.argv.slice(2);
const base = lobby.replace(/\/app\/?$/, '');
const ZH = process.env.ZH_DIR || `${process.env.HOME}/commanders-host/zh`;
const t0 = Date.now();
const step = (text) => console.log(`[host ${((Date.now() - t0) / 1000).toFixed(1)} s] ${text}`);
const until = async (test, limit) => {
  const start = Date.now();
  while ((Date.now() - start) / 1000 < limit) {
    if (await test().catch(() => false))
      return true;
    await new Promise((resolve) => setTimeout(resolve, 250));
  }
  return false;
};

const browser = await chromium.launch({
  channel: 'chromium', headless: true,
  args: ['--ignore-gpu-blocklist', '--use-gl=angle', '--use-angle=gl-egl', '--autoplay-policy=no-user-gesture-required'],
});
let code = 1;
let page = null;
try {
  const context = await browser.newContext({ viewport: { width: 1280, height: 720 } });
  await context.addInitScript(() => {
    window.showDirectoryPicker = async () => {
      const root = await navigator.storage.getDirectory();
      const folder = await root.getDirectoryHandle('stand-in-zero-hour', { create: true });
      await folder.getFileHandle('INIZH.big', { create: true });
      return folder;
    };
  });
  page = await context.newPage();
  page.on('pageerror', (e) => console.log(`[host] pageerror ${e.message}`));
  page.on('crash', () => console.log('[host] the page crashed'));
  page.on('console', (m) => m.type() === 'error' && console.log(`[host] console ${m.text().slice(0, 200)}`));
  const login = 'host' + Math.floor(Math.random() * 1e6);
  await page.goto(`${base}/app/`);
  await page.getByRole('button', { name: 'CHOOSE THE FOLDER', exact: true }).waitFor({ timeout: 120000 });
  await page.setInputFiles('input[type=file]', ZH, { timeout: 120000 });
  await page.getByText('Create one', { exact: true }).waitFor({ timeout: 180000 });
  await page.getByText('Create one', { exact: true }).click();
  const password = 'pw' + Math.random().toString(36).slice(2) + 'Z9';
  await page.locator('input.input').first().fill(login);
  await page.locator('input[type=password]').nth(0).fill(password);
  await page.locator('input[type=password]').nth(1).fill(password);
  await page.getByRole('button', { name: 'CREATE AND SIGN IN', exact: true }).click();
  await page.getByRole('button', { name: 'PLAY', exact: true }).waitFor({ timeout: 60000 });
  if (await page.getByRole('button', { name: 'NOT NOW', exact: true }).count())
    await page.getByRole('button', { name: 'NOT NOW', exact: true }).first().click();
  step(`signed in as ${login}`);
  await page.getByRole('button', { name: 'PLAY', exact: true }).first().click();
  await page.getByRole('button', { name: 'CREATE LOBBY', exact: true }).click();
  if (gameId) {
    const catalog = await (await fetch(`${base}/api/games`)).json();
    const name = (Array.isArray(catalog) ? catalog : catalog.games || []).find((g) => g.id === gameId)?.name;
    if (!name)
      throw new Error(`no game ${gameId} in /api/games`);
    await page.locator('form .game-picker-button').click();
    await page.locator('.game-picker-option .name', { hasText: name }).first().click();
  }
  await page.locator('form.side-card input.input').first().fill(`watched by the native client ${login}`);
  await page.locator('form.side-card button.primary').click();
  await page.waitForTimeout(3000);
  await page.screenshot({ path: `${stopFile}-room.png` }).catch((e) => console.log(`[host] no picture: ${e.message}`));
  step(`the room asked for, at ${page.url()}`);
  await page.getByRole('button', { name: '+ Bot' }).first().waitFor({ timeout: 60000 });
  if (!(await until(async () => !/DOWNLOADING|LOADING THE GAME OF THE ROOM/.test(await page.evaluate(() => document.body.innerText)), 600)))
    throw new Error('the room did not get its game in 600 s');
  await page.getByRole('button', { name: '+ Bot' }).first().click();
  await page.waitForTimeout(1500);
  await page.getByRole('button', { name: 'START THE MATCH', exact: true }).click();
  const engine = () => page.frames().find((f) => f.url().includes('/engine/'));
  if (!(await until(async () => (await engine()?.evaluate(() => window.commanders?.match?.shown === true)) === true, 180)))
    throw new Error('the match did not show in 180 s');
  step('the match shows');
  console.log(`HOST-MATCH ${login}`);
  const end = Date.now() + Number(seconds) * 1000;
  while (Date.now() < end && !existsSync(stopFile))
    await page.waitForTimeout(1000);
  step(existsSync(stopFile) ? 'told to stop: leaves' : 'its time is over: leaves');
  code = 0;
} catch (error) {
  console.log(`HOST-FAILED ${(error?.message || String(error)).split('\n')[0]}`);
  // What the page showed then, and its picture beside the stop file.
  const text = await page?.evaluate(() => document.body.innerText).catch(() => '');
  console.log(`HOST-PAGE ${page?.url()} ${(text || '').replace(/\s+/g, ' ').slice(0, 600)}`);
  await page?.screenshot({ path: `${stopFile}.png` }).catch(() => {});
} finally {
  await browser.close();
}
process.exit(code);
