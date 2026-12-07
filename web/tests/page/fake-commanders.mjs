// The engine module of Emscripten (commanders.js) for the tests of its worker: createEngine gives the engine of the test
// (globalThis.fakeEngine), after its wasm came through instantiateWasm when the test asks for that (globalThis.loadWasm).
export default async function createEngine(options) {
  globalThis.engineOptions = options;
  if (globalThis.loadWasm)
    await new Promise((resolve) => options.instantiateWasm({}, resolve));
  return globalThis.fakeEngine;
}

/** An engine whose file system notes what it is asked; its syncs to IndexedDB end when the test says (finishSync). */
export function makeEngine() {
  const engine = {
    syncs: [],
    pending: [],
    calls: [],
    args: null,
    dirs: new Set(),
    finishSync(error = null) {
      engine.pending.shift()(error);
    },
    FS: {
      analyzePath: (path) => ({ exists: engine.dirs.has(path) }),
      mkdir: (path) => engine.dirs.add(path),
      mount() {},
      writeFile() {},
      createLazyFile() {},
      unlink() {},
      syncfs(populate, done) {
        engine.syncs.push(populate ? 'load' : 'save');
        engine.pending.push(done);
      },
    },
    WORKERFS: {},
    IDBFS: {},
    callMain(args) {
      engine.args = args;
    },
    ccall(name) {
      engine.calls.push(name);
      return 1;
    },
  };
  return engine;
}
