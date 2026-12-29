// The page's part of the check of the app for Android with a lobby (android/tools/app-check.sh): puts the steps of
// macos/tools/app-check/app.page.js into the lobby's page of the app's WebView, through its debugging port (a debuggable APK
// only), and prints what they say until their end.
//   node app-check.mjs <port of the WebView's debugging> <the page's script> <seconds>
import { readFileSync } from 'node:fs';

const [port, script, seconds] = process.argv.slice(2);
const until = Date.now() + Number(seconds) * 1000;
let id = 0;
async function page() {
  for (; Date.now() < until; await new Promise((r) => setTimeout(r, 1000))) {
    const list = await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json()).catch(() => []);
    const found = list.find((t) => t.type === 'page' && /\/app\//.test(t.url));
    if (found) return found.webSocketDebuggerUrl;
  }
  throw new Error('no page of the lobby in the WebView');
}
const socket = new WebSocket(await page());
await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = () => reject(new Error('no connection to the page')); });
const waiting = new Map();
const call = (method, params = {}) => new Promise((resolve) => { waiting.set(++id, resolve); socket.send(JSON.stringify({ id, method, params })); });
const done = new Promise((resolve) => {
  socket.onmessage = (event) => {
    const message = JSON.parse(event.data);
    if (message.id) waiting.get(message.id)?.(message.result ?? message.error);
    if (message.method === 'Runtime.exceptionThrown') console.log('EXCEPTION ' + JSON.stringify(message.params.exceptionDetails).slice(0, 400));
    if (message.method !== 'Runtime.consoleAPICalled') return;
    const line = message.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
    if (line.startsWith('PROBE ')) console.log(line);
    else if (message.params.type === 'error') console.log('PAGE ERROR ' + line.slice(0, 300));
    if (line === 'PROBE end') resolve(0);
  };
  socket.onclose = () => { console.log('the page closed'); resolve(1); };
  setTimeout(() => { console.log('no end in time'); resolve(2); }, until - Date.now());
});
await call('Runtime.enable');
await call('Runtime.evaluate', { expression: readFileSync(script, 'utf8') });
process.exit(await done);
