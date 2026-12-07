# Zero Hour in the browser: feasibility and plan

An experiment of the branch `experiment/web-port`: the engine of Zero Hour of this fork, compiled
to WebAssembly with Emscripten, drawing with WebGL2, so that a player plays it in a browser. It
does not touch the work of the other branches; the build lives in `web/` and in `build/web`.

## The game data

The data stays with the player. The page asks for the folder of an installed game (the File
System Access API, or `<input type=file webkitdirectory>`), and the engine reads the `.big`
archives and the loose files of `Data/` and `Maps/` straight from the `File` objects of that
folder, in the browser of the player. Nothing of it is uploaded, copied to a server, cached by the
page, put into the build, the repository or a site. The page carries no name or mark of the
publisher of the game.

A Zero Hour install of Steam holds the archives of Generals in `ZH_Generals/`; other installs have
Generals in a folder of its own beside it. The page finds both (`INIZH.big` and `INI.big`, the
shallowest of each), mounts them at `/game/zh` and `/game/generals`, and the registry of the
compatibility layer answers the install path of Generals with `/game/generals/`.

## What stands in the way

| Part | In the engine | In the browser |
|---|---|---|
| Windows API | `PreRTS.h` includes ~35 Windows headers; time, files, registry, critical sections, message boxes | The compatibility headers of the Linux server (`linux-server/compat` of `feature/linux-server`), copied to `web/compat`: wasm32 has the sizes of Win32 (`int`, `long` and pointers of 32 bits), so their i686 branch fits as it is |
| Wide strings | `wchar_t` of two bytes, the files of the game are UTF-16 | `-fshort-wchar` with the wide functions of 16 bits of the Linux server (`wchar16.cpp`), which replace those of musl |
| Direct3D 8 | `DX8Wrapper` and the rest of WW3D2 call ~75 methods of the D3D8 interfaces: render and texture stage states, FVF buffers, `DrawIndexedPrimitive`, `DrawPrimitiveUP`, locks of textures and surfaces, `CopyRects`, render targets, a few pixel and vertex shaders | A D3D8 device of our own on WebGL2 (below) |
| D3DX | Textures, surface copies, mip filtering, shader assembly | The functions that WW3D2 calls, on the CPU (as `ServerD3DX.cpp` of the Linux server, with real pixel work) |
| GDI fonts | `FontCharsClass` draws glyphs with GDI into a bitmap | A 2D canvas of the worker (`OffscreenCanvas`) draws each glyph with a system font of the same name, the engine copies its alpha |
| Miles | `MilesAudioManager` | First the null audio; later a WebAudio manager (below) |
| Bink | Intro, campaign briefings | Cut: no videos |
| DirectInput, window messages | `DirectInputKeyboard`, `Win32Mouse` fed by `WndProc` | The page forwards DOM events to the worker; the mouse gets them as the same window messages, the keyboard as DirectInput scan codes |
| Threads | The texture loading thread of WW3D2, GameSpy threads, the screenshot thread | One thread: textures load in the foreground; GameSpy, screenshots cut |
| Networking | LAN (UDP), GameSpy, the authoritative client (UDP) | Cut. Later: the WebSocket tunnel of the lobby (`/play/{match}`), since a browser has no UDP |
| x86 code | Inline asm under `_MSC_VER`/`__i386__`, SSE intrinsics | Their portable branches; the math stays deterministic (`gamemath`), and wasm floats are IEEE like SSE2 |
| Memory | The game uses ~0.5–1 GB | wasm32 grows up to 4 GB; the archives are not loaded into memory but read in pieces |
| Main loop | `GameEngine::execute` loops until the game quits | One `GameEngine::update` per animation frame of the browser (`emscripten_set_main_loop`) |

Nothing of this needs the parts that the project cuts anyway: the tools, the web browser of the
shell, GameSpy, the IME, the crash dialogs.

## Rendering: a D3D8 device on WebGL2

Three ways:

1. **A D3D8 device of our own, on WebGL2.** Classes that implement `IDirect3D8`,
   `IDirect3DDevice8`, textures, surfaces, vertex and index buffers, the part of them the game
   calls. `DX8Wrapper` and all of WW3D2 stay as they are. The fixed function pipeline (transforms,
   lights, materials, fog, the texture stage combiners, alpha test) becomes GLSL ES 3.0 shaders
   generated for each combination of states and cached. The caps report no pixel and vertex shaders,
   so the engine takes its fixed function paths (`W3DShaderManager` has them for old cards).
2. **A D3D8→D3D9→GL chain of existing layers** (d3d8to9 and a D3D9 on GL of the ports of other
   games): two layers of foreign code, made for desktop GL, not for WebGL and wasm.
3. **A W3D renderer of its own on WebGL** (as OpenSAGE redraws W3D in C#): the whole of WW3D2 and
   of the W3D device rewritten. Far too much.

The first is the way: the surface is known from the calls of the game, and the ports below took it
too.

The device keeps:
- vertex buffers as copies in memory plus a GL buffer, uploaded on unlock (dynamic buffers of
  WW3D2 are locked with `D3DLOCK_DISCARD`/`NOOVERWRITE` every frame);
- the FVF layout of the current vertex shader handle (`SetVertexShader(FVF)` of DX8), mapped to
  vertex attributes; `DrawPrimitiveUP` through a streaming buffer;
- textures in the D3D formats of the game: DXT1/3/5 through `WEBGL_compressed_texture_s3tc` (CPU
  decoding without it), 16-bit formats (565, 1555, 4444) and 8888 converted to RGBA8 on unlock;
- the render states and the stage states as a key of the generated shader plus its uniforms;
- the coordinates of D3D: the projection is fixed up from D3D clip space (z in 0..1) to GL, the
  pixel centers keep the half pixel of D3D for the 2D art, the back buffer is drawn upside down
  into the canvas at present, or the viewport flipped.

## Threads and the main loop: the engine in a worker

The engine runs in a dedicated Web Worker, not on the page:

- A worker reads the `File` objects of the chosen folder synchronously (`FileReaderSync`), which
  Emscripten's `WORKERFS` does: the engine opens and reads files as on Windows, without copying
  4 GB of archives anywhere. On the page itself only asynchronous reads exist, which would need
  Asyncify or JSPI through the whole file code.
- The canvas goes to the worker as an `OffscreenCanvas` with WebGL2.
- Loading a map takes seconds of one frame; in a worker that blocks no page.
- One thread, without `SharedArrayBuffer`: no COOP/COEP headers are needed, static hosting works.
  pthreads stay possible later, if the logic or the loading need them.
- Input events come from the page with `postMessage` and are queued between frames; the frame
  loop gives control back to the worker each frame (`requestAnimationFrame` of the worker).
- Sound: WebAudio exists only on the page, so the worker would send each sound (its data, once,
  and play, stop, volume, position commands) to the page, which plays it with an `AudioContext`.

## Input

The page listens on the canvas: mouse moves and buttons (with pointer coordinates scaled to the
resolution of the game), the wheel, keys (`KeyboardEvent.code` to DirectInput scan codes), and
hides the system cursor over the canvas; the game draws its own cursor (W3D or polygon mode of
`W3DMouse`). Right-click menus and the browser's keys that the game needs (F-keys, Tab) are
suppressed while the canvas has the focus.

## The ports of others

- **GeneralsX** (fbraz3) and the Linux port of Fighter19 before it: Linux and macOS with SDL3,
  DXVK (D3D8→Vulkan), OpenAL or MiniAudio, FreeType, 64-bit. Not for the web: no Vulkan there.
- **GeneralsXWeb** (meerzulee, write-up at mrz.sh): GeneralsX compiled to wasm, with a D3D8→WebGL2
  layer of its own ("d8web") of the same kind as above: the interfaces the game calls, fixed
  function state as generated GLSL cached per state, DXT through S3TC, luminance formats expanded
  on the CPU. One thread, a `requestAnimationFrame` loop, no SharedArrayBuffer. The archives are
  copied into the private storage of the origin (OPFS, ~1.9 GB) before the first start. Their
  lessons: `CLOCK_BOOTTIME` does not run in Emscripten; a WebGL context with `alpha: true` shows
  the alpha that the engine leaves in the back buffer (black triangles); two copies of `INIZH.big`
  must not both mount; the first parsing of the INI files takes most of a minute.
- **wasm-generals** (origami): GeneralsX on wasm with WebGPU, a synchronous worker and a
  SharedArrayBuffer bridge for files streamed from the local disk, so HTTPS with COOP/COEP.
- **d3d9-webgl**: D3D9 fixed function over WebGL2 for Emscripten; its author calls the fixed
  function shaders the longest part of the work.

What this port does differently: it builds on this fork (the authoritative client included, for the
later network play), with the compatibility layer of the Linux server instead of SDL3, and reads
the folder of the player in place instead of copying it.

## Stages

1. This plan.
2. The engine compiles and links to wasm: `web/CMakeLists.txt` takes the lists of sources of the
   game, as `linux-server/CMakeLists.txt` does; what does not port is cut, not wrapped.
3. The page: the player picks the folder, the worker mounts it, the engine starts, reads the
   archives and the INI files, and logs to the page.
4. The D3D8 device on WebGL2: the shell draws (the main menu, its shell map behind it).
5. Mouse and keyboard; then sound through WebAudio; then a skirmish against the AI.

Later, not in this experiment: network games through the WebSocket tunnel of the lobby, the videos.

## Where it stands (2 November 2026)

All five stages run, in Chromium on an Apple Silicon test machine:

- The engine is one 6–7 MB wasm (`build/web/page/commanders.wasm`) with its 100 KB loader, beside
  the page; nothing of the game is in the build or the repository.
- The page takes the folder of the player in place: `File` objects mounted with WORKERFS and read
  in pieces by the worker. Tested through Blobs as the picker gives them (`?dev=blob`) and with the
  ranges of `web/serve.py` (`?dev`); the pickers themselves need a person to click them.
- The shell and its shell map, the menus, the skirmish setup and a game against the AI draw on WebGL2
  through the D3D8 device, at the 30 frames of the game, with DXT textures, the fonts of the canvas,
  the cursor of the game. Resolutions change in the options (a reset of the device).
- Mouse, keys and the double click arrive as on Windows; selection, building and the menus of the
  game work.
- Sound: the effects, the speech and the music through WebAudio on the page.
- The options, replays and saved games stay in IndexedDB of the site.

What does not, or not yet:

- The load screen of a map stays still: the map loads in one frame of the worker, which shows its
  frames only between them. JSPI (Chrome) could let the load hand frames back.
- The detail is the lowest that the engine picks for a card it does not know (no pixel shaders): no
  shader water, no screen filters; the fixed function paths of old cards draw instead.
- User clip planes (the reflections of the water) and point sprites are not there.
- No videos (Bink), no LAN games or matches of GameSpy (no UDP in a browser), no IME. The matches of
  the authoritative servers do run, through the WebSocket tunnel of the lobby (below).
- `AsciiString::format` with `%ls` goes through musl, whose wide strings have four bytes: such texts
  (in the debug log only, as far as seen) come out empty.
- Only Chromium was tried. Firefox and Safari have OffscreenCanvas with WebGL2 and S3TC on desktops,
  but were not run.

## Matches of the authoritative servers (3 November 2026)

The engine plays the matches of the servers of Commanders Online inside the browser lobby, which
loads the page in a frame and drives it through `window.commanders` (`MATCHES.md`): it starts a match
from a ticket and leaves it, mounts the Community Patch by URL as `-mod` (data checksum B649B667), and
takes custom maps. The authoritative client sends its datagrams as WebSocket messages to the tunnel
of the lobby. After a match the engine stays up for the next one, and it can pause while the player
is in the lobby.

Tried in this tab: the patch and its checksum; the tunnel opening to a local test lobby (the
server of that test spoke another protocol version and dropped the hellos, which the later merge of
`feature/authoritative-server` fixed); start, leave and the natural end of a match against a tunnel
that does not answer, twice in one engine; pause; the cursor. A whole match through a real lobby and
server is not yet run in the browser. After a match of the server the shell shows no menu (on the
desktop the lobby covers the game there); the browser lobby hides and pauses the engine instead.

Found on the way in the game itself: the skirmish menu looked up the windows of MAX_SLOTS slots,
which the authoritative server makes 40, for a layout of eight rows, and called a missing window
through null; the Windows client of `feature/authoritative-server` crashes there too. The fix is in
`SkirmishGameOptionsMenu.cpp` of this branch.

## Speed on a Mac (3 November 2026)

A player on a Retina Mac had about 20 FPS where Linux had plenty. Measured in a skirmish on an Apple Silicon test machine,
with the timer queries of WebGL (the log says, every 30 seconds, the frames, the engine, the draws, the
uploads and the GPU time; `commandersProfileFrame()` in the console logs the GPU time of each draw of
one frame):

| 3456×2160 | before | after |
| --- | --- | --- |
| frames per second | 18.6–24 | 49.8 (the limit of the skirmish was 58) |
| GPU per frame | 26–36 ms | 6.1–6.4 ms |
| engine per frame | 40–53 ms, nearly all of it waiting for the GPU | 2.7 ms |
| buffer updates between draws | 69 | 0 |

The CPU was never the cost: the engine and its WebGL calls take 1–3 ms a frame. The cost was the GPU of
tiles, and how ANGLE drives it through Metal. The engine writes its dynamic vertex and index buffers
again for most draws. Each such write into a buffer that earlier draws of the frame still read
(glBufferSubData) split the render pass: the GPU stored the whole frame and loaded it again. At Retina
size that happened dozens of times a frame. GPUs that draw without tiles, as on most Linux machines,
never pay that. Each draw from a dynamic buffer now takes its part into a buffer of its own, given whole
(`WebDevice::streamVertices`).

The textures written in a frame (2–3 levels) were also tried, by uploading them before the frame draws.
The GPU time did not change, so that was left out. A WebGPU backend would not change the GPU work of
these frames, so it would not make them faster. It is still the renderer to come (see below).

## The renderer on WebGPU (plan, 3 November 2026)

The device moves from WebGL2 to WebGPU, and WebGL goes. Speed is not the reason: on the machine above the GPU
does the same work either way. The reasons:
- WebGPU has no ANGLE translation in between;
- the browsers are building on it;
- WebGPU has what WebGL lacks: copies of the frame on the GPU (the heat haze), compute, and timestamps
  that do not need an extension.

### The way

The device stays a Direct3D 8 of our own; WW3D2 and `DX8Wrapper` do not change. It keeps:
- the CPU copies of textures, surfaces and buffers that the engine locks;
- the tracking of the render and stage states;
- the shader keys of the fixed function (`WebFF::Key`).

Only what draws them changes:
- **The API:** `webgpu.h` in C++, from the `emdawnwebgpu` port of Emscripten (Dawn v20260423, which
  Emscripten fetches at the first build; `-sUSE_WEBGPU` is gone). A device of its own on the JS side would
  only move the same code into JavaScript.
- **Start:** adapters and devices are asked for asynchronously, while the engine starts synchronously.
  So the worker asks for both before it starts the engine (`powerPreference: 'high-performance'`; the
  features `texture-compression-bc`, and `timestamp-query` when there is one). It passes the device as
  `Module.preinitializedWebGPUDevice`, which `emscripten_webgpu_get_device()` takes. The worker
  configures the `webgpu` context of the OffscreenCanvas, and each `Present` imports the current
  texture of the canvas.
- **The switch:** a canvas has one kind of context, so the page picks before it hands the canvas over.
  `?gpu=webgpu` or `?gpu=webgl`. While WebGPU is young, the default is WebGL2. Then WebGPU becomes the
  default, with WebGL2 when there is no `navigator.gpu` or no adapter (done in the lobby,
  which asks the page for WebGPU: MATCHES.md, "A start on WebGPU"). Both backends are in the one
  build. The log names the adapter as it names the renderer of WebGL now:
  `WebGPU: vendor, architecture, description`.
- **The code:** a backend under the same COM classes. `WebD3D8.cpp` keeps the state tracking. The
  resources get a WebGPU object beside the GL one, and each backend has its own:
  - draw;
  - upload;
  - pass handling.
  The WebGPU backend is `WebGpuDevice.cpp`, and its shaders come from `WebGpuShaders.cpp`. When WebGL
  goes, the GL halves go with it.

### Direct3D 8 on WebGPU

| Direct3D 8 | WebGPU |
| --- | --- |
| Render states: blend, color write mask, depth test, write and function, ZBIAS, stencil, cull | Baked into the pipeline. The pipeline key is the shader key plus: the vertex layout (FVF, stride), the topology (and the index format of strips), these states and the formats of the targets. The pipelines are cached by key; their shader modules are cached by shader key. A new key costs a stall the first time it draws. Later, the keys of a run are kept and made in advance with `createRenderPipelineAsync` at the next start. |
| Viewport, stencil reference | Dynamic states of the pass. The viewport is clamped into the target, which WebGPU requires. |
| Fixed function (transforms, lights, materials, fog, the stage combiners, alpha test) | WGSL generated from the same key: a port of the GLSL generator of `WebFixedFunction.cpp`. The alpha test is a `discard`. D3DCOLOR vertices are `unorm8x4`, read as `.bgra`. |
| Clip space and rows | As Direct3D: z is 0..1, and the rows of the framebuffer come top first. The fix-up of the projection goes, along with the flip at present. The half pixel of D3D stays (`u_pixelOffset`). Winding is as in D3D (cull CCW = front face cw, cull back). |
| Uniforms | A uniform ring of the frame. A draw writes the groups that changed (transform; material and lights; fog and pixel) at 256-byte offsets, bound with dynamic offsets (bind group 0). The ring is written once per frame, before the submit. |
| Textures and samplers of the stages | Bind group 1: four stages, each a view and a sampler. Groups are cached by texture and sampler, and dropped with the texture. Samplers are cached by address, filters and anisotropy. Border addressing becomes clamp, as now on WebGL. A LOD bias is applied in the shader. |
| DXT1/3/5 | `bc1/bc2/bc3-rgba-unorm` with `texture-compression-bc`, which Apple silicon Macs and desktop GPUs have. Without it, or when the top level is not a multiple of 4 (which WebGPU requires), the CPU decodes to RGBA8, as now. |
| A8R8G8B8, X8R8G8B8 | `bgra8unorm`, without the swizzle on the CPU. |
| R5G6B5, A1R5G5B5, A4R4G4B4, A8, L8, A8L8 | RGBA8, converted on unlock as now. WebGPU has no packed 16-bit formats. |
| Static vertex and index buffers, textures | `queue.writeBuffer` / `queue.writeTexture` on unlock. In WebGPU these writes land before the whole command buffer of the frame runs. So a resource written again after a draw of the same frame used it makes the device submit what it has first (a stats counter; expected rare). |
| Dynamic buffers (`D3DLOCK_DISCARD`/`NOOVERWRITE`, written again between draws) | They are never written in place. Each draw appends its range to the stream buffer of the frame (`VERTEX\|INDEX\|COPY_DST`), as `streamVertices` does now on WebGL. The stream is written once before the submit. The order is right, and nothing splits a pass. |
| `DrawPrimitiveUP`, `DrawIndexedPrimitiveUP` | The same stream. |
| Triangle fans | WebGPU has none: they become triangle lists, with indices made into the stream. |
| `Clear` | A clear of a whole target at the start of a pass becomes the `loadOp` of the pass, which is the cheapest for tiles. Other clears (a viewport, rects, later in a pass) draw a quad with a clear pipeline, which writes the color, the depth or the stencil asked for. |
| `SetRenderTarget`, back buffer, depth buffer | One render pass per pair of targets. It begins at the first draw or clear and ends at a change of target, a copy, or `Present`. Render-target textures are `RENDER_ATTACHMENT\|TEXTURE_BINDING\|COPY_SRC`; depth buffers are `depth24plus-stencil8`. |
| `CopyRects` between GPU surfaces | `copyTextureToTexture`. This gives the heat haze (`HeatEffects`, `W3DSmudge`) the copy of the picture that it lacks on WebGL. |
| Reading pixels back (`CopyRects` from a target into memory, `GetFrontBuffer`, lock of a target) | WebGPU reads back only asynchronously (`mapAsync`), and the frame loop of the engine cannot wait in the worker. Only screenshots need pixels on the CPU. On WebGPU, the screenshot copies the back buffer into a buffer at `Present`, and the file is written when the map completes, a frame later. A lock of a render target fails (`D3DERR_INVALIDCALL`), as no path of the game needs one. |
| `Present` and gamma | The back buffer is a texture of the canvas's format. With the identity ramp, `Present` copies it into the texture of the canvas. With another ramp, it draws it through the ramp as a 256×1 texture. That replaces the SVG filter of the page. |
| GPU timer queries | `timestamp-query`: the start of the first pass and the end of the last, resolved into a buffer that is read a few frames later, as now. Chrome rounds them to 100 µs without its developer flag, which is enough for the time of a frame. `commandersProfileFrame()` draws its frame with one pass per draw. |
| Device loss, errors | The `crashed` event with the reason. The first uncaptured errors go to the log. |

### The order

1. **This plan.**
2. **The backend behind `?gpu=webgpu`**, until it matches WebGL2. It must pass:
   - the shell map and a skirmish;
   - a match of the servers (`audible.mjs`);
   - particles, UI, radar, shadows, water;
   - gamma, screenshots;
   - a change of the resolution;
   - the texture settings.
   It is then measured against WebGL2 on the Apple Silicon test machine, at 3456×2160 and at 1600×900: frames, engine time
   and GPU time.
3. **WebGPU by default, with WebGL2 behind it** where there is no WebGPU.
4. **WebGL goes** once WebGPU runs in the browsers of the players. As the
   [implementation status](https://github.com/gpuweb/gpuweb/wiki/Implementation-Status) of the gpuweb
   wiki states it:
   - **On by default:** Chrome and Brave on macOS and Windows (since 113), and on Android 12+.
   - **Linux:**
     - on by default for Intel Gen12+ (Chrome 144) and for NVIDIA on Wayland with driver 535.183.01+
       (Chrome 147);
     - AMD and the other GPUs need a flag (`chrome://flags/#enable-unsafe-webgpu`, with Vulkan).
     - Firefox on Linux has no WebGPU.
   So before WebGL goes:
   - the browser of the Linux machine is checked;
   - if its GPU still needs a flag, the lobby's gate for the game folder tells players without WebGPU
     what to do: the flag, or another browser.

### Where it stands (3 November 2026)

`?gpu=webgpu` draws with WebGPU (`WebGpuDevice.cpp`, `WebGpuShaders.cpp`). The default is still WebGL2.

What runs on WebGPU, on the Apple Silicon test machine (Chrome):
- the shell map and the menus;
- a skirmish, with a change of the resolution in it;
- a match of the servers through the lobby. `audible.mjs` passed:
  - the match shows, with the camera at the base;
  - the settings page over it, the volumes, the menu;
  - the clicks on the radar.

What it has:
- one render pass a frame;
- no buffer written between the draws;
- no errors of the device.

The GPU time, against WebGL2 on the same machine, the same map (Alpine Assault) and the same start, in the
first seconds of a skirmish at the limit of 30 frames. The army is random, so the bases differ:

| GPU per frame | 1600×900 | 3456×2160 |
| --- | --- | --- |
| WebGL2 | 6.0 ms | 8.8–9.0 ms |
| WebGPU | 4.0–4.3 ms | 5.0–5.4 ms |

The engine takes 1.2 ms a frame on WebGL2 and 1.3–1.5 ms on WebGPU. Each call of webgpu.h goes into
JavaScript, as the calls of GL did. The two GPU times are not measured alike:
- WebGL2 times the whole frame, with the copy into the canvas;
- WebGPU sums the passes, without that copy.

The gamma of the options:
- On WebGPU, `Present` draws the back buffer into the canvas through the ramp, as a texture of 256 texels.
  In a match through the lobby, Gamma 10, 50 and 90 give a picture of mean brightness 19, 37 and 78.
- On WebGL the page still applies the ramp to the canvas as an SVG filter.

The heat haze of the microwave tank and the GPS scrambler: the only smudges of the game and of the
Community Patch.
- It copies the picture into a render target texture each frame. Copies between render targets now
  stay on the GPU on both backends: `copyTextureToTexture` on WebGPU, `glBlitFramebuffer` on WebGL.
- Before, WebGL refused the copy. Its test still said yes, so the haze drew from a texture that was
  never written.
- Not yet looked at in a match.

`commandersProfileFrame()` profiles one frame on WebGPU too: each draw in a pass of its own, with
timestamps. Passes of their own cost a GPU of tiles more than one pass of the frame does. So the times
show what the draws cost next to each other, not what the frame costs.

The canvas has the format that the browser prefers:
- `bgra8unorm` on the Mac and Windows;
- `rgba8unorm` on Linux and Android.
The back buffer and the render targets take that format, so that they copy into the canvas. `gpuformat=rgba8unorm` forces the format of Linux elsewhere. On macOS
with it, a match through the lobby has the right colors and the gamma works. The log names the format:
`WebD3D8: WebGPU, DXT textures yes, the canvas rgba8unorm`.

Screenshots of the game are cut in the browser port on both backends.

On Linux, on the Linux test machine (an NVIDIA GPU), with Chromium 141 in the new headless mode:
- WebGPU draws the shell map, the menus and a skirmish. The adapter is `nvidia, lovelace`, with BC and
  timestamps. There are no errors of the device.
- The canvas there was `bgra8unorm`, not the `rgba8unorm` that other Linux browsers may prefer.

The GPU time of a frame in the first seconds of a skirmish (Alpine Assault, the limit of 30 frames):

| GPU per frame | 1600×900 | 3456×2160 |
| --- | --- | --- |
| WebGL2, ANGLE on the OpenGL of the driver (`--use-angle=gl-egl`) | 3.5–5.2 ms | 7.1–8.5 ms |
| WebGL2, ANGLE on Vulkan | 33–36 ms | 54–63 ms, 16 frames a second |
| WebGPU | 0.6–0.7 ms | 2.9–3.7 ms |

WebGL2 on ANGLE's Vulkan is slow there. That was not looked into: perhaps the buffer of its own that
each draw is given (`glBufferData`). Chromium on Linux takes ANGLE on OpenGL by default.

A match of a server of protocol 13 through the test lobby of a kit on the Linux test machine, on Tournament Desert
against a bot, with the engine of 6a1f4604:

| | frames | GPU per frame | engine per frame |
| --- | --- | --- | --- |
| WebGPU | 54–60 | 0.7 ms | 3.0–4.5 ms |
| WebGL2 on the OpenGL of the driver | 55–60 | 3.9–12.2 ms | 1.9–4.2 ms |

Both show the match with the camera at the base, and have no errors of the device.

With `MatchFps` 30, the client plays the snapshots of the server some 50 frames late. It catches up
only by playing about 30 frames a second at once, half of the frames of the server. Each logic step
plays one frame of the server, and the engine makes one logic step for each frame it draws. The
playout of the network code is to keep pace with the clock instead.

The draws of the big army (AOD Extreme Spiral, 1770 objects) on WebGPU, at 60 frames:
- Each frame has 480–515 draws, which take 1.6–1.8 ms of the 7.5–8.8 ms of the engine. The GPU takes
  0.5–0.7 ms.
- 50–56 draws a frame repeat the draw before with only another transform: the meshes of the same model
  in a row. They are what instancing could merge, about a tenth of the draws.
- W3D sets the lights of every object again. A block of uniforms whose bytes equal the block before
  keeps its place in the ring: the frame uploads 2.3 MB instead of 2.7 MB, and the lighting of those
  repeats is now the same. The log counts the repeats: `Frames: … draws each frame repeat the draw before`.

Headless Chromium on Linux shows a WebGPU canvas blank in its screenshots, though it shows a WebGL
canvas. `commanders.snapshot()` gives the picture of the engine instead, on both backends.

For tests in headless Chromium:
- The old headless shell has only SwiftShader, whose WebGPU canvas never gives a valid texture.
- The new headless mode has the GPU of the machine: Playwright's `channel: 'chromium'`, with
  `--enable-unsafe-webgpu`.

## The processor in the big army (3 November 2026)

A CPU profile of the worker of the engine (`Profiler` of the DevTools protocol on the worker's target),
10 seconds of the big army of AOD Extreme Spiral (1770 objects) on WebGPU, on the Linux test machine. The functions of
the wasm are named by its name section, with `c++filt`. Of the 10 seconds the engine took 2195 ms,
the rest waits for the next frame.

| Part of the frame | ms in 10 s, before | after |
| --- | --- | --- |
| The W3D scene: traversal, culling, the meshes and their draws | 550 | 426 |
| The terrain (`HeightMap`): its tiles and the shroud | 320 | 200 |
| The interface (`W3DInGameUI::draw`) | 493 | 334 |
| — of it the shortcut bar of the special powers (`updateSpecialPowerShortcut`) | 202 | 38 |
| — and the numbers on its buttons (`drawSpecialPowerShortcutMultiplierText`) | | 65 |
| The puppet world (`PuppetWorld::update`), its own time | 305 | 271 |
| — the UDP link of the server under it | 117 | 102 |
| The bridges and other dynamic buffers written once a frame | 217 | 92 |
| `Present`: the uniforms and the stream into the GPU (`writeBuffer`) | 204 | 54 |
| Walks over all the objects of a player, all callers | 393 | 55 |
| Particles (`ParticleSystemManager::update`) | 20 | 28 |
| Audio | 2 | 5 |
| JavaScript called from the wasm (WebGPU, the clock), its own time | 101 | 105 |
| The 16-bit textures decoded (`decodeLevel`), 6d7c7070 | 66 | 14 |
| The engine in all | 2195 | 1556 |

The start positions of the map are random, so the view, and with it the scene and the terrain, differ
between runs; the parts that do not depend on the view compare well.

What changed:
- 7a315ea8: the control bar asked every frame, for each of the 11 shortcut buttons, whether the player
  has any shortcut power, and each asking walked all the objects of the player. It counts once a button,
  and keeps the answer for a quarter second.
- e98a260e: a dynamic buffer that is written once in a frame, as those of the bridges and of the decals
  are, draws from its own buffer of the GPU, on WebGPU and on WebGL, instead of being copied into the
  stream again for each of its draws.
- The 16-bit formats of textures (R5G6B5, X1R5G5B5, A1R5G5B5, A4R4G4B4, X4R4G4B4) decode through a table
  of the 65536 values each, made when first needed: the shroud is redrawn often.
- The time of the draws in the log of the frames is measured in one frame of eight, with the clock read
  twice for each draw of that frame only: each read is a call into JavaScript.

The puppet world in µs a step of the logic, timed with the clock around each part (Binaryen inlines its
loops into one function whatever `noinline` says, so the profile does not split it); 1771 objects, all
in the view, the logic at 60 steps a second:

| Part | µs a step |
| --- | --- |
| The UDP link, with the playout and the view of the frame (`viewAt`) | 195–235 |
| `matchWorldToView`: the states (`applyState`) of all the view | 260–340 |
| — the walk over all objects for those gone | 65–75 |
| — the pass that creates the new ones | 40–50 |
| — the containers | 25–40 |
| `recordMotion`: the smoothing of all that moved | 125–145 |
| `pulseStealth` | 45–55 |
| Events, private state, resting, effects | under 20 |
| In all | about 850 |

Nearly all of it walks every object or every entry of the view each step, although few change. The
playout is to give the ids whose shown state changed (the network code's), and these walks then take
only those.

## The battle of 8×500 in the browser (3 November 2026)

The scene to compare with the native client: Twilight Flame, the scenario of 8 armies of 500 that attack-move
to the middle 15 s after the start and every 20 s, the player China in slot 0 and 7 hard bots, 2560×1440,
the camera put on the middle of the radar at once and every 30 s, the windows of 30 s of the log counted from
there. Headless Chromium on the Linux test machine, the engine of 7edbbe51, the battle server 3a764186 of the
scenes stand.

| | fps | engine ms a frame | GPU ms | draws | uploaded a frame |
| --- | --- | --- | --- | --- | --- |
| WebGPU, High | 37–42 early, 56–60, late 50–55 | 17–18, 10.5–12, 15–16 | 4–5 | up to 1891 | ~5.5 MB |
| WebGL (ANGLE over GL), High | 42–48, one window 59 | 17–20 | 8.4–9.7 | 740–810 | ~3.7 MB |
| WebGPU, Very High | one window 10.7, then 38–58 | 89 in that window, then 13–21 | 3–4 | 1050–1280 | 32.7 MB in that window, then 5.4–7.3 MB |

The browser is bound by the processor here, not by the GPU. In the window of 10.7 frames a second on Very
High, the present of a frame took 51 ms, the draws 10.6 ms, and dozens of frames took 100–350 ms without
building a program or giving a texture: geometry that the frame writes anew, 32.7 MB of it each frame.

The engine's time of a frame in the profile of 10 s two minutes in, each sample counted for the innermost
kind of work on its stack (the device layer under the shadows counts as the device layer):

| Kind of work | WebGPU High | WebGL High | WebGPU Very High |
| --- | --- | --- | --- |
| Our device layer: WebD3D8, the calls of WebGPU or GL, their JavaScript | 4.1 ms | 3.9 ms | 6.0 ms |
| The W3D scene: culling, meshes, animation | 2.4 ms | 3.3 ms | 3.8 ms |
| The drawables and objects of the client, their update | 2.2 ms | 4.9 ms | 4.4 ms |
| The puppet world: matching the view, the motion, the events | 1.9 ms | 3.5 ms | 3.0 ms |
| Shadows | 0.8 ms | 0.5 ms | 0.8 ms |
| Particles and effects | 0.25 ms | 1.9 ms | 2.0 ms |
| The network link and the playout | 0.2 ms | 0.4 ms | 0.3 ms |
| Audio | 0.2 ms | 0.3 ms | 0.4 ms |
| The interface | 0.15 ms | 0.2 ms | 0.3 ms |
| The terrain, water, roads and trees | 0.1 ms | 0.15 ms | 0.2 ms |
| The engine in all | 12.2 ms | 19.0 ms | 21.2 ms |

The runs differ in what the camera shows, so the columns compare only roughly; the Very High profile came
after its slowest window. A third of the engine's time is our device layer: about 2.5 µs a draw on WebGPU,
`writeBuffer`, the bind groups, and the 64-bit values of the WebGPU calls through JavaScript BigInts
(`bigintToI53Checked`). The native client in the same scene comes next; nothing is changed for these scenes
before that comparison.

Long frames, 100 ms and more, as the log of the frames names them (`Frames: a frame of N ms`): on WebGPU a
new pipeline and the textures of a new model take 0–2 ms; on WebGL a new program takes 5–9 ms (a frame of
134 ms built 8 in 71 ms). The longest stalls, 400–950 ms, build nothing: the engine loads there.

### The dynamic vertices of WebGPU (3 November 2026)

WebGPU on the battle that went on after the bases were kept fell to 2–16 frames a second, uploading 60–270 MB a
frame. Two rules of our layer did it. An indexed draw from a dynamic vertex buffer that went into the stream
copied every vertex from the base vertex up to the highest index, and W3D draws far into big buffers that it
fills draw after draw, so each draw took all that the frame had written before it. And a buffer that one draw
of the batch read was streamed for the rest of the batch, whatever part of it was written next, as the vertices
that a lock with `D3DLOCK_NOOVERWRITE` adds after those drawn. Now a draw scans its indices for the first and
the last vertex it reads and streams only those, with the base vertex moved to match, and a buffer keeps the
range of bytes the batch drew from: a write outside it goes to the buffer of the GPU at once, one inside it
submits the batch first.

The benchmark recordings on the Linux test machine (`bench/runner/run-gfx.sh`, 1920×1080, 87 s measured after 3 s,
headless Chromium), the page of ead957f4 before and of 3b4800ed after:

| Recording, setup | fps | 1% low | p99 ms | CPU ms | GPU ms | draws | uploaded a frame |
| --- | --- | --- | --- | --- | --- | --- | --- |
| bench-gfx, WebGPU High, before | 2.7 | 1.4 | 717.8 | 356 | 6.07 | 3908 | 193 MB |
| bench-gfx, WebGPU High, after | 59.0 | 32.8 | 30.5 | 12.95 | 3.60 | 4459 | 4.6 MB |
| bench-gfx, WebGPU Very High, before | 2.4 | 1.7 | 600.1 | 404 | 6.49 | 4161 | 213 MB |
| bench-gfx, WebGPU Very High, after | 57.3 | 31.4 | 31.9 | 13.04 | 4.88 | 4747 | 4.7 MB |
| bench-gfx, WebGL High (for comparison) | 45.5 | 30.4 | 32.9 | 18.35 | 14.62 | 4435 | 5.4 MB |
| battle-8x500, WebGPU High, before | 16.8 | 1.8 | 550.1 | 56.05 | 3.50 | 1329 | 29.1 MB |
| battle-8x500, WebGPU High, after | 55.4 | 30.6 | 32.7 | 13.11 | 3.35 | 2105 | 3.4 MB |
| battle-8x500, WebGPU Very High, before | 9.6 | 1.8 | 566.6 | 100.16 | 4.53 | 1591 | 50.9 MB |
| battle-8x500, WebGPU Very High, after | 52.2 | 30.2 | 33.1 | 14.63 | 3.52 | 2474 | 3.5 MB |
| battle-8x500, WebGL High (for comparison) | 46.0 | 24.3 | 41.1 | 18.47 | 13.72 | 2055 | 6.2 MB |

WebGPU now draws the same frames as WebGL (the pictures at 30 s match) at 20–30% more frames a second, with about
30% less of the processor's time a frame and a quarter of the GPU's.

The engine as the v107 kit ships it (`site/engine/cdef7e07`), bench-gfx, the same runner and machine:

| Setup | fps | 1% low | p99 ms | CPU ms | GPU ms | draws | uploaded a frame |
| --- | --- | --- | --- | --- | --- | --- | --- |
| WebGL High | 49.8 | 30.2 | 33.1 | 16.81 | 13.86 | 4421 | 5.3 MB |
| WebGPU High | 59.3 | 34.6 | 28.9 | 12.45 | 4.81 | 4456 | 4.6 MB |
| WebGPU Very High | 56.8 | 30.0 | 33.3 | 13.00 | 4.90 | 4746 | 4.7 MB |

WebGL went 45.5 → 49.8 with no change to its path: the spread from run to run on this machine.

### The far camera of bench-gfx-2 (3 November 2026)

The camera of a benchmark went as high as the player's own camera height, so two players' runs did not see the
same. Now the recording's `cameraHeight=` holds for the run whatever the player chose (20a4c006). bench-gfx-2 is
bench-gfx with `cameraHeight=300`, the highest a player can set (930, three times the game's MaxCameraHeight of
310), the same records and camera key. It took the place of bench-gfx as `bench/bench-gfx-p15.bin` of the test machine's work folder,
the name the lobby fetches; the old one is `bench-gfx-camera1-p15.bin` beside it. Its frame at 30 s holds the clash
of all four armies, ground to the edges, at 1920×1080 and at 2940×1506. Results in `bench/gfx/`; those of the old
camera moved to `bench/gfx-camera1/`. The page of 20a4c006, the same runner and machine:

| Camera, setup | fps | 1% low | p99 ms | CPU ms | GPU ms | draws | uploaded a frame |
| --- | --- | --- | --- | --- | --- | --- | --- |
| far, WebGL High | 17.9 | 9.4 | 107.0 | 55.10 | 51.48 | 13696 | 14.3 MB |
| far, WebGPU High | 19.8 | 13.4 | 74.7 | 50.00 | 9.70 | 13936 | 19.1 MB |
| far, WebGPU Very High | 19.7 | 13.2 | 75.8 | 50.24 | 9.70 | 13925 | 19.1 MB |
| far, WebGPU High, 2940×1506 | 19.8 | 13.5 | 74.0 | 49.98 | 14.33 | 13677 | 18.6 MB |
| old, WebGL High | 51.3 | 30.3 | 33.0 | 16.29 | 13.63 | 4440 | 5.3 MB |
| old, WebGPU High | 59.6 | 51.0 | 19.6 | 12.09 | 4.79 | 4450 | 4.6 MB |

The far camera takes three times the draws and the bytes a frame, and four times the processor's time. WebGPU is bound by the processor there (50 ms of the engine a frame, 10 ms of the GPU), so the
larger screen of 2940×1506 costs only GPU time; WebGL's GPU time grows with the draws as well.

## Building and running

```
web/build.sh                                   # build/web with Emscripten, the page in build/web/page
web/serve.py --port 8700                       # serves it on http://localhost:8700
web/serve.py --port 8700 --game <game folder>   # and a folder of the game for ?dev
WEB_BUILD=build/web-log WEB_CMAKE_ARGS=-DWEB_DEBUG_LOGGING=ON web/build.sh  # with the log of the engine
```

The page served from anywhere else needs no special headers (one thread, no SharedArrayBuffer), only
the type `application/wasm` for the engine. Emscripten lives in `toolchain/emsdk` of the work folder (with a
Python 3.12 of its own in `toolchain/python312`, since emsdk needs 3.10 or later).
