# Commanders Online as a native macOS app

Branch `exp/macos-native`, from `test/android-modern` (b59cb382c: the Android app's 64-bit engine merged with the modern
renderer at 47db86982). An experiment of 17 Nov 2026, a native version that draws through Metal, which builds on a Mac
only. It went to the site the same day as it was: "The app of the site" below, branch `macos/app`.

## The app of the site (17 Nov 2026)

The app goes
to the players signed ad hoc, with no Developer ID of Apple, and the site says how a Mac lets it open.

Branch `macos/app`: the engine of the live site (`commanders/main` 64c1df2be, v315) merged with `exp/macos-native`.
`commanders/main` itself is as it was. `exp/macos-native` stood on `test/android-modern`, so the commits of the
Android app are in the branch too. The merge was clean; the one thing it left is in its commit (e881f3502).

```
macos/tools/build-dawn.sh              # Dawn, once for each change of its build (the names of its sources)
macos/tools/package.sh v315            # build/macos-release/CommandersOnline-mac-v315-<commit>.zip, and -mac.zip
UPLOAD=1 macos/tools/package.sh v315   # the same, and to build host, where the kits take it
macos/tools/release-check.sh           # its checks, with nothing on the screen
```

**What a player gets.** `CommandersOnline-mac.zip`: `CommandersOnline.app` packed with `ditto`, which keeps its
signature. Apple Silicon, macOS 26 or newer (`LSMinimumSystemVersion`: an older system says so itself). It opens the
site's lobby, play.commanders-online.net, with no arguments in it.

**The first opening.** macOS does not open an app from the internet that Apple has not checked: "Apple could not
verify...". The owner of the Mac allows it once, in System Settings, Privacy & Security, at the bottom: Open Anyway
beside "Commanders Online" was blocked, then Open Anyway again, with the password of the Mac. The site says so
beside its download. A new version from the site is a new app to the system and asks the same once more.

**The game.** A Mac has no Zero Hour that the app could find (a game of Windows). The lobby's gate says so in the
shell's words and has its button (`chooseGameFolder` of the bridge, as in the apps for Windows and Linux), which
opens the system's panel. The player names:
- the folder of Zero Hour, copied from a computer that has the game, with Generals in its `ZH_Generals` (Steam) or
  in a folder `Command and Conquer Generals` beside it (the EA app); or
- a zip of that folder made without compression, as the lobby's gate asks of a phone (`zip -0 -r`, 7-Zip's Store),
  which the app reads in place as the app for Android does (`android/common/GameZip.cpp`, built into the shell and
  into the engine). The zip stays where the player keeps it.

The zip stands for one folder, `GameZip` in the shell's data (`macos/shell/GameZipMac.h`): the shell answers for its
files from the zip, the page gets the files of the map previews out of it, and the engine's process inherits a
descriptor of the zip and opens it as its game folder (`COMMANDERS_GAME_ZIP_FD`, `macos/device/MacMain.cpp`,
`MacGameZip.cpp`). What the game writes, its settings, is on the disk in that folder. The shell's core hears of a
folder only. What is no game is refused with its reason, which the gate shows: a file that is no zip, a zip without
the game, a compressed zip (with how to make one that is not), a folder without Zero Hour, a folder of Zero Hour
without Generals (the macOS engine has no registry to find Generals in: the shell hands it the folder).

A game in Documents, Desktop or Downloads: macOS asks its owner once whether the app may read that folder, for each
new version of the app ("The game files" below).

**No update of itself.** The shell always starts with `--no-update`: its update is for the files of the Windows and
Linux apps. It names to the lobby's page, as its version, the commit of the site's engine that it was built for
(`SHELL_COMMIT`; `package.sh` takes the newest commit of `commanders/main` that the branch holds). The page compares
that with the site's (`/download/index.json`, `version`) and shows its line "This app does not update itself:
download the new version" when they differ (the lobby's `nativeUpdate.ts`, with no change for macOS). The link of
that line opens in the system's browser, which downloads the file: the window keeps no files. Which file the line
offers a Mac is the lobby's part (`downloadUrl` gives the app for Windows to a platform it does not know; the
session of the site's downloads reads the `mac` entry of the index).

So a kit of a new engine needs the app built again for it, on a Mac, before the kit is made: else the site would
offer the app of before to players who were just told to replace it. The app says what it is in
`Contents/Resources/version.txt` (version, commit, site), and the kit's `make-kit.sh` refuses a kit whose engine is not
the app's: `make-apps.sh` beside it builds the app and the APK of a kit's engine, before each kit.

**In the kit** (`~/work/tools/buildhost/remote`, 065e9f4 and 674f47a): `make-kit.sh` takes
`/srv/games/commanders/mac-release/CommandersOnline-mac.zip` (or `MAC_APP`) into `site/download`, with the entry
`"mac": { file, size, sha256, minimumMacOS: "26.0", arch: "arm64" }` of `index.json` and the line `Mac app: sha256
...` of `VERSION.txt`, by which the deploy sends `site/download` when the app changed and the game's commit did not.

**What differs from the build of this worktree** (`macos/build.sh`): a build folder of its own
(`build/macos-release`); no `arguments.txt`; a shell without `--screenshot` and `--test-script`; the identifier
`net.commandersonline.app`; the icon of the lobby's apps; nothing of the Mac that built it (the source files by
their place in the tree, in Dawn too; no debug information; the build's folder of Dawn is no path of the engine).
`package.sh` refuses an app that still names a folder of the Mac, and a zip that does not give the same app back.

### Built and checked (17 Nov 2026)

Dawn again in 3.7 minutes, the engine and the app in 2.7, at the lowest priority with four jobs.

`CommandersOnline-mac-v315-d0086ad6.zip`: 8,353,447 bytes, sha256
`c808b8c01b77346477d10b4fb42e6062959d608976abb16d6905b8c085579b63`, the app of commit d0086ad6 for the site's engine
64c1df2b. On build host in `/srv/games/commanders/mac-release`, under that name and as `CommandersOnline-mac.zip`,
the same bytes. In the app: the shell 1.1 MB, the engine 13.8 MB, Dawn 10.2 MB, the icon, `version.txt`.

Checked, with nothing on the screen (`macos/tools/release-check.sh`, the lobby's page of staging; the app out of its
zip with a shell that has the hooks, and for the last point the app as it is):

- no game: the lobby's gate hears "... was not found. Choose its folder (with ZH_Generals), or a zip of that folder
  made without compression, as for a phone: zip -0 -r ZeroHour.zip <the folder>";
- five choices that are no game are refused, each with its reason: a file that is no zip, a zip without Zero Hour, a
  compressed zip, a folder without Zero Hour, a folder of Zero Hour without Generals;
- the player's zip of the game (2.59 GB, `zip -0 -r` of the tester's folder): the engine starts on it, "The game is
  read from the player's zip in place", and is ready with the data B649B667 and protocol 17; the page gets
  `MapsZH.big` (39.7 MB) and Generals' `INI.big` out of the zip, whole and a part of each, the same bytes as the
  files of the folder (SHA-256);
- the next start has the zip of before: ready with the same data, nothing chosen;
- the folder of the game: ready, with the same data as on the zip;
- the app names `64c1df2b` to the lobby, platform `macos`, bridge 3, no update; staging's version was the same that
  day, and the lobby showed no line;
- the same app with a shell that names another version (`0123abcd`) gets the lobby's line, "This app does not update
  itself: download the new version", with its button. The button's link was the app for Windows
  (`/download/CommandersOnline.exe`): the lobby's choice of the file does not know macOS yet;
- the app as it is in its zip: its signature whole, the site's lobby (play.commanders-online.net), "does not update
  itself", the engine up 1.4 s after the shell's start on a game folder given on the command line, data B649B667.

And outside that script: the app out of its zip in a folder outside `~/Documents`, started directly, hidden, under a
sandbox that refuses and reports every read and write under `~/Documents`: the lobby, the patch, the engine up and
20 s of its frames, and nothing refused ("The game files" below).

`spctl` rejects the app, as it does any app without a Developer ID: that is the question a Mac asks its owner.

Not checked: everything a person sees and does. The first opening of a downloaded app and its question in System
Settings; the panel of the system for the folder or the zip; a match against a game server (the sign-in, a room, the
tunnel through the lobby); the lobby's line about another version, seen in the window, and its link in the browser;
a game folder in Documents, Desktop or Downloads and the system's question about it; another Mac than the tester's.

## What it is

The engine as a native arm64 program of macOS that draws through Metal:

- the game's code is the Android app's build of it (`android/CMakeLists.txt`): 64 bits, the Windows headers of
  `web/compat`, the wide strings of 16 bits, the engine's own main, fonts, sound and input in place of Windows';
- the Direct3D 8 device is the engine's own, `web/device`, on its WebGPU half, as the Windows engine has it since step (f)
  of `docs/modern-render/PLAN.md`, with every part of the modern renderer (instancing, skins and shadow volumes in the
  vertex shader, the sprites, the pass on the pool's threads);
- WebGPU is Dawn (`chromium/8166`, 922930e3, the commit of the Windows engine's library), built for macOS arm64 with its
  Metal backend as one library, `libwebgpu_dawn.dylib`.

```
 CommandersOnline.app
   Contents/MacOS/CommandersOnline          the shell: the site's lobby in a WKWebView, which starts the engine
   Contents/MacOS/CommandersEngine          the engine and the game's window (a program of its own)
   Contents/Frameworks/libwebgpu_dawn.dylib Dawn: WebGPU on Metal
   Contents/Resources/arguments.txt         the arguments of an app opened from the Finder, one a line

 the engine's process:
 main thread      AppKit: NSApplication, the window, its view with a CAMetalLayer, the mouse and the keys
 engine thread    the game (16 MB of stack, as the game's main thread on Windows): logic, the client, the device's calls
 render thread    dx8threaded.cpp: the queued calls of the device, the present
 pool threads     the game's pool: hierarchies, the pass over the visible objects, shadows
 audio thread     CoreAudio's, which asks the mixer for the next samples
```

## The parts

Two sides, compiled apart (`macos/CMakeLists.txt`), with `macos/platform/MacPlatform.h` between them in plain C++:

- **`macos/device`, the engine's side**, with the engine's headers of Windows and its `wchar_t` of two bytes:
  - `MacMain.cpp`: the program's `main` and the engine's (what `AndroidMain.cpp` is to the Android app): the arguments,
    the registry as an install of Zero Hour leaves it, the engine's start, the resolution, the loop of
    `GameEngine::execute` with the window's input between the frames, a crash's stack in the output;
  - `MacLibrary.cpp`: what the page gives the engine in the browser that the app has no use for (the cursor of
    Direct3D, the cursor of a pad).
- **`macos/platform`, the system's side**, against Apple's headers:
  - `MacWindow.mm`: the app, its menu and its window; the view with the `CAMetalLayer`; the mouse as the messages of
    Windows and the keys as the scan codes of DirectInput, as the page and the Android app send them to
    `web/device/WebInput.cpp`; the engine's thread;
  - `MacDevice.mm`: what `web/device/native/NativeDevice.cpp` is to the Windows engine: the adapter and the device of
    WebGPU on Metal, the surface of the layer, the present, the clock, the picture of a frame as a PNG;
  - `MacFonts.mm`: the five font calls of `web/compat/gdi_web.cpp` on CoreText (the Android app has them on
    `android.graphics`);
  - `MacAudio.cpp`: the five sound calls of `web/device/WebAudio.cpp`: the Android app's mixer on CoreAudio's default
    output, MP3 decoded by AudioToolbox;
  - `MacCursor.mm`: the game's cursors, the animated cursors of Windows of `Data/Cursors` (`.ani`), as cursors of
    AppKit over the game's view, frame by frame at the pace of the file, as the page shows them (`main.js`).
- `macos/compat`: what macOS adds to the Windows headers of `web/compat` (`windows.h`, a copy of the Android app's;
  `malloc.h`).
- **`macos/shell`, the shell** (a program of its own, `CommandersOnline`, with the system's `wchar_t`): the shell of
  `native/shell` as it is (`Shell.cpp`, `EngineHost.cpp`, `GameFiles.cpp`, `GameTunnel.cpp`, `WatchRelay.cpp`,
  `SelfUpdate.cpp`), with macOS in place of its Windows and Linux parts, as `android/shell` has Android:
  - `WebViewMac.mm` and `include/webview/webview.h`: what the shell uses of webview/webview, over a WKWebView of the
    app's own making;
  - `PlatformMac.mm`: `Platform.h` for macOS: files and the log with POSIX, SHA-256 by CommonCrypto, HTTP and the
    tunnel's WebSocket by NSURLSession, the engine as a child process;
  - `WindowMac.mm`: `NativeWindow` for macOS, and the program's main.
- `macos/tools`: `build-dawn.sh` (Dawn and its probe), `bench.sh` (the melee benchmark, headless),
  `app-lobby.sh` (which lobby and which game folder the app opens with), `app-benchmark.sh` (an app of the engine
  alone that plays the benchmark in a window, for a person), `shell-check.sh` (the shell's platform and the pin of the
  direct way, on the loopback), `exact-math-test.c`.

### How the device runs

- **Made as in the browser and the Android app**: the device of `web/device` is the engine's Direct3D 8
  (`Direct3DCreate8` through the `LoadLibrary` of `web/compat`). There is no `d3d8.dll` to fall back to.
- **Under the render thread as the Windows engine has it** (`DX8T_OWN_DEVICE` of `dx8threaded.cpp`): the device is made
  on the engine's thread, the queued calls run on the render thread, and a call that the engine waits for runs on the
  engine's thread once the render thread has made every call before it. `COMMANDERS_RENDER_THREAD=0` keeps all of it on
  the engine's thread.
- **The threads** of the engine and of the device are pthreads with stacks of their own size (a thread of macOS has
  512 KB unless told) at the priority of what the player looks at (`QOS_CLASS_USER_INTERACTIVE`), which keeps them on
  the fast cores of Apple's processors.
- **Objective-C's pools.** Metal hands out autoreleased objects, and neither the engine's thread nor the render thread
  has a run loop to drain them: each drains a pool of its own at the end of each of its frames
  (`MacDevice_endFrame`).
- **The picture and the window.** The back buffer has the game's resolution; the surface of the layer has it too, and
  the layer shows it as large as the view allows in its proportions. The mouse comes in the pixels of the game's
  picture. The engine draws as fast as it can and never waits for the window: a thread takes the layer's next
  texture ahead, a frame whose texture is ready goes to the window with the display's next frame, and the frames
  between are drawn and not shown (`COMMANDERS_GPU_VSYNC=1`: the engine waits for the texture and draws the display's
  frames, no more; see "Frames in a window on the screen" below). A window that showed and is not on the screen now
  (the lobby has it, another window covers it, it is in the Dock) gets no texture from its layer: its frames stay in
  the back buffer, 30 a second at most.
- **Headless** (`--headless`): no app, no window, no surface and no sound of the system. The frames end in the back
  buffer of the device, and `COMMANDERS_SNAPSHOT_SECONDS` reads some back (`snapshot-<seconds>.png`). So that the
  engine cannot run ahead of the GPU there, it waits at each frame's end while more than two frames are still with the
  GPU, as the few textures of a window's surface would make it. The sounds go on by the clock of the frames and are
  heard by nobody.
- **A hidden window** (`--window-hidden`): the app and its window are made, the window is never shown, the app has no
  icon in the Dock and no sound. The surface of the layer and its presents run as in the window a player sees. For an
  automated check of that path, which must show nothing on the screen of the person at the Mac.
- **The end.** The process ends without the destructors of its static objects: every `new` and `delete` of the
  program goes through the engine's memory manager (the system's libraries' too, since the engine replaces the global
  operators), which is gone with the engine.

## The shell: the lobby, and a match

The lobby is the site itself in a WKWebView, with `window.commandersNative` as in the desktop apps (bridge 3, platform
`macos`). The page asks for the engine, the shell finds the game, brings the Community Patch of the site and starts the
engine, the page starts matches with the lobby's tickets, and the game goes through the lobby's tunnel: all of it is
the shell of `native/shell`, unchanged but for the names of the platform.

- **The engine is the app's own**, `CommandersEngine` beside the shell (the shell's `--engine`): the site's builds of
  the engine are for Windows. So the app plays with the engine it was built with, whatever build the site has; its
  protocol (17) must be the servers'.
- **Two processes, as on the desktop**: the engine cannot start twice in one process, and the shell starts it again
  for another game or another rate of the logic. The engine ends with the shell (it watches for the end of the process
  that started it).
- **One window to the player, two to the system.** macOS lets no window of one process live inside a window of
  another, as the game's does on Windows. So the game's window is a window without borders of the engine's process
  that lies exactly over the lobby's page:
  - the shell tells the engine where its page is on the screen (`EngineHost::placeEngine`, in pixels from the corner
    of the first screen) at the engine's start and whenever its window moves, changes its size or its screen, or goes
    into the Dock (no place then, which hides the game); the engine's resolution follows the size
    (`LobbyFrontend::followPlace`);
  - `LobbyFrontend` shows the game's window while its match shows and hides it in the lobby, as under the other
    shells; its calls of Windows on the game's window (`ShowWindow`, `SetForegroundWindow`, `SetWindowPos`,
    `AllowSetForegroundWindow`) go to the app's window on macOS (`macos/compat/windows.h`);
  - the game's window keeps the place right above the shell's among all the windows of the screen, whichever app is
    in front (`keepAboveShell`: it asks the system for the shell's window and orders itself above it), as a window
    inside the shell's would be;
  - the front: macOS lets an app come to the front only when the app in front lets it. The shell yields to the engine
    when a match starts and shows (`allowForeground`, `place`), the engine to the shell when it hides its window.
    When the player takes the shell's window by its title during a match, the keys go back to the game once the
    mouse's button is up. Should the system refuse the game the front, the pointer still moves in the game (its view
    follows the pointer in any state of the app) and the first click there brings the keys.
  - The engine tells the shell of its window in its hello as the engine under Wine tells of its window of X11
    (`-parentWindow mac`); the number is the engine's process.
- **The page's calls** are those of upstream webview (`window.__native(...)` returns a promise), over a script message
  handler that answers the top document only; the shell answers the pages of the lobby's origins only, as everywhere.
  Links to other sites open in the system's browser.
- **The game's files for the page** (the previews of the maps) have an address of their own, `commanders-game://`, as
  in the Linux shell, answered from the game folder with parts of a file (`Range`). WebKit refuses a page over https a
  fetch from an address that it does not take for a safe one ("Load failed"), and its public headers have no way to
  say that an address of the app's own is safe. The shell says it with WebKit's own call of the process pool
  (`_registerURLSchemeAsSecure:`), when the system has it; without it the page gets no file of the game and the lobby
  shows no previews, and nothing else changes. A test build may do so; a build for Apple's store may not.
- **The app's data**: `~/Library/Application Support/CommandersOnline` (the shell's log `shell.log`, the engine's
  output `engine-out.log`, the patch, the tickets); the game's settings in `<game>/CommandersOnlineData`; the page's
  own (the sign-in) in WebKit's store of the app.
- **No update of itself**: the app has no commit of the site, so the shell never looks for a new version and the lobby
  shows no line about one.
- **A check without a window** (`--hidden` of the shell, with `--engine-args --window-hidden`): the shell's window is
  made and never shown, the app has no icon in the Dock, and the page keeps nothing (no sign-in stays). With the
  suite's `--test-script`.

## What the shared code got

Small, and each compiles as before for every other target:

- `RTS_MACOS` beside `RTS_ANDROID` where the engine takes the app's way and not Windows' (the keyboard and the mouse
  of the device layer, no web browser of the shell, the folders of the user data, the memory of the machine, the reset
  of the device, the buffers of the shadow volumes, LobbyFrontend without the pictures of Windows). Not where Android's
  way is the tablet's alone: the zip of the game read in place, the lobby's chat line in place of the game's.
- `dx8threaded.cpp`: `DX8T_OWN_DEVICE` (the Windows engine with `RTS_NATIVE_WEBGPU`, and macOS); the render thread as
  a pthread on macOS.
- `web/device/WebGpuDevice.cpp`: a present without a surface (the headless run).
- `native/shell`: the platform's name `macos` and what draws there (`metal`) in `Shell.cpp`; `MSG_NOSIGNAL` for a
  system without it in `Net.h`.
- `LobbyFrontend.cpp`: `-parentWindow mac`, a window that the shell places on the screen, as `x11`.
- Fixes that macOS showed and that are right everywhere:
  - `Compression/EAC/gimex.h` took every Apple system for a big-endian one (the PowerPC Macs of 2003) and read the
    numbers of a compressed file in the wrong byte order on Apple Silicon;
  - `Utility/endian_compat.h` named types of a header it did not include on Apple systems;
  - `Utility/time_compat.h` (`CLOCK_BOOTTIME`) and `thread_compat.h` (a thread's id as a number) for macOS;
  - `web/compat/wchar16.cpp`: macOS has an `iswspace` of its own that does not depend on the size of `wchar_t`.
- **arm64's own instructions for the square roots and for a float to the nearest integer** (`wwmath.h`), where
  gamemath has software: a sixth of the engine's thread on the M5. For the Android app too. Checked bit for bit
  against gamemath (`macos/tools/exact-math-test.c`).

## Building

On the Mac only (a macOS app needs Apple's SDK), at the lowest priority with four jobs, since that Mac is in
use meanwhile. Everything else of the project still builds on build host.

```
macos/tools/build-dawn.sh fetch     # once: Dawn into ~/work/toolchain/dawn, built, and its probe run
macos/build.sh                      # build/macos/CommandersOnline.app: the shell, the engine, Dawn
macos/tools/app-lobby.sh staging    # what the app opens with: prod, staging or an address; the game folder
macos/tools/shell-check.sh          # the shell's platform, on the loopback
macos/tools/match-check.sh          # a match's way through the app, to a stand-in of the tunnel on the loopback
```

- Tools: Xcode's clang, and CMake and Ninja of `~/work/toolchain`.
- The dependencies of the game's build (`DEPS_DIR`) are those the kit's build fetched; the shell's
  nlohmann/json 3.11.3 is in `~/work/toolchain/shell-third-party` (copied from the kit's builds on build host).
- The deployment target is macOS 26: the engine parses numbers with `std::from_chars`, which Apple's C++ library has
  for floats from that version on. Dawn is built for macOS 13.
- The app is signed ad hoc: no certificate of Apple, so a Mac that got it from the internet asks its owner before
  it opens ("The app of the site").

## The game files

The engine reads a folder of Zero Hour (`--zh`), with Generals in its `ZH_Generals` (or `--generals`), as the Android
app's layout. On the Mac: `~/Games/zh-mac/zh`, APFS clones of the archives the Mac already had (the same
files as build host's `ZH_DIR`, by their MD5), with the Community Patch of the kit v310 in `patch` and the benchmark's
recording in `bench`. Nothing of the game is in the repository or in the app.

Not under `~/Documents`: macOS asks its owner whether an app may read
that folder, once for each build of an app signed ad hoc, and the engine waits in `open` until he answers. The game
was in `~/work/game/zh-mac` until 17 Nov and moved on his word; no link under `~/Documents` leads to it, since a
read through one would ask the same. The game's settings are in the game's folder (`zh/CommandersOnlineData`), the
shell's data in `~/Library/Application Support/CommandersOnline`: with the game where it is, the app reads nothing
under `~/Documents` but its own bundle.

A tester's own start after the move asked nothing (17 Nov 14:18, through LaunchServices; the app was signed
anew when its arguments changed, so it was a new app to the system). In the system's log `tccd` has no request for
the Documents folder for the app in the whole of that run, 14:18 to 16:30: the shell, the lobby's page, three starts
of the engine, two runs of the benchmark. It has WebKit's questions about the state of the microphone and the
camera, which show nothing on the screen. The two processes held no file under `~/Documents` but the bundle's
(`lsof`), and 57 files of the game in `~/Games/zh-mac`.

The same with the app of the site (17 Nov 19:10): out of its zip in a folder outside `~/Documents`, its program
started directly, hidden, under a sandbox that refuses every read and write under `~/Documents` and reports each to
the system's log. The shell with the site's lobby, the patch, the engine up on `~/Games/zh-mac/zh` and 20 s of its
frames: nothing refused. (The one line of that minute that names the app is the system's own GamePolicyAgent, which
was refused an attribute of the app's folder by its own sandbox.) The app of the test build with a match's way and
the benchmark app's engine were not run under it.

## Status, 17 Nov 2026

**Stage 1, the benchmark on Metal: done.** Stage 2, the shell with the site's lobby: built, and checked as far as a
check without a window and without an account of a lobby goes (below).

- `build/macos/CommandersBenchmark.app`, which `macos/tools/app-benchmark.sh` makes of the engine alone: opened from
  the Finder, it plays the melee benchmark in its window, with sound. Started as the Finder starts it with a hidden
  window, for the first 6 s of the recording: it runs, writes its result and closes.
- The engine starts with the data
  checksum of every other client, B649B667 with the Community Patch, and plays `bench-gfx-p17-v2` through Metal with
  every part of the modern renderer: 2,850–2,990 draws a frame, which the render thread makes in 1.7–2.3 ms.
- The frames read back from the device show the whole scene: the terrain, the units, the shadow volumes, the
  particles, the interface with CoreText's fonts, the engine's counters of frames.
- Checked without anything on the screen: headless (no surface), and with a hidden window (the layer's surface and its
  presents), started as a program and through LaunchServices (`open`), which reads the bundle's `arguments.txt`.
- **Not checked, because it needs a window on the screen:** the window as a person sees it, the mouse, the
  keys, the cursors, the sound heard, a window that changes its size, the full screen.

### The numbers

`macos/tools/bench.sh <label>`: headless, 1920×1080, Very High, the first 13 s of the recording, as
`bench-native.sh` measures the Windows engine. All while the Mac was in use.

On its charger (17 Nov, the engine of 873abe294; the tester's browser at 9% of a core and the window server at 39%
just before):

| run | fps | 1% low |
|---|---|---|
| modern, two runs back to back | 108.4, 108.9 | 73.3, 76.1 |
| classic (`MODERN=0`: every draw as Direct3D 8 makes it) | 69.1 | 51.4 |
| modern, the whole recording (118 s, `BENCH_SECONDS=0`) | 125.9 | 74.9 (0.1% low: 46.8) |

On battery, earlier the same day, under more of the tester's load:

| run | fps | 1% low | the engine's thread a frame |
|---|---|---|---|
| the first run ever (the pipelines compiled; later runs take them from Metal's cache) | 22.7 | 8.3 | 44.0 ms |
| five runs back to back, before the arm64 square roots | 41.2, 33.8, 30.5, 28.8, 23.3 | 29.6, 24.6, 19.4, 16.0, 12.1 | 24.3 … 43 ms |
| one run over 27 s of the recording instead of 10 (quieter moment) | 54.8 | 38.2 | 18.2 ms |
| with the arm64 square roots, the tester's browser at 100% of a core and the window server at 50%: modern | 23.0 | 12.5 | 43.4 ms |
| the same minute, classic (`MODERN=0`: every draw as Direct3D 8 makes it, 18,489 a frame) | 15.5 | 7.4 | 64.2 ms |

- The frame waits for the engine's thread (97% busy; the render thread 20%, the three pool threads 6–8% each), as on
  every other platform. Its speed on this Mac goes with what else runs there and with its heat: the Mac has
  no fan, and five runs in a row fell from 41 to 23 fps. The tester's browser and the window server took one to one
  and a half of the four fast cores during these runs.
- So the runs on battery say that it runs, not what the Mac can do; those on the charger are the Mac's numbers. What
  of the three made the difference (the tester's load, the heat, the battery) was not measured apart; the system's
  low power mode was off for both.
- For scale, the same recording and settings elsewhere (`docs/modern-render/PLAN.md`): the Windows engine on its own
  device over Dawn's Vulkan, the test GPU: 98 fps on the PC's fast cores, 55 on its efficiency cores; the page 41–43.

### Found on the way

- The profile of the engine's thread on arm64 (`sample`, 6 s of the melee): gamemath's square roots 11% and its
  `lrintf` through the floating point environment 5%, both software where x86 has instructions. Fixed for arm64 in
  `wwmath.h` (the Android app builds from the same code and gets it with this branch).
- Left as it is: gamemath's `atanf`, `atan2f` and `sinf` (2.5% together), software on every platform.
- **A start through LaunchServices is not a check without a window.** The game is under `~/Documents`, and macOS
  asks its owner whether an app may read that folder: once for each build, since an app signed ad hoc is known to the
  system by the hash of its code, and a new build is a new app to it. A start with `open`, even hidden (`-g -j`) and
  of a copy of the app, brought that question onto the screen: eight times on 17 Nov from this session's
  checks (04:58, 05:44, 05:59 twice, 06:28, 06:38, 07:10, 07:13; `tccd` in the system's log), each time the engine
  waiting in `open` of the game's folder until he answered; the last two he did not answer, and the shell ended the
  engine after 180 s ("the engine did not come up"). The checks start the app's program itself from now on, which the
  system counts to the terminal's app. A tester's own starts asked once for each build (06:07, 06:50), until
  the game moved out of `~/Documents` ("The game files" above): the start at 14:18, after the move, asked nothing.
- **The allocator's locks before main.** The engine's `operator new` and `delete` are the global ones, so on macOS
  the system's libraries allocate through the engine's allocator too, from threads of their own, as soon as the app
  starts; its locks were set at the engine's start, after AppKit's. One start of the engine hung there (a sample:
  the main thread in `NSApplication`'s init waiting for a lock of the system, a worker thread of LaunchServices
  turning forever in a destructor): two threads in the allocator's lists at once. The locks are set before `main`
  now (`AllocatorLocks`, MacMain.cpp).
- A thread of macOS has a stack of 512 KB unless told. The engine's and the render thread have their own sizes; the
  three threads of the game's pool (`NetAuthority::WorkerPool`, `std::thread`) have 512 KB, half of what they have on
  Windows and Android. No overflow seen in the benchmark.
- The engine's threads ask for the priority of what the player looks at; the system gave them the default one (31)
  in these runs, where the app was never the one in front. Not measured in a window in front.

## Stage 2: the shell with the lobby

`build/macos/CommandersOnline.app`, 26 MB. `macos/tools/app-lobby.sh [prod | staging | <address>]` says which lobby it
opens with and where the game is; then the app is opened as any other.

### Checked, with nothing on the screen (17 Nov 2026)

The shell with `--hidden`, the engine with `--window-hidden`, against the lobby of staging, the shell's data and the
game's settings in folders of the check:

- The lobby's page loads in the WKWebView and finds the bridge (3, `macos`). It asks for the engine; the shell finds
  the game, brings the Community Patch of staging (12 archives and a cursor, 78 MB in 3 s) and starts the engine; the
  engine says its hello over the loopback: data B649B667, protocol 17, 30 steps of the logic a second. 3.5 s from the
  start of the shell to an engine that is ready, with the patch to download.
  The same against the site's own lobby, once (the page, the patch of the site, an engine that is ready with the
  same data and protocol); nothing was sent to either lobby but the requests for their pages and files.
- The engine tells of its window, the shell places it (`the game's place: 190,146 2560x1600`), the engine's
  resolution follows (2560×1600, the page's 1280×800 points on a screen of two pixels a point).
- **The site's benchmark through the bridge** (`commandersNative.runBenchmark`, as the lobby's settings run it): the
  shell downloads the recording, the engine plays it as a match of the shell's, shows its window for it and hides it
  after (LobbyFrontend's calls, in the engine's log), and the result comes back to the page: **102.5 fps, 1% low
  46.4** over the whole recording (118 s) at Low, 2560×1600, through the window's surface, the Mac on its charger.
  The frames ran into 120 a second in the quieter two thirds of the recording: the pace at which a layer that
  presents at once gets its textures back (below). At Very High, later the same day: 102.9 fps (1% low 51.6), and
  115.0 (1% low 71.1) with the app started as the Finder starts it.
- **Input** (`COMMANDERS_TEST_INPUT`, `COMMANDERS_INPUT_LOG`): events sent to the game's window as the system sends
  them reach the game as the page's do: the pointer in the pixels of the game's picture (the middle of the view is
  1280, 800 of 2560×1600), the buttons with their messages and the double click, and Esc, which stopped the benchmark
  in the game: the shell heard it and the page got "stopped in the game before its end".
- **The game's files for the page** (`commandersNative.readGameFile`, which the lobby's previews of the maps use):
  `MapsZH.big` of Zero Hour comes whole (39,749,312 bytes in 78 ms), `generals/INI.big` of Generals too (7,607,479
  bytes), a file that is not there gives nothing.
- **A match's way, without a game server** (`macos/tools/match-check.sh`): the page starts a match with a made-up
  ticket of the tunnel, as the lobby does with its own; the shell writes the config and opens the tunnel, whose other
  end is a stand-in on the loopback in place of the lobby (`--tunnel-origin`); the engine takes the options, loads
  Tournament Tundra as its player (1.2 s) and says hello to the server from a UDP port of its own: the hellos (20
  bytes, `G S 17 1 …`) reach the stand-in through the shell's tunnel and its WebSocket; the stand-in's answer, the
  server's reject of an unknown token, goes back the other way and the engine says "the server rejected the
  connection, reason 1"; the match ends, the page hears `matchended`, the tunnel closes, the app ends when the page
  says so. So the datagrams go both ways on macOS; what a server that welcomes sends after is not in the check.
- The engine ends with the shell (no process left after each run).
- `macos/tools/shell-check.sh`, on the loopback: SHA-256 and the piece hashes of files, downloads into a file with
  their progress, a file that is not there, a download given up; the WebSocket against an echo server, messages of
  1 byte to 1 MiB there and back; the pin of the direct way with the test of the Windows and Linux shells
  (`native/buildhost/test/pin-test.cpp`): no pin and a wrong pin refused before the request goes out, the right pin
  connects, both again after it, and the server saw the token exactly twice. The check found two faults of the first
  version of the WebSocket (a block that kept a reference of C++ to a variable of its caller), fixed.

### Frames in a window on the screen (17 Nov 2026)

The tester ran the lobby's benchmark twice in the app (Very High; the window at 2940×1662 and at 2560×1600) and
closed it both times before its end: 70.5 then 42.6 frames a second in the 10 s windows of the first run, 36 a second
at the recording's frame 299 and 88 at frame 599. The browser on the same Mac holds the display's 60 (1% low 56.5).
What the measurements say, each with nothing on the screen:

| what | frames a second | the GPU a frame | the engine's thread waits for the render thread |
|---|---|---|---|
| headless, 1920×1080, first 13 s | 106.2 | 4.81 ms | 0.03 ms a frame |
| headless, 2940×1662, first 13 s | 106.6 | 5.30 ms | 0.03 ms |
| a window never shown, 2940×1662, first 13 s | 97.4 | 4.85 ms | 0.18 ms |
| the app, hidden, whole recording at 2560×1600 | 102.9; at frame 299: 101, at 599: 130 | 4.3–5.7 ms | 0.22 ms |
| the same, started as the Finder starts it | 115.0; at frame 299: 111, at 599: 104 | 3.8–5.2 ms | |
| the tester's runs on the screen | 36 at frame 299, 88 at 599 | not measured then | 5.42 and 2.82 ms over all frames |

- **Not the pixels, not the GPU.** The GPU takes 5 ms for a frame at either size (its timestamps around each pass, now
  a line of the engine's log, `GPU:`). The browser's card says 11.93 ms for its frames; a GPU with time to spare runs
  slower, so the two numbers do not compare.
- **Not the engine.** Its thread and the GPU make 100 frames a second and more of the same part of the recording in
  every run without a window on the screen, through the shell too, however the app is started.
- **Not the lobby's page under the game.** WebKit's process of the page took 0.8% and 4.2% of a core during the two
  runs (the system's log); the shell runs one script a second in it (the run's progress), and nothing of the page
  moves meanwhile.
- **Not the heat.** The system's thermal pressure was at its lowest level from 06:06 to 06:16, the runs were at
  06:08 and 06:09 (`thermalmonitord` in the system's log). What heat costs, for scale: at level 2 the engine's thread
  works 12.3 ms a frame where it works 9.4 ms, and the same run gives 72.7 fps for 97.4.
- **The render thread stood waiting.** In the tester's runs the engine's thread waited 5.42 and 2.82 ms a frame for
  the render thread, over all frames of the run. The frames of the lobby (10 a second) wait for nothing, so in the
  first run the benchmark's frames waited about 7 ms each (the second run is too short to split), where a window that
  never showed makes them wait 0.2 ms. The render thread's own work was 1.3 to 1.8 ms a frame in every run, on the
  screen or not. Besides the GPU, what the render thread can wait for is the layer's next texture: the present itself
  takes 0.01 ms.
- **The layer's textures come back at a pace that is not the game's.** A layer has three; the device takes the next
  one when one is free, and with presents at once nothing else holds the frames. Without a window on the screen that
  pace is 120 a second with three textures (`Surface: 6 ms a frame waiting for its texture` in the quiet parts of the
  recording) and 103 to 106 with two (`COMMANDERS_GPU_DRAWABLES=2`).
- **So, on the screen** (concluded from the above, not measured there: the tester's runs had no `Surface:` line yet):
  the window server takes each frame into its own picture of the screen, on the same GPU that the game keeps busy
  with frames beyond the display's, and hands the textures back as it gets on; in the heavy part of the recording
  the frames fell to 36–43 a second, under the display's 60, while the engine and the GPU had time left.

**The first change (c41766b87):** the presents go with the display, as the browser's (`displaySyncEnabled` of the
layer, Dawn's Fifo), and the render thread waits for the layer's texture, so the game draws the frames the display
shows and no more: 60 a second on this Mac. With it:
- a window that showed and is not on the screen gets no texture (a frame presented with the display would wait there
  for a frame of the display that never comes, and the next texture a second), and draws 30 frames a second at most;
  checked with `COMMANDERS_TEST_OFFSCREEN=8,12` on a window never shown: the frames go on, the snapshots too, and the
  presents come back after;
- the engine's log says every 10 s what a frame took: `GPU:` (its timestamps), `Engine:` (what its thread worked, not
  what it waited), `Surface:` (the wait for the layer's texture, and the present).

**On the screen, the tester's run with the change** (06:50, the window at 2940×1662, Very High, closed 11 s after the
game's window showed, so the first 10 s of the recording, its heaviest): the display's 60 frames a second. 651 frames
in the 10 s that began a second before the window showed, 140 in the last 2.3 s; the recording's first 300 frames at
77 a second by the client's count, where the run with presents at once had 36. In those 10 s the render thread waited
12.0 ms a frame for its texture (the display's pace), the engine's thread worked 10.3 ms a frame of the 16.7, and the
GPU took 11.55 ms a frame, as the browser's card says of its own (11.93): a GPU with time to spare runs slower.

**So no lock at 60** (the native apps for Windows and Linux have none, and the engine has time
for 100 frames a second here). **The second change:** the engine draws as fast as it can again, and the render thread
never waits for the window:
- a thread of the window (`texturesAhead`, MacWindow.mm) takes the layer's next texture ahead, and waits for the
  window server there;
- at the end of a frame the device asks the layer for a texture as before (Dawn, `nextDrawable`): the layer gives the
  one taken ahead, or none, and then the frame stays in the back buffer and is not shown (the device takes "no
  texture" as it took a window whose size changed);
- the frames that are shown go with the display's, as in the first change, so the window server gets one frame for
  each of the display's and no flood of them; the layer has two textures in this mode, so that the frame the display
  shows is the newest one, not one that waited behind another;
- so that the engine does not run ahead of the GPU, it waits at a frame's end while more than two frames are still
  with the GPU, as headless;
- `COMMANDERS_GPU_VSYNC=1` is the first change again (the engine at the display's pace, three textures), for a Mac
  that should stay cool; `COMMANDERS_GPU_DISPLAY_SYNC=0` shows the frames at once instead of with the display's, to
  try, and `COMMANDERS_GPU_DRAWABLES=2|3` the other count of textures.

Without a window on the screen: 106.5 fps at 2940×1662 for the first 13 s (headless 106.6; with the render thread
waiting 97.4), the render thread waits 0.00 ms for a texture; at Low the frames are 120, 142, 156, 205 and 239 a
second in the 10 s windows of the recording's first 53 s, where the layer held them at 120. `Surface:` says how many
frames a second went to the window and how many were not shown.

**On the screen, the tester's runs with the second change** (14:18 to 14:21, the build 9a2f455ee, the window at
2940×1662, on the battery, low power mode off):
- the whole recording at Very High: 136.66 fps, 1% low 74.78, 0.1% low 28.52; a frame 7.32 ms (99% under 13.37,
  99.9% under 35.06, the longest 96.4). The browser on this Mac: 60 fps at the display's cap, 1% low 56.52;
- before it, a run at the game's own detail that he stopped after 14.3 s, the heavy first part: 92.52 fps, 1% low
  60.12, the longest frame 27.5 ms.

So no lock at the display's frames. Sixteen frames of the whole run's 15718 took 35 ms or longer, which no run
without a window had (0.1% low 62.61 in the hidden app at 2560×1600, before this change); their cause is not known.
The engine's own lines of these runs are gone (`Frames:`, and `Surface:` with the frames a second that reached the
window): the shell keeps the engine's log of one start before, and the lobby's page loaded anew twice after the runs
(14:43, 15:57), each time with a new start of the engine. So the count to the window is still not read from a run
on the screen: about 60 a second with the rest not shown and 0 ms waiting is what the mode should give; fewer would
mean that the window server does not keep the display's pace beside an engine that keeps the GPU busy.
`COMMANDERS_GPU_VSYNC=1` is the way back. The one frame in flight between the two threads is as it was.

### STOP of the benchmark's strip

STOP did nothing, three runs in a row (the window was closed instead). The strip and its STOP are drawn by
the game (`LobbyFrontend::drawBenchmarkStrip`), and a click on it is taken in `LobbyFrontend::handleWindowMessage`,
which the window procedure of the Windows engine calls with every message of the mouse; the macOS main gave the
mouse to the game's input alone (`MacMain.cpp`, as the page's `web_input_mouse`), so the strip never heard a click.
Only the macOS app: the shell of `native/shell` and the page were never asked. Now the main gives the frontend each
message of the mouse first, under the shell, as the window procedure does (STOP, AGREE of a pause's strip, a press
outside the chat line). Checked without a window on the screen (`COMMANDERS_TEST_STOP=<seconds>`: clicks along the
strip's row, through the hidden app): "the player stops the benchmark with its STOP", the shell ends the run, the
page hears "stopped in the game before its end". Esc did the same before and does now. The Android main has no call
of `handleWindowMessage` either; whether its strip has the same fault was not looked at.

On the screen: the first run of 14:18 ended at a stop in the game after 14.3 s ("the player stops the
benchmark in the game (Esc or its STOP)" in `shell.log`, and the page's "stopped in the game before its end"). The
shell's line is the same for Esc and for STOP; the engine's line that tells them apart went with its log.

### Not checked

- **A match with a game server**: the sign-in, a room, the lobby's own ticket, the tunnel through the lobby (and its
  direct way with the lobby's own certificate), a server that welcomes the engine, the view and the orders of a game.
  It needs an account of a lobby, which no check made (an account is a person's to make). The match's
  way is checked up to the server's first answer, on the loopback; the tunnel's WebSocket with TLS and the pin
  against a server of the check, not the lobby's.
- **Everything a person sees**: the two windows as one (the game's window over the page, its order among the
  windows, the front and the keys going to the game and back), a window that moves, changes its size, goes into the
  Dock or over the whole screen, more than one screen, the cursors, the sound. The code is there and ran in the
  checks above without a window to show.
- The previews of the maps as the lobby draws them (the page gets the game's archives, above; what it draws of them
  is on the screen).
- Mods and Zero Hour 1.04 (the engine starts again with another folder), a spectator's match (the relay), the
  lobby's benchmark at the other detail levels.

### "No sound" in the app of the site (17 Nov 2026, the tester's match at 20:10)

The sound played, at the volumes of the tester's account, which were next to nothing. Nothing of the macOS app was
wrong, and nothing of it changed but its log.

- The lobby's page gives the game the settings of the player's account at every start of the engine
  (`syncAccountSettings` of its Settings.tsx: `MusicVolume=2` and so on, numbers of 0 to 100), and the engine takes
  them as they are (`LOBBY_SETTINGS` of LobbyFrontend.cpp: a hundredth of the number is the volume) and writes them
  into Options.ini. One page and one engine code for the browser and for every app: no number is on another scale
  anywhere, and the native way converts nothing that the browser's would.
- The engine's log of that start: 0.55, 0.72, 0.64, 0.70 of a fresh folder of settings, then "the lobby changed the
  settings", then 0.02 for all four. The app of the test build, which talks to staging, had 3, 3, 4 and 4 in its
  Options.ini: another lobby, another account. After the tester moved the sliders in the match: 0.16, 0.14, 0.16.
  The game's folder on build host has 13, 12, 14 and 15 from 14 Nov, written by the same way: the account's numbers of
  that day. Who lowered them since cannot be told from the Mac; the lobby keeps them in `UserSettings`.
- Through the bridge, with nothing on the screen: 50, 70, 70 sent, the engine says 50, 70, 70; 2 gives 2, 100
  gives 100 (Options.ini: 100, the 2D sounds 90 by the game's own relation of the two).
- The mixer multiplies each sample by the volume the engine gives it, as the page's gain node does, with nothing
  after it but the limit of the output. Measured with nothing heard (`COMMANDERS_AUDIO_MEASURE=1`: a silent run mixes
  into a buffer that nothing plays), the melee recording, hundreds of sounds at once: at the engine's own volumes the
  output is over its limit most of the time (9 dB above it on average in the thick of it: the mixer has no room
  above its 80 voices, as the page has none); at 0.02 it is 34 to 26 dB under the limit on average; at the tester's
  0.16 it is 19 to 10 dB under. The tester's match had 4 to 13 sounds at once where the recording has the 80 loudest
  of several hundred, so it was quieter than these numbers by what that makes; its own level was not measured (the
  app he ran had no such line in its log yet).
- The engine's log now says how loud the output was, with the mixer's other numbers every 10 s: "Audio: the output
  at -34.3 dB on average, -18.8 dB at its loudest, 0 samples over its limit; the loudest voice at 0.02 of its sound".
  A player who hears nothing has a loudest voice of a few hundredths (his volumes), or an output that plays what
  nobody hears (the Mac's own volume, its output device).

### The menu of Esc did not come at the first press (18 Nov 2026, the app of the site; 31ef60b8b)

A player's report: the menu of Esc does not work at the first try. The menu came, under the game's window.

- The game's window is a window of the engine's process over the shell's page. At Esc the game lets the shell take
  the front (`MacWindow_yieldFront`) and tells it of the page (`showPage`, LobbyFrontend.cpp); the shell asks the
  system for the front (`place` of WindowMac.mm).
- The system's log of his third match that night: at 03:54:22.831 and .839 the shell's window is "ordered front from
  a non-active application and may order beneath the active application's windows", and the app in front stays the
  engine. At 03:54:25.472 the Finder is in front, at .818 the shell, and the menu is there: 3 s after the key. The
  two matches before have the same order of the three apps (03:42:18.996 and 19.447; 03:48:34.602 and 34.915); what
  made the Finder come was not found.
- Meanwhile the page had told the game that it covered the match, and a covered game takes no key and no click
  (GameClient.cpp, `isOverlayShown`). So nothing the player did in the game counted until the front changed.
- The same way for every page the game opens over a match: the chat of the allies and of everyone
  (CommandXlat.cpp), the players' page (Diplomacy.cpp), the settings from the menu.
- The other way, the shell handing the front to the game (`activateFromApplication`), the system gave a millisecond
  after it was asked (03:54:27.256 and .257). And the shell's own asking was answered when the player had just
  used its page, at the match's end (03:54:27.301 and .305).

Now a page over the match takes the game's window off the screen: the shell gives it no place while the page
shows, as the shell of Windows puts the game's window under its page, and the window hands the front to the shell
itself as it goes (`frontToShell`, MacWindow.mm). The shell asks again 0.12 s and 0.5 s later while it is not in
front. Checked with nothing on the screen: the place goes away and comes back with the page, in the shell and in
the engine. The front and the keys themselves are a person's to see.

Seen in the same logs: "the direct way of the lobby did not open, the game goes through the lobby: A TLS error
caused the secure connection to fail" at the start of each match (below); and, left, "the mod ... is not whole: not
kept", seven mods, dozens of times in a second at each start.

### The direct way of the lobby never opened (18 Nov 2026; 4bee6765a)

- **Which connection.** The game's datagrams go through a WebSocket of the shell (GameTunnel.cpp). The lobby's
  ticket may name a direct way past the lobby's proxy, which the shell takes first: for the site
  `wss://<vps-address>:443`, the lobby's own address, behind TLS 1.3 with a certificate that the lobby makes itself
  (CN=Commanders Online lobby, itself its issuer, a key of P-256, 2 Nov 2026 to 3 Nov 2046, no extensions). The
  shell takes it by its hash (`directCertificate` of the ticket). When it does not open, the game goes through the
  lobby's proxy, as it did in every match of the tester.
- **Which TLS.** On macOS the shell's WebSocket is NSURLSession's (PlatformMac.mm), on the system's own TLS.
- **What failed.** Not the handshake: the system's log has it done up to the server's certificate. The shell's
  delegate found the hash right and answered with the trust. Then the system looked at the trust again by its rules
  for a web server and ended the connection: "Trust evaluate failure: [leaf AnchorTrusted OtherTrustValidityPeriod
  SSLHostname ServerAuthEKU]", "strict TLS Trust evaluation failed(-9802)": no authority, twenty years, no name
  (and a number for an address), no usage. For an address of the Mac's own network the system does not look again:
  a stand-in with the same kind of certificate at 192.168.0.207 opened with the app as it was, and so did every
  check on the loopback before.
- **Windows and Linux**, by their code: not theirs. The shell of Windows tells WinHTTP to pass an unknown issuer,
  a wrong name, a wrong date and a wrong usage on a connection with a hash, and checks the hash itself
  (PlatformWin.cpp, `SECURITY_FLAG_IGNORE_*` and `checkPin`); the shell of Linux answers libsoup's
  accept-certificate for the certificate of the hash (PlatformLinux.cpp, `acceptPinned`).
- **Now** the delegate tells the trust what the hash stands for before it answers: the certificate shown is the
  trust's only anchor, and its rule is that of a certificate in its time (`SecPolicyCreateBasicX509`).
- **Checked with nothing on the screen** (`macos/tools/match-check.sh`, which has the direct way now):
  - the app as it was, the site's direct way, a made-up match: "A TLS error", with the system's two lines; the app
    with the change: "TLS Trust result 0", the lobby's 403 for the made-up match ("There was a bad response from
    the server"), and the game through the lobby;
  - a stand-in of the direct way with a certificate as the lobby's at the Mac's own address of its network: "the game
    reaches its server the direct way", the datagrams go that way and the answer comes back;
  - `WRONG_PIN=1`: the connection ends in the handshake, and no request, so no token, reaches the stand-in;
  - `macos/tools/shell-check.sh`: no hash and a wrong one refused, the right one open, the token seen twice.
- **Not checked:** a match of the site by the direct way. Its line in `shell.log`: "the game reaches its server the
  direct way".

### Known limits of the test build

- Under the shell the game's window has no menu of the system: Cmd+Q does nothing while the game has the keys (Esc
  opens the lobby's menu over the match, as everywhere).
- The game's resolution is the page's size in pixels of the screen (2560×1600 for the window as it opens on the
  Mac): the whole screen is 2940×1912.
