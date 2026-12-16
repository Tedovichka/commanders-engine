# The native client: the site in a webview, the engine on the player's machine

Branch `feature/native-client` (from `experiment/web-port`) of the engine, and `native/shell` (from `main`) of the
lobby. Since 2 November 2026 Commanders Online runs only in the browser, where the engine is CPU-bound (bench-gfx-2
at the far camera: ~20 fps, ~50 ms of engine CPU a frame on the Linux test machine). The native Windows client drew the same scenes
2–4 times faster (client-trace, 3 November). This brings the native client back without the C# desktop app
(`Lobby.Client`, which stays retired): the lobby is the site itself, in a webview of a small native program, and only
the engine runs as a native process.

## The parts

```
 ┌─ CommandersOnline.exe (the shell, C++) ───────────────────────────────┐
 │  webview: https://play.commanders-online.net/app/  (the lobby, as is)  │
 │     window.commandersNative  ⇄  bridge (JSON calls, events)           │
 │  engine host: downloads, checks and starts the engine of the site's   │
 │     build; LobbyFrontend over loopback TCP                            │
 │  game tunnel: UDP on loopback ⇄ WebSocket /play/{match}?token=…       │
 │  files: finds Zero Hour, caches the Community Patch, writes maps      │
 └───────────────┬───────────────────────────────────────────────────────┘
                 │ 127.0.0.1 TCP (LobbyFrontend.h messages) and UDP (the game)
 ┌───────────────┴──────────────────────────┐
 │ CommandersEngine.exe (Win32, i686, D3D8) │  the same client code as the browser's
 └──────────────────────────────────────────┘
```

### The shell: webview/webview, WebView2 on Windows, WebKitGTK on Linux

- [webview/webview](https://github.com/webview/webview) is a header-only C++ library (MIT) over the web engine of the
  system: WebView2 (Edge) on Windows, WebKitGTK on Linux. The shell is a static exe of about 1 MB, C++ like the engine,
  and builds with llvm-mingw on the Linux build machine: the first test exe was 0.9 MB.
- WebView2 is part of Windows 11 and of current Windows 10, and Windows keeps it up to date. A machine without it gets
  the Evergreen bootstrapper of Microsoft, which the shell runs once.
- Electron or CEF were not needed:
  - each is 100–200 MB with a Chromium of its own, which we would have to ship and keep patched;
  - the page needs nothing that Edge or WebKitGTK lacks.
- What webview does not wrap the shell reaches through its native handles: `ICoreWebView2` and the HWND on
  Windows, `WebKitWebView` on Linux. These are:
  - the files of the game for the map previews (WebView2's WebResourceRequested on a host of its own, a URI scheme
    of WebKit), served from the folder the shell has when the page asks;
  - bringing the window to the front;
  - turning off the browser's own accelerators and DevTools in a release.
- **Under Wine (measured on 3 November).** In a copy of Zero Hour's Proton prefix, with Proton Experimental 11
  (20261027b) and the WebView2 runtime 156.0.4314.58 installed as winetricks' `webview2` verb does it
  (`msedgewebview2.exe` set to Windows 7, the `edgeupdate` service manual), the test exe:
  - loaded `http://127.0.0.1:8860/app/` (Edge 156);
  - ran the scripts of the page;
  - answered a call of the page and got its answer back.

  So the Windows build is tested on the Linux test machine as it is.

### The bridge: `window.commandersNative`

The shell injects a script before the scripts of the page (`webview_init`), and only into pages of the lobby's exact
origin: `https://play.commanders-online.net`, and the `--url` of a stand only when it is https or on this machine
(`http://127.0.0.1:<port>`, `http://localhost:<port>`). The bridge drives local processes and reads the game folder, so:
- every call checks the origin of the top document of the webview, the only one that can call the host;
- a navigation to any other origin is cancelled and opens in the system's browser, as do new windows.

The script defines `window.commandersNative`:
- an `EventTarget` with the calls and events of `window.commanders` that `engine.ts` uses (MATCHES.md of web-port);
- `kind: 'native'`, `bridgeVersion`, `platform`, and the calls that only a native client has: `gameFolder()`,
  `chooseGameFolder()`, `useEngine(engineUrl, patchIndexUrl)`;
- `shellVersion`, the commit the app is built from, and `update` with its event (bridgeVersion 3; under Updates).

**The calls.**
- They go through one bound function, `__native(method, argsJson)`, which returns a promise.
- Bytes go as base64: the frontend messages (small) and the files of custom maps (up to a few MB).
- Events come from the shell as `commandersNative.__event(name, detail)`, with the names and details of the engine
  page:
  - `loadprogress`, `ready`;
  - `matchstarted`, `matchshown`, `matchfailed`, `matchended`;
  - `frontend`, `crashed`;
  - `benchmarkprogress`, `benchmarkresult`.

**In the lobby.** `engine.ts` gets a `NativeEngine` path. When `window.commandersNative` exists, the `Engine`
attaches to it as its `api` instead of to the frame of `/engine/`, so no frame is drawn. Then:
- the gate of the game folder shows the folder that the shell found, with a button to choose another;
- the folder picker and keeping the game in the browser are not offered;
- everything else, `frontend.ts`, the overlay pages and the results, stays as it is;
- the browser path does not change.

### The engine: the Windows build of the same code, started once and kept up

The engine is `z_generals` of `feature/native-client`, the Windows build of the shared client code:
- llvm-mingw, i686, as `build/kit`;
- protocol 15 and `AuthoritativeClient`.

The shell runs it the way the desktop app ran its game window, `-lobbyFrontend <port>`, plus a new `-lobbyShell`:

```
CommandersEngine.exe -setCwd <Zero Hour> -mod <patch folder> -userDataDir <data> -lobbyFrontend <port> -lobbyShell
                     -win -xres <screen> -yres <screen> [-logicFramesPerSecond <n>]
```

**Why the engine stays up.** The engine starts once, when the shell has the game and the patch, and stays up
between matches, as the engine page does in the browser. A process per match would be simpler, but:
- every match would wait for the engine to start;
- the settings page would have no engine to talk to outside a match;
- the data checksum would not be known before the first match.

With the engine kept up:
- it says hello with its protocol and its data checksum (B649B667 with the patch);
- `ready` means what it means in the browser;
- a match starts with message 2 of LobbyFrontend, the path of the client config;
- the settings go to the engine at any time (6 and 10), and the engine keeps them in its `Options.ini`.

The shell starts it again when it crashes, when a ticket needs another rate of the logic (`frameRate`, as the page
does), and when the site names another build.

**What `-lobbyShell` changes in the engine.** All of it is in `LobbyFrontend.cpp`, `WinMain.cpp`, `GlobalData.cpp`
and `CommandLine.cpp`, and only with the flag:
1. No pictures of the lobby and no splash. The game takes its own mouse and keys, as `RTS_WEB` does: the lobby is
   the shell's window.
2. The window of the game:
   - it is a borderless window over the whole screen, at the screen's resolution;
   - it is hidden outside a match and while the match loads: the lobby shows the load, as in the browser;
   - it comes to the front when the match shows (Loading 101), and is hidden again at the end;
   - while it is hidden the engine draws nothing and idles.
3. Each side hands the front of the screen to the other with `AllowSetForegroundWindow`:
   - ShowPage (Esc, Enter, the players, the settings) raises the shell's window over the game with the page;
   - Overlay 0 brings the game back to the front.

   On Linux, KWin (Plasma's) refuses a window's own request for the front once another window has had input since (its
   focus stealing prevention). So, measured with KWin 6.7.5 (`window-order.sh`), the shell asks KWin as a taskbar does:
   - its window is of X11, under XWayland on a desktop of Wayland, because Wayland has no such request;
   - with ShowPage it sends `_NET_ACTIVE_WINDOW` from a pager for its own window;
   - with Overlay 0 and Loading 101 (`WINDOW_GAME`) it sends the same for the game's window. It finds that window by
     its title (Commanders Online, which the engine sets) from a process other than its own. The class is Proton's
     (`steam_proton`, or `steam_app_2732960` with Steam's ids), not the game's.

   v149's window was of Wayland and only presented itself. A page over the match stayed behind the game.
4. MatchEnded gets a byte more, for how the match ended (normal, connection lost, left, surrendered), so that the
   shell gives the `reason` of the engine page: the lobby's rejoin after `connectionLost` needs it.
5. A message to the game, 10 MapsChanged: the map cache reads the custom maps of the user data again, with web-port's
   fix for re-added maps once it lands in the shared code.
6. `-userDataDir <folder>`: one user data folder for every version of the engine, so that the settings, the maps and
   the replays survive an update (see **The settings of the game** below). Under the shell the options are always
   `Options.ini`, whatever number of instance the engine got: with the numbered `Options_Instance<N>.ini` of
   `-lobbyFrontend`, an engine that got another number read other settings.

The rest is the desktop client of before: UDP to the address of its config, plain-HTTP watch of a relay, D3D8. Under
Proton, DXVK runs D3D8.

### One window

The game lives in the shell's window, as the engine page does in the tab of the browser: one window from the lobby through
the match to its results, one in the taskbar and in Alt-Tab, in the whole screen or in a window as the player chose
(`setFullscreen` of the bridge, kept in `shell.json`; a match leaves it so). The shell starts the engine with
`-parentWindow`, and the engine's hello names its window (LobbyFrontend.h). The shell then:
- places it over its page (message 11, Place), and the engine sets it itself;
- puts it over the page while its match shows, and under it otherwise;
- gives it the keyboard (message 12, Focus) when the match shows, and again when the shell's window comes back to the
  front.

The game draws at the resolution of the screen, and the device stretches the picture over a smaller window. The mouse
follows it (Win32Mouse), and the device no longer sizes or moves the window (`DX8Wrapper::Set_Window_Placed_Elsewhere`).

**Windows: a child window.** `-parentWindow <HWND>`: the engine makes its window a child of the shell's from the start
(`WS_CHILD`), as Unity's `-parentHWND` does. The shell orders it against the webview's window with
`SWP_ASYNCWINDOWPOS`, so that it never waits on the engine's thread. Two things change in the engine:
- DirectInput's keyboard wants a window of the process at the top. The child has the keys of its window's messages as
  DirectInput's scan codes instead (`ShellKeyboard`, as the browser port's keyboard).
- A child hears of no activation of its own. It is active while it has the focus: `WM_SETFOCUS` and `WM_KILLFOCUS` do
  what `WM_ACTIVATEAPP` and `WM_ACTIVATE` do.

The threads of a parent and its child share their input. An engine that does not pump its messages, as in a long load,
holds the shell's input meanwhile.

**Linux: Wine's window in the shell's window of X11.** `-parentWindow x11`: the engine's window stays a window of Wine,
and the shell takes its window of X11 (the `__wine_x11_whole_window` property) into its own, before it ever shows. A
window of Wine that a window manager places went wrong in another program's window from Wine 9.22 on:
- the mouse fell at the wrong place after the window moved (WineHQ bug 57603);
- the offset showed in the plugins' interfaces (bug 57754);
- with Wine 11, no mouse came through at all (bug 59822).

Those reports concern yabridge, which uses this embedding. The engine's window is therefore unmanaged. The shell sets
Wine's option `Managed=N` for the engine's program in the prefix, once (`reg add` through the runner, kept in
`wine-unmanaged.txt`), so that no window manager has it and Wine places it itself, in the coordinates of the screen:
- The shell holds it in a window of X11 of its own (the holder) whose origin is the screen's. The places Wine gives it
  are then right in it. Message 11 gives the engine the place of the page on the screen, also after the shell's window
  moves.
- While no match shows, the holder shrinks to a pixel out of sight. The game's window stays mapped and keeps drawing,
  clipped away. Unmapping it could stall a present to it.
- An unmanaged window that becomes the foreground takes the focus of X11 itself, so message 12 is the engine's
  `SetForegroundWindow`. For a page the shell takes the focus back to its own window. A focus that comes back to the
  shell's window during a match goes on to the game (`focusIn`).
- On Wayland without XWayland there is no embedding.

`--separate-window` starts the engine with a window of its own, as before, on both systems. An engine of before, whose
hello names no window, keeps a window of its own too, with the shell's window over the whole screen for its matches. On
Linux it finds `Managed=N` set in the prefix, so its window is unmanaged, over the other windows. The shell and the
engine of one kit never meet that way.

### The benchmark

BENCHMARK of the settings calls `runBenchmark(url, { detail, report })`, as on the engine page. The browser starts an
engine of its own for the run; the shell runs it in the engine that is up, as a match of its own:
- **The recording.** The shell fetches `url` (a path of the lobby's site, `/benchmark/bench-gfx-p<protocol>-v2.bin?build=`)
  into `benchmark/` of its data. The next run of the same address takes that file. The site serves it with gzip only to
  those who ask: WinHTTP does not ask, and libsoup unpacks it.
- **The run.** The config is `detail=<0..3>` (none for the player's) and the recording after it, as `bench-native.sh` has
  it. It goes to the engine as message 2, Start Match. The engine (`LobbyFrontend`, under `-lobbyShell`):
  - plays it at that detail level, without sound;
  - sends the progress of each second and the result as message 14, Benchmark: a byte, done, then the JSON of
    `AuthoritativeClient`'s hook;
  - adds `gpu` to the result, the adapter that the device names (`W3DDisplay`; DXVK gives the GPU's name);
  - ends the run with message 7, MatchEnded, as a match does, then has the player's detail level and sound again.
  `Options.ini` keeps the player's all along.
- **What the page sees.** The state is `match` with no `match` meanwhile, and the page hears nothing of a match: no
  `matchshown`, no load, no menu. The game's window comes to the front when the recording shows, and the lobby's
  afterwards. The events are `benchmarkprogress { seconds, of, fps }` and `benchmarkresult`.
- **The result** is the engine page's `BenchmarkResult`:
  - what the engine measured;
  - `renderer: 'd3d8'`, `gpu`, `detail`;
  - `browser: 'the app on Windows'` (or Linux);
  - `text`, the line to show and copy (`copyBenchmark`);
  - none of the browser's device averages (`gpuMs`, `drawsPerFrame` and the rest are null).
- **The report.** With `report`, the bridge sends it as the engine page does (POST `/api/reports`, a stored zip,
  `Authorization: Bearer` of `setReportAuth`), with `benchmark.json`, the tails of the engine's output and of the
  shell's log, and the log of the run.
- **The strip over the run.** The lobby's strip (the time left, the frames a second, STOP) is behind the game's window,
  so the engine draws the same strip at the top of the screen while the recording plays (`LobbyFrontend`
  `drawBenchmarkStrip`): its numbers are the progress it sends the shell, its texts the engine's (`CT_BENCH_*` of
  `tools/commanders-text`, in the language of the game), and its STOP takes the mouse (a click that goes down on STOP
  never reaches the game).
- **Stopping.** `stopBenchmark()`, and Esc or the strip's STOP in the game, end it with no result: Leave Match. The
  engine tells the shell of Esc and of its STOP alike, as the menu asked for (9). `runBenchmark` rejects with
  "stopped", or after a stop in the game with "stopped in the game before its end"; the lobby takes either for the
  player's stop. A stop during the download ends the download.
- **A game server's benchmark** (`benchmarkMatch: true`): the lobby starts a melee on a node, and the engine watches it as
  its one spectator, through the tunnel, with `startMatch(ticket, configText, { cameraHeight })`:
  - The shell writes the config from the ticket as for any match: the game server's direct spectator, through the tunnel,
    `spectator=1`. Of the lobby's text it takes `benchmark=`, `recordedSeconds=`, `cameraHeight=`, `cameraOrbit=` and
    `detail=`, plain values only, and only when the text names a benchmark.
  - The engine's progress and result during a match fire `benchmarkprogress` and `benchmarkresult`, the result composed as
    `runBenchmark`'s.
  - The engine leaves the match at its end, and the match ends as any match does.
  - `reportProblem` sends its report as the engine page does. Each reason the shell sends by itself goes once; the
    player's and the benchmark's always go.
- **Configs start afresh.** The engine reads each client config afresh, keeping only the frame limit and the smooth
  motion that the lobby set during a game. Before, a key of the config before stayed: a benchmark's recording and
  spectator, or a watched match's relay, would have become the next match's.

### The network: the tunnel in the shell, not in the engine

- A ticket with `tunnel: true` gets a C++ port of `GameTunnel.cs`:
  - a UDP port on the loopback, which the client config names (`server=127.0.0.1:<port>`);
  - a WebSocket to `/play/{matchId:N}?token=…` of the lobby;
  - reconnects as before: give up a connect after 8 s; wait 1, 2, 4, then 5 s; replace a connection that is silent
    for 3 s while the game sends.
- The direct way past Cloudflare is tried first at every connection when the ticket has it (`directUrl`, and the hash of
  the lobby's own certificate in `directCertificate`, as `DirectWay.cs`):
  - the WebSocket goes to the direct address with the path and query of the usual one, within 4 s, then through the lobby;
  - the server must show the certificate of that hash (the SHA-256 of its DER bytes), whatever its name and issuer;
  - before every request with the token, a request without it (`GET /`) to the same host checks the certificate. Then
    the request itself is checked again: at `SENDING_REQUEST` and after the upgrade.
  - The WinHTTP of Wine calls `SENDING_REQUEST`, but closing the request there does not keep it from going out. With only
    that check the token reached a server of another certificate.
  - What is left: under Wine the request with the token opens a TLS connection of its own after the check. A host of
    another certificate never gets the token, but a man in the middle who lets the check through and takes the next
    connection could.
  - On Linux libsoup lets the shell look at the certificate after each TLS handshake, before the request goes out
    (`network-event`, `TLS_HANDSHAKED`). Another certificate cancels the connection there, so no pre-flight is needed.
    `accept-certificate` alone would not do: glib-networking resumes the TLS session of a host and port it knew, and a
    resumed handshake asks nothing, nor does a certificate an authority signed.
  - `native/buildhost/test/pin-test.sh` checks the cases against TLS servers of a certificate of their own, on Windows and
    Linux: no pin (refused as before), a wrong pin (refused, the token never reaches the server), the right pin, then a
    wrong and the right pin again after it, when the TLS session may be resumed. On Linux also a certificate an authority
    signed, which the box trusts for the test: a wrong pin is refused before and after no pin took it.
- The UDP socket of the tunnel has buffers of 4 MB (`DirectWay.UdpBufferBytes`): a battle of thousands of units sends
  more than a megabyte a second, and the 64 KB of Windows let datagrams go.
- The traffic goes into the shell's log every 10 s, and in all at the end: KB/s and datagrams each way, the largest
  datagram, and the way (direct or lobby).
- **WATCH.** A spectator watches through `WatchRelay` (`WatchRelay.cpp`), as the desktop app did:
  - The engine's config gets `watch=http://127.0.0.1:<port><relayPath>`, and its `BroadcastDownlink` asks that port over
    plain HTTP, with its ticket in `X-Watch-Ticket`.
  - The shell asks the lobby's site for the same path over https (the gate's headers too). It gives the engine the
    relay's status and its bytes as they come, until either side ends.
  - Only paths under `/relay/`, only with a ticket. Each request of the engine (it asks again after a break) is one of the
    relay.
  - The bridge says `canSpectate`, so the lobby offers WATCH (`Games.tsx`). For a mod the shell lacks, it asks first
    (`watchRule.ts`), and the shell downloads the mod as the engine switches to it. STOP WATCHING leaves the match as
    a player leaves it.
  - `shell-test` checks the relay against the site of `linux-unit.sh`, on Linux and under Wine. native-mvp.sh's W
    watches the match of a player in a headless browser.

Why the shell and not the engine:
- The engine stays the Win32 program that the desktop client ran, without TLS or a WebSocket of its own.
- It runs unchanged under Wine from a native Linux shell, since loopback TCP and UDP cross into Wine as they are.
- The shell uses the HTTP stack of the system, WinHTTP on Windows and libsoup (under WebKitGTK) on Linux, so we
  ship no OpenSSL.
- It costs one hop on the loopback.

## The game files

**Zero Hour.** The shell finds the folder by itself, with no picker. It looks, in order, at:
1. the folder of the settings;
2. Steam: `SteamPath` in the registry, `libraryfolders.vdf`, then `appmanifest_2732960.acf` and its `installdir`;
3. the EA app and Origin: `InstallPath` under `HKLM\SOFTWARE\WOW6432Node\Electronic Arts\EA Games\Command and Conquer
   Generals Zero Hour`, and The First Decade;
4. the keys that the game itself reads.

A folder counts when it has `INIZH.big` and the archives of Generals: in `ZH_Generals\` on Steam, or the Generals
folder of the registry. The settings page of the lobby shows the folder, and CHANGE opens the system's folder dialog
(`chooseGameFolder`).

**The Community Patch.** It comes from `/patch/index.json` of the site, which has `archives` and `sizes`:
- the shell downloads the archives for all and those of the game's language (`CommunityPatch.BelongsTo`);
- from v118 an archive of the index is `{ name, url: "<name>?v=<16 hex of its sha256>" }`. The `v` is the key of the cache
  (`versions.json` beside the archives), so a changed archive comes again and an unchanged one never does. The older
  form, a name, is checked by its size;
- they go to `%LOCALAPPDATA%\CommandersOnline\patch\<language>`, which the engine gets as `-mod`;
- an archive whose size differs is downloaded again;
- archives that the index no longer names are removed;
- the downloads count in `loadprogress`, as in the browser.

**The settings of the game** (they stay from one start to the next, in the game folder).
- The user data of the engine are `Options.ini`, the custom maps and the replays. They are kept in the game folder:
  `<Zero Hour>\CommandersOnlineData`. That is the folder where the engine has always kept them for the desktop client,
  so the settings and maps of a player who had it stay. (`<Zero Hour>\CommandersOnline` of that client is a file, its
  Linux launcher.)
- When the game folder cannot be written, they go to `%LOCALAPPDATA%\CommandersOnline\GameData`. That happens with
  Program Files without the rights; the shell's manifest asks for no virtualization, so a write there fails rather than
  landing in VirtualStore.
- The settings page of the lobby says where they are kept.

**The checksum.** The engine says it in its hello, and `commandersNative.dataChecksum` has it, as in the browser.
With the patch it is B649B667, as on the servers. A server of other data ends the match with `rejected`, which the
lobby already shows.

**Custom maps.**
- `addMaps` writes the files the lobby hands out into `Maps\` of the user data. Paths are checked: under `Maps\`,
  no `..`.
- A running engine gets MapsChanged; one that starts later reads them anyway.
- `listMaps` lists them.
- `readGameFile` gives the files of the game folder (as `MapsZH.big` for the previews) read-only, through a virtual
  host of the webview, which the page fetches as a Blob.

### The game of a room: the Community Patch, Zero Hour 1.04, a mod (bridgeVersion 2)

The lobby has games (games/next): the Community Patch, Zero Hour 1.04, and mods of the site (Contra). A room is of one
game, and the engine must run it, with the data checksum of its game servers.

- **The call.** `commandersNative.useGame({ id, name, kind, index, dataChecksum })` resolves with
  `{ build, kept, game: { id, version } }`:
  - `kind: 'patch'`: the Community Patch, from its index (`/patch/index.json`, or the one of useEngine);
  - `kind: 'mod'`: a mod, from `/mods/<id>/index.json` (tools/mods/make-mod-index.py of the lobby): `{ id, version,
    size, archives: [{ name, url: "<version>/<name>", size, hash }] }`, with the piece hash of the page's gameCheck.ts;
  - `kind: 'none'`: Zero Hour 1.04, without `-mod`.
  - The game it runs, or is being prepared, is kept (`kept: true`); a second call for it waits for the first.
  - Another call ends an unfinished one, which fails with "replaced by another game". It is refused during a match.
  - `useEngine` from a page loaded again keeps the game, and answers with it.
  - The view has `game: { id, version }`. From the call until its answer the view says `loading`: the engine that runs
    then is the one of the game before. v157's step C took the old engine's `ready` with Contra chosen for Contra's
    (B649B667, the patch's data).
  - A game that cannot be had (a file of its mod that does not come, a damaged one, an engine that does not come up
    with it) fails the call with a message for the player. The view keeps `gameError: { id, name, message }` until
    another game is asked for, and a `gamefailed` event says it at once. The engine goes on with the game it had, so the
    page can close the loading of the room's game and say why, rather than wait for good.
- **A mod's archives** and its files (the index's `files`: `mod.ini`) are kept in the user data at
  `Mods/<id>/<version>/`: `<Zero Hour>/CommandersOnlineData/Mods/...`, where the page's browser path keeps them too, so a
  copy of either serves both.
  - Each file is checked by its size and piece hash. A hash, once found, is kept in `.hashes.json` with the file's size
    and time, so a later start reads nothing.
  - What is missing or differs is downloaded. An archive of an older version that did not change is moved, not
    downloaded. The older versions are removed once the new one is whole.
  - Progress: `loadprogress` with `stage: 'checking'` while archives are hashed, `'download'` while they come.
  - A version is whole once the shell prepared it to its end: `.whole.json` names its files and their sizes. Only a
    whole version, with every file there at its size, is kept. A version that a download left halfway, or that someone
    put together, is not: the lobby asks before its download, and the shell completes it against the index.
  - Without the site, the whole version kept last plays.
  - `keptGames()` lists the mods kept whole, `removeGame(id)` removes one that the engine does not run.
- **How the engine runs a mod: `mod.ini`** in the mod's folder, beside its archives, written by the lobby's
  tools/mods/build-mod.sh (never part of the mod's data; `-mod` loads only `.big`). The engine reads it when `-mod` names
  a folder (`parseMod`, CommandLine.cpp): `Key = Value` lines, `;` comments, keys of any case, unknown keys left for
  later versions.
  - `Hide = <path under the game folder>`, any number: the loose files there are absent for the game (FileSystem), so
    that the mod's archives give them. For Contra, `Hide = Data/Scripts`: the loose scripts of a Steam install would beat
    its own in the games whose logic the engine runs (skirmish). They do not touch the data checksum, which is the
    INIs' (A8EBCFA4).
  - The same code runs in the three engines: the native one on the player's folder, the page's on its file system
    (which takes `Data/` of the player's folder; the page puts `mod.ini` in `/mod` with the archives), and the Linux
    server, which also runs in a view of the folder without those paths.
- **The engine** starts again with the game's archives as `-mod`, as the game servers of each game run (games.json:
  serverMod). While a mod downloads, the engine goes on with the game it had. A mod that cannot be had leaves it so, and
  the call fails with a message for the player.
- **The checks:**
  - `native-mvp.sh` with `NATIVE_GAME=contra NATIVE_CHECKSUM=A8EBCFA4`: a match in a room of Contra, the engine with that
    data checksum;
  - `native/buildhost/test/server-mod-checksum.sh <commanders-server> <Contra's archives> A8EBCFA4`: the Linux server's
    checksum with `mod.ini` read and without, the same (4bddd8bb: A8EBCFA4 both);
  - `linux-unit.sh`: `shell-test` of the download of a mod, on Linux and under wine.

## Updates

- **The engine.** The lobby page names its engine build in `ENGINE_PATH`, `/engine/<commit>/`. The kit puts the
  native engine beside the engine page: `/engine/<commit>/windows/CommandersEngine.exe`, with
  `/engine/<commit>/windows/files.json` giving `{ name: { size, sha256 } }`. When the page calls
  `useEngine(<site>/engine/<commit>/, <site>/patch/index.json)`, the shell:
  - starts the cached engine of that commit, when its files have their sizes and hashes;
  - or downloads it first, with `loadprogress`, and checks it;
  - stops an engine of another commit that runs, and starts this one;
  - keeps two versions.

  So a shell from before an update loads the new page of the site, which names the new engine, and gets that engine
  before it plays.
- **The shell updates itself** (`native/shell/src/SelfUpdate.cpp`), so that a player never downloads it again by hand.
  - **Its version.** A kit builds the shells from the commit of its engine, and their build carries it: `SHELL_COMMIT`,
    8 hex digits, which `native/kit/build-shell.sh` and `build-shell-linux.sh` take from the tree's `.source` (or git).
    `site/download/index.json` of the kit names the same commit: `{ version, windows | linux: { file, size, sha256 } }`.
    A build of no commit, or of uncommitted changes (`<commit>-dirty`), never updates itself, nor does a shell with
    `--no-update` (the tests' runs, unless `SELF_UPDATE=1` for `shell-run.sh`), nor one whose lobby is of plain http
    but on this machine (https, or `http://127.0.0.1:<port>` and `http://localhost:<port>` of a stand).
  - **At the start**, before the lobby and so before any engine and any match, the shell reads
    `<lobby's origin>/download/index.json` (with the key of a stand's gate when `--tunnel-origin` is the lobby's site).
    The window stays empty until the answer, 10 s at most; then the lobby comes.
  - **One start at a time.** The start that updates holds `update.lock` of the app's data to its end (an exclusive open
    on Windows, `flock` on Linux): a second start of the app, while the first runs (perhaps in a match), neither
    updates nor cleans up. The new version of an update waits up to 10 s for the one it replaced to end.
  - **Another version** (`version` is another commit than the shell's): the window shows "Updating Commanders Online"
    with the progress of the download, and the shell:
    - downloads its system's `file` beside what it replaces and checks its `size` and `sha256`;
    - has the new program say its version where it will run, before it replaces anything: `<program> --write-version
      <file>` writes the commit it is built from and ends, with no window and no log (15 s at most; on Windows with no
      dialog of the system when it cannot load). The bundle's program loads its own libraries for that, so a version
      that does not start on this system (a newer glibc, a missing library) or that is of another commit than the index
      says never replaces the one that runs. Such a file is refused and kept in `update-refused.json` of the app's data,
      so that it is not downloaded at each start until the site offers another;
    - Windows: moves the exe that runs aside to `<exe>.old` (a running exe can be renamed, not written), gives the
      download the exe's name, closes the window's WebView2 browser (5 s at most for its process to end: a new shell
      that came while it ended took it and ended with it, under Wine) and starts the new exe with the same arguments;
      the new one removes `<exe>.old`;
    - Linux: unpacks the bundle with the system's `tar` into `.<folder>.update` beside the player's folder, swaps the
      two folders in one step (`renameat2` with `RENAME_EXCHANGE`; two renames where the file system cannot), and execs
      the new `usr/bin/commanders-online` with the same arguments and the session's environment (the same process, so
      Steam or gamescope go on waiting for it); the new one removes `.<folder>.update` with the bundle of before. The
      player's folder keeps its name and place, and their links to it work on;
    - the new shell gets `--updated-from <version>` and goes on with the same `shell.log`;
    - when the new version does not start then (exec or CreateProcess fails), the version of before goes back to its
      place, and the app ends: its next start tries again.
  - **When it cannot** (a folder it cannot write, a program that does not run from its bundle, a download that fails, a
    size or SHA-256 that differs, a new program that does not start here or is of another version, files it cannot
    replace): the lobby comes with the version the player has. `shell.log` says why, and the page gets
    `update: { status: 'failed', version, current, url, message }`, `message` being the one line for the player (what
    went wrong, and "It tries again at its next start." or "Download the new version from the site." when that can
    help).
  - **Not covered:** a new version that starts but fails later is not rolled back by itself; the test of a kit from one
    version to the next (both shells) is what catches it. Where the file system refuses `RENAME_EXCHANGE`, the two
    renames leave the player's folder missing for a moment: a kill right then needs a person to move `.<folder>.old` back.
  - **Never during a match.** The shell updates itself only at its start. A site that answers after the 10 s, or that
    has a new version while the shell runs (the page asks for an engine of another build than the shell's, and the
    shell asks the index again), gives `update: { status: 'later', ..., message: 'A new version of the app is ready:
    restart the app to install it.' }`; the next start installs it.
  - **The page** reads `commandersNative.update` and the event `update` (bridgeVersion 3); `shellVersion` and `update`
    go into the reports too.
  - **In `shell.log`**, every step is a line that begins with `the update:`.
- **For the kit (coordinator).** Two scripts of this branch run on the Linux build machine, in the distrobox `commanders-webbuild`,
  from the checkout of the web tree. That checkout needs the commits of `feature/native-client`: `-lobbyShell` and the
  rest are in the shared engine code.
  - `native/kit/build-native-engine.sh <tree> <site>/engine/<commit>/windows [cores] [jobs]` builds `z_generals` (i686)
    in `<tree>/build/kit-native` and writes:
    - `CommandersEngine.exe`;
    - `files.json`: `{"exe": "CommandersEngine.exe", "files": {"CommandersEngine.exe": {"size": <bytes>, "sha256": "<64 hex>"}}}`.
  - `native/kit/build-shell.sh <tree> <site>/download/CommandersOnline.exe [cores] [jobs]` builds the shell, with its
    headers at pinned versions: the site's exe, stripped, its symbols in `CommandersOnline.exe.debug`, and the suite's
    `CommandersOnline-test.exe`, which alone takes `--screenshot` and `--test-script` ([ANTIVIRUS.md](ANTIVIRUS.md)).
  - `native/kit/build-shell-linux.sh <tree> [out] [cores] [jobs]`, in the distrobox `commanders-linux-kit`, builds the
    Linux shell and its bundle for players (below, under Linux).
  - The kit packer (make-kit.sh of the coordinator's tools) puts the shells in `site/download/` and writes its
    `index.json`, as the one place that knows the final file set (below, under the release).
  - `/engine/<commit>/` is immutable on the site, as the shell assumes: a build never changes under its commit.

## Linux

- **The shell** is `commanders-online`: the same `Shell.cpp`, `EngineHost`, `GameFiles` and `GameTunnel` as on Windows,
  on webview's GTK backend. What differs is behind two interfaces:
  - `NativeWindow` (`Shell.h`), in `WindowGtk.cpp` on WebKitGTK 4.1 (GTK 3):
    - other origins and new windows go to the system's browser (`decide-policy`);
    - the page reads the game's files under `commanders-game://zh/` and `://generals/`, a scheme of the shell with CORS;
    - the folder dialog is GtkFileChooserNative; a match makes the window fullscreen;
    - the window is of X11 (XWayland on a desktop of Wayland), so that it and the game hand each other the front as a
      taskbar would (above, under what `-lobbyShell` changes).
  - `Platform.h`, in `PlatformLinux.cpp`:
    - HTTP and the WebSocket of the tunnel on libsoup 3, with the direct way's pin checked after each TLS handshake
      (above, under the network);
    - SHA-256 of GLib;
    - the engine as a child in its own process group, with `PR_SET_PDEATHSIG`. Ending it ends the group, Wine's
      programs included.
- **The engine** is the Windows engine under Wine. `findEngineRunner` (`PlatformLinux.cpp`) chooses the runner:
  - `$WINE`, with the `WINEPREFIX` of the environment, when it is set;
  - else the Proton that Steam runs Zero Hour with, so that the prefix stays at its version: `CompatToolMapping` of
    Steam's `config/config.vdf` for app 2732960, else the one for every game (`0`). Names map to folders:
    `proton_experimental`, `proton_hotfix`, `proton_9` (Proton 9.0), or a tool of `compatibilitytools.d` (GE-Proton).
    Without a mapping, the newest numbered Proton, then Experimental.
  - Every Steam library is searched (`libraryfolders.vdf`), so a Proton on an SD card is found.
  - It runs as `proton run`, in the prefix of Zero Hour (`compatdata/2732960`), with the `STEAM_COMPAT_*` variables Steam
    gives it.
  - Each failure has its own message in the lobby: no Steam; no Proton ("start Zero Hour once from Steam, which installs
    it"); the Proton Steam is set to use is not installed; Zero Hour has not run under Proton yet; a Zero Hour that is not
    Steam's.
  - The engine gets its paths as `Z:\…`. It talks to the shell on the loopback only, as on Windows.
  - Proton's wine runs 32-bit programs the classic way (`lib/wine/i386-unix`), so it needs the system's 32-bit
    libraries: libc, Vulkan, X11, sound. Steam's own Linux runtime brings them; a bare system or container needs them
    installed.
- **The game files.** Zero Hour is found through Steam's `libraryfolders.vdf`, under `~/.local/share/Steam`,
  `~/.steam/steam`, `~/.steam/root` and Flatpak's Steam. Its settings go to `<Zero Hour>/CommandersOnlineData`, as on
  Windows.
- **The data of the shell** (the patch, the engines, the settings when the game folder is not writable) is in
  `$XDG_DATA_HOME/CommandersOnline`.
- **The bundle for players** is `build/shell-linux/CommandersOnline-linux.tar.gz` (on the site
  `commanders-online-linux-x86_64.tar.gz`), a folder `CommandersOnline/`:
  - `CommandersOnline`, a link to `usr/bin/commanders-online`, which any file manager runs (GNOME Files would open a
    script as text); `README.txt`;
  - `usr/lib`: WebKitGTK 2.50, GTK 3, GLib 2.72, libsoup 3 and their libraries (102, 199 MB, 77 MB packed), with
    `usr/share/doc` naming their Ubuntu packages and licenses (LGPL and others);
  - the system's own libraries stay the system's: glibc, libstdc++, the GPU's (GL, EGL, gbm, drm, Vulkan), X11 and
    Wayland (the system's Mesa needs its own), fontconfig, freetype, harfbuzz, D-Bus, systemd, p11-kit;
  - built in Ubuntu 22.04 (the distrobox `commanders-linux-kit`), so it needs glibc 2.35: Ubuntu 22.04, Debian 12,
    Fedora 36, SteamOS 3 and newer. The CA certificates are the system's `/etc/ssl/certs/ca-certificates.crt`, which
    those have (Fedora as a link).
  - Each program finds the bundle's libraries by its RUNPATH (`$ORIGIN`), so no `LD_LIBRARY_PATH` reaches the engine.
  - WebKitGTK starts its processes from a path built into it, `/usr/lib/x86_64-linux-gnu/webkit2gtk-4.1`. The bundle
    changes it to `././/lib/x86_64-linux-gnu/webkit2gtk-4.1`, of the same length, relative to `usr/`.
  - Started from `usr/bin`, the program sets up the bundle before GLib reads anything (`enterBundle`, `WindowGtk.cpp`):
    - GLib's modules (TLS) and GTK's settings schemas of the bundle; no GStreamer plugins, as the lobby plays no media;
    - the desktop's folder dialog (portal); `WEBKIT_DISABLE_DMABUF_RENDERER` with NVIDIA;
    - `usr/` as its working folder.
    The values of before are kept in `COMMANDERS_HOST_<name>`, and the engine gets them back.
  - Why not an AppImage: it needs FUSE and a chmod, the lobby serves no unknown file type, and it would have the same
    insides.
- **Building:** `native/kit/build-shell-linux.sh <tree> [out]` builds the program and its bundle, in a system with the
  development packages of WebKitGTK 4.1, GTK 3 and libsoup 3, and patchelf. A build of another box's compiler starts
  again from nothing. On the build machine, `native/buildhost/build-shell-linux.sh` builds it in `commanders-linux-kit`.
- **Tests:** `native/buildhost/test/linux-unit.sh` (no window): the choice of Proton against a Steam folder it makes, and
  the engine's environment. The matches run the bundle on the Linux test machine itself, as a player has it (`shell-run.sh`), with the
  engine in the prefix of the native client, never Steam's.
- A Linux engine of its own (the web port's GL device on desktop GL, or DXVK-native) is a project of its own.

### The chat line and the pause strip over the game

What the page floats over the canvas in the browser (`MatchOverlay.tsx` ChatOverGame and PauseRequest, `Settings.tsx`
BenchmarkStrip, `styles.css`) is behind the game's window here, so the engine draws the same things under the shell, in
the page's geometry, colours and fonts:
- **Sizes.** The page sends its `devicePixelRatio` (LobbyFrontend message 13 to the game, u16 hundredths; `frontend.ts`
  sendPixelRatio, at each ready and match), and the engine draws a CSS pixel as that many of its pixels
  (`LobbyFrontend::cssPixels`, 1 until the page says). Fonts: IBM Plex Sans (400, 600) and IBM Plex Sans Condensed (700),
  the page's, which the engine carries in its resources (`CommandersEngine.rc`, loaded for its process with
  AddFontMemResourceEx; Arial if they do not load). Boxes have the page's radius and a border of one pixel
  (`LobbyFrontend::drawBox`).
- **The chat line.** Enter and Backspace in a match open it at 16, 132 from the top left, min(620, width - 32) wide: the
  translucent box with the amber edge, "Everyone:", "Allies:" (green) or "Spectators:" in front of the field
  (`InGameChat.cpp`, under the shell in place of `InGameChat.wnd`). Enter sends, Esc and a press of a mouse button outside
  it leave it and drop the text (the press goes on to the game), Tab switches between the allies and everyone. The field is
  the game's own text entry, so its focus keeps the keys from the hotkeys and the IME works as before.
- The line the player writes goes to the lobby, as LobbyFrontend message 13 (u8 flags: 1 the allies, then UTF-8). The
  lobby sends it to the chat of the match or of the team (`frontend.ts`).
- The lines of the others come into the game as before (message 8).
- **The pause strip.** A pause that another player asked for floats at the top in the middle as the page's yellow strip:
  who asks, the votes and the time left, and AGREE, which votes for the pause as the page's does (`AuthoritativeClient::
  vote(2, -1)`). The player's own vote shows "You asked for a pause" without AGREE, as on the page.
- The texts are the engine's own in the language of the game (`CT_PAUSE_*`, `CT_CHAT_TO_*`, `CT_BENCH_*` of
  `tools/commanders-text`), with the page's words.
- A page of the lobby that covers the match without the player asking (the page of a pause, of players who lost the
  connection) brings the shell's window over the game. The engine lets it take the front with each Waiting message.

## The release: what the site offers

- **The files**, in `site/download/` of a kit, put there by the kit packer (make-kit.sh), which also writes their
  `index.json` for the front page's button (file, size, sha256 for each system; the page links `/download/<file>?v=<sha256
  prefix>`):
  - `CommandersOnline.exe`: Windows 10 or 11, x64; it needs the WebView2 Runtime, which Windows 11 has and Windows 10
    gets with Edge. Without it the shell says so.
  - `commanders-online-linux-x86_64.tar.gz`: Linux x86_64, the bundle (above), copied from build-all's
    `shell-linux/CommandersOnline-linux.tar.gz`.
- **The kit from one commit** (tools/build-all of `commanders/main`):
  - target `windows`: `native/kit/build-native-engine.sh` in `commanders-webbuild` → `site/engine/<commit>/windows/`;
  - target `shell`: `native/kit/build-shell.sh` in `commanders-webbuild` → `build/shell/CommandersOnline.exe`, its
    `.debug` and `CommandersOnline-test.exe`;
  - target `shell-linux`: `native/kit/build-shell-linux.sh` in `commanders-linux-kit` →
    `build/shell-linux/commanders-online` and `build/shell-linux/CommandersOnline-linux.tar.gz`, collected into
    `all/<commit>/shell-linux/` of the build host's work folder;
  - make-kit: the files into `site/download/` and their `index.json`; the test build into `test/` of the kit, which
    the site does not serve; the symbols of the shell and the engine next to the kit (`<kit>.shell.debug`,
    `<kit>.engine.debug`).
- **What a player sees, unsigned:**
  - Windows:
    - the browser may hold the download back, as a file "not commonly downloaded" (Keep);
    - the first start shows SmartScreen's "Windows protected your PC" with an unknown publisher (More info, Run anyway);
    - each new version starts with no reputation again.
    - A code-signing certificate puts the publisher's name there. The warning goes away as the signed files gain
      reputation. [ANTIVIRUS.md](ANTIVIRUS.md) has what antivirus programs saw in the exe, what the build does about it,
      and the options of signing.
  - Linux: no signing to speak of. The tar.gz keeps the x bit of `CommandersOnline`, so extracting it and starting
    that is all; nothing asks for a password.
- **The checks** in the suite's native tier (the Linux test machine, one command each, exit code 0 when all passed):
  - `native-client/tool/native-mvp.sh <exe> <engine|site> <lobby url> [map]` (Windows);
  - `native-client/tool/native-mvp-linux.sh <the bundle's .tar.gz> <engine|site> <lobby url> [map]` (Linux);
  - with `SHELL_SRC=<tree>`, both run the Linux unit tests and the pin test first;
  - after A and B, W: a player in a headless browser (`watch-host.mjs`, Playwright) plays a match with a bot, and the
    shell WATCHes it to Esc and STOP WATCHING (`WATCH=0` skips it). With `WATCH_GAME=<a mod's id>`, that match is of the
    mod, and the shell, which drops the mod first, must be asked before its download;
  - in A, W and Q, one window: `shell-run.sh` counts the app's windows at the top of the display (those with a window
    named Commanders Online in them, that show) at the lobby, the match, the menu over it, the results, a watched match
    and a benchmark. An app whose engine's window lives in the shell's (`commandersNative.oneWindow`) must have one at
    each;
  - for a Linux bundle, K: `window-order.sh`, the shell beside a stand-in of the game's window, in a KWin of its own
    (headless, its own XWayland, a private D-Bus and an empty config). A page over the match must bring the shell's
    window in front, and Overlay 0 the game's. gamescope gives the front to any window that asks, so A cannot see this.
  - Q, with each shell (`BENCH=0` skips it): SETTINGS, BENCHMARK, a run at Medium that Esc in the game stops, then a run
    at `BENCH_DETAIL` (Low) to its result. The result shows, goes as a report, and has a GPU. The player's detail level is
    the same after it, and a match follows in the same engine.
  - The runs go under `native-client/.suite-native.lock`, never while someone plays a game on that machine (`user-plays.sh`).

## What is not in the MVP

- A transparent overlay: the lobby's pages over a match cover the game with the shell's window, opaque.
- Reports of problems with the engine log: only the benchmark's goes (`reportProblem` is not there yet).
- Signing the exe: Windows SmartScreen warns about an unsigned exe.

## The test on the Linux test machine

- **Builds.** On the Linux build machine, on the cores reserved for measurements:
  - the engine with llvm-mingw i686, as `win/build-win.sh` of the build host's work folder, in `native/engine-<commit>`;
  - the shell with llvm-mingw x86_64, in `native/shell-<commit>`.
- **The run.**
  - The shell runs under Proton Experimental in the prefix `native-client/pfx` of the test work folder: a copy of
    Zero Hour's, with WebView2.
  - It runs in a headless gamescope at 1920×1080, with a null sink, so that nothing shows on the desktop.
  - It is pointed at the QA stand (`--url http://127.0.0.1:8860/app/`).
- **The test.** It signs in with a test account of the stand, creates a room on a map with a bot, plays the match
  and gets the result screen.
- **The numbers.** The native engine plays the recordings of bench-gfx (a client config with `#broadcast`,
  `benchmarkResult=`): `bench-gfx-p15.bin` at camera 300%, at 1920×1080, against the browser's numbers in
  `bench/gfx/`.

## Building and running it

From a checkout of this tree. Everything builds and runs on the Linux build machine (`BUILDHOST_HOST`).

```
native/buildhost/build-engine.sh [commit|WORKTREE]   # <build work folder>/native/CommandersEngine-<commit>.exe (i686)
native/buildhost/build-shell.sh [commit|WORKTREE]    # <build work folder>/native/CommandersOnline-<commit>.exe (x64)
```

The scripts of a run are in `native/buildhost/test`, copied to `native-client/tool` of the test work folder there.
They run in the prefix `native-client/pfx` of the same folder:
- it is a copy of Zero Hour's Proton prefix;
- WebView2 is installed in it as winetricks' `webview2` verb does it (`wv2-install.sh` of the spike);
- the runs are in a headless gamescope, with a null sink;
- each run holds the lock of bench-server, as `run-gfx.sh` does.

- `engine-smoke.sh <engine> <seconds>`: the engine with the shell's flags, with `frontend-stub.py` in place of the shell.
  It shows the hello, the settings and the log.
- `stand-proxy.mjs <port> <app> <stand> [engines]`: a stand for the client without a stand of its own. It serves:
  - the web lobby of the Lobby worktree at `/app/`;
  - optionally `/engine/<commit>/windows/` from a folder made by `native/make-engine-manifest.py`;
  - everything else from a running stand (the QA stand, 8860), WebSockets included.
- `shell-run.sh <shell> <engine> <lobby url> <seconds> [map]`: the shell at the lobby, with `native-match.page.js` in
  its page (`--test-script`): DevTools does not open in WebView2 under Proton. A shell that is not an `.exe` is the Linux
  one: it runs in the distrobox `commanders-native`, with the engine under Proton's wine in the same prefix. The steps:
  1. a new account of the stand;
  2. a room with a bot;
  3. the start;
  4. Esc in the game window (xdotool);
  5. SURRENDER in the lobby's menu over the match;
  6. the results.
- `bench-native.sh <engine> <name> <Low|Medium|High|VeryHigh>`: bench-gfx (`bench-gfx-p15.bin`, camera 300%) played by the
  native engine at 1920×1080 without vsync, with its result in `bench/<name>-<detail>/result.json`.

## Results on the Linux test machine, 3 November 2026

### The MVP: a match against the QA stand

The QA stand is v117: lobby d9c31ce0, server 76d18a15. The runs go through `stand-proxy.mjs`: the lobby of `native/shell`
at /app/, everything else from the stand. The shell runs under Proton Experimental 11 with WebView2 156, in a headless
gamescope at 1920×1080. Run `20261103-175259` and two runs since are the same:

| s after the page loaded | what happened |
|---|---|
| 0 | the page calls `useEngine`; the shell has Zero Hour (given with `--game`, as Proton hides it) and the patch of `/patch/index.json` (8 archives for English) |
| 2.0 | the engine is up: B649B667, protocol 15, 30 Hz; the gate opens by itself |
| 2.7 | a new account of the stand signed in |
| 5.0 | START on Tournament Desert with a Hard bot; the ticket goes to the engine, and the tunnel to `/play/{match}` opens in 1 ms |
| 12.0 | the match shows: the engine's window comes to the front at Loading 101 |
| 57 | Esc in the game: ShowPage(menu); the shell's window covers the match with the lobby's menu 20 ms later (Overlay 1) |
| 58 | SURRENDER in the lobby's menu: the engine surrenders, `matchended` surrendered, the engine's window hides |
| 61.5 | the results: DEFEAT, the bot's VICTORY, the score and the stats of both |

The page closes the shell, the shell ends its engine (code 0), and gamescope ends after them.

In a match the engine draws at 60 fps. It takes 560–590 MB, and idles at 10 fps hidden in the lobby.

### Linux, and both in one command (de6c48be)

`native/buildhost/test-native.sh` passed whole, at 23:03–23:09, through stand-proxy (8650) against the QA stand:
- the pin of the direct way, Windows and Linux (above, under the network);
- A and B with the Windows shell: runs `20261103-230407`, `20261103-230554`;
- A and B with the Linux shell, in the distrobox `commanders-native` with the engine under Proton Experimental's wine:
  runs `20261103-230723` (air-wars-modded, the chat line, Esc, SURRENDER, the results) and `20261103-230819` (Gamma 90
  kept).
- The Linux shell needed Proton's 32-bit runtime libraries in that box: its wine runs 32-bit programs the classic way.

The bundle of the Linux shell came after that run: its libraries resolve on Fedora with no version missing, and
its unit tests pass. Its matches wait for the suite's native tier (`native-mvp-linux.sh`).

### bench-gfx-2 (`bench-gfx-p15.bin`, camera 300%), 1920×1080

| setup | fps | 1% low | 0.1% low | frame p99 ms | engine CPU ms a frame |
|---|---|---|---|---|---|
| native deb1f525, High (D3D8 on DXVK under Proton) | 22.64 | 18.38 | 14.27 | 54.4 | 44.1 |
| native deb1f525, Very High | 22.67 | 17.98 | 14.42 | 55.6 | 44.0 |
| browser 20a4c006, WebGL High | 17.91 | 9.35 | 6.86 | 107 | 55.1 |
| browser 20a4c006, WebGPU High | 19.82 | 13.39 | 10.96 | 74.7 | 50.0 |
| browser 39cde3a2 (v117), WebGL High | 15.88 | 11.98 | 10.13 | 83.5 | 62.3 |
| browser 39cde3a2 (v117), WebGPU High | 16.83 | 10.79 | 9.49 | 92.7 | 59.0 |

- The browser rows are those of `bench/gfx/results.csv`, measured the same day in headless Chromium.
- The native rows are `native/buildhost/test/bench-native.sh`.
- The native engine is the code of web-port 8ac704e4 with the shell's changes, which leave a benchmark alone.

Against the best browser row (WebGPU High of 20a4c006), the native engine has:
- 14% more frames a second;
- 30–37% higher lows;
- a p99 frame 27% shorter;
- 12% less engine CPU a frame.

Against the browser engine of v117 it has 35–43% more frames a second.

Both are CPU-bound in this view:
- Very High costs the native engine nothing;
- its frame is its CPU time, 44 ms for about 14,000 draws a frame;
- so the engine's own work per draw dominates in both builds, and native code alone does not make this view fast.

The client-trace runs at the player's own camera found native 2–4 times faster away from the clash.

Not measured: Windows itself. Under Proton every draw of D3D8 also goes through DXVK (D3D8 → D3D9 → Vulkan) on the
engine's thread.
