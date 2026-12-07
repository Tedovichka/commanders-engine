# The modern renderer: plan

Begun as an experiment on the branch `exp/modern-render`. It was then prepared for a
release: "The release" below says what a kit of this branch gives the players, how, and what was
checked. The goal is big battles several times faster in the browser, on Android and in the native app, by changing
how the engine draws, not only which API it calls.

## The release (17 Nov 2026)

### What the players get

- **In the browser** every part of the modern renderer is on, by the page's own default; `?modern=0` draws as
  before, `?modern=<sum of parts>` with some of them. The melee on the page: 23.6 fps with `?modern=0`, 43.3
  (WebGL2) and 43.9 (WebGPU) with all of it, on the efficiency cores of the test machine; on its performance cores the page reaches its 60 fps cap with 14 ms of
  engine work a frame, where the classic path has 40–43 fps.
- **WebGPU is the lobby's default** (WebGL2 where there is no WebGPU),
  for every player who did not pick WebGL 2 on the settings page, in a browser that has WebGPU. The engine page
  comes up on WebGL2 by itself where WebGPU does not draw or a start on it stops, and the lobby keeps that
  (`docs/web-port/MATCHES.md`, "A start on WebGPU"; the lobby's `web/src/clientSettings.ts`). The device has run in
  the browsers of Chromium only: in Safari and Firefox nobody has run the engine on WebGPU, and nothing on the
  test machine can (its WebKit gives the engine's worker no WebGL2 either). `webGpuByDefault` of `clientSettings.ts` is
  the one place that would keep WebGL 2 the default there.
- **In the Linux app** the engine draws through its own device on WebGPU (Dawn's library, on Vulkan) with every
  part, where it drew through `d3d8.dll` of DXVK: the melee 53–55 fps where it had 28–30 (efficiency cores), 98 where it
  had 50 (performance cores). It is the engine's choice under Wine on Linux. The app does one thing for it: under gamescope
  (Steam's game mode, a Steam Deck) it turns gamescope's layer for Vulkan off for its engine, without which the
  device cannot draw in the game's window there ("Under gamescope", below).
- **In the Windows app** the engine draws through its own device too: the app for Windows has the new
  renderer by default, before a test on a real Windows. `OWN_DEVICE_ON_WINDOWS` in `web/device/native/NativeDevice.cpp` is the one switch, on. The
  library chooses its backend there, Direct3D 12 first, and the device runs on the game's thread (the app for
  Windows does not ask for the render thread, as before). Nothing of it has run on a real Windows: its start gives
  way to `d3d8.dll` wherever it can tell that it should ("What the start does", below), and
  `COMMANDERS_DEVICE=d3d8` in the app's environment keeps the device off for a player. How fast it is there
  against `d3d8.dll` of Windows itself is not measured.
- **On Android** this branch alone changes nothing: the app's engine is built from `feature/android-apk`, which
  merged this branch at 47db86982 for its test APK (the tablet's numbers are in the results).

### How the engine chooses its device

`NativeDevice::Wanted` (`web/device/native/NativeDevice.cpp`), asked by `DX8Wrapper::Init`:

| the environment | the device |
|---|---|
| `COMMANDERS_DEVICE=webgpu` | the engine's own |
| `COMMANDERS_DEVICE=d3d8` | `d3d8.dll` |
| none, under Wine on Linux (Proton) | the engine's own, on Vulkan (`COMMANDERS_GPU_BACKEND` names another) |
| none, with gamescope's layer for Vulkan on and the game's window inside the app's | `d3d8.dll` (below: an app of before 17 Nov, or a `DISABLE_GAMESCOPE_WSI` of the player's own) |
| none, under Wine on a Mac | `d3d8.dll` |
| none, on Windows | `OWN_DEVICE_ON_WINDOWS`: the engine's own, on the backend the library chooses (Direct3D 12 first) |

- **Under gamescope** the Linux app turns gamescope's layer for Vulkan off for its engine, and the engine's own
  device draws there: `findEngineRunner` of
  `native/shell/src/PlatformLinux.cpp` gives the engine `DISABLE_GAMESCOPE_WSI=1`, under Steam's Proton and under a
  Wine of the environment alike. The layer is on in every program that gamescope starts (`ENABLE_GAMESCOPE_WSI=1`)
  and gives a swap chain to a window at the top only, whose whole picture it takes; the game's window lives
  inside the app's (`-parentWindow`), loses its surface there 0.3 s after the engine comes up, a new surface is
  refused, and Dawn loses its device over either. The suite's `native-linux` (a headless gamescope) showed it on
  kit v311: "CreateSwapChain failed with VK_ERROR_SURFACE_LOST_KHR", part A down at every start. With the layer
  off the engine's Vulkan goes through X11 there, as on a desktop, and the device draws in that window: parts A and
  B pass on it, and the app's benchmark at Low has 83.0 fps (1% low 37.6–38.0) where `d3d8.dll` has 35.9 (16.9),
  on the cores reserved for measurements.
  - `d3d8.dll` (DXVK) draws through X11 the same way when the device does not start: with the surface refused on
    purpose the match plays on it.
  - The engine still knows the layer by `ENABLE_GAMESCOPE_WSI=1` without `DISABLE_GAMESCOPE_WSI=1` in its
    environment, and draws through `d3d8.dll` then (2702fd953). That is left for an app of before this change,
    and for a `DISABLE_GAMESCOPE_WSI` of the player's own, which the app leaves as it is: with 0 the match plays
    on `d3d8.dll`.
  - The shell's own environment is not changed (its window is the one at the top). Outside gamescope the variable
    says nothing.
  - A game that is the window at the top (the benchmark by itself) has the device with the layer too.
- **When the device is lost in a match** (the driver took it away), nothing of it draws again in that run. The
  engine ends as a release crash with its reason ("The graphics device was lost. The game draws through Direct3D 8
  from its next start."), which the shell passes to the lobby as any crash of the engine, and leaves
  `device-lost.txt` beside itself. While that file is there the engine of that build draws through `d3d8.dll`
  (the next build has a folder of its own, and tries the device again); `COMMANDERS_DEVICE=webgpu` asks for the
  device all the same. The device is not made again in the run: its textures and buffers would have to be, with
  every object of the GPU that the device keeps.
- **A window of another size.** In a match the picture follows the game's window, drawn at the resolution the
  match began with; when the match is over the resolution follows the window (`LobbyFrontend`'s `followPlace`),
  which resets the device. As with `d3d8.dll`.

### What the start does, case by case

The device starts in this order (`start` and `web_gpu_surface` of `NativeDevice.cpp`): the library, the instance,
the adapter, the device, the proof, the surface of the game's window. When a step fails, what the start made is
let go (the surface, the device, the adapter, the instance), `d3d8.dll` draws in that same start, and the game's
log says why: "The engine's own device did not start (<the reason>): d3d8.dll draws".

| the case | what the engine does | checked under Proton by |
|---|---|---|
| `libwebgpu_dawn.dll` is not beside the engine, or this Windows cannot load it (it is built for Windows 10) | no call of the library is made (it is linked to load at its first call, and the system's box for a library that does not load is kept quiet); `d3d8.dll` | `NO_LIBRARY=1`, `FAIL=library`: 29.9 and 30.3 fps |
| no instance of WebGPU | `d3d8.dll` | `FAIL=instance`: 30.0 |
| no adapter (no GPU that Direct3D 12, Direct3D 11 or Vulkan serves), or no answer in 20 s | `d3d8.dll` | `FAIL=adapter`: 30.1 |
| the adapter draws on the CPU (a system without a driver for its GPU) | `d3d8.dll`: the device would be far slower there | `FAIL=software`: 30.3 |
| no device, or no answer in 20 s | `d3d8.dll` | `FAIL=device`: 30.0; and by itself with `GPU_BACKEND=d3d12`: vkd3d-proton refuses the device ("D3D12 create fence handle failed with E_NOTIMPL"), 29.5 |
| the device does not draw its proof: a shader compiled, a pipeline made, one triangle drawn into a window of its own (64×64, never shown) and presented, and no error of the device in all that | `d3d8.dll` | `FAIL=proof`: 30.2 |
| no surface for the game's window, or the surface gives no texture (the window takes no swap chain; nothing is drawn or presented to it for this check) | `d3d8.dll` | `FAIL=surface`: 29.7; `FAIL=texture`: 30.5 |
| the engine crashes inside the start | it leaves `device-starting.txt` beside itself (written before the first call of the library, deleted when the start ends either way): the next start of that build draws through `d3d8.dll` and says "a start of it before did not end" | `FAIL=crash` leaves the file; `STARTED_BEFORE=1`: 30.2 |
| the start hangs in the library or the driver | after 30 s (`COMMANDERS_DEVICE_START_SECONDS`) the engine ends itself, with "Release crash: The graphics device did not start in 30 seconds…" where the shell reads a crash's reason; the file stays, so the next start draws through `d3d8.dll`. Without this the shell would wait its three minutes for an engine that does not come up | `FAIL=hang`; and by itself with `GPU_BACKEND=d3d11`: Dawn's Direct3D 11 on DXVK hangs after its adapter |
| the device is lost in a match | the release crash with its reason, `device-lost.txt`, `d3d8.dll` from the next start (below) | `LOSE_AFTER` |
| `COMMANDERS_DEVICE=d3d8` | `d3d8.dll`, nothing of the device is tried | `DEVICE=d3d8` |
| `COMMANDERS_DEVICE=webgpu` | the device, whatever files are beside the engine | `STARTED_BEFORE=1 DEVICE=webgpu`: 55.6 |
| none of these | "the device drew its proof", then "Direct3D 8 from the engine's own device on WebGPU" | 55.8 fps |

- **Why the proof has a window of its own.** Direct3D 12 presents through swap chains of the flip model, and by
  Microsoft's description of that model a window that one of them presented to cannot be presented to in the
  older way afterwards, which is how `d3d8.dll` presents (not checked here: no Windows). So nothing is presented
  to the game's window until the device has shown, on another window, that it compiles, draws and presents; the
  game's window gets its swap chain as the last step, and that step presents nothing either.
- **What the start cannot tell**: a device that proves itself and then draws the game wrong or slowly; a crash in a
  later frame that is no loss of the device; an engine that does not end at its end (seen with Direct3D 12 on
  vkd3d-proton on 16 Nov; the shell ends an engine that does not end within 10 s).
- **What speaks for Direct3D 12 without a run of it here**: the device's code is the browser port's, and a player
  of the page on Windows who chooses WebGPU draws through the same code on the same library's Direct3D 12 backend
  (Chrome's). New on Windows are this build of the library (32 bits, llvm-mingw), the surface of a window, and
  `NativeDevice.cpp`.

### What a kit carries

- **The engine's folder** (`site/engine/<commit>/windows`): `CommandersEngine.exe`, `libwebgpu_dawn.dll`
  (13.3 MB) and `files.json`, which names both with their sizes and SHA-256. `native/kit/build-native-engine.sh`
  makes it, for `tools/build-all` and for the kits.
- **The shells are not changed.** They download every file that `files.json` names into the folder of that
  build of the engine (`prepareEngine` of `native/shell/src/GameFiles.cpp`), check each by its size and SHA-256,
  and start the exe there: the library is beside it. A new build of the engine brings the library again, 13 MB,
  though it is the same file: a copy from the folder of the build before would save that download (not done).
- **The lobby has to serve `.dll`**: its site answered 404 for a type it does not know, which leaves the shell
  without an engine. Lobby branch `modern/engine-library`, 98b890f (one mapping and its test), on `release/next`
  35b8f77: a kit needs it together with this branch.
- **Dawn's library** is built by `native/kit/build-dawn.sh`: Dawn `chromium/8166` (922930e3) for 32-bit Windows by
  the project's llvm-mingw, with two stub headers and four small source changes (`native/kit/dawn`), as one DLL
  with its runtime inside; 220–230 s on the build machine from a clone. It is built once and kept in
  `native/third_party/dawn-922930e3-i686-r2` of the build host's work folder (`include`, `lib`, `bin`, `PACKAGE.txt`): every engine
  after that takes the same bytes. `DAWN_RECIPE` in the script counts the changes of the recipe.
- **The suite's native benchmark** (`native-gfx`, tools cb1ce2d) runs by the kit's own tree, whose script takes the
  library with the engine; the copy it ran before took the exe alone and would have measured `d3d8.dll`.

### What was checked on 17 Nov, on the Linux test machine (Proton Experimental)

| what | how | result |
|---|---|---|
| the kit's engine build | `tools/modern-render/build.sh WORKTREE windows` (the kit's script), Dawn from a clone | the exe, the library and `files.json` with both; Dawn in 218 and 230 s |
| `tools/build-all` | its `remote.sh … windows` of 44319961, on the second build slot | `all/44319961/windows/engine` of the build host's work folder: the exe, the library of the kept package (the same bytes) and `files.json` with both |
| the shell downloads the library | the Linux app of kit v310 against a stand whose site has this engine, `tools/modern-render/desk.sh` | "the engine 47db8698: libwebgpu_dawn.dll, 13378048 bytes", and the engine draws through its device; with the lobby of the kit the library is a 404 |
| the default under Proton | `bench-native.sh` with no device named | "the device drew its proof", "Direct3D 8 from the engine's own device on WebGPU", 53.3–55.8 fps |
| every case of a start that fails | `FAIL=<step>`, `NO_LIBRARY=1`, `STARTED_BEFORE=1` | "What the start does", above: `d3d8.dll` draws each time, 29.5–30.5 fps |
| the device lost before | `LOST_BEFORE=1` | "The engine's own device is not used (it was lost in a run before…)", 29.8 fps |
| the device lost in a run | `LOSE_AFTER=10` (Dawn's `wgpuDeviceForceLoss`) | the release crash with its reason at once, `device-lost.txt` written |
| the device lost in a match of the app | `LOSE_AFTER=60 desk.sh` | "the engine stopped by itself, code 1: The graphics device was lost…" in the shell's log and on the lobby's page; no box, nothing hangs |
| a match of the app | `desk.sh`, three times: the lobby, a room with an easy bot, the match, the chat line, Esc, SETTINGS, SURRENDER, the results, with screenshots | the test passes; the picture is right at the desktop's full size |
| the window's size in a match | `desk.sh` with `size 1600 900`, `size full`, `toturned`, `towide` | the picture follows at 1600×854, full size, the turned screen and back |
| the resolution after the match | `desk.sh` with the window left at 1600×854 | "the resolution follows the game's window: 1600x854", the engine ends with code 0 |
| the Linux app under gamescope | parts A and B of the suite's `native-linux`, `tools/modern-render/native-ab.sh` | on kit v311 the device is lost at the start of A; with the engine that knows the layer both pass on `d3d8.dll`; with `LAYER=0` both pass on the device |
| the app that turns the layer off itself | `APP=tree native-ab.sh` against a stand of kit v313 (its engine, 724451d8), parts A, B and Q, twice; a desk match, `APP=tree desk.sh` | "the app runs under gamescope: its layer for Vulkan is off for the engine", "Direct3D 8 from the engine's own device on WebGPU" at every start; A and B pass; Q's benchmark at Low on the device, 83.0 and 83.07 fps, and the match after it fails as before; the desk match passes (the device, full size, the real pointer's clicks) |
| the game's picture there | `SHOT=22 APP=tree native-ab.sh`, the app's window read from the X server of the run's gamescope | the match on the map with its interface, in the app's window |
| `d3d8.dll` there | `DEVICE=d3d8` part Q; `FAIL=surface` part B; `LAYER=on` part B (the player's own `DISABLE_GAMESCOPE_WSI=0`) | the benchmark 35.93 fps (1% low 16.91); "did not start (no surface for the game's window): d3d8.dll draws" and the match plays; "the engine keeps the DISABLE_GAMESCOPE_WSI=0 of the environment", `d3d8.dll`, the match plays |
| the shell's unit tests | `native/buildhost/test/linux-unit.sh` (the Linux half and the Windows half under Wine) | all pass; `DISABLE_GAMESCOPE_WSI=1` for the engine under Steam's Proton and under a Wine of the environment, a value of the environment left to it |
| the page without the pass | `MODERN=238` against `1`, WebGL2, two runs each | below |
| the page as before | `?modern=0` | runs: 23.6 fps (efficiency cores), 40.2 and 42.6 (performance cores) |
| the page without threads, as a browser of an iPhone has it (in Chromium) | `ISOLATION=0`, WebGL2 | 27.5 fps, 1% low 25.0, with all the parts; 16.0 and 14.3 with `?modern=0` |

- **The pass on WebGL2** (part 16) made the slowest frames slower before step (d) (p99 43.5 ms with it, 39.4
  without). With all the steps it does not: with the pass 42.3 and 41.2 fps, 1% low 33.4 and 31.8, p99 30.0 and
  31.4 ms; without it 35.9 and 36.1 fps, 1% low 29.0 and 29.1, p99 34.5 and 34.4 ms. It stays on.
- **The address space.** The engine is a 32-bit program without the large addresses: 2 GB for the game, the
  library and the driver. It writes what it has taken into its log every minute. In the melee, one minute in: the
  engine's device 818 MB committed and 890 MB free (the largest free block 863 MB), `d3d8.dll` of DXVK 824 MB and
  882 MB (857 MB). The device takes no more than DXVK did. In a match of the app of 15 minutes (two players, an
  easy bot): 397 MB after one minute, 414 after five, 423 after nine, 424 after fourteen; 1283 MB free at the end,
  the largest free block 895 MB all along.

### Not verified

- **WebKit** (Safari, and every browser of an iPhone and iPad). Playwright's WebKit on the Linux test machine (26.0 for
  Debian 13, headless) starts the engine, loads the game, and then gives the engine's worker no WebGL2 context,
  with the modern renderer and with `?modern=0` alike (`tools/modern-render/webkit-bench.sh`); a canvas of the
  page itself gets one. The engine draws in a worker always, so that WebKit cannot show the game. It needs a
  WebKit whose workers have WebGL2: Playwright's on a Mac, or an iPad.
- **Windows.** The device is on there, and nothing of this ran on a real Windows: not the device on Direct3D 12
  or 11 (under Proton vkd3d-proton refuses Dawn its device, and Dawn's Direct3D 11 hangs on DXVK, so neither drew
  the game here), not the swap chain on the app's game window, not the download of the library by the Windows app,
  not what an antivirus says to a new DLL beside the engine, not how fast it is against `d3d8.dll` of Windows.
- **Another GPU under Proton** (AMD, Intel, a Steam Deck): only the test GPU ran. A device that starts and draws
  wrong has no fallback; `COMMANDERS_DEVICE=d3d8` in the app's environment is the player's way out.
- **Steam's game mode** (a gamescope session with a screen, a Steam Deck): only the suite's headless gamescope
  ran, where the app turns the layer off for its engine and the device draws. What else the layer does for a game
  there (the engine goes without it now) was not looked at.
- **Mods in the app**, and **a long match of many units**: the match played was two players on a small map.
- **The rejoin** of a match after the device was lost: the lobby showed the reason; the match was not joined again.

What the release suite of kit v311 found (17 Nov), by case:

- **native-linux A and B**: the device lost under gamescope, above. Fixed by the engine knowing the layer (kit
  v313: both on `d3d8.dll`), then by the app turning the layer off for its engine: both on the device.
- **native-linux Q** (the benchmark, then a match whose chat line and Esc do not arrive): failed on kits v238, v239
  and v243 too, with `d3d8.dll`; it is not the device's (it fails the same on `d3d8.dll` here). With the app that
  turns the layer off its benchmark runs on the device (83 fps at Low, 36 on `d3d8.dll`), and the match after it
  fails the same way on both.
- **desk-windows**: the real pointer's clicks on the lobby's menu do nothing in the app for Windows of the nested
  desk, and the menu does not come again: the same with `COMMANDERS_DEVICE=d3d8`
  (`APP=windows tools/modern-render/desk.sh`, both ways). The match and the menu draw right on the device.
- **melee-webgl-high, melee-webgpu-high, settings-restart**: the suite asked for recordings that a kit of protocol
  17 has not (`bench-gfx-p15-v2`, of another protocol; `bench-gfx-p17.bin`, a 404), so no benchmark started; the
  page of v311 plays `bench-gfx-p17-v2`. `settings-restart` failed so in every full run since v236. Fixed in the
  suite (tools f6acada).

Found on the way, and not this branch's: with the app's window out of the whole screen in a match (a thing only
the window manager can do to it) the real pointer's clicks on the lobby's menu over the match do nothing, with the
engine's device and with `d3d8.dll` alike (`desk.sh` with `size 1600 900` left to the end). And the engine's exe
has 82 strings with the folders of the machine that built it (`/home/<user>/…`), in the kits of before too.


## Why

W3D draws as a Direct3D 8 game of 2003 does. Each mesh of each object is a draw of its own, made after the engine set
that object's world matrix, its material and its lights. Skinned meshes are deformed on the CPU every frame, shadows are
volumes that the CPU builds, and every frame builds its render lists again.

The measurements (4–15 Nov 2026, the notes `frame-perf.md`, `native-vs-browser.md` and `bench-gfx-v2.md`, which
are not in this repository, and `docs/android/PLAN.md` step 8):

- The frame waits for one engine thread, and the GPU idles. The native app on the test GPU keeps the GPU 27–45% busy,
  and Very High costs no frames.
- The melee benchmark (`bench-gfx-p17-v2`, about 4000 units) is 19–20 thousand draws a frame.
- In the browser (v159, WebGL2) the draw pass was 73% of the engine's thread: the submission of the draws 40%, the
  shadow volumes 29% (4300–8000 volumes a frame, a third of all draws), the sorted alpha pool 11%, the meshes by
  texture 10%. Beside it: the particle update 11%, the light environment of each object 6%.
- On the tablet (Mali-G72) 58% of the render thread is the uniforms of each draw, in the driver: the world and view
  matrices 25%, the lights 15%, the ambient light 9%.
- The render threads (`dx8threaded.cpp`) took the cost of the API off the game's thread (+37–52%). The cost of each
  object stayed.

So the lever is the count of draws and what each of them makes the CPU do, on every platform alike.

## The design

### One device, one modern API

The engine already has a Direct3D 8 device of its own, `web/device`: `WebD3D8` with the fixed function as generated
shaders, on WebGPU (`WebGpuDevice.cpp`, written against Dawn's `webgpu.h`) and on WebGL2/GLES3. The browser and the
Android app draw through it. The native Windows engine has it too, over Dawn's library ("The native backend"):
the Linux app's engine draws through it under Proton, the Windows app's through `d3d8.dll` until the device is
checked on Windows.

- The modern renderer is built on that device, not on Direct3D 8, which has no instancing, no buffers for the shaders
  to read and no programmable skinning worth the name.
- WebGPU is the main API: the browser has it, and a native build of the same device code links a native WebGPU
  (see "The native backend"). WebGL2/GLES3 stays as the fallback and gets every step too, as far as it can.
- Direct3D 8 stays as it is, for `d3d8.dll`: the engine asks the device whether it has the modern draws, and draws as
  before when it has none.

### The draws beyond Direct3D 8 (`dx8modern.h`)

The device keeps its Direct3D 8 interface, which everything else of W3D still draws through, and adds an interface
beside it, `DX8Modern::Device`. A device that has it registers it for its `IDirect3DDevice8` (`DX8Modern::Register`).
The device that queues the calls for the render thread (`dx8threaded.cpp`) has it when the real one has, and queues
its calls with copies of their data, as it does the calls of Direct3D.

A draw of the interface takes the states of the device as a draw of Direct3D does (the textures, the material, the
shader's render and stage states, the stream, the indices, the view and the projection), so the fixed function and its
keys of shaders stay one system. What the draw adds is data for each instance.

### Step (a): instanced rigid meshes

- **What is one draw.** A `DX8PolygonRendererClass` is the polygons of one mesh model in one pass with one texture
  category (textures, shader, vertex material). All objects made from one prototype share it; a house color is a
  prototype of its own. `DX8TextureCategoryClass::Render` groups its queued render tasks by polygon renderer and draws
  each group with one instanced draw (`Render_Instanced`).
- **What an instance has** (`DX8Modern::Instance`, 64 bytes): the world matrix of the mesh (the camera-aligned and
  camera-oriented meshes get theirs computed as before) and the index of its light set.
- **The lights.** The lights of an object are its `LightEnvironmentClass`: the ambient light and up to four lights,
  directional or point. They become a `DX8Modern::LightSet` (208 bytes) of a table of the frame, in which equal sets
  are one entry: most objects of a scene are lit alike. `RTS3DScene::renderOneObject` enters the set once for an
  object; its meshes copy the environment with the index. The device gets the new sets before the draws that name
  them: a storage buffer on WebGPU, a texture of floats that the vertex shader reads on WebGL2.
- **The shaders** are the fixed function's, from the same key with `instanced` set: the world-view matrix comes from
  the instance, the lights from its set, in a loop instead of a variant for each combination of light types.
- **The same picture.** The device computes each instance's world-view matrix on its thread with the product that a
  draw of Direct3D has for the same mesh, and the shader multiplies it the same way, so a vertex gets the same place
  on both paths. The lights give what the fixed function gave: the ambient light in 8 bits a channel, the first light
  alone specular, the point lights with the factors of `DX8Wrapper::Set_Light_Environment`.
- **What stays a draw of its own**, counted in the engine's frame log:
  - a mesh with an alpha or material override (fading objects, the treads of a tank);
  - a mesh that a procedural material pass draws on this frame (the shroud of a fogged object, heat vision): that pass
    tests its depth against the base passes, so both stay on one path;
  - a mesh without a light environment, whose lights Direct3D takes from whatever was drawn before it;
  - sorted polygons, skins, and everything that is not a mesh (terrain, particles, shadows, the interface).

### Step (c): shadow volumes extruded by the vertex shader

Taken before (b): the frame log's count of draws by part of the frame, and the profile, put the shadows first (see
"Results").

- **Before.** `W3DVolumetricShadow` builds the stencil volume of every mesh of every caster on the CPU when the mesh
  turned or travelled: the silhouette from the neighbors of each polygon, then two triangles for each edge of it. The
  dynamic volumes are copied into a buffer of the device each frame; the static ones are each a draw, twice.
- **Now** (`FEATURE_VOLUMES`). A mesh of a shadow geometry has one static mesh for all its casters: a quad for each
  edge (`DX8Modern::VolumeVertex`). A vertex carries the normal and the plane of a polygon at the edge and a mode, and
  the vertex shader moves it away from the light when the light sees that polygon or does not. The quad of a
  silhouette edge opens; the others have no area. These are the triangles that `buildSilhouette` and
  `constructVolume` make, wound the same way.
- **The draws.** All casters of one mesh are one instanced draw for each pass of the stencil
  (`DX8Modern::KIND_SHADOW_VOLUME`). An instance is the transform of the caster's mesh, the light and how far the
  volume goes. The stencil states, the two passes and the darkening quad are as before, so the picture is the same
  kind of shadow.
- **What differs.** The volumes follow the transform and the light of the frame; a CPU volume was as its mesh was when
  it was last built, which a spinning rotor showed. Volumes are no longer tested one by one against the view, only
  their caster is.
- **Not a shadow map.** A shadow map needs every receiver's shader to sample it (the terrain's passes, the meshes,
  the roads), or a pass that reads the depth buffer. The extruded volumes needed neither and keep the look. A shadow
  map stays an option if the fill of the volumes becomes the cost on a phone's GPU.

### Step (b): skins deformed by the vertex shader

- **What it replaces.** W3D deformed every visible skin on the CPU in every frame into a dynamic vertex buffer
  (`Deform_Skin`, on the pool's threads since 10 Nov), and drew each with a draw of its own.
- **The vertices** of a skin model go once into a static buffer, at rest, each with the index of its bone
  (`DX8Modern::SKIN_FVF`, 48 bytes; W3D binds a vertex to one bone, so there are no weights). Many models share a
  buffer of 32,768 vertices.
- **The bones** of each skinned hierarchy of the frame go into one table (`DX8Modern::Bones_Of`, 12 floats a bone):
  a storage buffer on WebGPU, a texture of floats on WebGL2.
- **The draw**: the skins of one model in one instanced draw (`DX8Modern::KIND_SKINNED`), an instance naming its
  light set and the first bone of its hierarchy.
- **What the CPU still deforms**: a skin with an alpha or material override or a procedural material pass on it,
  sorted polygons, and a skin model the first time it renders (it gets its static buffer then).

### Step (d): the sprites of the sorting pool

- **What it replaces.** The sorting pool (`SortingRendererClass`) takes what is translucent and must be drawn from
  the back to the front: the particles (the quads of `PointGroupClass`, the streaks) and the small lit meshes of
  the effects. It sorts the triangles of all its nodes by depth, together, and draws them in runs of one render
  state. In the melee that was 1,080 nodes of 12,800 triangles in 6,900 runs a frame: the triangles of nodes with
  different textures mix in depth, so a run was two triangles long, and each run applied its states and made a
  draw (5.3% of the engine's thread, and most of the draws of the frame for the render thread and the browser).
- **What the pool holds**, counted in the melee: 61% of the triangles are unlit sprites of 13 textures, additive or
  alpha-blended; the rest are 443 lit nodes of nine kinds, 2 to 12 triangles each (the rotors of the helicopters
  alone are 500 nodes at the peak; muzzle flashes, rocket flames, lights, a light beam). Nothing else. The sprites
  alone in one draw would have left 5,150 runs: the lit nodes lie between them in depth.
- **A sprite** is a node whose draw needs nothing beyond its vertices but one texture and additive or alpha
  blending: the texture times the color of the vertex, read against the depth and not written to it, no second
  texture, no mapper of texture coordinates, no alpha test.
- **The lit meshes become sprites in the pool** (`Pool_Vertices`, in the jobs on the pool's threads that copy the
  nodes' vertices): the pool lights their vertices as the fixed function of Direct3D would (the material's
  emissive, ambient and diffuse colors, directional and point lights, the ambient light that is set as the pool is
  flushed), takes them into the space of the camera, and takes the area from the triangles that Direct3D would cull
  (by their winding on the screen; the draw of sprites culls nothing). Checked by count: a runway light's quad seen
  from above loses none of its triangles, a rotor of two-sided geometry exactly half.
- **One draw for the sprites that follow each other in depth**, whatever their textures and blending
  (`DX8Modern::Device::Draw_Indexed_Sprites`). Each vertex names, in its second set of texture coordinates, the
  slot of its texture among up to 16 that the draw binds at once, and its blending. The shader samples the texture
  of the slot (with derivatives taken before the branch) and gives the color with the alpha multiplied in, or
  without alpha for an additive sprite; the device blends one way for all: the color plus what is there times one
  minus the alpha.
- **Not a texture array.** The textures stay what they are: no copy into layers of one size, no resampling, the
  same samplers. 16 textures at once is what a fragment shader has for certain on WebGL2 and on WebGPU. The
  textures of the most triangles of a flush get the slots; the sprites of a texture without a slot are drawn as
  before (22 triangles a frame at the peak of the melee, where a flush has 19 textures).
- **What differs from Direct3D**: the alpha that the draw leaves in the target, which nothing reads after the
  pool; the order of triangles of exactly one depth.
- **What stays as it was**: a node of another blending (multiplicative), with alpha test or depth written, with two
  textures or a mapper, lit with specular light or by a spot light.
- **With it, for the classic path too**: the triangles of the pool are sorted by counting, in three passes over
  eleven bits of the depth (`Sort_By_Depth`), not by comparisons; the lists of the nodes are vectors; and
  `W3DParticleSystemManager::doParticles` walks the particles of a system once, not twice.
- **Not done**: the simulation of the particles (`ParticleSystemManager::update`, 6.6% of the engine's thread): the
  particles are objects of a list, a few hundred bytes each, which every frame walks; a store of the game client's
  own to change. The quads of the particles made by the vertex shader from one record each (`PointGroupClass`
  makes them on the engine's thread, 1.6%).

### The treads: the scroll of a texture in the instance

- **What it replaces.** A material may scroll its texture (`LinearOffsetTextureMapperClass`: an offset in its
  texture matrix), and a mesh may have an offset of its own in place of the material's
  (`RenderObjClass::Material_Override`: a tank moves its treads by the way it went, `W3DTankDraw`). Direct3D 8 drew
  each such mesh alone: its offset into the mapper, the material applied again, the draw, the mapper back. In the
  melee that was 720–1,000 rigid meshes a frame, all of them treads: the meshes that steps (a) and (g) left draws
  of their own.
- **The offset is in the instance** (`DX8Modern::Instance::uv`, the two words that were spare). The vertex shader
  adds it to the texture coordinates of the first stage after the texture matrix, where the stage has a matrix
  and takes the coordinates of the vertex.
- **The draw of a category whose material scrolls** (`Modern_Begin_Scroll` to `Modern_End_Scroll`,
  `dx8renderer.cpp`) has the texture matrix without an offset. Each instance gets the offset of its mesh, wrapped
  or clamped by the mapper itself, or the material's own offset if the mesh has none. The mapper is left as a draw
  of Direct3D would have left it, and the material is applied again for what is drawn next. Both ways of an
  instanced draw have it: the meshes that the pass queued by their slots, and those among the render tasks.
- **What stays as it was**: a skin with a scroll of its own; a mesh whose alpha is overridden.
- **The switch** is part 64 of `?modern=` and `COMMANDERS_MODERN` (`?modern=62` has every part but this one).
- **Checked**, by counts of a test build, since two runs never show the same moment and their frames cannot be
  compared pixel by pixel: of 400,000 instances with a scroll of their own none had another offset than the
  wrapped offset of its mesh; no draw with an offset in an instance had one in its texture matrix too; and on both
  APIs the vertex shader gets the offset (a shader that moved the vertices by it moved the treads and nothing
  else).

### Step (e): what did not change is not computed again

- **Counted first**, in the scene's walk of its visible objects, a frame of the melee: 1,690–1,790 objects, 910–1,170
  of them (52–65%) with the transform of the frame before; 1,550–1,660 models, 770–860 with an animation. And yet
  1,500–1,610 models had their bones to compute, and only 80–115 objects had neither moved nor anything to compute.
- **Why.** The game gives every drawable in view its transform in every frame
  (`W3DModelDraw::doDrawModule`), and captures and controls the bones of the turrets and barrels of every vehicle
  in every frame. Each of those calls marked the bones, the transforms of the sub-objects and the bounding volumes
  to compute again, changed or not.
- **The change.** `HLodClass::Set_Transform` and `Set_Position` with the transform that the model has,
  `Capture_Bone` of a bone that is captured, and `Control_Bone` with the transform that controls the bone already,
  change nothing (compared bit for bit; not for a model whose bones follow a blend or a combination of anims, which
  their owner may change without a word to the model). What else the bones follow says so itself: an animation,
  the sub-objects, a level of detail.
- **After it**: 1,170–1,290 hierarchies to compute a frame (the models that moved, and those with an animation,
  which end at once when its frame is the one computed), and 400–480 objects with nothing to compute.
- **Checked** in a test build: after the scene had the hierarchies of a frame computed, the bones of every visible
  model were computed again from nothing and compared: of 646,652 models in 400 frames of the melee, with 13.9
  million bones, none differed in a bit.
- **Persistent instances and render lists are not built.** The numbers say what they could give. The scene's own
  work for an object in a frame (its test against the frustum, the pass with its listing, `renderOneObject`, the
  mesh flush: 13% of the engine's thread for 1,750 objects) is 1.4 µs. A quarter of the objects of a frame of the
  melee change nothing, so keeping their instances and their place in the lists would save 0.6 ms of 24.5 at
  most, for a retained renderer beside W3D's immediate one, with every reason to drop an object from it (a level
  of detail, a hidden sub-object, a color of the team, an alpha, a material pass, the shroud). A quiet scene has
  more unchanged objects, and is not where the frame is short of time.
- **What the profile shows instead**: no single piece of the renderer's work is above 7% of the engine's thread
  any more (the profile with all the steps to (e), in the results). What is left is many walks of a few percent
  each, and one thread that does them all while the pool's threads idle 95% and the render thread 68%.

### The particles' simulation

- **Counted first**, a frame of the melee: 3,800–5,350 particle systems, of which 750–1,040 have particles; 5,000
  particles, which is the limit of the detail level (the manager drops the oldest of the lowest priority above
  it), 4,300 of them on screen. No system has 64 particles on average.
- **So the particles' own motion was not the cost.** It was reading every system from memory, four of five of them
  empty, in the walks of every frame: the draw of the particles (`doParticles`, 6.7% of the engine's thread), their
  motion between two logic frames, once a frame and once more at each logic frame, and the smudges.
- **The systems that have particles** are kept by the manager, in the order of its list
  (`ParticleSystemManager::getSystemsWithParticles`): a system tells it when its first particle comes and its
  last one goes. The draw, the motion and the smudges walk these. Checked in a test build: in 500 frames the list
  was the same as a walk of all the systems that skips the empty ones, in the same order.
- **The motion of a frame in the draw's walk** (`takeDrawTimeScale`): the draw of the particles moves each particle
  as it reads it, where the frame read each particle twice. What the draw of a frame did not do, the logic update
  completes as before.
- **One lookup** of what a system is attached to in its logic update, where `updateVisibility` and
  `updateTransform` each looked the same drawable up by its ID, for 2,000 systems in each logic frame.
- **Not done, by the counts.**
  - *Systems asleep.* The systems without particles of a logic frame are 3,200–4,600, and their update is most of
    `ParticleSystem::update` (4.0% of the engine's thread). But they are of many kinds: 860–1,690 stopped, 50–570
    in their delay, 900–1,900 between two bursts, 130–270 slaves, up to 1,000 under a particle; those that are
    stopped for ever on a drawable and nothing else (the dust of the treads) are 660–1,260, a quarter. A rule for
    them alone would save under 1% and change when a system notices that its drawable is gone and where its
    first burst after a stop lies.
  - *The particles as arrays.* A read of a particle costs about 125 ns (`Particle::draw`, 4% of the thread for
    5,000 particles): the particles are objects of a pool, read in the order of their systems. Moving the key
    frames (192 bytes in the middle of a particle) out of the way of what the walks read changed nothing that the
    runs or the profile could tell, and is not in. Arrays of the particles would: a new store for the game
    client, its save files and the particles that carry systems, for 5,000 particles.
  - *The completion of a logic frame in the system's own update* (one read of each particle less, 1.4%): the
    systems under a particle read that particle's place before its own system has its turn.

### The shadows

- **Where their time went** (`DoShadows`, 9.1% of the engine's thread in the melee): 1.9% is not the shadows' (the
  scene's meshes are flushed from there); the volumes are 5.5% (the checks of every caster of the world, 4,000 of
  them, 1.8%; the instances of the 7,800 volumes of the 1,700 casters in view 2.6%; the height of the ground under
  each caster 0.4%; their draws 0.6%); the decal shadows 1.7%.
- **The checks of a caster** (`W3DVolumetricShadow::updateVisible`, the first half of `Update`): a caster outside
  the wider of its two boxes leaves before the height of the ground is asked, and the height is kept while the
  caster stays where it is (and asked again every 64–127 frames all the same: a bridge may go from under it).
- **The instances on the pool's threads** (`W3DVolumetricShadowManager::updateShadowsApart`, where the vertex
  shader extrudes the volumes): the manager lists the casters in view, the threads make the instances of their
  meshes, each caster into places of its own, and the engine's thread queues them in the casters' order, as one
  thread did. The bones that a pool thread may not compute are computed before, by the scene's own rule; a mesh
  whose buffers are not made yet goes the old way on the engine's thread.
- **Found on the way**: the instance of a mesh took the mesh's box before its transform, and asking for the
  transform is what computes the bones of a model that did not render yet in the frame: such a mesh had the box of
  the frame before (its volume a little too long or short). The transform is asked first now.
- **Checked** in a test build: with every caster's transforms and boxes fresh, the instances made on the pool and
  those made again on one thread are the same bit for bit (300 frames, 7,400–8,300 instances each). Without that
  first step they differ in the length of 7–11 volumes a frame, by the stale boxes above.
- **Not done**: the decal shadows (quads that follow the terrain, built again in every frame for every caster in
  view); the two stencil passes of the volumes as one (the top bits of the stencil mark the pixels of occluded
  units, and a decrement before its increment would wrap into them: the two passes keep the increments first);
  the walk of every caster of the world (1.7%).

### The terrain

- **What was drawn**: every tile of the terrain's vertex buffers in every pass, in view or not. A tile is 32 by 32
  cells; a map that is drawn whole has 169, and the terrain has three passes (the base, the blends, the clouds
  with the noise) and the shroud's on top: 579–590 draws of the 2,860 of a frame, and a million triangles a frame
  for the vertex shader, where the camera of the melee sees 50 tiles.
- **Only the tiles in view** (`HeightMapRenderObjClass::findTilesInView`): each tile's box against the frustum of
  the render's camera. The buffers hold the map shifted round by the origin of its last slide, so a tile's columns
  and rows are one run of the map's, or two where the shift falls inside the tile, and then the tile is taken to
  span the map along that axis; no tile is higher or lower than the terrain's heights. For every device; part 128
  of `?modern=` (`126`: every part but this).
- **After it**: 207–221 draws for the terrain: the tiles in the three passes 150, the shroud's pass 50, roads 8,
  the extra blends 2, scorches 2. The frames show the terrain to every edge of the screen.
- **Not done: the passes.** Every tile in view is still drawn four times.
  - The shroud could be a stage of the last pass, which multiplies the picture as the shroud does: 50 draws and
    one pass over the whole screen less. It needs a view with shroud to check, which the benchmark has not.
  - The base, the blends and the clouds in one pass: the fixed function cannot say it (the blend's alpha is the
    texture's times the vertex's, and the device has four stages); a shader of the device's own could.

### The walk of the drawables: looked at, not changed

- **What it is**: in every frame the view walks all the drawables twice and, for those in its rectangle on the
  ground, runs their draw modules (`Drawable::draw`, 9.0% of the engine's thread in the melee) and their icons
  (`drawablePostDraw`, 5.0%); the walks themselves are 1.2%. A frame has 4,400–6,270 drawables, 2,075–3,760 of
  them in the rectangle.
- **Where the time is**: `Drawable::draw` itself 2.4%; the model draw module 4.6% (itself 1.1%, the muzzle flashes
  found again among the sub-objects for every barrel 1.0%, the turrets 0.9%, the bones of particle systems 0.8%);
  the physics of the drawable's transform 0.9%; the shadows' switch 0.7%. The icons: the function itself 2.1%, the
  health region of every drawable 1.0%, the shroud status 0.8%, the healing icon 0.5%. No piece is above 2.4%, and
  each is a read of the drawable, its object and its model from memory, a few hundred nanoseconds a drawable.
- **Tried and taken out: the drawables out of the camera's view.** The rectangle is the box of the screen's four
  corners on the ground and the walk's overscan (75 and more on each side), wider than the view under a tilted
  camera. But the melee's drawables are in view. Counted in a test build: of the 2,900–3,600 in the rectangle,
  83–85% touch the camera's frustum with their own size alone, 6% more are within 50 of it, 9–11% are farther.
  The walk is what moves a model, so a model just out of view whose shadow or smoke reaches into it must still be
  walked, and only the far ones can be left out: with the walk's own overscan 54–118 drawables of 3,600. A test
  of each drawable against the frustum in both walks cost more than those few saved: 43.5 → 41.7 fps on WebGL2,
  43.4 → 42.6 on WebGPU (one run each). The icons reach nowhere, so they could be tested closer, but that leaves
  out a tenth of their 5.0% and costs as much. Not in.
- **Not done, and why**:
  - *The muzzle flashes and the turrets kept from the frame before* (1–1.5%): the flash of a barrel is also shown
    and hidden by the fire effects and by the lists of sub-objects of a model state, six places in all; a flash
    left shown is a visible fault, for one percent.
  - *The shadows' switch only when it changes* (0.7%): the modules' own state is also set from other places, and
    the call of every frame is what puts it right.
  - *The draw modules on the pool's threads*: they reach into what all drawables share (the particle systems'
    lists, the random numbers of the client, the model states' assets). Splitting each of the fifteen module
    classes into a part that may run apart is the game client's own work, not the renderer's.

### The steps after them, in the order that the measurements give

- **Done since**: (d), the sprites of the sorting pool, above; (e), above; the particles' simulation, the shadows
  and the terrain's tiles, above.
- **The walk of the drawables**: 15.2% of the engine's thread, looked at above and left as it is.
- **Done since**: the treads, above. The rigid meshes that still stay draws of their own are the 87 a frame under
  a material pass.
- **Done since**: (b), the skins, above; (g), the instance data of the objects on all cores, its section below.
- **The particles' own work** after their step: 12.8% of the engine's thread (the systems' logic update 6.5%, the
  draw with the motion of the frame 6.3%).
- **The shadows** after their step: 7.4% of the thread (3.5% of it the scene's mesh flush and the decal shadows).
- **The terrain** after its step: four passes over each tile in view (see above), 213 draws a frame.
- **Done since**: (f), the Windows engine on the engine's device ("The native backend"): 52 fps in the melee
  where `d3d8.dll` through DXVK has 29.5. What a release of it still needs is listed there.
- **Not the renderer's**: the client's side of the game logic (`PuppetWorld::update`, the snapshot apply) is 21% of
  the engine's thread in the benchmark, the largest single item after (a) and (c).

### Step (g): the instance data of the objects on all cores

Added after (a) and (b).

- **What it replaces.** `RTS3DScene::renderOneObject` made the light environment of an object when the object
  rendered. `MeshClass::Render` then tested each of its meshes against the frustum, copied the environment into the
  mesh and queued a render task for each polygon renderer; the mesh flush grouped the tasks and built the instances.
  All of it on the engine's thread, one object after the other: 15% of that thread after (b).
- **The pass** (`RTS3DScene::prepareObjects`, before any object of the scene renders). The visible models and meshes
  of the scene go into a list (`prepareHierarchies` lists them in the walk of the scene that it makes anyway), each
  with its places in the tables of the frame: its slots of the frame's instances, room for its bones and for its
  light set. Then the threads of the game's pool (`WW3D::Parallel_For`, 16 objects a piece) make for each object:
  - its light environment (`lightObject`: the lights of the scene with the drawable's tint and selection flash, the
    scene's and the dynamic lights in reach) and the index of its light set in the frame's table;
  - for each mesh that `HLodClass::Render` would render (`MeshClass::Prepare_Apart`): whether it is in view, and
    then either its instance in its slot, when an instanced draw can show it (the world matrix or, for a skin, the
    first bone of the hierarchy, whose bones go into the frame's table once for the object), or its copy of the
    environment.
- **Then the objects render in their order, as before, and find the work done.** `renderOneObject` takes the
  environment of the pass. A mesh found out of view returns at once. A mesh found fit for an instanced draw
  (`DX8Modern::PREPARED_DIRECT`) is queued by its slot (`DX8TextureCategoryClass::Add_Instance`) with no render
  task, and its polygon renderer draws all its queued meshes in one instanced draw from the slots.
- **What stays on the engine's thread**: what asks the game's objects (the shroud status, which may take an object
  out of the scene); the procedural material passes and everything overridden (shroud, heat vision, alpha, the
  treads); the objects of other classes; an object whose hierarchy `Render` computes (`Hierarchy_Ready`); a model
  that never rendered and a skin that has no static buffer yet; the queues and the reference counts.
- **The rules that keep it right.** An object writes only what is its own, and reads what is shared. Two tables
  give out places to the threads: the light sets under a lock (`Light_Set_Of_Apart`), the bones from an atomic
  counter (`Take_Bones`); both get their room before the threads start, so nothing allocates there. The scene's
  lights are read from a list made before the pass, and a tint is given to `LightEnvironmentClass::Add_Light` as a
  color instead of being written into the light and taken back. What a pass prepared holds for one render of the
  scene (the stamp of the pass, `DX8Modern::ThePassStamp`), and a mesh is drawn from its slot only while its
  object renders with the prepared environment and nothing more (`TheDirectStamp`).
- **The switch** is part 16 of `?modern=` and `COMMANDERS_MODERN`. Without a device of instanced draws (`d3d8.dll`)
  the pass still makes the lights and the tests of the frustum, which the draws of Direct3D 8 use as they are.
- **The pool** has three threads at most beside the engine's; `COMMANDERS_POOL_THREADS` (the page's `?pool=`, 0 to
  3 there) asks for another count, for measurements.
- **With it**: `HLodClass::Sub_Objects_Apart`, which the pool's hierarchy step asks for every visible object in
  every frame, remembers the classes of the sub-objects until they change (2.4% of the engine's thread).
- **Not done**: the scene's own test of each object against the frustum (`Visibility_Check`, 1.6% of the thread):
  an object's sphere may compute its hierarchy, which not every thread may do. One use of the pool for the
  hierarchies and the pass together instead of two. A pool whose caller does not wait for threads that woke too
  late to take a piece (`WorkerPool` is the game server's too).
- **Not this step: GPU commands recorded on several threads.** A browser's WebGPU device belongs to one worker, and
  after instancing one render thread is enough: it idled 43% of the melee on the desktop.
- **With (e).** Persistent lists stop the work for objects that did not change; this step spreads the work that is
  left. With both, the pass runs over the objects that changed.

### The lights of the frame in one buffer

Step (a) already takes the lights out of the uniforms of each draw: an instanced draw sets no light and no ambient
state. The draws that stay draws of their own still do. As the later steps take more draws, the per-draw lights go
with them.

## The native backend

The question: can the Windows engine (32-bit i686, llvm-mingw 20261020) draw through the engine's own device on a
native WebGPU, and does that run under Proton? Checked on the Linux test machine on 16 Nov 2026 with a probe program (an adapter, a
device, a WGSL shader, a triangle into a texture, the pixels read back), built by llvm-mingw as a 32-bit exe and run
under Proton Experimental with a prefix of its own. The full report, with the commands and the patches, is the note
`modern-render-native-backend.md`, which is not in this repository; the probe and its scripts are on the test
machine in `modern/native-probe/` of the build host's work folder.

What the check found:

- **Dawn** (branch `chromium/8166`, commit 922930e3 of 15 Nov 2026) builds for i686 Windows with llvm-mingw as one DLL
  (`webgpu_dawn`), with Vulkan, D3D12, D3D11 and the null backend, in 189 s on the build machine. As it is it does not build:
  it needs two stub headers, four small source changes (12 added lines) and three CMake settings. None of the errors
  was about 32 bits; all were gaps of the mingw-w64 headers or MSVC-only constructs. Three constants of
  `d3d_platform.h` were written from memory and must be checked against a Windows SDK before the D3D backends are
  relied on.
  - The DLL is 13.4 MB stripped, with its C++ runtime inside (11.2 MB with Vulkan alone). It exports all 203 functions
    of the `webgpu.h` that the browser's build uses.
  - Under Proton its Vulkan backend passes the probe on the test GPU, on the host's real driver.
  - Its D3D12 backend passes too, through vkd3d-proton, but the process had to be killed at its exit, and the adapter
    shows DXVK's made-up vendor.
  - Its D3D11 backend fails at the device (DXVK: `create device context state failed with E_INVALIDARG`).
- **wgpu-native** v29.0.1.1 has a 32-bit Windows DLL only as an MSVC build (7.4 MB, needs `vcruntime140.dll`). An exe of
  llvm-mingw links it through its C interface.
  - Under Proton its Vulkan backend passes the probe.
  - Its D3D12 backend fails at the first pipeline: Wine's `d3dcompiler_47.dll` refuses the HLSL it writes
    (`Shader translation error … Invalid parameter (0x80070057)`). Its GL backend found no adapter without a display.
  - It lacks four functions of the `webgpu.h` that the device is written against.
- **The 32-bit address space** under Proton: 0.6–0.8 GB are in use once the device exists, 0.5 GB of it from Wine's
  own listing of the GPUs, which loads the Vulkan drivers. Dawn on Vulkan used the least (631 MB after one triangle).
  The exe must be large-address-aware.
- **A trap.** A program that starts Vulkan before it asked Windows for its displays never returned under Proton, with
  both libraries. The engine opens its window first anyway.
- **Not verified:** anything on real Windows; a window, a surface, presenting; the engine's real shaders; other GPUs.

The choice: **Dawn, built by the project's own toolchain, as one DLL.**

- The device is written against Dawn's `webgpu.h` already: the browser's port is Dawn's.
- It builds with the engine's compiler for its 32-bit target, in the mingw ABI, with no runtime of another compiler.
- Both of its backends that matter ran: Vulkan and D3D12. wgpu-native's D3D12 did not.
- **Under Proton: Vulkan, asked for explicitly** (Dawn left alone picks D3D12 there). It ends cleanly, shows the real
  GPU, needs no stand-in for the HLSL compiler, and used 126 MB less address space than D3D12 through vkd3d-proton.
  The engine can tell Proton from Windows by `wine_get_version` in `ntdll.dll`.
- **On real Windows: Dawn's default, D3D12, with Vulkan as the fallback.** A candidate only, until the probe has run
  on a Windows PC (`probe-dawn.exe d3d12`, `probe-dawn.exe vulkan`, in the run dir on the test machine).
- wgpu-native is the fallback if carrying the Dawn patches is not wanted: no build at all, Vulkan only under Proton.

What it costs: a DLL of 13 MB beside the engine, the patches to carry on every roll of Dawn (12 lines today, in a
configuration its authors do not build), three more minutes in the kit's build, and the device's platform parts for
Windows (the surface of the game's window, the threads). `d3d8.dll` stays as the fallback: the engine asks the device
for the modern draws and draws as before without them.

### Step (f): the Windows engine on the engine's device

Built on 17 Nov 2026, and run under Proton only. Since the release's preparation it is what the engine of the
Linux app draws through ("The release").

- **What is compiled.** The device of the browser port as it is (`web/device`: `WebD3D8.cpp`,
  `WebD3D8Resources.cpp`, `WebGpuDevice.cpp`, `WebGpuShaders.cpp`, `WebFixedFunction.cpp`, `WebFormats.cpp`) goes
  into the Windows engine when the build is told where Dawn is (`-DCOMMANDERS_DAWN_DIR=<the package of
  native/kit/build-dawn.sh>`, which the kit's script of the engine gives it: the target `windows` of
  `tools/modern-render/build.sh` and of `tools/build-all`). Its classes implement the interfaces of the same
  `d3d8.h`. Its WebGL2 half compiles against headers of OpenGL ES that do nothing
  (`web/device/native/GLES3/gl3.h`, written by `make-gl-stub.py` from the Khronos headers) and never runs.
- **What is new**: `web/device/native/NativeDevice.cpp`, 400 lines, what the page and Emscripten were to the
  device: the instance, the adapter and the device of WebGPU, the surface of the game's window, the present (the
  browser presents a canvas by itself), the clock, a frame saved as a BMP.
- **How the engine takes it** (`DX8Wrapper::Init`): when `NativeDevice::Wanted` says so ("The release", how the
  engine chooses its device) the engine asks the device's `Direct3DCreate8` in place of the one of `d3d8.dll`; if
  the library is not beside the engine or no device starts, `d3d8.dll` draws. Dawn's DLL is linked to load at its
  first call, so an engine without it beside still starts.
- **The backend**: Vulkan under Wine and Proton (found by `wine_get_version`), the library's own choice on Windows;
  `COMMANDERS_GPU_BACKEND` names another. The surface presents at once (no wait for the display) unless
  `COMMANDERS_GPU_VSYNC=1`.
- **The render thread** is the one the engine has for `d3d8.dll` (`dx8threaded.cpp`,
  `COMMANDERS_RENDER_THREAD=1`), with what the device asks of a thread in the browser: its textures and surfaces
  keep their pixels on the CPU, where the game locks them, and what touches the GPU for them goes to the thread in
  order with the draws (`DX8Threaded::DeferToThread`, `RunOnThread`, `Device`). The device is made on the game's
  thread before the thread starts, and a call that the game waits for runs on the game's thread once the render
  thread has made every call before it: the two never run the device at once.
- **Since the release's preparation** (17 Nov, "The release" above): a lost device ends the engine with its
  reason and sends the next start to `d3d8.dll`; a window that changes its size is followed; the address space is
  measured; Dawn is built by the kit's own script; a match was played in the app.
- **Not there**: anything on real Windows, another GPU or the D3D12 backend. The cursor of Direct3D is not there
  either, and the game of Windows does not use it (it has the cursors of Windows, or its own drawn in the scene);
  the gamma of the options is the device's own work at its Present. No video and no mod was played on it.

## Risks

- **A picture that differs.** The fixed function has many corners (texture mappers, material passes, the order of
  blended draws). Each part keeps a switch, and frames of the benchmark are compared with the classic path of the
  same build. The switch is `?modern=` on the page, `--modern` for the engine, `COMMANDERS_MODERN` in the
  environment: 0 draws all as Direct3D 8 does, 1 (or nothing) has every part on, another number is the sum of the
  parts that are on (2 instanced rigid meshes, 4 shadow volumes).
- **Vertex shaders that read buffers.** The instances and light sets are storage buffers on WebGPU. A WebGPU of the
  compatibility mode on old mobile GPUs may give the vertex stage none; the WebGL2 path (instance attributes and a
  float texture) covers those.
- **Float textures and instancing on WebGL2/GLES3** are core, but slow or broken on some old drivers. The Mali-G72 of
  the tablet is the first device to check.
- **Two paths for one mesh.** While some passes of a mesh are instanced and others not, their vertices must land on the
  same pixels and depths. Step (a) keeps a mesh on one path within a flush, and the device's matrices are the same
  product on both.
- **The render thread's ring.** Instances travel through it as copies. A frame of tens of thousands of instances is a
  few megabytes; persistent buffers (e) take that away.
- **The native backend** may not exist for 32-bit Windows (see above); the fallback is the classic path there.

## How to build and measure

- `tools/modern-render/build.sh [WORKTREE | commit] <web windows server shell-linux>`: the tree on the build machine in
  `modern/tree` of its work folder, on the build cores at the lowest priority. `shell-linux` is the Linux app
  and its bundle for players, by the kit's script; a bundle of `WORKTREE` with uncommitted changes does not
  update itself to a site's version, so a run tests the app it was given.
- `tools/modern-render/bench.sh <label> [setups]`: the melee benchmark of that page, with `MODERN=0` for the classic
  path of the same build (or the sum of the parts that are on: 2 the rigid meshes, 4 the shadow volumes, 8 the
  skins, 16 the pass over the objects); one GPU run at a time (`gpu.lock`), on the cores reserved for measurements.
- `tools/modern-render/bench-native.sh <label> [detail]`: the same melee of the Windows engine that `build.sh`
  built (`windows`: the kit's script, the engine with its own device and Dawn's library beside it), under Proton,
  by the tree's `native/buildhost/test/bench-native.sh`. The engine draws by its own choice, through its device;
  `DEVICE=d3d8` asks for `d3d8.dll` of DXVK, which has no instanced draws (of the modern renderer only the pass
  over the objects runs there). `MODERN=` is `COMMANDERS_MODERN`, `POOL=` `COMMANDERS_POOL_THREADS`,
  `SNAPSHOTS=9,14` saves the frames at those seconds after the device started; `NO_LIBRARY=1`, `LOST_BEFORE=1` and
  `LOSE_AFTER=<seconds>` are the tests of the device's fallbacks.
- `tools/modern-render/desk.sh <label> <stand> [seconds]`: a match of the native Linux app on a desktop as a player
  has it (the tree's `native/buildhost/test/desktop-run.sh`), against a test stand of the suite, the engine
  downloaded from the stand's site; `CMDS` gives the desk its commands at their times (the size of the app's
  window, the other output), `LOSE_AFTER` loses the device in the match.
- `tools/modern-render/native-ab.sh <label> <stand> [parts]`: parts A, B and Q of the suite's `native-linux` (the
  Linux app in a headless gamescope: a match with a Gamma set, a new start that keeps it, the benchmark of the
  settings and a match after it), on the cores of the measurements. `APP=tree` takes the bundle of the tree's
  build in place of the kit's (`desk.sh` too); `LAYER=0` turns gamescope's layer for Vulkan off for the whole run
  by hand, `LAYER=on` gives the run a player's own `DISABLE_GAMESCOPE_WSI=0`; `DEVICE=` and `FAIL=` are the engine's
  `COMMANDERS_DEVICE` and `COMMANDERS_DEVICE_FAIL`; `SHOT=22` reads the app's window from the X server of the run's
  gamescope so many seconds after the app came, which shows the game's picture while Vulkan goes through X11
  (22 s is before the test types: with pictures at 30 and 36 s its chat line stayed empty and Esc brought no menu).
- `tools/modern-render/unit.sh [page] [lobby] [lobby-build]`: the unit tests of the engine page (`web/tests/page`)
  and of the lobby's worktree (`web/tests` of the lobby checkout), and the web lobby's build with its type check,
  as the suite's cases `engine-page` and `lobby` run them, of the trees as they are.
- `tools/modern-render/stand-web.sh <stand> [page] [lobby]`: this tree's engine page and the lobby worktree's web
  lobby into the site of a test stand, in place of the kit's; `tools/modern-render/coord.sh <label> <stand> <script>`
  then runs a browser check of the suite against it (`coord-renderer-default.mjs`, `coord-renderer-switch.mjs`, or
  `qa.mjs` with `BEFORE=<case>`), the script as it is in the working copy of `commanders-tools`.
- `tools/modern-render/webkit-bench.sh <label>` and `webkit-match.sh <label> <stand>`: the engine page's benchmark,
  and a case of the suite's browser driver as an iPad, in Playwright's WebKit. On the Linux test machine that WebKit gives the
  engine's worker no WebGL2 context ("The release", not verified).
- The engine's frame log says what the renderer did (`Frames: the modern renderer draws each frame …`, `the vertex
  shader extrudes …`, `… deforms …`, `the pass over the visible objects prepares …`), counts the draws of each part
  of the frame (`the draws of each frame by part`), and on WebGPU what its stream is made of.
- `PROFILE=4,8` with `bench.sh` writes Chromium's CPU profile of the run;
  `tools/modern-render/threads.py <trace.json.gz>` (on the test machine, where the trace is) shows every thread of it, the
  render thread too. The engine's thread is the one that hardly idles; `--thread <id> --around "A|B"` lists what the
  samples through a function were in.

## Results

`bench-gfx-p17-v2` (the melee, about 4000 units), the first 13 s of the recording, Very High, 1920×1080, the test GPU,
headless Chromium 141, the engine with threads and its render thread, on the cores reserved for measurements. Both sides of a row are the same
page, with `?modern=0` and `?modern=1`.

| 16 Nov 2026 | classic | modern | |
|---|---|---|---|
| WebGL2, step (a) alone | 23.5 fps, 1% low 20.2, engine 42.4 ms | 24.2 fps, 1% low 20.2, engine 41.3 ms | 18.9k → 13.6k draws |
| WebGL2, (a) + (c) | 23.3 fps, 1% low 20.0, engine 42.8 ms | 28.4 fps, 1% low 21.0, engine 35.0 ms | 18.9k → 11k draws |
| WebGPU, (a) + (c), with the stream fix on both sides | 23.4 fps, 1% low 20.6, engine 42.6 ms | 28.4 fps, 1% low 24.6, engine 35.2 ms | |
| WebGPU before the stream fix | 7.0 fps, 1% low 3.3 | 6.9 fps with (a) | 52 MB of stream a frame |
| WebGL2, (a) + (c) + (b) | | 30.8 fps, 1% low 25.7, engine 32.4 ms | 28.5 fps without (b), same page |
| WebGPU, (a) + (c) + (b) | | 30.3 fps, 1% low 26.1, engine 32.9 ms | 28.7 fps without (b), same page |
| WebGL2, all the steps with (g) | 23.6 fps, 1% low 20.8, engine 42.2 ms | 32.1 fps (31.7–32.3), 1% low 23.0, engine 31.1 ms | 18.9k → 10.4k draws |
| WebGPU, all the steps with (g) | 23.6 fps, 1% low 19.9, engine 42.2 ms | 33.0 fps (32.8–33.2), 1% low 28.0, engine 30.2 ms | |
| WebGL2, all the steps with (d) | 23.9 fps, 1% low 20.0, engine 41.8 ms | 40.0 fps (39.4–40.5), 1% low 32.1, engine 24.9 ms | 18.96k → 3.5k draws |
| WebGPU, all the steps with (d) | 23.3 fps, 1% low 19.9, engine 42.8 ms | 40.1 fps (39.9–40.5), 1% low 31.8, engine 24.9 ms | |
| WebGL2, all the steps with the treads | not measured again | 40.7 fps (40.5–40.9), 1% low 31.8, engine 24.5 ms | 18.96k → 2.86k draws |
| WebGPU, all the steps with the treads | not measured again | 40.9 fps (40.7–41.1), 1% low 32.5, engine 24.4 ms | |
| WebGL2, all the steps with (e) | not measured again | 41.1 fps (41.0–41.3), 1% low 32.4, engine 24.2 ms | |
| WebGPU, all the steps with (e) | not measured again | 41.1 fps (40.7–41.5), 1% low 32.7, engine 24.2 ms | |
| WebGL2, all the steps with the particles | not measured again | 42.1 fps (41.8–42.4), 1% low 33.3, engine 23.7 ms | |
| WebGPU, all the steps with the particles | not measured again | 42.1 fps (42.0–42.3), 1% low 33.2, engine 23.6 ms | |
| WebGL2, all the steps with the shadows and the terrain | not measured again | 43.3 fps (43.0–43.7), 1% low 33.8, engine 23.0 ms | 18.96k → 2.49k draws |
| WebGPU, all the steps with the shadows and the terrain | not measured again | 43.9 fps (43.4–44.1), 1% low 33.9, engine 22.7 ms | |

The tablet, measured on the device itself (17 Nov 2026): the lobby's benchmark at Low in the Android
app. The test APK is the merge of this branch at 47db86982 into `test/android-modern` (b59cb382c): the steps
(a), (c), (b), (g), (d), the treads and (e). The particles' walks, the shadows on the pool's threads and the
terrain's tiles out of view came after that commit and are not in it.

| 17 Nov 2026, the tablet | APK 0.3 | APK 0.4-test-modern | |
|---|---|---|---|
| the lobby's benchmark, Low | 4.9–6.0 fps | 10.59 fps | 1.8–2.2 times |

Step (g) by itself, the pass off and on (three runs a side on the page, two natively):

| 16 Nov 2026 | the pass off (`?modern=14`) | the pass on (`?modern=1`) | |
|---|---|---|---|
| WebGL2 | 30.7, 30.9, 30.9 fps; 1% low 25.4, 24.9, 25.4; p99 39.4, 40.2, 39.4 ms | 32.3, 31.7, 32.2 fps; 1% low 23.0, 22.7, 23.3; p99 43.5, 44.1, 43.0 ms | +4%, and slower slow frames |
| WebGPU | 30.1, 30.7, 30.1 fps; 1% low 26.6, 26.4, 26.6; p99 37.6, 37.8, 37.6 ms | 32.8, 32.9, 33.2 fps; 1% low 27.8, 28.1, 28.1; p99 36.0, 35.6, 35.6 ms | +9% |
| the Windows engine under Proton, d3d8 through DXVK | 27.0, 28.0 fps; 1% low 23.5, 22.4; the scene's draw 21.6, 20.8 ms | 28.9, 29.0 fps; 1% low 24.7, 23.8; the scene's draw 19.9, 19.8 ms | +5%; with 5 pool threads 29.1 fps, 19.5 ms |
| the page without the pool (`?pool=0`), the pass on | | WebGL2 28.4 fps, WebGPU 27.7 fps | the pass alone 3.0–3.6 ms on one thread |

Step (d) by itself, the sprites off and on (two and three runs; the page of both has the sort by counting and the
one walk of the particles, which have no switch):

| 16 Nov 2026 | the sprites off (`?modern=30`) | the sprites on (`?modern=1`) | |
|---|---|---|---|
| WebGL2 | 32.5, 32.4 fps; 1% low 22.2, 22.8; p99 45.1, 44.0 ms | 39.4, 40.2, 40.5 fps; 1% low 29.7, 33.2, 33.5; p99 33.6, 30.1, 29.9 ms | +23%; the browser's GPU process 25 → 13 ms a frame |
| WebGPU | 34.5, 34.5 fps; 1% low 28.8, 29.2; p99 34.7, 34.3 ms | 39.9, 40.5, 39.9 fps; 1% low 31.1, 32.5, 31.7; p99 32.1, 30.8, 31.5 ms | +16% |
| the Windows engine under Proton | | 29.4 fps, 1% low 24.8 (28.9, 29.0 before) | no sprites there: the sort and the walk alone |

The treads by themselves, their scroll in the instance off and on (three runs a side):

| 17 Nov 2026 | the scroll off (`?modern=62`) | the scroll on (`?modern=1`) | |
|---|---|---|---|
| WebGL2 | 39.2, 39.2, 39.7 fps; 1% low 30.9, 30.7, 31.9; p99 32.4, 32.6, 31.3 ms | 40.6, 40.5, 40.9 fps; 1% low 32.8, 30.8, 31.7; p99 30.5, 32.5, 31.5 ms | +3%; 3,515 → 2,860 draws |
| WebGPU | 39.4, 39.4, 39.1 fps; 1% low 30.8, 30.9, 30.5; p99 32.5, 32.3, 32.8 ms | 41.1, 40.9, 40.7 fps; 1% low 32.5, 33.0, 31.9; p99 30.7, 30.3, 31.4 ms | +4% |
| the Windows engine under Proton | | 30.0 fps, 1% low 25.7 (29.4 before) | no instanced draws there: a check that it runs |

Step (f), the Windows engine under Proton (Experimental 11.0) on the test GPU, the same melee, Very High, 1920×1080
in a headless gamescope, on the cores reserved for measurements, with the render thread but for the row that says not:

| 17 Nov 2026 | fps | 1% low | frame, p99 |
|---|---|---|---|
| `d3d8.dll` through DXVK, the classic path (`COMMANDERS_MODERN=0`) | 28.3 | 22.8 | 43.9 ms |
| `d3d8.dll` through DXVK, with the pass of step (g), all of the modern renderer that it can have | 29.5, 29.7 | 23.6, 24.3 | 42.3 ms |
| the engine's device, the classic draws (`COMMANDERS_MODERN=0`) | 18.4, 18.9 | 10.6, 12.7 | 94 ms |
| the engine's device, the modern renderer, on the game's thread (no render thread) | 33.2, 33.8 | 25.4, 23.4 | 39.5 ms |
| the engine's device, the modern renderer | 52.1, 52.1, 52.3, 52.0 | 38.9, 39.1, 39.4, 39.4 | 25.6 ms |

The engine's device with the modern renderer is 1.76 times `d3d8.dll` through DXVK at its best, and 1.84 times the
classic path there. The classic draws alone are slower on the engine's device than through DXVK: 19 thousand
draws a frame cost it more. The page of the same build has 41.1 fps on the same machine.

The shadows and the terrain, measured together on a quiet machine (17 Nov, later in the night; the same build
before them measured 42.6 and 42.8 fps then, where it had 42.1 two hours earlier). The shadows' step has no switch;
the terrain's is part 128.

| 17 Nov 2026 | before both | the shadows (`?modern=126`) | the shadows and the terrain (`?modern=1`) |
|---|---|---|---|
| WebGL2 | 42.6, 42.8, 42.4 fps | 43.6, 42.6 fps | 43.3, 43.0, 43.7 fps; 1% low 33.0, 33.9, 34.4; 2,490 draws |
| WebGPU | 43.0, 42.6, 42.8 fps | 43.9, 44.0 fps | 43.4, 44.1, 44.1 fps; 1% low 33.6, 34.3, 33.8 |
| the Windows engine on the engine's device | 53.7, 53.5 fps | 54.9 fps | 55.4, 55.3 fps; 1% low 41.0, 40.7 |

The shadows give 1–3%. The terrain's tiles give this PC nothing that the runs can tell on the page (370 draws a
frame less, where the engine's thread is the limit), and under 1% natively; they are for where the draws and the
fill are the limit.

The particles' step has no switch: the build before it against the build with it, three runs each on the page, two
on the Windows engine.

| 17 Nov 2026 | before (step (e)) | with the particles' step | |
|---|---|---|---|
| WebGL2 | 41.3, 41.1, 41.0 fps; 1% low 31.9, 33.2, 32.0 | 42.4, 41.8, 42.1 fps; 1% low 33.5, 33.3, 33.0 | +2.4% |
| WebGPU | 40.7, 41.1, 41.5 fps; 1% low 32.3, 32.6, 33.2 | 42.0, 42.3, 42.0 fps; 1% low 33.9, 33.0, 32.8 | +2.5% |
| the Windows engine on the engine's device | 52.1, 52.1, 52.3, 52.0 fps; 1% low 38.9–39.4 | 53.7, 53.5 fps; 1% low 40.1, 40.3 | +2.9% |

Step (e) has no switch: the build before it against the build with it, three runs each.

| 17 Nov 2026 | before (the treads) | with (e) | |
|---|---|---|---|
| WebGL2 | 40.6, 40.5, 40.9 fps; 1% low 32.8, 30.8, 31.7 | 41.3, 41.1, 41.0 fps; 1% low 31.9, 33.2, 32.0 | +1% |
| WebGPU | 41.1, 40.9, 40.7 fps; 1% low 32.5, 33.0, 31.9 | 40.7, 41.1, 41.5 fps; 1% low 32.3, 32.6, 33.2 | within the runs' spread |
| the Windows engine under Proton | 30.0 fps, 1% low 25.7 | 29.5 fps, 1% low 24.3 | within the runs' spread |

- **Step (a).** 715 instanced draws a frame stand for 5,830 mesh draws. The gain on this machine is small because
  the frame waits for the engine's thread, and a draw costs that thread little once the render thread makes the
  calls: the render thread idles 43% of the time. Where the render thread is the limit (the tablet: 58% of it is
  the uniforms of each draw) the same change removes that work; the tablet's row is above, for all the steps
  together.
- **Step (c).** 7,400–8,100 volumes a frame in about 900 instanced draws, none built on the CPU. `DoShadows` went
  from 21% of the engine's thread to 8.5% (the decal shadows 3.5%, the checks of the casters 2.5%).
- **The stream fix** (WebGPU, both renderers): the lock of a dynamic buffer goes into the stream once for all its
  draws. The sorted pool took all the vertices of its runs again for each run.
- **Step (b).** 570–600 skins a frame in 20–24 instanced draws with 11.2–11.5 thousand bones; the CPU deforms
  none in the melee.
- **Step (g).** The pass prepares 1,730–1,780 objects a frame, and 6,600–7,200 of their meshes are drawn from
  their slots with no render task. The threads' part takes 0.85–1.1 ms of the engine's thread a frame with the
  three pool threads, 3.0–3.6 ms without them (`?pool=0`). In the profile of the engine's thread
  `renderOneObject` went from 10.9% to 3.8% (`MeshClass::Render` from 5.0% to 1.8%), the mesh flush from 4.8% to
  3.2%, `Hierarchy_Update_Apart` from 2.4% to 0.2%; the pool's threads idled 97.6% before and 96.2% with the pass.
  - In the browser four threads do about three milliseconds of one thread's work in one millisecond of the
    engine's thread: the pool's threads wake late for so short a piece of work, and the engine's thread does more
    than its quarter.
  - On WebGL2 the average rose and the slowest frames got slower in every run (the table). WebGPU and the Windows
    engine do not show it. The cause is not found. The threads' part of the pass is not it by itself: its longest
    time in an interval of the log was 3.1–3.6 ms on both APIs. With the skins left to the CPU (`?modern=22`
    against `6`, two runs each) the pass gives WebGL2 nothing on average, 28.2 against 28.3 and 28.5 fps, with the
    same slower tail: p99 54 against 48 ms, 1% low 18.5 against 20.7. Two facts fit this and prove nothing yet. On
    WebGL2 the browser's GPU process is busy 25 ms of a 31 ms frame (7–8 ms on WebGPU), on the six cores where the
    pool's threads then run too. And `NetAuthority::WorkerPool::parallelFor` returns only when every thread of the
    pool has woken and reported, so each use of the pool costs the engine's thread at least the slowest wake-up;
    the pass is one more use in a frame.
  - Natively the pass is all that the modern renderer does (`d3d8.dll` draws as before): the lights and the tests
    of the frustum on the pool's threads took 1.1–1.7 ms off the scene's draw. Two more pool threads gave nothing
    on the six cores of the measurement, where DXVK's threads run too.
- **Step (d).** The pool's 1,080 nodes and 12,900 triangles of a frame at the peak go in 28 runs, 14 of them draws
  of sprites (6 runs in the quieter half of the window), where they were 6,900; 10,000 vertices of lit meshes are
  lit by the pool; 22 triangles a frame have no slot for their texture. The frame has 3,500 draws, the particles
  and the pool 56–86 of them. On the engine's thread the flush of the pool went from 9.0% to 4.3% with the sprites
  (the sort by counting takes more of the rest), in a frame a fifth shorter.
  - WebGL2 gained the most, and its slow frames went: the browser's GPU process, which ran the draws, was busy
    25 ms of a frame and is at 13 ms. The slower slow frames that the pass of step (g) brought to WebGL2 (below)
    are not there with the sprites: p99 30 ms where it was 44 ms, 1% low 33 where it was 23.
  - The sort, the lists and the one walk of the particles gave WebGPU 33.0 → 34.5 fps and WebGL2 32.1 → 32.4 before
    the sprites.
- **Step (e).** In the profile of the engine's thread `HLodClass::Update_Sub_Object_Transforms` went from 5.0% to
  4.2%, the pool's work under the scene from 3.6% to 3.5%, the test of the objects against the frustum from 2.0%
  to 1.7%. The pool's threads compute a fifth fewer hierarchies; they idled before.
- **The treads.** 790–800 instanced draws a frame stand for 6,750–7,700 mesh draws, 840–1,020 of them with the
  scroll of their texture in their instance; no rigid mesh stays a draw of its own for an override, 87 do under a
  material pass. The frame has 2,860 draws where it had 3,515, and the engine's thread takes 24.5 ms of it where
  it took 25.4.
- **Frames.** Classic and modern side by side, on the test machine in `modern/results/compare/` of the test work folder:
  `d-webgl-12s.png`, `d-webgpu-12s.png` (and `-6s`) after (a) and (c), `b-*.png` after (b), `g-webgl-12s.png`,
  `g-webgpu-12s.png` (and `-6s`) with (g), `s-webgl-12s.png`, `s-webgpu-6s.png`, `s2-webgpu-12s-top.png`,
  `s2-webgl-6s-right.png` with (d): the fire, the smoke, the sparks, the tracers and the rotors as before. The
  particles of two runs are not the same particle for particle (their random numbers go by the frames), so the
  frames of (d) are compared by what they show, not pixel by pixel. The same units, lights and shadows. WebGPU shows wider dark wedges of
  shadow than WebGL2 at Very High, and the roof of a storage tank green where WebGL2 has it grey, on both paths;
  that was so before this branch.
- **A fault of step (b), found and fixed with (g)** (3b3e0e954): the fill of a rigid mesh's instance still cleared
  three reserved words after (b) made the third the first bone, and wrote a zero into the first element of the
  next instance's world matrix, or past the array. The frames of (b) were compared before the fix.

The draws of a frame by part, with (a) and (c) (the frame log's line; two intervals of the run). With (b) the skins
are 20–24 draws, and the frame 10.4 thousand:

| part | draws a frame |
|---|---|
| particles and the sorted pool | 3,700–7,000 |
| rigid meshes | 1,700–1,950 (about 700 instanced draws, 830–1,080 meshes of their own, material passes) |
| shadow volumes | 860–915 (5,800 before (c), and 10,400 volumes in the dynamic batch) |
| skins | 570–600 |
| terrain | 575–590 |
| water, the interface and the rest | 250–350 |

The engine's thread after (a) and (c) (Chromium's sampling profiler, inclusive): `GameLogic::update` 25%
(`PuppetWorld::update` 21%), `RTS3DScene::Render` 48% (`Flush` 35%: the sorted pool 9%, shadows 8.5%, particles
5.5%, the mesh flush 5%; `renderOneObject` 12%), the walk of the drawables 11%, the view's update 7%, the particle
update 6%.

With all the steps to (e), the treads too (17 Nov, WebGL2): `GameLogic::update` 26% (the positions of the objects
set from the server's 4.5%, the partition 2.8%), `RTS3DScene::Render` 39% (`Flush` 24%: shadows 9.3% (the decal
shadows 3.6%, the update of the volumes 2.7%), the draw of the particles 6.7%, the pool 2.6%, the objects that
wait for the stencil 2.4%, the mesh flush 1.4%; `Customized_Render` 15.5%: the pool's work 3.1%, the terrain 2.5%
and its update 1.6%, `renderOneObject` 1.9%, the test against the frustum 1.7%), the walk of the drawables 14.8%
(`Drawable::draw` 8.4%, the icons after the draw 4.9%), the particles' simulation 6.5%, the interface 3%. The
pool's threads idle 95%, the render thread 68%.

With all the steps to (d), the sprites (before the sort by counting and the one walk of the particles):
`GameLogic::update` 27%, `RTS3DScene::Render` 41% (`Flush` 25%: shadows 9.0%, the draw of the particles 6.5%, the
pool 4.3%, the objects that wait for the stencil 2.4%, the mesh flush 1.7%; `Customized_Render` 16%), the walk of
the drawables 13%, the particles' simulation 6.6%. The pool's threads idle 94.3%.

With all the steps to (g): `GameLogic::update` 26%, `RTS3DScene::Render` 43% (`Flush` 27%: the sorted pool 9.0%,
shadows 7.7%, particles 5.7%, the objects that wait for the stencil 2.1%, the mesh flush 1.5%;
`Customized_Render` 15.5%: the terrain 3.4%, the pool's work 4.3%, the test of the objects against the frustum
1.7%), the walk of the drawables 12% (`Drawable::draw` 7.2%), the particle update 6.6%. The particles and the
sorted pool are now the largest part of the renderer's own work: step (d).
