// What the engine page does about a start on WebGPU (web/page/main.js, createWebGpuStart): which renderer a launch asks
// its worker for, the start on WebGL2 after one on WebGPU that stopped, the mark of a start that never ended, and what
// the page tells the lobby once the engine is up.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';

// The logic is a block of main.js (the kit takes the page's files by their names): read from between its markers.
const page = readFileSync(new URL('../../page/main.js', import.meta.url), 'utf8');
const block = page.slice(page.indexOf('// ---- The start on WebGPU ----'), page.indexOf('// ---- end of the start on WebGPU ----'));
const { createWebGpuStart, WEBGPU_START_KEY } = new Function(`${block}\nreturn { createWebGpuStart, WEBGPU_START_KEY };`)();

/** A tab: its storage, whether it shows, and the log of its page. A page of the tab is createWebGpuStart(tab.deps). */
function makeTab() {
  const kept = new Map();
  const tab = {
    hidden: false,
    lines: [],
    marked: () => kept.has(WEBGPU_START_KEY),
    deps: {
      storage: () => ({ getItem: (key) => kept.get(key) ?? null, setItem: (key, value) => void kept.set(key, value), removeItem: (key) => void kept.delete(key) }),
      hidden: () => tab.hidden,
      log: (text) => tab.lines.push(text),
    },
  };
  return tab;
}

test('WebGL2 asked for: it is asked for, and the page says nothing of WebGPU', () => {
  const tab = makeTab();
  const start = createWebGpuStart(tab.deps);
  assert.equal(start.launch(''), '');
  assert.equal(start.launch('webgl'), 'webgl');
  start.drawsWith('webgl', '', true);
  assert.equal(tab.marked(), false);
  assert.deepEqual(start.ready('webgl'), { renderer: 'webgl', webGpuFailure: '', webGpuStopped: false });
});

test('WebGPU that draws: asked for, marked while it starts, and nothing wrong once the engine is up', () => {
  const tab = makeTab();
  const start = createWebGpuStart(tab.deps);
  assert.equal(start.launch('webgpu'), 'webgpu');
  assert.equal(tab.marked(), false, 'not before the worker says that it starts on WebGPU');
  start.drawsWith('webgpu', '', true);
  assert.equal(tab.marked(), true);
  assert.deepEqual(start.ready('webgpu'), { renderer: 'webgpu', webGpuFailure: '', webGpuStopped: false });
  assert.equal(tab.marked(), false);
  assert.equal(start.launch('webgpu'), 'webgpu', 'the next launch of the page asks again');
});

test('a browser without WebGPU that draws: WebGL2 in the same start, and the page says why', () => {
  const tab = makeTab();
  const start = createWebGpuStart(tab.deps);
  assert.equal(start.launch('webgpu'), 'webgpu');
  start.drawsWith('webgl', 'no adapter', true);
  assert.equal(tab.marked(), false);
  assert.deepEqual(start.ready('webgl'), { renderer: 'webgl', webGpuFailure: 'no adapter', webGpuStopped: false });
  assert.deepEqual(start.facts(), { asked: 'webgpu', draws: 'webgl', why: 'no adapter' });
});

test('the device went to WebGL2 after its worker took WebGPU: what the device says counts, whatever the worker says at the end', () => {
  const tab = makeTab();
  const start = createWebGpuStart(tab.deps);
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  start.drawsWith('webgl', 'the canvas of the game gets no context of WebGPU', true);
  assert.equal(tab.marked(), false);
  assert.deepEqual(start.ready('webgpu'), { renderer: 'webgl', webGpuFailure: 'the canvas of the game gets no context of WebGPU', webGpuStopped: false });
});

test('an older worker says what draws only at the end', () => {
  const start = createWebGpuStart(makeTab().deps);
  start.launch('webgpu');
  assert.deepEqual(start.ready('webgl'), { renderer: 'webgl', webGpuFailure: 'it did not start', webGpuStopped: false });
  start.launch('webgpu');
  assert.deepEqual(start.ready('webgpu'), { renderer: 'webgpu', webGpuFailure: '', webGpuStopped: false });
});

test('an engine that stops while it starts on WebGPU starts again on WebGL2, once, and the page says that it stopped', () => {
  const tab = makeTab();
  const start = createWebGpuStart(tab.deps);
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  assert.equal(start.stopped('the graphics device was lost: gone', true, false), true);
  assert.equal(tab.marked(), false);
  assert.match(tab.lines.at(-1), /^WebGPU: the start on WebGPU stopped \(the graphics device was lost: gone\): the game starts again with WebGL2$/);
  // The launch after it, with the same options.
  assert.equal(start.launch('webgpu'), 'webgl');
  start.drawsWith('webgl', '', true);
  assert.equal(start.stopped('out of memory', true, false), false, 'a stop on WebGL2 is a stop');
  assert.equal(start.launch('webgpu'), 'webgl', 'no launch of this page asks for WebGPU again');
  start.drawsWith('webgl', '', true);
  assert.deepEqual(start.ready('webgl'), { renderer: 'webgl', webGpuFailure: 'the start on WebGPU stopped (the graphics device was lost: gone)', webGpuStopped: true });
});

test('not every stop starts again: one of an engine that is up, of one on WebGL2, of a launch with files of its own', () => {
  const start = createWebGpuStart(makeTab().deps);
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  assert.equal(start.stopped('the device was lost in a match', false, false), false, 'the engine was up');
  start.launch('webgpu');
  start.drawsWith('webgl', 'no adapter', true);
  assert.equal(start.stopped('out of memory', true, false), false, 'WebGL2 drew');
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  assert.equal(start.stopped('the recording did not load', true, true), false, 'a benchmark, whose files went to the worker');
  start.launch('webgpu');
  assert.equal(start.stopped('the Community Patch did not load', true, false), false, 'before the worker took WebGPU');
  assert.equal(start.launch('webgpu'), 'webgpu', 'none of them is held against WebGPU');
});

test('a start on WebGPU that never ended, as a tab that crashed: the next start in the tab is on WebGL2 and says so', () => {
  const tab = makeTab();
  const crashed = createWebGpuStart(tab.deps);
  crashed.launch('webgpu');
  crashed.drawsWith('webgpu', '', true);
  // The page is gone without a word; the tab loads it again.
  const next = createWebGpuStart(tab.deps);
  assert.equal(next.launch('webgpu'), 'webgl');
  assert.equal(tab.marked(), false, 'the mark is taken once');
  next.drawsWith('webgl', '', true);
  assert.deepEqual(next.ready('webgl'), { renderer: 'webgl', webGpuFailure: 'the start on WebGPU before this one never ended', webGpuStopped: true });
});

test('a tab closed, loaded again or left while it starts is no failure of WebGPU', () => {
  const tab = makeTab();
  let start = createWebGpuStart(tab.deps);
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  start.leave();
  assert.equal(createWebGpuStart(tab.deps).launch('webgpu'), 'webgpu', 'the page went away');
  start = createWebGpuStart(tab.deps);
  start.launch('webgpu');
  start.drawsWith('webgpu', '', true);
  tab.hidden = true;
  start.visibility();
  assert.equal(tab.marked(), false, 'out of sight, where the browser may end the tab');
  tab.hidden = false;
  start.visibility();
  assert.equal(tab.marked(), true, 'in sight again, the start still goes on');
  // A worker that takes WebGPU while the page is out of sight leaves no mark until the page shows.
  const behind = makeTab();
  behind.hidden = true;
  const hiddenStart = createWebGpuStart(behind.deps);
  hiddenStart.launch('webgpu');
  hiddenStart.drawsWith('webgpu', '', true);
  assert.equal(behind.marked(), false);
});

test('a tab without storage: every start asks for WebGPU', () => {
  const start = createWebGpuStart({ storage: () => { throw new Error('no storage here'); }, hidden: () => false, log() {} });
  assert.equal(start.launch('webgpu'), 'webgpu');
  start.drawsWith('webgpu', '', true);
  assert.deepEqual(start.ready('webgpu'), { renderer: 'webgpu', webGpuFailure: '', webGpuStopped: false });
});
