# Commanders Online as a native Android app: plan

Branch `feature/android-apk` of the engine (from `commanders/main` 7515b516b) and `android/apk-gate` of the lobby (from
`release/next` ef835bd). Written 15 Nov 2026, before the work.

## Why

Since 15 Nov 2026 Android has no game in the browser: players get an APK instead. The measurements on the test tablet
(Samsung Galaxy Tab S6 Lite SM-P610, Android 13, Exynos 9611 with 4 × Cortex-A73 + 4 × Cortex-A53, Mali-G72 MP3, 4 GB,
Chrome 128):

- every read of a picked file costs about 220 ms, whatever its size; eight parallel reads take 180 ms together;
- the start took 95 s, 20 s with workarounds; a match loads very slowly and runs at 24 fps;
- WebGL2 has no DXT there, so the page decodes every texture on the CPU.

The browser work for Android (lobby and engine `fix/android-start`, staging v303) stops. iOS and the desktop browsers stay
as they are.

## What the app is

The Android app is the native client of `docs/native-client/DESIGN.md`, with Android in place of Windows and Wine:

- the lobby is the site itself, in a WebView, with `window.commandersNative` as on the desktop;
- the engine is the same client code, built for arm64 with the NDK;
- the engine draws with GLES3 through the D3D8 device of the browser port (`web/device`);
- matches go through our servers as in the desktop shells: the lobby's engine API, then the game tunnel.

```
 ┌─ process of the app (net.….app) ─────────────────────────────────────────────────┐
 │ ShellActivity (Java)                                                             │
 │   FrameLayout: SurfaceView (the game's window)  +  WebView (the lobby, over it)  │
 │                + touch keys (Views, over the game while a match shows)           │
 │   WebView ⇄ window.commandersNative (Shell.cpp's bridge script, platform android)│
 │ libshell.so: Shell.cpp, EngineHost.cpp, GameFiles.cpp, GameTunnel.cpp,           │
 │   WatchRelay.cpp of native/shell, with PlatformAndroid.cpp (POSIX files, JNI     │
 │   to Java for HTTP, WebSocket and TLS) and a webview adapter (JNI to the WebView)│
 └───────┬──────────────────────────────────────────────────────────────────────────┘
         │ Binder: the Surface of the SurfaceView, the start and the end of the engine
         │ 127.0.0.1 TCP: LobbyFrontend.h messages (-lobbyFrontend <port> -lobbyShell)
         │ 127.0.0.1 UDP: the game, to GameTunnel
 ┌───────┴──────────────────────────────────────────────────────────────────────────┐
 │ process :engine — EngineService (Java) → libcommanders.so (the engine, arm64)    │
 │   EGL + GLES3 on the Surface: the GL half of WebD3D8                             │
 │   AAudio: the five calls of WebAudio.cpp; fonts: android.graphics via JNI        │
 │   the game files with fopen from the app's storage                               │
 └──────────────────────────────────────────────────────────────────────────────────┘
```

### Two processes, as on the desktop

The engine runs in a process of its own (`android:process=":engine"`), started and ended by the shell, as
`CommandersEngine.exe` is under the desktop shells:

- **Crashes stay apart.** A crash of the engine leaves the lobby up, which starts the engine again (EngineHost already
  does that).
- **The engine can start again.** The shell starts it again for another game (`useGame`: the patch, 1.04, a mod), for
  another rate of the logic, and for another build of the site. The engine has globals and cannot start twice in one
  process; ending the process is the clean way.
- **The protocol stays.** EngineHost speaks LobbyFrontend over loopback TCP as now. Only its `ChildProcess` (start,
  wait, end, pid) becomes a start of EngineService with the arguments, and `Process.killProcess` for the end.
- **The engine stays alive.** The shell binds EngineService with `BIND_IMPORTANT`, so the engine's process has the
  priority of the visible lobby and Android does not reclaim it while the lobby shows.

### One window: the game's Surface in the shell's Activity

The shell's Activity owns a SurfaceView and hands its `Surface` to EngineService over Binder. A Surface is a framework
Parcelable, so this works across processes. The engine makes its EGL window surface from it (`ANativeWindow_fromSurface`).
This is the `-parentWindow` of the desktop: the game lives in the shell's window, and the rules of `place()` stay:

- while a match shows, the WebView is hidden and the game is on top, with the touch keys over it;
- otherwise (lobby, load, ShowPage pages) the WebView is over the game, and the engine draws nothing and idles, as under
  the desktop shell.

When the Surface goes (the app goes to the background), the engine keeps its EGL context on a 1×1 pbuffer, keeps the
logic and the network going, and draws again on the next Surface. Its textures are never lost.

The SurfaceView can have a fixed buffer size below the screen's (`SurfaceHolder.setFixedSize`). The hardware scaler then
stretches the picture for free. This is the knob for the speed of weak GPUs: the engine draws at, say, 1280×720 on a
2000×1200 screen.

### Input: touch, as on the engine page

On the engine page (`web/page/main.js`) the page turns fingers into the mouse (`createTouchGestures`: tap, double tap,
box, hold, two-finger tap for the right button, two-finger pan and pinch) and draws the touch keys:

- the teams 1–5;
- Shift, Ctrl, Alt, Stop;
- chat, F9, camera, H, Space, Esc;
- help.

The worker then gets `web_input_*` calls (`WebInput.cpp`).

The app does the same, split in the same place:

- the shell's Activity runs a Java port of `createTouchGestures` (tested against the cases of `touch-gestures.test.mjs`);
- the touch keys are Android Views in the same places. Their icons are the same SVG paths, as VectorDrawables;
- what they make goes to EngineService over Binder (`EngineLink`, events of six ints: `{ move, leftDown, drag, leftUp,
  leftDouble, rightClick, pan, zoom, outside, key down/up, touch mode }` in the pixels of the game), not through
  LobbyFrontend, so that the engine alone (no lobby) takes it too;
- the engine hands them to the input functions of `WebInput.cpp`, which `RTS_ANDROID` compiles too;
- a hardware keyboard and mouse (Bluetooth, DeX) go the same way: KeyEvents as scan codes, the mouse as the mouse.

**Parity with the engine page (15 Nov 2026).** The rule: what the page does with fingers, a mouse or a pad, the app does
too. The page's touch UI (`web/page/main.js`, `web/page/index.html`) against the app's (`TouchKeys`, `TouchHelp`,
`TouchGestures`, `ShellActivity`):

| The page | The app |
| --- | --- |
| Gestures (`createTouchGestures`): tap, double tap (400 ms, 32 px), box, hold (450 ms), two-finger tap (400 ms) for the right button, two-finger pan and pinch, cancel, slop 10 px | Same: a Java port with the same states and thresholds |
| Positions in the game: rounded down, clamped to the game (`gamePosition`) | Same since 15 Nov (they were rounded and unclamped) |
| Teams 1–5 at the left, Shift/Ctrl/Alt (held until pressed again) and Stop at the right, chat, F9, camera back, H, Space, Esc at the top | Same keys and actions |
| A held team key: Ctrl with it after 450 ms, the key lit 300 ms (accent, its digit #111) | Same; the digit turns #111 since 15 Nov |
| Keys of 40 px, 6 apart, 8 from the edges (`max(8px, env(safe-area-inset-*))`), the columns centred on 41 % of the height | Same since 15 Nov, in CSS pixels times the density (they were 3 dp further in and rounded per margin); clear of a cutout of the screen, which the app draws under |
| Colors: accent #d9a441, text #e6e6e6, the digits 600 16px | Same since 15 Nov (the app had #f0a641, #e9edf2, a fake bold) |
| «?» at the end of the top row, in the accent, lit while the help is open | Added 15 Nov |
| The help (`createTouchHelp`, `touchHelpPlaces`): the match dimmed under the keys, each key's name next to it, the gestures with their pictures, the hint; smaller words under 500 px of height, shorter names where they would collide, one column under 280 px, right to left for Arabic; a touch anywhere closes it, and Esc | Added 15 Nov: the page's own style and code, copied into the APK at each build (`android/tools/touch-help.py`, `android/app/touch-help.html`), in a WebView over the game and under the keys, with the boxes of the app's keys. Back closes it too |
| A touch on a key while the help is open closes it and does nothing else | Added 15 Nov |
| The words of the help: the lobby's, in its language (`setTouchHelp`, `TouchHelp.*` in 11 languages), English before | Added 15 Nov: `commandersNative.setTouchHelp` (Shell.cpp) to `TouchHelp`; the lobby already calls it on any engine API (`engine.ts` connect, and when its language changes), so the lobby is unchanged. English in the engine alone |
| The keys show in a match once a finger played it, again at the next match and after the lobby's pages without a new touch; they go while the lobby covers the match, and when a mouse plays | Same since 15 Nov (the app wanted a touch in each match and kept them for a mouse) |
| The tab loses the focus: the keys held come up, the engine's keys too, the cursor is outside | Same since 15 Nov (`onWindowFocusChanged`) |
| The chat key: the lobby opens its chat line over the game within the touch (`touchchat`), so the keyboard of the screen comes up, in any language | Since 15 Nov the lobby's line with the keyboard of the screen: on Android the game opens the lobby's chat page for its chat keys (`CommandXlat.cpp`; under the desktop shells it opens its own line, which on a tablet took no text at all), and the app asks for the keyboard for the line the page focuses. Missing: the game behind the line, which the lobby's page covers while the line is open (the WebView and the lobby's page are opaque) |
| A mouse or a pen (pointers that are not fingers): buttons as their messages with double clicks (500 ms, 4 px), moves with the buttons and Shift/Ctrl, the wheel (±120); a press takes the game from the fingers | Added 15 Nov (a mouse played as a finger, its right button was Back, no hover, no wheel). Checked with the mouse events of adb: a press takes the game from the fingers and the keys go. The other buttons, the wheel and a pen are not checked: there is no mouse at the tablet |
| The game's own cursor, from its .ani files (`web_cursor_*`) | Postponed: Android's pointer shows. The engine's cursor hooks are no-ops on Android (`AndroidLibrary.cpp`); they would have to reach the app's process |
| A pad (Gamepad API): the standard layout and two layouts of Linux (`PAD_LAYOUTS`), the triggers as the mouse (0.4 down, 0.25 up), `web_input_gamepad` every change; the pad's cursor drawn where the pad put it (`padCursor`) | Postponed: the app reads no pad (`web_input_gamepad` is in the engine; `web_pad_cursor` is a no-op on Android) |
| Hints: only the help's own ("Tap the screen to close") | Same (in the help) |


### The engine on arm64

**The build.** `android/CMakeLists.txt` builds `libcommanders.so` with the NDK's clang for `arm64-v8a`:

- the same lists of sources as `web/CMakeLists.txt` (`sources_of` of the game's CMakeLists);
- the Windows headers of `web/compat`, which already have the `__LP64__` branches of the Linux server: DWORD and LONG of
  four bytes, the `_PTR` types of a pointer's size;
- the flags of the other ports: `-fshort-wchar -ffp-contract=off -fno-strict-aliasing -fno-delete-null-pointer-checks
  -fnew-alignment=8`;
- `wchar16.cpp` for the 16-bit wide functions, bound inside the library (`-Wl,-Bsymbolic`), so that bionic's 32-bit ones
  never answer the engine's calls.

**64 bits.** The Linux server builds the logic, WW3D2, the W3D device and most of the client code as x86_64 and plays
every match of the service that way. `WindowMsgData` is `uintptr_t` already. What only a client runs has not run as
64-bit before: the menus, the drawing paths of W3D, the fonts, the audio, the shell's windows. Faults there are found by
running it. The first runs use `-O1 -g` builds, with the NDK's AddressSanitizer in a debuggable APK (`wrap.sh`). HWASan
would need Android 14, and the tablet has 13.

**`RTS_ANDROID`.** A new define beside `RTS_WEB`. Where the browser's choice is right for Android too (input from the
host, no DirectInput, fonts and audio of the device layer, the D3D8 device of `web/device`), the code takes
`RTS_WEB || RTS_ANDROID`. Where the desktop's is right (LobbyFrontend over TCP with `-lobbyShell`, UDP, the watch relay
over loopback HTTP, threads), it keeps the desktop's path. LobbyFrontend's Windows parts (the HWND, the splash bitmap,
`AllowSetForegroundWindow`) get Android branches that tell the shell what to show, through messages that already exist
(window, loading 101, show page, overlay). The define touches 24 shared files at most (those with `RTS_WEB` now).

**The device.** WebD3D8, WebFixedFunction, WebFormats and WebD3DX compile against the NDK's GLES3 headers:

- of Emscripten they use only `emscripten_get_now` and `emscripten_webgl_enable_extension`, which become
  `clock_gettime` and a lookup in `glGetStringi(GL_EXTENSIONS)`;
- `WebGpuDevice.cpp` stays out;
- the functions that `web_library.js` gives the wasm get native versions in `android/device`: the EGL context and its
  size, the gamma ramp (drawn at Present, as the WebGPU path does), the cursor (none for touch; the engine's own for a
  mouse), the snapshot for tests (a PNG);
- `AndroidMain.cpp` is the engine's main for Android: what `WebMain.cpp` does to start the engine and drive its frames,
  plus WinMain's `-lobbyFrontend`/`-lobbyShell` path. The frame loop runs on a thread of its own in the engine's
  process.

**Textures.** Mali has ETC2 and ASTC, no DXT. The first builds decode DXT on the CPU into RGBA8, as WebGL does without
S3TC. That is up to 4 times the GPU memory of DXT5 and 8 times that of DXT1, on a device with 4 GB. After the first match
plays: transcode to ETC2 at load (an etcpak-like fast encoder with NEON), or keep a transcoded copy in the app's cache
after the first start. The choice follows the measured memory and load time.

**Audio.** The five calls of `WebAudio.cpp` (load PCM, load encoded, play, stop, set) get a mixer of our own on AAudio,
with `web_audio_ended` called back as the page does. WAV (PCM and IMA ADPCM) is decoded by the engine already. MP3 (the
music, some speech) is decoded by the NDK's `AMediaCodec` or by a single-file public-domain decoder (dr_mp3), whichever
proves simpler.

**Fonts.** The five calls of `gdi_web.cpp` (font create, destroy, metrics, text width, draw char) go through JNI to
`android.graphics` (Typeface, Paint, Canvas on an ALPHA_8 Bitmap): a system font for the font of the game, drawn glyph by
glyph, as the page's OffscreenCanvas does. Android's font fallback gives every script the lobby has.

**Threads.** The device's render thread runs on Android as in the browser (`dx8threaded.cpp`, 2715ed10c): the context of
EGL and the device of WebD3D8 are made on it, and the game's thread only queues calls (`COMMANDERS_RENDER_THREAD=0`
turns it off). RTS3DScene's pool for the hierarchies is not on yet.

**Exact math by the processor.** gamemath computes a square root in a loop and rounds a float to an integer in software
between `feholdexcept` and `feupdateenv`; on arm64 the engine takes `fsqrt` and `fcvtns` in their place (76064686c of the
macOS app, in the APK 0.5 as 7e160fedd), which give the same bits. `macos/tools/exact-math-test.c`, built with the NDK
against the app's `libgm.a`, ran on the emulator's arm64 (Android's translation of ARM on x86_64) on 17 Nov 2026: 0
differences in 30 million values of each of the four functions, as on an Apple Silicon Mac. Its gain on the tablet is not
measured yet. On the emulator (ARM translated, GL drawn in software), the site's benchmark at Low, two runs each of
4d8cb5502 and 7e160fedd: the engine thread's `drawables` went from 3.48 and 3.64 to 2.55 and 2.62 ms a frame and
`drawWorld` from 15.12 and 15.56 to 13.93 and 13.85, `logic` stayed at 13.1-13.5; the frame rate stayed at 8.4-8.9,
since the frame there waits about 70 ms on the software GL.

### The game files

- **Where.** The game lives in the app's own storage, `Context.getExternalFilesDir(null)/game`. The engine reads it with
  `fopen`. That folder needs no permission, `adb push` reaches it for tests, and it goes when the app is uninstalled.
  Android's shared storage may sit on FUSE, so its read speed is measured at the first start. If it costs, the game goes
  to `getFilesDir()` instead (internal, no FUSE).
- **Case.** The engine's paths are of Windows; `StdLocalFileSystem` already matches them without case, as on the Linux
  server.
- **How a player brings it in.** One zip of the game folder, never a folder: the system's picker of folders fails for
  players and refuses Download on Android 11+. The zip is read in place, as on iPhone and iPad,
  and never unpacked:
  - the lobby's button (`chooseGameFolder` of the bridge) opens the system's picker of one file (`ACTION_OPEN_DOCUMENT`,
    zip types, starting in Download); a zip opened with the app or shared to it (`ACTION_VIEW`, `ACTION_SEND`) serves too;
  - the app keeps the picker's permission (`takePersistableUriPermission`) and one descriptor of the zip
    (`GameZip.java`), opened again at each start; one that cannot be read any more is forgotten and asked for again;
  - `android/common/GameZip.cpp` reads the zip's central directory (ZIP64 too) and maps the files that the engine page
    gives the engine of a zip (the archives of Zero Hour's and Generals' folders, their cursors, water and scripts) to
    the game folder (`game/`, Generals in `game/ZH_Generals`); its entries must be stored (zip -0, 7-Zip's Store), as on
    iPhone, and a compressed zip gets that explained;
  - the shell finds the game through it (`fileExists`), the lobby's page reads map previews as slices of it, and the
    engine's process gets the descriptor over Binder: `StdLocalFileSystem` finds, lists and sizes the files of the zip,
    and `LocalFile` opens each as a stream of the C library over its slice (`funopen` with `pread`).

  Measured on the tablet (15 Nov 2026), the zip of the Steam folder (2.95 GB, stored) in Download against a file of the
  app's own storage, both through `pread`: random reads of 1 KiB 498 against 306 us, of 64 KiB 732 against 692 us, of
  1 MiB 5.3 against 3.1 ms, in order 438 against 427 MB/s. The engine's start: 4.1 s from the zip, 4.0 s from an
  unpacked copy (3.7 s from the zip at a cold start of the app).
- **The Community Patch, mods, user data.** `GameFiles.cpp` as on the desktop: patch archives by `/patch/index.json`,
  mods by their index, `Options.ini`, maps and replays in the user data folder. All of it lives in the app's storage.
- **The data checksum** comes in the engine's hello, as everywhere: B649B667 with the patch.

### The network

- **The tunnel.** GameTunnel stays in the shell: a UDP port on the loopback for the engine, a WebSocket to
  `/play/{match}?token=…`, and the direct way with its certificate pin first.
- **The WebSocket.** Android's framework has no WebSocket client. A small one of our own in Java does it: `SSLSocket`,
  the HTTP upgrade, RFC 6455 frames. The pin is checked right after the TLS handshake and before the request with the
  token goes out, as libsoup's `TLS_HANDSHAKED` check does on Linux. `PlatformAndroid.cpp` reaches it through JNI behind
  `shell::WebSocket`.
- **HTTP.** `HttpURLConnection` (system TLS) behind `shell::httpGet`, with the progress, the file, the headers, the cancel
  and the sink of its interface.
- **The engine** sends UDP to the loopback, as on the desktop. The watch relay is the shell's WatchRelay, over loopback
  HTTP.

### The bridge to the lobby

The desktop shell injects its bridge script before the page's own (`webview_init`); `engine.ts` reads
`window.commandersNative` once, when the module loads. Android's framework WebView can only inject a script at the start
of a page through androidx, and the app takes no libraries. So:

- The WebView has one harmless Java object, `CommandersAndroid`, through `addJavascriptInterface`:
  - `bridgeScript()` gives the text of Shell.cpp's bridge script (platform `android`) and of a small `__native` that
    speaks over a message port;
  - `ready()` asks the app for that port.
- **The lobby: one line in `index.html`.** An inline classic script at the top of `<head>`, which runs before any module:
  `if (window.CommandersAndroid) (0, eval)(CommandersAndroid.bridgeScript())`. The lobby sends no Content-Security-Policy
  today (only COOP and COEP, `Program.cs`); if it ever does, the line needs its hash.
- **The calls** go over a `WebMessagePort`. The app posts it with `WebView.postWebMessage(…, Uri.parse(<lobby origin>))`,
  which delivers it to the main frame of that origin only. Frames of other origins can read the script but never get the
  port.
- **Navigation** of the top frame is allowed for the lobby's origins only. Other links and new windows open in the
  system's browser. File and content access of the WebView are off.
- **Events** of the shell go back over the port, or through `evaluateJavascript`, which runs in the main frame only.
- **The game's files for the page** (`readGameFile`, the map previews from `MapsZH.big`) come from a virtual host that
  `shouldInterceptRequest` answers, as WebView2's virtual host does on Windows. It sends the CORS and
  `Cross-Origin-Resource-Policy` headers that the page's COEP needs.
- **The adapter.** `Shell.cpp` keeps its `webview::webview` calls (bind, resolve, eval, dispatch, init, navigate). An
  Android adapter with the same methods implements them over JNI. `runShell`'s blocking loop becomes an entry point that
  the Activity calls, since Android owns the loop.

### Building

- No Gradle. The APK is put together by the SDK's tools in a script (`android/build.sh`):
  - the NDK's CMake toolchain for `libcommanders.so` and `libshell.so`;
  - `javac` against `android.jar`, then `d8`;
  - `aapt2` for the manifest and the resources;
  - `zipalign` and `apksigner`.

  The Java code uses the framework only (no androidx, no Kotlin), so there is nothing to fetch at build time.
- **Where.** On build host, in a distrobox of its own, `commanders-android` (Debian 13, `openjdk-21-jdk-headless` from
  Debian), pinned with `run-slot.sh` at nice 19.
- **The SDK packages** come straight from Google's repository, as `android-setup2.sh` took the emulator: NDK, build-tools
  and the platform's `android.jar`. They go into `/srv/games/commanders/android/sdk`, checked by their SHA-1
  (`android/tools/setup-sdk.sh`).
- **Targets.** minSdk 26 (Android 8: AAudio, GLES 3.0 is everywhere by then); targetSdk the newest stable; arm64-v8a only.
- **Signing.** The release key, on build host only (`/srv/games/commanders/android/keys`), never in the repository
  (a decision). `DEBUGGABLE=1` packages a debuggable APK for tests with the same key.

### Updates

- **The engine.** The desktop shell downloads the engine of the site's build (`/engine/<commit>/windows/…` with
  `files.json`). The Android shell does the same with `/engine/<commit>/android/arm64-v8a/libcommanders.so`: it keeps it
  in the app's storage, read-only, and EngineService loads that file. The engine built into the APK serves when the
  site's commit is the APK's. So the APK is not reinstalled for engine changes, which come far more often than shell
  changes. A kit then also builds the Android engine.
- **The APK itself.** An APK of another version is installed through the system's installer (`PackageInstaller`, after
  the player allows installs from this app once). That comes after the first APK ships, with the coordinator's
  decisions on keys and hosting. Until then the gate's download link is the way.

### The lobby

- **The gate** (`android/apk-gate`). In an Android browser (`picksZip`'s detection in `GameFolder.tsx`), `GameGate.tsx`
  offers the APK download instead of the zip, with a line on how to install it. iPad, iPhone and the desktop browsers keep
  their gates.
- **In the app**, the lobby runs as in the desktop shells (`nativeShell`):
  - `platform: 'android'`;
  - the texts of the gate and the settings for bringing the game in on Android;
  - the download link of `nativeUpdate.ts` for Android;
  - the one line of `index.html`.
- These lobby changes ship together with the first APK that plays a match. The coordinator deploys them.

## Milestones

Each milestone ends with commits on these branches and a report to the coordinator. Status on 15 Nov 2026, engine
`feature/android-apk` 9e905c2d6, lobby `android/apk-gate` a37b0df: milestones 1–5 and 7 done, 6 played a match on prod,
8 in part (below).

1. **This plan.**
2. **The toolchain and a link.** The SDK packages and the distrobox are set up. `libcommanders.so` compiles and links for
   arm64, with stubs where the Android device is not written yet. Each shared-code change keeps the other builds
   compiling: the Linux server, the web build and Windows (`tools/build-all`).
3. **The engine starts on the tablet.** A test Activity runs the engine alone (no lobby), with the game pushed by adb:
   - it reads the game files;
   - it draws the shell map and the main menu through EGL/GLES3;
   - with the patch it logs the data checksum B649B667 and reaches ready.

   First on the emulator `tab37` as a smoke test (lavapipe), then on the tablet.
4. **A skirmish against a bot with touch.** The gestures and the touch keys drive the main menu, the skirmish setup and a
   game against the AI, with sound and fonts. First measurements: fps, load time, memory.
5. **The shell.**
   - The WebView with the lobby and the bridge.
   - EngineHost with the engine in its process and the Surface.
   - GameFiles: the patch.
   - The game import through the pickers.
   - The lobby's native gate and settings work in the app.
6. **Matches.** GameTunnel with the WebSocket and the pin, then a match on the tablet against a bot of our servers
   (staging, or a stand the coordinator names). Then WATCH. Done: a match on prod through the tunnel (orders 125–161 ms).
   WATCH not checked yet.
7. **The package and the gate.**
   - The debug-signed APK installs on the tablet and plays a match.
   - The lobby branch has the Android gate with the APK link.
   - Both go to the coordinator together, with what each needs tested.
8. **Speed.** ETC2 instead of RGBA8, the threads, the render scale. The fps of a match and its load time on the tablet
   against the browser's 24 fps. Done so far: the render thread; stream rings for the locks of dynamic buffers, uniform
   uploads of the changed lights only, the Mali's tile loads and stores at Present, half floats in the fragment shaders;
   the mixer in fixed point with the 80 loudest voices; render scale 0.75. The benchmark recording (4764 objects) went
   from 2.4 to 4.9–6.0 frames a second at Low, from ~1.5 to 2.9–3.3 at Very High.

   Measured on the tablet on 15 Nov 2026 (0380e9fae and after):
   - a match against a bot on prod (Alpine Assault, its start): about 40 frames a second, ~780 draws a frame, 20 ms of
     the render thread's work a frame, against the browser's 24;
   - the load of the benchmark, from the tap to the match: about 10 s (the engine 2.8 s, the map 3.7 s, the first
     snapshot 0.3 s, its 4764 objects shown 2.1 s later), then 1–2 slow frames a second for 10 s; a match of the lobby
     showed 11–21 s after its start (the engine's log says it in steps of 10 s);
   - in the benchmark's battle the engine's thread is busy all the time and the render thread 84% of it. The render
     thread's time goes to the uniforms of each draw (58%: the world and view 25%, the lights 15%, the ambient 9%), all
     in the Mali's driver. The engine thread's goes to the drawing of the scene (52%, the occluded objects into the
     stencil 15% of it): the engine's code of all platforms;
   - ETC2 is not worth it now: the textures take 58 MB of the GPU's memory at Very High (52 MB of 32 bits, from TGA; no
     DXT at all) and 28 MB at Low, of 335–359 MB in all (the engine's "Textures:" line every 10 s); the rest is buffers
     and the driver's. The engine's process had 1.36 GB (PSS) at Very High, with 595 MB of the tablet's 3.8 GB free.

## Risks

- **Client code that never ran as 64-bit.** Truncated pointers or `long` in a structure read from a file would show as
  crashes or garbage in the menus, the drawing, fonts or audio. Mitigation: sanitizer builds, the Linux server as proof
  for the shared parts, and fixes in shared code kept compiling for all targets.
- **Memory.** 4 GB, of which Android leaves an app about 1.5–2 GB. The engine (0.5–1 GB in the browser), RGBA8 textures
  and the WebView's renderer (200–300 MB) together may not fit. Mitigation: texture reduction by default on 4 GB devices,
  ETC2 soon after, and the WebView's renderer is idle during a match.
- **The Mali driver.** GLES3 there is not ANGLE. Shader compile times, precision (`mediump` defaults) and buffer
  streaming may behave unlike WebGL. Mitigation: the device's GLSL declares `highp` where WebGL's defaults did; GL errors
  are logged at first draws.
- **The Surface across processes.** A Surface that goes while the engine is in a long load cannot be released at once.
  The engine must survive a failing `eglSwapBuffers` and make the next surface when it comes. This is tested by sending
  the app to the background during a load and during a match.
- **The bridge without document-start injection.** It depends on one line in the lobby's `index.html` and on
  `WebMessagePort`. If a WebView build misbehaves, the fallback is `evaluateJavascript` at `onPageStarted` with the lobby
  waiting for the bridge.
- **Bringing the game in.** 2–3 GB through the pickers is slow on some devices and needs free space twice while a zip is
  extracted. It is copied once, and only what the engine reads.
- **Storage speed.** FUSE on shared storage may slow the engine's many small reads. The alternative is internal storage
  (above).
- **Android stops background work.** A match keeps its network only while the app shows. The tunnel lives in the
  shell's process, which goes to the background with the app. A match left in the background is like a lost connection
  (the server's wait and rejoin). A foreground service to keep a match alive is possible later, if players need it.
- **Heat.** A tablet throttles in long matches. The frame limit and the render scale are the levers.
- **Updates of the APK.** Each one needs the player's consent in the system's installer. Engine updates avoid it (above).
- **Licences.** The engine is GPL-3.0, as is the app. The game data stays the player's and is never in the APK, the kit or
  the site, as in the browser and desktop paths.

## Decided

- **The applicationId:** `net.commandersonline.app`.
- **The release key:** kept on build host only (above).
- **Where the APK is served:** `/download/android/CommandersOnline.apk`, with an `android` entry in
  `site/download/index.json`.
- **The lobby the tablet plays against:** prod.
- **The detail level:** the app keeps what the lobby sends (the account's settings); no Low default on Android.
- **The game import:** one zip, never a folder (above).
- **The version codes:** the site served 0.3 (versionCode 3) on 17 Nov 2026. The test APK with the modern renderer
  (`test/android-modern`, `0.4-test-modern`) took versionCode 4, so that it installs over 0.3 and keeps the game; the
  next APK on the site needs versionCode 5 or more. It is of 17 Nov 2026: 0.5,
  versionCode 5, from `feature/android-0.5` (the app with commanders/main 3acef3c1e, whose modern renderer went live
  as beta-v314), with the STOP of the benchmark's strip working in the app (the main gives each mouse message to
  `LobbyFrontend::handleWindowMessage` first, as the Windows engine's window procedure and the macOS app's main do).
