// The device of WebGPU that the worker asks for when the page starts it with gpu 'webgpu' (engine-worker.js requestGpu),
// with a fake navigator.gpu: a browser that cannot draw with WebGPU starts the engine on WebGL2 in the same start and
// tells the page why (the message renderer), which the lobby keeps; one that can gives the engine its device.
import assert from 'node:assert/strict';
import { mock, test } from 'node:test';
import { makeEngine } from './fake-commanders.mjs';

await import('../../page/engine-worker.js');

Object.assign(globalThis, {
  GPUTextureUsage: { RENDER_ATTACHMENT: 16, COPY_SRC: 1, COPY_DST: 2 },
  GPUBufferUsage: { COPY_DST: 8, MAP_READ: 1 },
  GPUMapMode: { READ: 1 },
});

const SIZE = 64;

/** The picture of the proof as a device that draws gives it back: white under the diagonal, black over it. */
function proofPixels() {
  const pixels = new Uint8Array(SIZE * SIZE * 4);
  for (let y = 0; y < SIZE; y++) {
    for (let x = 0; x < SIZE; x++) {
      if (x + (SIZE - 1 - y) < SIZE - 1)
        pixels.fill(255, (y * SIZE + x) * 4, (y * SIZE + x) * 4 + 4);
    }
  }
  return pixels;
}

/** A device of WebGPU as far as the proof uses it; what: { error, pixels, context: false } for one that fails it. */
function fakeGpu(what = {}) {
  const device = {
    destroyed: false,
    scopes: 0,
    lost: new Promise(() => {}),
    pushErrorScope() {
      device.scopes++;
    },
    async popErrorScope() {
      device.scopes--;
      // The scope of validation is the first pushed, so the last popped.
      return device.scopes === 0 && what.error ? { message: what.error } : null;
    },
    createShaderModule: () => ({}),
    createTexture: () => ({ createView: () => ({}), destroy() {} }),
    createRenderPipeline: () => ({}),
    createCommandEncoder: () => ({
      beginRenderPass: () => ({ setPipeline() {}, draw() {}, end() {} }),
      copyTextureToBuffer() {},
      finish: () => ({}),
    }),
    createBuffer: () => ({
      mapAsync: async () => {},
      getMappedRange: () => (what.pixels || proofPixels()).buffer,
      unmap() {},
      destroy() {},
    }),
    queue: { submit() {} },
    destroy() {
      device.destroyed = true;
    },
  };
  globalThis.OffscreenCanvas = class {
    getContext(kind) {
      return kind === 'webgpu' && what.context !== false ? { configure() {}, getCurrentTexture: () => ({ createView: () => ({}) }), unconfigure() {} } : null;
    }
  };
  const adapter = { info: { vendor: 'nvidia', architecture: 'lovelace', isFallbackAdapter: what.cpu === true }, features: new Set(['texture-compression-bc']),
    requestDevice: async () => device };
  globalThis.self.navigator = { gpu: { requestAdapter: what.requestAdapter || (async () => (what.adapter === null ? null : adapter)),
    getPreferredCanvasFormat: () => 'bgra8unorm' } };
  return device;
}

/** The worker started with the renderer asked for: its message renderer, and the device its engine got. */
async function started(gpu, wait = async () => {}) {
  globalThis.posted.length = 0;
  globalThis.engineOptions = null;
  globalThis.loadWasm = false;
  globalThis.fakeEngine = makeEngine();
  globalThis.onmessage({ data: { type: 'start', gpu, blobs: [], lazy: [], mod: [], files: [], language: 'english', args: [], canvas: null } });
  await wait();
  for (let i = 0; i < 200 && globalThis.fakeEngine.syncs.length === 0; i++)
    await new Promise((resolve) => setImmediate(resolve));
  const said = globalThis.posted.filter((m) => m.type === 'renderer');
  assert.equal(said.length, 1, JSON.stringify(globalThis.posted));
  return { renderer: said[0].renderer, why: said[0].why, device: globalThis.engineOptions?.preinitializedWebGPUDevice };
}

test('WebGL2 asked for: no device is asked for, and nothing to say of WebGPU', async () => {
  fakeGpu();
  globalThis.self.navigator.gpu.requestAdapter = async () => assert.fail('no request');
  assert.deepEqual(await started(''), { renderer: 'webgl', why: '', device: undefined });
  assert.deepEqual(await started('webgl'), { renderer: 'webgl', why: '', device: undefined });
});

test('a browser that draws with WebGPU: the device proved itself and is the engine\'s', async () => {
  const device = fakeGpu();
  const got = await started('webgpu');
  assert.deepEqual({ renderer: got.renderer, why: got.why }, { renderer: 'webgpu', why: '' });
  assert.equal(got.device, device);
  assert.equal(device.destroyed, false);
  assert.equal(device.scopes, 0, 'every error scope of the proof is popped');
  assert.ok(globalThis.posted.some((m) => m.type === 'log' && m.text === 'WebGPU: nvidia, lovelace, texture-compression-bc'));
});

test('no WebGPU in the worker, no adapter (Chrome on Linux without its flags), an adapter that draws on the CPU: WebGL2 in the same start, with why', async () => {
  globalThis.self.navigator = {};
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'this browser has none', device: undefined });
  fakeGpu({ adapter: null });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'no adapter', device: undefined });
  fakeGpu({ cpu: true });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'the adapter draws on the CPU', device: undefined });
  assert.ok(globalThis.posted.some((m) => m.type === 'log' && m.text === 'WebGPU: the adapter draws on the CPU, the game draws with WebGL2'));
});

test('a device that does not draw its proof is let go, and WebGL2 draws: an error of the device, another picture, no context for a canvas, a request that throws', async () => {
  let device = fakeGpu({ error: 'the shader did not compile' });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'the device did not draw its proof (the shader did not compile)', device: undefined });
  assert.equal(device.destroyed, true);
  device = fakeGpu({ pixels: new Uint8Array(SIZE * SIZE * 4) });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'the device did not draw its proof (the picture read back is not the one drawn)', device: undefined });
  assert.equal(device.destroyed, true);
  fakeGpu({ context: false });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'the device did not draw its proof (a canvas gets no context of WebGPU)', device: undefined });
  fakeGpu({ requestAdapter: async () => { throw new Error('the GPU process is gone'); } });
  assert.deepEqual(await started('webgpu'), { renderer: 'webgl', why: 'it did not start (Error: the GPU process is gone)', device: undefined });
});

test('a browser that never answers the request: WebGL2 after 20 s, and a device that comes later is let go', async () => {
  mock.timers.enable({ apis: ['setTimeout'] });
  try {
    let answer = null;
    const device = fakeGpu({ requestAdapter: () => new Promise((resolve) => { answer = resolve; }) });
    const adapter = { info: {}, features: new Set(), requestDevice: async () => device };
    const got = await started('webgpu', async () => {
      await new Promise((resolve) => setImmediate(resolve));
      mock.timers.tick(20000);
    });
    assert.deepEqual(got, { renderer: 'webgl', why: 'no answer to the request of a device in 20 s', device: undefined });
    answer(adapter);
    for (let i = 0; i < 50 && !device.destroyed; i++)
      await new Promise((resolve) => setImmediate(resolve));
    assert.equal(device.destroyed, true);
  } finally {
    mock.timers.reset();
  }
});
