// A stand for the native client without a stand of its own: the web lobby of a build of the Lobby worktree at /app/,
// everything else (the API, SignalR, the tunnel /play, the patch, the engine pages) from a running stand, WebSockets
// included. Nothing of the stand changes.
//   node stand-proxy.mjs <port> <app folder> <stand origin, http://127.0.0.1:8860> [engine folder]
// With an engine folder, /engine/<commit>/windows/ comes from <engine folder>/<commit>/windows/: the native engine as a kit
// would put it beside the engine page, which the shell downloads. The lobby of the stand sends away a page of another build
// than its site's (SiteBuild): the build that the page names, in X-Commanders-Build and in the build= of the hub, becomes
// the stand's.
import http from 'node:http';
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';

const [port, appDir, standOrigin, engineDir] = process.argv.slice(2);
const stand = new URL(standOrigin);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.png': 'image/png',
  '.svg': 'image/svg+xml', '.woff2': 'font/woff2', '.webp': 'image/webp', '.jpg': 'image/jpeg', '.ico': 'image/x-icon' };

// The build of the stand's site, as its /app/index.html names it, looked at again every minute.
let standBuild = '';
async function readStandBuild() {
  try {
    const page = await (await fetch(new URL('/app/index.html', stand))).text();
    standBuild = page.match(/\/app\/assets\/index-[^"']+\.js/)?.[0] ?? standBuild;
  } catch {
    // The stand is down for a moment.
  }
}
await readStandBuild();
setInterval(readStandBuild, 60000);

/** The request as the stand takes it: its build in place of the page's. */
function asStand(req) {
  const url = new URL(req.url, 'http://x');
  if (url.searchParams.has('build'))
    url.searchParams.set('build', standBuild);
  const headers = { ...req.headers, host: stand.host };
  if ('x-commanders-build' in headers)
    headers['x-commanders-build'] = standBuild;
  return { path: url.pathname + url.search, headers };
}

function serveApp(req, res, pathname) {
  let file = path.join(appDir, decodeURIComponent(pathname.slice('/app/'.length)));
  if (!file.startsWith(path.resolve(appDir)) || !fs.existsSync(file) || fs.statSync(file).isDirectory())
    file = path.join(appDir, 'index.html');
  res.writeHead(200, { 'content-type': types[path.extname(file)] || 'application/octet-stream', 'cache-control': 'no-cache' });
  fs.createReadStream(file).pipe(res);
}

const server = http.createServer((req, res) => {
  const { pathname } = new URL(req.url, 'http://x');
  if (pathname === '/app' || pathname.startsWith('/app/'))
    return serveApp(req, res, pathname === '/app' ? '/app/' : pathname);
  const native = engineDir && /^\/engine\/([0-9a-z]+)\/windows\/([A-Za-z0-9._-]+)$/.exec(pathname);
  if (native) {
    const file = path.join(engineDir, native[1], 'windows', native[2]);
    if (!fs.existsSync(file)) { res.writeHead(404); return res.end(); }
    res.writeHead(200, { 'content-type': 'application/octet-stream', 'content-length': fs.statSync(file).size });
    return fs.createReadStream(file).pipe(res);
  }
  const { path: upstreamPath, headers } = asStand(req);
  const upstream = http.request({ host: stand.hostname, port: stand.port, method: req.method, path: upstreamPath, headers }, (answer) => {
    res.writeHead(answer.statusCode, answer.headers);
    answer.pipe(res);
  });
  upstream.on('error', () => { res.writeHead(502); res.end(); });
  req.pipe(upstream);
});

// WebSockets (SignalR, the tunnel of the game): the raw bytes both ways after the upgrade.
server.on('upgrade', (req, socket, head) => {
  const upstream = net.connect(Number(stand.port), stand.hostname, () => {
    const { path: upstreamPath } = asStand(req);
    const lines = [`${req.method} ${upstreamPath} HTTP/1.1`];
    for (let i = 0; i < req.rawHeaders.length; i += 2) {
      const name = req.rawHeaders[i].toLowerCase();
      lines.push(`${req.rawHeaders[i]}: ${name === 'host' ? stand.host : name === 'x-commanders-build' ? standBuild : req.rawHeaders[i + 1]}`);
    }
    upstream.write(lines.join('\r\n') + '\r\n\r\n');
    if (head.length) upstream.write(head);
    upstream.pipe(socket);
    socket.pipe(upstream);
  });
  upstream.setNoDelay(true);
  socket.setNoDelay(true);
  const end = () => { upstream.destroy(); socket.destroy(); };
  upstream.on('error', end);
  socket.on('error', end);
  upstream.on('close', end);
  socket.on('close', end);
});

server.listen(Number(port), '127.0.0.1', () => console.log(`the stand proxy on ${port}: /app/ from ${appDir}, the rest from ${standOrigin} as its build ${standBuild}`));
