// What the worker of the engine page keeps of the game in IndexedDB (/user: Options.ini, replays, maps), and when: what
// was the logic half of the suite's cases settings-keep (the settings outlive a visit closed 2 s or 20 s after them)
// and settings-audit (an engine that gives way to a new one saves first, so that the new one starts with them).
// The tests share one worker, in order, as a page uses it.
import assert from 'node:assert/strict';
import { mock, test } from 'node:test';
import { makeEngine } from './fake-commanders.mjs';

mock.timers.enable({ apis: ['setTimeout', 'setInterval'] });
await import('../../page/engine-worker.js');
const engine = makeEngine();
globalThis.fakeEngine = engine;
const send = (data) => globalThis.onmessage({ data });
const saved = () => globalThis.posted.filter((m) => m.type === 'saved').length;
const settled = () => new Promise((resolve) => setImmediate(resolve));
const START = { type: 'start', gpu: '', blobs: [], lazy: [], mod: [], files: [], language: 'english', args: ['--embed', '1'], canvas: null };

test('a save asked before the engine is up says saved at once: there is nothing to keep', () => {
  send({ type: 'save', reply: true });
  assert.equal(saved(), 1);
});

test('the engine starts once what the browser kept came from IndexedDB', async () => {
  send(START);
  await settled();
  assert.deepEqual(engine.syncs, ['load']);
  assert.equal(engine.args, null, 'not before the load');
  engine.finishSync();
  await settled();
  assert.deepEqual(engine.args, ['--zh', '/game/zh', '--generals', '/game/generals', '--language', 'english', '--embed', '1']);
});

test('the lobby\'s settings go to IndexedDB a second after the game took them', () => {
  send({ type: 'frontend', kind: 6, payload: new TextEncoder().encode('MusicVolume=37\n') });
  assert.deepEqual(engine.calls, ['web_frontend_receive']);
  mock.timers.tick(999);
  assert.deepEqual(engine.syncs, ['load']);
  mock.timers.tick(1);
  assert.deepEqual(engine.syncs, ['load', 'save']);
  engine.finishSync();
});

test('a save the page asks for with a reply (before another engine starts) says saved once IndexedDB has it', () => {
  const before = saved();
  send({ type: 'save', reply: true });
  assert.equal(engine.syncs.at(-1), 'save');
  assert.equal(saved(), before, 'not before IndexedDB has it');
  engine.finishSync();
  assert.equal(saved(), before + 1);
});

test('a save asked while one runs goes after it, and both are told saved after the second', () => {
  const before = saved();
  const syncs = engine.syncs.length;
  send({ type: 'save', reply: true });
  send({ type: 'save', reply: true });
  assert.equal(engine.syncs.length, syncs + 1, 'one at a time');
  engine.finishSync();
  assert.equal(engine.syncs.length, syncs + 2, 'what was written meanwhile goes too');
  assert.equal(saved(), before);
  engine.finishSync();
  assert.equal(saved(), before + 2);
});

test('a save without a reply (the page hides, the game quits) says nothing', () => {
  const before = saved();
  send({ type: 'save' });
  engine.finishSync();
  assert.equal(saved(), before);
});

test('and every 15 s what the game wrote goes to IndexedDB anyway', () => {
  const syncs = engine.syncs.length;
  mock.timers.tick(15000);
  assert.equal(engine.syncs.length, syncs + 1);
  engine.finishSync();
});
