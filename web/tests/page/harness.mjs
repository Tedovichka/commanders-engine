// The worker of the engine page (web/page/engine-worker.js) loaded by node --test, as a worker of the browser would load
// it (node --import ./web/tests/page/harness.mjs --test web/tests/page/*.test.mjs): the engine it imports
// (./commanders.js, which the build makes) is the fake beside this file, and the globals of a worker are there.
import { registerHooks } from 'node:module';

const fakeEngine = new URL('./fake-commanders.mjs', import.meta.url).href;
registerHooks({
  resolve(specifier, context, next) {
    if (specifier === './commanders.js' && context.parentURL?.endsWith('/engine-worker.js'))
      return { url: fakeEngine, shortCircuit: true };
    return next(specifier, context);
  },
});

/** What the worker posts to the page. */
globalThis.posted = [];
globalThis.postMessage = (message) => globalThis.posted.push(message);
globalThis.self = { addEventListener() {} };
globalThis.onmessage = null;
