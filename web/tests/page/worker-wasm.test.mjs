// The download of the engine's wasm in its worker, counted for the progress of the page (loadprogress), with a fake fetch:
// what was the page's half of the suite's case download-gate for the engine's code. The page counts the patch itself.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { makeEngine } from './fake-commanders.mjs';

await import('../../page/engine-worker.js');
const settled = () => new Promise((resolve) => setTimeout(resolve, 0));
const progress = () => globalThis.posted.filter((m) => m.type === 'loadprogress');

/** A fetch whose answer comes in pieces of the given sizes, gap ms apart, as on a slow line; fetched notes each URL. */
function fakeFetch(pieces, gap = 0) {
  const fetched = [];
  globalThis.fetch = async (url) => {
    fetched.push(String(url));
    let next = 0;
    return new Response(new ReadableStream({
      async pull(controller) {
        if (next > 0 && gap > 0)
          await new Promise((resolve) => setTimeout(resolve, gap));
        if (next < pieces.length)
          controller.enqueue(new Uint8Array(pieces[next++]));
        else
          controller.close();
      },
    }), { status: 200 });
  };
  return fetched;
}

test('the wasm counted as it streams in: its bytes for the page at most every 0.1 s, the last with done, then the engine starts', async () => {
  const fetched = fakeFetch([1 << 20, 1 << 20, 512 << 10], 110);
  const compiled = [];
  WebAssembly.instantiateStreaming = async (response) => {
    compiled.push((await response.arrayBuffer()).byteLength);
    return { instance: {} };
  };
  globalThis.loadWasm = true;
  globalThis.fakeEngine = makeEngine();
  globalThis.onmessage({ data: { type: 'start', gpu: '', blobs: [], lazy: [], mod: [], files: [], language: 'english', args: [], canvas: null } });
  for (let i = 0; i < 100 && globalThis.fakeEngine.syncs.length === 0; i++)
    await new Promise((resolve) => setTimeout(resolve, 20));
  assert.equal(fetched.length, 1);
  assert.match(fetched[0], /\/commanders\.wasm$/);
  assert.deepEqual(compiled, [(2 << 20) + (512 << 10)], 'the compiler has the answer itself, whole');
  const events = progress();
  assert.ok(events.length >= 3, JSON.stringify(events));
  assert.ok(events.every((e) => e.file === 'commanders.wasm'));
  assert.ok(events.every((e, i) => i === 0 || e.bytes >= events[i - 1].bytes), 'never back');
  assert.deepEqual(events.at(-1), { type: 'loadprogress', file: 'commanders.wasm', bytes: (2 << 20) + (512 << 10), done: true });
});

test('a server that does not call it application/wasm: the wasm compiles whole from a second fetch', async () => {
  globalThis.posted.length = 0;
  const fetched = fakeFetch([1000]);
  WebAssembly.instantiateStreaming = async () => {
    throw new TypeError('Incorrect response MIME type. Expected \'application/wasm\'.');
  };
  const whole = [];
  WebAssembly.instantiate = async (bytes) => {
    whole.push(bytes.byteLength);
    return { instance: {} };
  };
  globalThis.fakeEngine = makeEngine();
  globalThis.onmessage({ data: { type: 'start', gpu: '', blobs: [], lazy: [], mod: [], files: [], language: 'english', args: [], canvas: null } });
  for (let i = 0; i < 20 && globalThis.fakeEngine.syncs.length === 0; i++)
    await settled();
  assert.equal(fetched.length, 2);
  assert.deepEqual(whole, [1000]);
  assert.ok(globalThis.posted.some((m) => m.type === 'log' && /compiles whole/.test(m.text)));
  assert.deepEqual(progress().at(-1), { type: 'loadprogress', file: 'commanders.wasm', bytes: 1000, done: true });
});
