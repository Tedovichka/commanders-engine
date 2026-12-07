# Matches of the authoritative servers in the browser

The engine page (`build/web/page`, served at `/engine/` of the site) plays the matches of the
authoritative servers of Commanders Online. The lobby in the browser loads it in a same-origin frame,
`/engine/index.html?embed=1&lobby=<origin>`, and drives it through `frame.contentWindow.commanders`.
The page keeps its own URLs relative.

## How a match reaches its server

A browser has no UDP. With `tunnel=` in its config, the authoritative client (`UdpLink` in
`AuthoritativeClient.cpp`) sends each datagram as one binary WebSocket message to the lobby, at
`/play/{matchId:N}?token={joinToken}` (`LobbyRoutes.GameTunnelUrl`). The lobby bridges it to the UDP
port of the game server or to its node (`Lobby.Server/GameTunnel.cs`), and the answers come back the
same way (`web/device/WebTunnel.cpp`). Reconnects work as in `GameTunnel.cs` of the desktop lobby app:
- a connection that does not open within 8 s is given up;
- a broken one connects again after 1 s, then 2 s, then 4 s, up to 5 s;
- one that hears nothing for 3 s while the game keeps sending is replaced at once.

The URL is `ws://` for an `http://` lobby and `wss://` for an `https://` one. Use the address behind
Cloudflare: the direct address has a self-signed certificate, which a browser rejects.

The game server drops packets of another protocol version without an answer. A client that loads the
map and then hears nothing ("no packet from the server for 5 seconds") is most likely built on another
`PROTOCOL_VERSION` (`NetAuthority/Protocol.h`) than the server.

## Page parameters

| Parameter | Meaning |
| --- | --- |
| `embed=1` | The game filling the frame, with no header, log or test panel; the lobby hands the folder over (`useFolder`). The engine runs as the window of the lobby, as with `-lobbyFrontend` on the desktop (see below): no shell map and no main menu, a black screen until a match and again after it, and the matches load under the lobby. A match takes the resolution of the frame (see `startMatch`). |
| `lobby=<url>` | The lobby whose tunnel the matches use. The default is the page's own origin when it is served over https. |
| `mod=<url>` | The index of the Community Patch, loaded before the first start (see `useMod`). |
| `gpu=webgpu` | The game draws with WebGPU, which the lobby asks for by default. Where the browser cannot draw with it, the game draws with WebGL2, as without the parameter, by itself (below: "A start on WebGPU"). The log names what draws: `WebGPU: …` or `WebGL: …`. |
| `logicHz=<10..60>` | The frames the logic steps a second, as the server has them, 30 by default; `commanders.logicHz` reports it. The engine takes it when it starts (`-logicFramesPerSecond`). It does not limit the drawing, which follows the display. |
| `gpuformat=rgba8unorm` | For tests: the canvas of WebGPU in the format of Linux, also where the browser prefers another. |
| `benchmark=<name>`, `autostart=1` | Runs the benchmark `/benchmark/<name>.bin` of the site once the engine is up (see `runBenchmark`), with `renderer=webgpu\|webgl`, `detail=low\|medium\|high\|veryhigh`, `width` and `height`, `benchmarkUrl=` for another file, `report=0` for no report. The result is also on `window.commandersBenchmarkResult` and in the console as `BENCHMARK RESULT {…}`, for runs without the lobby. |
| `dev`, `panel` | Tests on one machine: `dev` takes the game folder from `web/serve.py --game`, and both show a panel to start a match from a pasted ticket. |
| `args=<...>` | Extra command-line arguments for the engine, separated by spaces. |

## window.commanders

`commanders` is an `EventTarget` with these properties:
- `state`: one of `idle` (no folder yet), `loading`, `ready` (in the menus), `match`, `quit`, `crashed`;
- `dataChecksum`: the checksum of the game data as 8 hex digits (`B649B667` with the Community Patch);
- `match`: the current match `{ matchId, slot, spectator, mapId, shown }`, or `null`;
- `paused`;
- `logicHz`: the frames the logic of the engine steps a second (the page parameter `logicHz`, or `setLogicHz`);
- `protocolVersion`: the version of the protocol of the authoritative server that the engine speaks, once it is up (0 before);
- `renderer`: what draws, `webgpu` or `webgl`, once the engine is up;
- `webGpuFailure`: once the engine is up, why WebGPU does not draw though this start asked for it (`no adapter`, `the adapter draws on the CPU`, `the device did not draw its proof (…)`, `the start on WebGPU stopped (…)`, …), `''` when it draws or was not asked for; `webGpuStopped`: that failure was a start on WebGPU that stopped, hung or never ended, after which the engine started again on WebGL2. The lobby keeps both and asks for WebGL2 from then on;
- `canSpectate`: `true`: the page plays the tickets of spectators (`startMatch` with a ticket that has `spectator` and `relayPath`), so the lobby can offer WATCH;
- `build`: the build of the engine once it is up, `{ commit, short, branch, date, uncommitted }`: the commit and its first 8 digits, the branch, the date of the commit, and whether the tree had changes not committed. The log starts with it, and reports and benchmark results carry it. `web/build.sh` takes it from git, or, for a tree copied without `.git`, from the `.build-info` that `web/build-info.sh --stamp` writes in the checkout before the copy; a build with neither says `unknown`.
- `gameFolder`: the folder of the game the player picked, a `FileSystemDirectoryHandle` (from `showDirectoryPicker` of the page or of `useGameFolder`), else `null`: a folder given as files (`useFolder`, the `<input>` of the page) has none. It is kept in IndexedDB of the site (database `commanders-page`, store `handles`, key `gameFolder`), so a later visit has it at once, though the browser asks again before it may be read (`queryPermission`/`requestPermission({ mode: 'read' })`, on a click). The lobby, of the same origin, can ask it for writing (`requestPermission({ mode: 'readwrite' })`, as for a mod) without a picker of its own; it may read the handle from that store in its own window, where its click counts for the permission.

| Call | What it does |
| --- | --- |
| `whenReady()` | Resolves with `dataChecksum` once the engine is up. |
| `setLobby(url)` | Sets the lobby for the tunnel. |
| `startMatch(ticket, clientConfigText?, options?)` | Starts the match of a `GameTicket` (an object or its JSON, camelCase or PascalCase), and resolves with `match` once the engine has taken it. Without a config text the page builds one as `GameClientConfig.Build` does, with `tunnel=`; a config text given is used as it is, with `tunnel=` added when it has none. `options`: `cameraHeight`, `smoothMotion`, `maxFps`, and `width`/`height` for the resolution of the match. Without them, in `embed=1`, the resolution is the size of the frame times `devicePixelRatio`, in the proportions of the frame, at least 800×600 and at most 2560×1440 (the picture then scales up). The options of the player keep their own resolution. A match started from the menus of the non-embedded page clears the shell map and hides the menus first. A spectator's ticket with `relayPath` watches the broadcast of the relay of the lobby, `watch=` at the lobby's address with that path, which the engine fetches with the token in `X-Watch-Ticket` as the body streams in, the delay of the spectators and all; a `watch=` of a config text given goes to the same path at the lobby's address. |
| `leaveMatch({ surrender })` | Leaves the match: with `surrender: true` the server counts a defeat. Resolves with the `matchended` detail. |
| `reconnect(ticket, clientConfigText?, options?)` | A new ticket of the lobby for the match that goes on, as after the lobby restarted and the tunnel went with it: the config is built as for `startMatch`, and the client connects again with it while the world and the match stay on the screen; they catch up once the view of the new connection is whole (at most 10 s), and the game says "Connecting to the server again." and "Connected to the server again.". The old link goes without a goodbye, which the server would count as leaving. Resolves with `true` when a new link opened; `false` when there is no match, the ticket is of another match, slot or spectator flag, or the link has ended already. Call it before the client gives up on silence (20 s); after `connectionLost` the lobby joins the match again instead. As measured on the QA stand (3 November 2026), the page rarely needs it while the tokens stay the same: a game link down for less than about 10 s comes back by itself, as the tunnel connects again with its token; one down longer has lost its session at the server, which the client hears with its first packet once the network is back, and it ends at once with `connectionLost`, after which a rejoin showed the match again in 2 s. |
| `useGameFolder(handle)` | Starts the engine on the files of a folder handle, as `useFolder` does on files, and keeps it as `gameFolder` for the next visit. Rejects when the browser does not let the page read the folder or it holds no game. The page's own button reuses the folder of the last visit first, asking the browser on that click. |
| `useMod(archives)` | The archives of the mod (the Community Patch): a list of URLs, of `{ name, url }`, of `{ name, data: Blob }`, or the URL of an index `{ "archives": ["600_900_SuperPatch_CoreINI.big", ...] }`, whose names are relative to the index. `.copatch` becomes `.big`, and language archives other than the game's are left out (as `CommunityPatch.BelongsTo`). The engine takes a mod only at start, so a running engine restarts; resolves with the new `dataChecksum`. |
| `addMaps([{ path, data }])` | Custom maps under `Maps/` of the user data (`MyMap/MyMap.map`, `.tga`, `map.str`...); `data` is an ArrayBuffer, a typed array or a Blob. The map cache reads them at once; IndexedDB keeps them. |
| `listMaps()` / `removeMaps([folder])` | The custom maps as paths under `Maps/`; removes map folders. |
| `hasMap(folder)` | Whether a match on the custom map of this folder would find it, as the engine looks for it when the match starts: its map cache, by the map's path in the game options (`maps\<folder>\<folder>.map`, the game's own folder of maps, where the server has it) or the same folder among the maps of the user data, where `addMaps` puts it, first; else the map's file in the game's own `Maps` folder, where the desktop client installs custom maps. Not whether the files of `addMaps` are there: a map the cache does not know is not found, whatever is in `/user/Maps`. |
| `hasStoredData()` | What this browser keeps of the game, or `null`: `{ language, storedAt, bytes, persisted, files: [{ name, size, hash }], leftOut }`; `leftOut` names the archives the copy was made without (`storeData`'s `leaveOut`), as `generals/Music.big`. `name` is under `zh/` or `generals/`, as the engine mounts them, for example `zh/INIZH.big`. `hash` is that of `gameCheck.ts` of the lobby: the SHA-256 of the SHA-256 of each 16 MiB. `persisted` says whether the browser promised to keep the files (see `storeData`). |
| `storeData({ leaveOut })` | Keeps the files of the folder the engine runs on in the private file system of the site (OPFS), in place of what was kept. These are the files the engine reads: the archives, `Data/` and `Maps/` of both games, without the movies, about 2.1 GB. They stay in this browser and nothing goes to the site. It first asks for `navigator.storage.persist()`, which some browsers ask the player about. `leaveOut`: base names of archives the copy goes without, in any case, as `['music.big', 'musiczh.big']` (185 MB) for a browser that gives the site too little room. They are neither written nor counted in the room it needs, the progress or the manifest, and a game started from the copy plays without them: the music is silent, the sounds and voices play. Without it everything is kept. The page logs what it writes against what the browser gives the site (`navigator.storage.estimate()`). Events `storeprogress` give `{ file, bytes, totalBytes }`. Resolves with `{ persisted, bytes, files, leftOut }`, and rejects when the browser has no room or the engine runs on no chosen folder. It reads the whole folder, so it is best called once the engine is `ready`. The manifest is written last: a copy that stopped is not kept. |
| `useStoredData({ verify })` | Starts the engine on the kept files, as `useFolder` does. Every file must have its size. With `verify: true` its hash is made again and compared, which reads them all; events `verifyprogress` give `{ file, bytes, totalBytes }`. Rejects when nothing is kept or a file is not whole; the folder is then chosen again. |
| `clearStoredData()` | Removes what is kept. |
| `readGameFile(path)` | A file of the picked folder as a Blob, or `null`: `MapsZH.big`, or `generals/INI.big` for the base game. For the map previews, as the desktop client reads them. |
| `snapshot()` | Resolves with the picture of the next frame as a PNG `Blob`, as the engine has it before the gamma. It is for tests where the browser shows no screenshot of the canvas: headless Chromium on Linux shows a WebGPU canvas blank. |
| `setLogicHz(rate)` | The rate of the logic for the engine, as a match ticket gives it (10 to 60): an engine at another rate starts again, out of a match only. Resolves with `dataChecksum` once it is up. A server of another rate ends the match with MatchEnded reason 3 and `matchended` with the reason `frameRate`; the page then starts the engine again at the server's rate by itself. |
| `writeEngineFile(path, data)` / `readEngineFile(path)` | For tests: a file of the engine's own file system, outside `/game`, as the actions a trace of the client plays (`-clientTraceActions` in `args=`) and the trace it writes. `data` is a string, an ArrayBuffer, a typed array or a Blob; the read resolves with a `Uint8Array`, or `null` when there is no such file. Both wait for the engine to be up. |
| `freezeNetwork(ms)` | For tests: the datagrams of the match through the tunnel of the lobby go neither way for `ms` milliseconds, as on a network that froze. A freeze past 20 s ends the match with `connectionLost`. |
| `logFrames()` | Writes the `Frames:` lines of the log now, for the frames since the last ones, and counts afresh from here, as every 30 seconds. A test measures one setting between two calls. |
| `runBenchmark(url, options)` | The benchmark of a recorded broadcast (a client config with `#broadcast` and the recording after it, gzipped or not): the engine starts again with it, plays it as a spectator with no server, the camera on its script, and measures its frames after 3 s of warm-up. The camera goes as high as the recording's `cameraHeight=` (percent of the game's own limit, 100 when it names none; zoom 1 of its script is at that height), whatever the player's camera height, which comes back after the run: every player sees the same frames. A run makes no sound (the engine starts with `--mute 1`, which turns the audio of the game off for that run); the player's volumes stay as they are, and the engine that starts after the run or a stop sounds as before. `options`: `renderer` (`webgpu` or `webgl`), `detail` (0–3 or `low`…`veryhigh`), `width`, `height`, `report` (true: the result goes to the lobby as a report of the reason `benchmark`), `restore` (starts the engine as it was afterwards; true in the frame of the lobby). Events `benchmarkprogress` `{ seconds, of, fps }` once a second and `benchmarkresult` at the end. The result is the engine's (`fps`, `low1`, `low01`, `frameMs`, `cpuMs`, `histogramMs`, `width`, `height`, `frames`, …) with what the page adds: `gpuMs`, `drawsPerFrame`, `uploadKBPerFrame`, `engineMsPerFrame` (averages over the measured part), `renderer`, `gpu`, `browser`, `detail`, `build` (as `commanders.build`), and `text`, a line of all of it. `copyBenchmark()` puts that line on the clipboard, from a click. |
| `stopBenchmark()` | Ends the benchmark that runs at once, from the download of the recording to its last frame: no `benchmarkresult` and no report, the promise of `runBenchmark` rejects with `Error('stopped')`, and an engine that started for the run starts again as it was. Without a run it does nothing. Returns true when it stopped one. The lobby shows its STOP button only when the page has it. |
| `selfCheck()` | A check of the engine for the lobby before a match: resolves with `{ protocol, dataChecksum, renderer, gpu, drawnFrames, ok, problems }`. Out of a match the device of the engine clears its back buffer to a color of test, presents it and reads it back, and the page compares the color: a device that draws nothing or nothing right is a problem (`problems` says what). `gpu` is what the log of the engine names (the renderer of WebGL or the adapter of WebGPU), `drawnFrames` the frames the engine drew since it started; an engine that is not `ready` or in a `match` is a problem. In a match it does not draw the color. |
| `focus()` | The keys to the game again, as the lobby gives the focus back to its frame, after its chat over the game. The page also takes the focus on its canvas whenever its window gets it. |
| `reportProblem(reason, text)` | Sends a report of a problem to the lobby with the log of the engine, as the page does by itself (see below): resolves with `{ reason, id, status }`, or `null` when it did not go or one of the same reason went from this page already. |
| `setReportAuth(token)` | The token of the player's sign-in in the lobby: the reports of problems then carry `Authorization: Bearer <token>`, so the lobby knows whose they are. `null` at the sign-out; without it the reports come in without a player. |
| `setTouchHelp(texts)` | The words of the help of the keys of the fingers (the key with the question mark at the end of their top row, over a match on a touch screen) in the lobby's language: an object of texts by the names of `TOUCH_HELP_TEXTS` in `main.js` (`help`, `close`, `gestures`, `teams`, `teamsTap`, … `radarNote`), and `dir`, `rtl` or `ltr`. A name it lacks, or one that is not a text, stays English. |
| `pause()` / `resume()` | Stops and restarts the engine's frames and sound while the player is in the lobby. A match does not pause (`pause()` returns `false`), and `startMatch` resumes the engine. A pause asked for while the engine loads takes effect when it is up. |

Events (`commanders.addEventListener(name, e => e.detail)`):

| Event | Detail |
| --- | --- |
| `loadprogress` | `{ stage, bytes, totalBytes, file }`: what a start of the engine downloads, the archives of the Community Patch of the player's language and the engine's `commanders.wasm`, for every start (the first, from the copy in the browser, after a change of the renderer, a benchmark). `stage: 'download'` at once with `bytes: 0`, then at most about four times a second and at the last byte: `bytes` over all of them as they come, `file` the one that comes now, `totalBytes` the sum of their sizes from `"sizes"` of the patch's `index.json` and `files.json` beside the page, which a kit writes (the site sends them compressed, with no length), or 0 when a size is not known, as on a page outside a kit. Then `stage: 'starting'` once all of it is in and the engine starts; `ready` follows. Files in the HTTP cache count through at once. |
| `ready` | `{ dataChecksum }`: the engine is up, after each start. |
| `matchstarted` | `match`: the map loads and the client goes to its server. |
| `matchfailed` | `match`: the engine did not take the match, with `message` when it said why, as `the map maps\x\x.map is not there`: a match whose map the map cache does not know does not start, where it used to load an empty world under the objects of the server. |
| `matchshown` | `match`: a frame drew the world after the first view of the server came, so the game is on the screen; the screen of the lobby over the frame can go. A world that draws nothing still shows 5 seconds after the view, so that its check reports it. The engine of the browser plays no intro (no logo, no screen of the team, no sizzle): the screen of the lobby is the only one before a match. |
| `matchended` | `match` plus `reason`: `normal` (the server ended it), `connectionLost` (the server went silent for 20 s or dropped the client before the game was over, as when the network of the player froze: the lobby can join the match again while its rejoin window is open), `left` and `surrendered` (the player left or surrendered, from the page, from the lobby's menu of the match, or from the menu of the game: the match ends at once, and is never `connectionLost`), `rejected` with `serverChecksum` and `dataChecksum` (the server has other game data), `frameRate` with `serverRate` and `engineRate` (the server steps another rate of the logic: the page then starts the engine again at `serverRate`, and the match can start again once it is `ready`), or `protocol` with `serverProtocol` (`null` when the server did not say) and `engineProtocol` (the server speaks another version of the protocol: the site was updated, and the page is to be loaded again). `shown: false` means that the match never appeared. |
| `crashed` | `{ message, match }`: the engine stopped; a new folder pick or `useMod` starts it again. |
| `touchchat` | None: the Chat key of the fingers over a match was touched. A lobby that opens its chat line itself calls `preventDefault()` in its listener, which runs within the touch, so that the focus it gives the line brings up the keyboard of the screen; when nobody does, the page gives the game Enter. |
| `problemreported` | `{ reason, id, status }`: the page sent a report of a problem by itself (see below); `id` is the name the lobby gave it. |

### Reports of problems that the page sends by itself

A player once saw the interface of a match, its control bar, money and chat, but a black world, with the logic
of the engine in sync with the server. The page now sends a report to the lobby by itself, as the button of
the lobby does (POST `/api/reports`, the form of `ReportUpload`: a zip as `report`, a note), once for each
reason a page has:
- `world`: 20 seconds after the match showed, the engine writes into its log what it drew and where it looks:
  `The world 20 s after the match showed: N draws of the world, …; the camera at x, y, z, zoom, pitch, the view
  WxH at x, y of the display WxH, its cell clear/fogged/shrouded; the map from … to …; player P with O of the
  N objects, S of them out of the shroud`. It reports when nothing of the world was drawn, a shader of the
  fixed function failed, the camera looks outside the map or at no number, the view has no size, or all the
  objects of the player are under the shroud.
- `webgpu`: the first error of the WebGPU device.
- `webgpu-start`: an engine stopped while it started on WebGPU, and the page started it again on WebGL2.
- `crashed`: the engine stopped during a match, as when the graphics device was lost.

The zip holds `report.json` (the reason and text, the browser, its screen and the canvas, the renderer, the
version of the page, the match) and `engine-log.txt`, the whole log of the page. The note says that the page
sent it by itself; the header `X-Client-Version` is `web-engine <commit>`.
| `quit` | The player closed the game from its menu. |

### A start on WebGPU

WebGPU is the lobby's default, with WebGL2 where there is no WebGPU, so a page
asked for it must come up on WebGL2 by itself wherever WebGPU does not draw, and say so, for the lobby to ask for
WebGL2 from then on. `navigator.gpu` alone says little: Chrome on Linux without its flags and a GPU on the browser's
blocklist have it and give no adapter.

| what happens | what the page does | what it says once the engine is up |
|---|---|---|
| no `navigator.gpu` in the worker, no adapter, an adapter that draws on the CPU, no device, no answer to the request in 20 s | WebGL2 in the same start (`engine-worker.js`, `requestGpu`) | `renderer: 'webgl'`, `webGpuFailure` with the reason |
| the device does not draw its proof: a canvas of the worker's own takes a context of WebGPU and is drawn into, a triangle is drawn into a texture and read back, with a shader and a pipeline made for it, and no error of the device in that, within 10 s | the device is let go; WebGL2 in the same start | the same |
| the canvas of the game gets no context of WebGPU, or the render thread no device (`web_library.js`) | WebGL2 in the same start, on the same canvas, which took no context | the same |
| the engine stops, closes or says nothing for 180 s while it starts on WebGPU | the page starts the engine again on WebGL2, once (`main.js`, `createWebGpuStart`), and reports `webgpu-start`; not a launch with files of its own (a benchmark) | `renderer: 'webgl'`, `webGpuFailure: 'the start on WebGPU stopped (…)'`, `webGpuStopped: true` |
| the tab crashes, or the browser ends it, in a start on WebGPU | nothing then; the start leaves a mark in the storage of the tab (`sessionStorage`, `commanders.webgpuStart`) while it goes on and the page shows, and the next start in the tab that finds it is on WebGL2. The mark goes once the engine is up or stops, and when the page goes away or out of sight: a tab closed or left while it loads is no failure of WebGPU | `renderer: 'webgl'`, `webGpuFailure: 'the start on WebGPU before this one never ended'`, `webGpuStopped: true` |
| the device is lost, or reports an error, once the engine is up | as before: a lost device is a stop of the engine (`crashed`), an error the report `webgpu` | nothing new |

The canvas of the game is left alone until the device has proved itself, since a canvas that had a context of WebGPU
never gets one of WebGL2. The lobby keeps the failure (its `clientSettings.ts`): for this version of the browser when
the browser gave no WebGPU that draws, so that a newer one is tried again, and for good when a start stopped or never
ended, which only the player's own choice of WebGPU on the settings page tries again.

After a match the engine stays `ready` for the next one, in the same tab.

## The lobby in the game (LobbyFrontend)

In `embed=1` the engine's `LobbyFrontend` (`Core/GameEngine/Source/GameNetwork/LobbyFrontend.cpp`) talks
to the page instead of the TCP connection of the desktop lobby. It uses the same message types and payload
bytes as described in `LobbyFrontend.h` and `Lobby.Client/Services/GameFrontend.cs`, without the length
prefix. The lobby draws its screens as HTML over the canvas, so these are left out:
- the pictures of the lobby (to the game: 1, frame);
- the mouse and keys (to the lobby: 2–6).

Each message of the game is an event:

```js
commanders.addEventListener('frontend', (e) => {
	const { kind, payload } = e.detail; // payload: Uint8Array
});
commanders.frontendSend(kind, payload); // a Uint8Array, ArrayBuffer, array of bytes, or a string as UTF-8
```

`commanders.FRONTEND` names the kinds: `TO_LOBBY`, `TO_GAME` and `PAGE`.

| To the lobby | Payload |
| --- | --- |
| 1 Hello | u32 protocol version, u16 width, u16 height, u32 data checksum. Sent right after `ready`, followed by 10. |
| 7 MatchEnded | u8 reason (0 ended, 1 could not start, 2 the server rejected the data: then u32 the server's checksum, u32 ours; 3 the server steps another rate of the logic: then u32 its frames a second, u32 ours; 4 the server speaks another version of the protocol: then u32 its version, 0xFFFFFFFF when it did not say, u32 ours). |
| 8 Resize | u16 width, u16 height: the resolution changed, for example for a match. |
| 9 ShowPage | u8 page: 1 Settings (preceded by 10), 2 Players, 3 Menu (Esc), 4 ChatEveryone (Enter), 5 ChatAllies (Backspace). Enter and Backspace ask for the chat on their down, in a match, as the keys of the original game; when the page loses the focus, as to the chat of the lobby, the keys that are down come up in the game, so a key whose up went to the lobby is not held, and the next Enter asks again. |
| 10 Settings | UTF-8 `key=value` lines: what the settings page edits. |
| 11 Loading | u8 percent of the load; 100 at the end of the load, 101 once the match shows. |
| 12 Waiting | UTF-8 lines: the waiting players and pause votes, as `LobbyFrontend.h` describes. |

| To the game | Payload |
| --- | --- |
| 3 Quit | none |
| 4 LeaveMatch | none: the game ends the match at once (as when its server failed) |
| 5 Overlay | u8 1/0: the lobby covers the running match with a page. Meanwhile the canvas takes no input: the page forwards nothing, and the game makes no orders, so Esc belongs to the lobby. The game is silent under 1. Under 2 it covers the match the same way, but the game stays audible: for the Settings page, so that the player hears the volumes he sets. |
| 6 Settings | UTF-8 `key=value` lines to apply. The game saves them in its `Options.ini` (IndexedDB) and answers with 10. |
| 7 Surrender | none |
| 8 Chat | u8 flags (1 team, 2 spectators), then UTF-8 sender, line feed, text |
| 9 Vote | u8 vote (0 kick, 1 wait, 2 pause, 3 go on), i8 server player index or −1 |

Messages to the game are handled right away, even while the engine is paused, so settings changed in
the lobby take effect between matches. `startMatch` starts the match through `LobbyFrontend`, as message 2
of the desktop lobby does. `leaveMatch` still works alongside LeaveMatch and Surrender.

### Settings (6 and 10)

`StaticGameLOD` is 0 Low, 1 Medium, 2 High, 3 Very High, 4 Custom. The details take effect only with
Custom (4). The game applies the level first, whatever the order of the lines. The settings the game
sends back (10) are the ones in effect. The levels are the game's own (`GameLOD.ini` of Zero Hour): High has the
3D shadows (`UseShadowVolumes`), which Medium has not, and an engine of a browser that never had settings starts
at Low, the level the game's own hardware test recommends in the browser, until the lobby gives it others.

The engine saves `Options.ini` to IndexedDB a second after a 6, and the page has an engine that gives way to a new
one (a benchmark, another renderer, a mod) save it before it stops: the new engine starts with the settings the
lobby gave the one before, even a moment before. Every engine of the page is the first instance of the game, the
one of a benchmark (`-authoritativeClient`) too, so all of them read and write `/user/Options.ini` (on the desktop
that switch makes a second instance, with `Options_Instance02.ini`). A benchmark at a detail level of its own (`--detail`, the
`detail` of `runBenchmark`) keeps it: a 6 meanwhile leaves the level and the details of that run, with
`the detail level of the player waits: this run has its own, …` in the log, and the other settings apply.

How each setting takes effect in the browser:
- **At once, as on the desktop:**
  - the detail level and the Custom details: `TextureReduction`, `UseShadowVolumes`, `UseShadowDecals`,
    `UseCloudMap`, `UseLightMap`, `ShowSoftWaterEdge`, `ExtraAnimations`, `DynamicLOD`, `BuildingOcclusion`,
    `MaxParticleCount`;
  - `Gamma`: the page draws the canvas through the game's gamma ramp, as an SVG filter;
  - `TextureFilter` and `AnisotropyLevel`: the filters of the draws that follow, on WebGL and WebGPU (on the
    desktop they waited for the game window to open again);
  - `ShowTrees`: all of it, in a match too (on the desktop it was read when a map loads). The trees of the map
    are always in the tree buffer, which draws them while it is on; the other shrubbery, objects of the logic
    that a client of a server has from the server's view whatever its option, hides its drawing while it is off.
    Nothing of the logic changes. The engine logs `the trees hide, and N drawables of other shrubbery`, and
    the count of the shrubbery in its status every 10 seconds;
  - the sound, controls and interface settings.
- **Depending on the device:** `HeatEffects` needs a copy of the picture. When the device cannot make one,
  the game sends 0 back.
- **`Retaliation`, at once with a server of 60ab2583 or later:** the client sends the setting of its player when the
  match shows and whenever it changes (`the setting of retaliation goes to the server: …` in its log), which only
  the logic of the player sent before and the client of a server does not run. An older server kept the default.
- **Not in the browser:**
  - `AntiAliasing`: the WebGL device draws without multisampling;
  - `CursorCaptureWindowed` and `CursorCaptureFullscreen`: a page cannot hold the cursor without pointer lock.
    The game scrolls at the edges of the screen only while the pointer is over the canvas, as in a window that
    does not hold the cursor: until the pointer first moves over it, and after it leaves the canvas, the tab
    loses the focus or the lobby covers the match, the cursor is outside. In the full screen of the browser the
    cursor stays at the edge and scrolls.

### The resolution

`commanders.setResolution(width, height)` sets the resolution of the game. This works in a match as well,
but not while a map loads; the options menu of the game itself changes it outside matches only. In a match the control bar is made again, for the
local player.

## Testing on one machine

```bash
python3 web/serve.py --port 8700 --game <game folder> --patch <folder of the patch archives>
```

Open `http://localhost:8700/?dev&mod=devpatch/index.json&lobby=<lobby>` and paste a ticket into the
panel, or call `commanders.startMatch(...)` from the console.
