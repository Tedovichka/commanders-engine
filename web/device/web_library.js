// The functions of the engine that the JavaScript of its worker implements, see engine-worker.js: the
// WebGL2 context or the WebGPU surface of the canvas, the cursor, the fonts of compat/gdi_web.cpp, and
// the end of the engine.
addToLibrary({
	web_engine_quit: function (exitcode) {
		postMessage({ type: 'quit', exitcode: exitcode });
	},

	web_engine_ready: function (dataChecksum, protocolVersion, commit, branch, commitDate, uncommitted) {
		const sha = UTF8ToString(commit);
		postMessage({ type: 'ready', dataChecksum: (dataChecksum >>> 0).toString(16).toUpperCase().padStart(8, '0'),
			protocolVersion: protocolVersion >>> 0, renderer: self.commandersRenderer || 'webgl',
			build: { commit: sha, short: sha.slice(0, 8), branch: UTF8ToString(branch), date: UTF8ToString(commitDate), uncommitted: uncommitted !== 0 } });
	},

	// The broadcast of the relay of the lobby for a spectator (web/device/WebWatch.cpp): a fetch whose body
	// streams in, which the engine reads frame by frame.
	web_watch_open: function (url, ticket) {
		const watches = self.commandersWatches || (self.commandersWatches = { next: 1, streams: new Map() });
		const id = watches.next++;
		const stream = { chunks: [], offset: 0, status: 0, ended: false, failed: false, abort: new AbortController() };
		watches.streams.set(id, stream);
		fetch(UTF8ToString(url), { headers: { 'X-Watch-Ticket': UTF8ToString(ticket) }, cache: 'no-store', credentials: 'include', signal: stream.abort.signal })
			.then(async (response) => {
				stream.status = response.status;
				if (!response.ok || !response.body) {
					stream.ended = true;
					return;
				}
				const reader = response.body.getReader();
				for (;;) {
					const { done, value } = await reader.read();
					if (done)
						break;
					if (value && value.length > 0)
						stream.chunks.push(value);
				}
				stream.ended = true;
			})
			.catch(() => { stream.failed = true; });
		return id;
	},

	web_watch_read: function (id, buffer, capacity, status) {
		const stream = self.commandersWatches && self.commandersWatches.streams.get(id);
		if (!stream)
			return -2;
		HEAP32[status >>> 2] = stream.status;
		let copied = 0;
		while (copied < capacity && stream.chunks.length > 0) {
			const chunk = stream.chunks[0];
			const count = Math.min(capacity - copied, chunk.length - stream.offset);
			HEAPU8.set(chunk.subarray(stream.offset, stream.offset + count), buffer + copied);
			copied += count;
			stream.offset += count;
			if (stream.offset === chunk.length) {
				stream.chunks.shift();
				stream.offset = 0;
			}
		}
		if (copied > 0)
			return copied;
		return stream.failed ? -2 : stream.ended ? -1 : 0;
	},

	web_watch_close: function (id) {
		const watches = self.commandersWatches;
		const stream = watches && watches.streams.get(id);
		if (!stream)
			return;
		watches.streams.delete(id);
		stream.abort.abort();
	},

	// The orders of the spectator for the playback of a replay (web/device/WebWatch.cpp): one short fetch each, whose status
	// the engine asks for until it came; asked once more after that, it is gone.
	web_watch_control: function (url, ticket) {
		const controls = self.commandersWatchControls || (self.commandersWatchControls = { next: 1, requests: new Map() });
		const id = controls.next++;
		const request = { status: 0 };
		controls.requests.set(id, request);
		fetch(UTF8ToString(url), { headers: { 'X-Watch-Ticket': UTF8ToString(ticket) }, cache: 'no-store', credentials: 'include' })
			.then((response) => { request.status = response.status; })
			.catch(() => { request.status = -1; });
		return id;
	},

	web_watch_control_status: function (id) {
		const controls = self.commandersWatchControls;
		const request = controls && controls.requests.get(id);
		if (!request)
			return -1;
		if (request.status !== 0)
			controls.requests.delete(id);
		return request.status;
	},

	web_match_event: function (kind, value) {
		postMessage({ type: 'match', kind: UTF8ToString(kind), value: value >>> 0 });
	},

	// The match did not start, with why, empty when the engine did not say (main.js matchfailed).
	web_match_failed: function (message) {
		postMessage({ type: 'match', kind: 'failed', value: 0, message: UTF8ToString(message) });
	},

	// The progress of a benchmark once a second, and its result once at the end (main.js runBenchmark).
	web_benchmark: function (json, done) {
		postMessage({ type: 'benchmark', json: UTF8ToString(json), done: done !== 0 });
	},

	// A problem that the page reports to the lobby by itself (main.js reportProblem).
	web_report_problem: function (reason, text) {
		postMessage({ type: 'problem', reason: UTF8ToString(reason), text: UTF8ToString(text) });
	},

	// A message of LobbyFrontend to the lobby, which is the page around the game: its type and payload.
	web_frontend_send: function (type, payload, size) {
		const bytes = HEAPU8.slice(payload >>> 0, (payload >>> 0) + size);
		postMessage({ type: 'frontend', kind: type, payload: bytes.buffer }, [bytes.buffer]);
	},

	// The canvas of the page, an OffscreenCanvas of this worker, with a WebGL2 context made current. The
	// device draws into framebuffers of its own and copies the back buffer into it: no depth, no stencil,
	// no alpha (an alpha of the canvas would show the alpha that the engine leaves in its back buffer).
	web_gl_create__deps: ['$GL'],
	web_gl_create: function (width, height) {
		var canvas = Module['canvas'];
		if (!canvas)
			return 0;
		canvas.width = width;
		canvas.height = height;
		var ctx = canvas.getContext('webgl2', {
			alpha: false, depth: false, stencil: false, antialias: false, premultipliedAlpha: false,
			preserveDrawingBuffer: false, powerPreference: 'high-performance',
		});
		if (!ctx)
			return 0;
		// The graphics of the player, for the log: what draws the game, when the browser names it.
		var info = ctx.getExtension('WEBGL_debug_renderer_info');
		out('WebGL: ' + (info ? ctx.getParameter(info.UNMASKED_RENDERER_WEBGL) + ', ' + ctx.getParameter(info.UNMASKED_VENDOR_WEBGL)
			: ctx.getParameter(ctx.RENDERER)) + ', ' + ctx.getParameter(ctx.VERSION));
		var handle = GL.registerContext(ctx, { majorVersion: 2, minorVersion: 0, enableExtensionsByDefault: 1 });
		GL.makeContextCurrent(handle);
		postMessage({ type: 'resize', width: width, height: height });
		return handle;
	},

	// The device of WebGPU that the page gave the engine (engine-worker.js), when it draws on WebGPU.
	web_gpu_available: function () {
		return Module['preinitializedWebGPUDevice'] ? 1 : 0;
	},

	// The canvas configured for the device of WebGPU, as a surface of webgpu.h, and whether its format is
	// BGRA: the back buffer and the render targets have its format, so that they copy into it
	// (WebGpuDevice.cpp).
	web_gpu_surface__deps: ['$WebGPU', 'emwgpuCreateSurface'],
	web_gpu_surface: function (width, height, bgra) {
		var canvas = Module['canvas'];
		var device = Module['preinitializedWebGPUDevice'];
		if (!canvas || !device)
			return 0;
		canvas.width = width;
		canvas.height = height;
		var context = canvas.getContext('webgpu');
		if (!context) {
			// WebGL2 draws then, on this canvas, which took no context (WebD3D8.cpp): the page is told, for the lobby.
			postMessage({ type: 'renderer', renderer: 'webgl', why: 'the canvas of the game gets no context of WebGPU' });
			return 0;
		}
		// The format the browser prefers: BGRA on the Mac and Windows, RGBA on Linux and Android, which the page
		// can ask for elsewhere too, for tests (?gpuformat=rgba8unorm).
		var format = Module['gpuCanvasFormat'] || navigator.gpu.getPreferredCanvasFormat();
		context.configure({
			device: device, format: format, alphaMode: 'opaque',
			usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_DST,
		});
		HEAP32[bgra >>> 2] = format === 'bgra8unorm' ? 1 : 0;
		postMessage({ type: 'resize', width: width, height: height });
		return WebGPU.importJsSurface(context);
	},

	// TheSuperHackers @performance tedovichka 10/11/2026 The render thread of the device (dx8threaded.cpp), a pthread whose
	// worker draws: the canvas of the page and a port to wake it go there from the engine's thread, and that worker makes
	// the context of WebGL2 or asks for a device of WebGPU of its own (the objects of both belong to the worker that made
	// them). The page asks for it unless ?renderthread=0 (engine-worker.js); it needs threads and the canvas here.
	web_render_thread_requested: function () {
		return Module['commandersRenderThread'] && Module['canvas'] ? 1 : 0;
	},

	// The engine's thread: the canvas and the port go to the worker of the thread, and what that worker posts for the page
	// (logs, the size of the canvas, snapshots, problems) passes through this one, whose messages reach the page.
	web_render_thread_give__deps: ['$PThread'],
	web_render_thread_give: function (thread) {
		var worker = PThread.pthreads[thread];
		var canvas = Module['canvas'];
		if (!worker || !canvas)
			return 0;
		worker.addEventListener('message', (e) => {
			var d = e.data;
			if (!d || typeof d.type !== 'string')
				return;
			var transfer = [];
			for (var key in d) {
				if (d[key] instanceof ArrayBuffer)
					transfer.push(d[key]);
			}
			postMessage(d, transfer);
		});
		var channel = new MessageChannel();
		Module['commandersRenderWake'] = channel.port2;
		// WebGPU when the page gave this thread a device of it (engine-worker.js), WebGL2 otherwise.
		worker.postMessage({ commandersRender: 1, canvas: canvas, port: channel.port1, format: Module['gpuCanvasFormat'] || '',
			webgpu: !!Module['preinitializedWebGPUDevice'] }, [canvas, channel.port1]);
		Module['canvas'] = undefined;
		return 1;
	},

	// The engine's thread: wakes the render thread in its event loop.
	web_render_wake: function () {
		Module['commandersRenderWake'].postMessage(0);
	},

	// The render thread: waits in the event loop of its worker for the canvas and the port, asks for its device of WebGPU
	// as engine-worker.js does for the engine's thread when the page draws on WebGPU, and calls ready(1 when it has one,
	// else 0: WebGL2 then). From then on each message on the port, or on a channel of its own when pump() returned 1 (a
	// frame to show first, which this task ending does), calls pump().
	web_render_thread_listen__deps: ['$callUserCallback', '$getWasmTableEntry'],
	web_render_thread_listen: function (pump, ready) {
		self.addEventListener('message', async (e) => {
			var d = e.data;
			if (!d || !d.commandersRender)
				return;
			Module['canvas'] = d.canvas;
			if (d.format)
				Module['gpuCanvasFormat'] = d.format;
			var device = null;
			try {
				var adapter = d.webgpu && self.navigator.gpu ? await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' }) : null;
				if (adapter) {
					var features = ['texture-compression-bc', 'timestamp-query'].filter((f) => adapter.features.has(f));
					device = await adapter.requestDevice({ requiredFeatures: features });
					// Kept as long as the worker lives: the device is lost when the browser lets go of the instance behind it.
					Module['commandersRenderAdapter'] = adapter;
					var errors = 0;
					device.onuncapturederror = (event) => {
						if (errors === 0)
							postMessage({ type: 'problem', reason: 'webgpu', text: 'WebGPU: ' + event.error.message });
						if (errors++ < 20)
							postMessage({ type: 'log', text: 'WebGPU: ' + event.error.message, error: true });
					};
					device.lost.then((lost) => {
						if (lost.reason === 'destroyed')
							return;
						postMessage({ type: 'log', text: 'WebGPU: the device was lost: ' + lost.message, error: true });
						postMessage({ type: 'crashed', message: 'the graphics device was lost: ' + lost.message });
					});
				}
			} catch (err) {
				postMessage({ type: 'log', text: 'WebGPU did not start on the render thread (' + err + ')', error: true });
				device = null;
			}
			// WebGL2 draws then (WebD3D8.cpp): the page is told, for the lobby, which asked for WebGPU.
			if (d.webgpu && !device)
				postMessage({ type: 'renderer', renderer: 'webgl', why: 'the render thread got no device of WebGPU' });
			Module['preinitializedWebGPUDevice'] = device || undefined;
			var own = new MessageChannel();
			var run = () => callUserCallback(() => {
				if (getWasmTableEntry(pump)())
					own.port2.postMessage(0);
			});
			own.port1.onmessage = run;
			d.port.onmessage = run;
			callUserCallback(() => getWasmTableEntry(ready)(device ? 1 : 0));
		});
	},

	web_gl_resize: function (width, height) {
		var canvas = Module['canvas'];
		if (!canvas)
			return;
		if (canvas.width !== width)
			canvas.width = width;
		if (canvas.height !== height)
			canvas.height = height;
		postMessage({ type: 'resize', width: width, height: height });
	},

	// The cursor of the game, as the cursor of the canvas on the page.
	web_cursor_set: function (rgba, width, height, hotX, hotY) {
		var data = HEAPU8.slice(rgba >>> 0, (rgba >>> 0) + width * height * 4);
		postMessage({ type: 'cursor', width: width, height: height, hotX: hotX, hotY: hotY, data: data.buffer }, [data.buffer]);
	},

	// The animated cursors of Windows (.ani) that the mouse of the game loads, and the one it shows:
	// 0 for none (WebCursor.cpp).
	web_cursor_file: function (id, bytes, size) {
		const data = HEAPU8.slice(bytes >>> 0, (bytes >>> 0) + size);
		postMessage({ type: 'cursorFile', id: id, data: data.buffer }, [data.buffer]);
	},

	web_cursor_use: function (id) {
		postMessage({ type: 'cursorUse', id: id });
	},

	// The cursor of the pad (GameClient/Gamepad.h), which the page draws over the canvas at x, y of the screen of the game
	// while the pad has it, and the canvas its own cursor again once the mouse takes it back.
	web_pad_cursor: function (on, x, y) {
		postMessage({ type: 'padCursor', on: !!on, x: x, y: y });
	},

	// The picture of a frame as rows of RGBA, the top one first, before the gamma (WebD3D8.cpp,
	// WebGpuDevice.cpp): for commanders.snapshot() of the page.
	web_snapshot_ready: function (rgba, width, height) {
		var data = HEAPU8.slice(rgba >>> 0, (rgba >>> 0) + width * height * 4);
		postMessage({ type: 'snapshot', width: width, height: height, data: data.buffer }, [data.buffer]);
	},

	// The gamma ramp of the options of the game, 256 values of red, green and blue each (WebD3D8.cpp).
	web_gamma_ramp: function (ramp) {
		const values = HEAPU16.slice(ramp >>> 1, (ramp >>> 1) + 768);
		postMessage({ type: 'gamma', ramp: values.buffer }, [values.buffer]);
	},

	web_cursor_show: function (show) {
		postMessage({ type: 'cursorShow', show: !!show });
	},

	// The sound of WebAudio.cpp, which the page plays: the files once (samples of 16 bits, or the bytes of
	// an MP3 for the page to decode), then the sounds by their handles.
	web_audio_load_pcm: function (name, samples, frames, channels, rate) {
		var data = HEAP16.slice(samples >>> 1, (samples >>> 1) + frames * channels);
		postMessage({ type: 'audio-pcm', name: UTF8ToString(name), frames: frames, channels: channels, rate: rate, data: data.buffer }, [data.buffer]);
	},
	web_audio_load_encoded: function (name, bytes, length) {
		var data = HEAPU8.slice(bytes >>> 0, (bytes >>> 0) + length);
		postMessage({ type: 'audio-encoded', name: UTF8ToString(name), data: data.buffer }, [data.buffer]);
	},
	web_audio_play: function (handle, name, volume, pan, rate) {
		postMessage({ type: 'audio-play', handle: handle, name: UTF8ToString(name), volume: volume, pan: pan, rate: rate });
	},
	web_audio_stop: function (handle) {
		postMessage({ type: 'audio-stop', handle: handle });
	},
	web_audio_set: function (handle, volume, pan) {
		postMessage({ type: 'audio-set', handle: handle, volume: volume, pan: pan });
	},

	// The fonts of the GDI of the browser port, drawn by a 2D canvas of this worker with the fonts of the
	// system: white on black, read back as the coverage of each pixel.
	$webFonts: { list: [null], canvas: null, context: null, css: '' },
	$webFontContext__deps: ['$webFonts'],
	$webFontContext: function (width, height) {
		if (!webFonts.canvas) {
			webFonts.canvas = new OffscreenCanvas(Math.max(width, 64), Math.max(height, 64));
			webFonts.context = webFonts.canvas.getContext('2d', { willReadFrequently: true });
		} else if (webFonts.canvas.width < width || webFonts.canvas.height < height) {
			webFonts.canvas.width = Math.max(webFonts.canvas.width, width);
			webFonts.canvas.height = Math.max(webFonts.canvas.height, height);
			webFonts.css = '';
		}
		return webFonts.context;
	},
	$webFontUse__deps: ['$webFonts', '$webFontContext'],
	$webFontUse: function (font, width, height) {
		var ctx = webFontContext(width, height);
		var f = webFonts.list[font];
		if (webFonts.css !== f.css) {
			ctx.font = f.css;
			webFonts.css = f.css;
		}
		return ctx;
	},

	web_gdi_font_create__deps: ['$webFonts', '$webFontContext'],
	web_gdi_font_create: function (face, height, width, bold) {
		var name = UTF8ToString(face);
		var ctx = webFontContext(64, 64);
		var css = (bold ? 'bold ' : '') + height + 'px "' + name + '", Arial, "Liberation Sans", Helvetica, sans-serif';
		ctx.font = css;
		webFonts.css = css;
		var x = ctx.measureText('x');
		// GDI makes a font of a given average width narrower or wider: the width of x, as tmAveCharWidth.
		var scaleX = width > 0 && x.width > 0 ? width / x.width : 1;
		var ascent = Math.ceil(x.fontBoundingBoxAscent !== undefined ? x.fontBoundingBoxAscent : height * 0.905);
		var descent = Math.ceil(x.fontBoundingBoxDescent !== undefined ? x.fontBoundingBoxDescent : height * 0.212);
		var widest = 0;
		var sample = 'WM@%&mw';
		for (var i = 0; i < sample.length; i++)
			widest = Math.max(widest, ctx.measureText(sample[i]).width);
		webFonts.list.push({
			css: css, scaleX: scaleX, ascent: ascent, descent: descent,
			average: Math.max(1, Math.round(x.width * scaleX)), widest: Math.ceil(widest * scaleX) + 1,
		});
		return webFonts.list.length - 1;
	},

	web_gdi_font_destroy: function (font) {},

	web_gdi_font_metrics__deps: ['$webFonts'],
	web_gdi_font_metrics: function (font, height, ascent, descent, averageWidth, maxWidth) {
		var f = webFonts.list[font];
		HEAP32[height >>> 2] = f.ascent + f.descent;
		HEAP32[ascent >>> 2] = f.ascent;
		HEAP32[descent >>> 2] = f.descent;
		HEAP32[averageWidth >>> 2] = f.average;
		HEAP32[maxWidth >>> 2] = f.widest;
	},

	web_gdi_text_width__deps: ['$webFonts', '$webFontUse'],
	web_gdi_text_width: function (font, character) {
		var f = webFonts.list[font];
		var ctx = webFontUse(font, 64, 64);
		return Math.round(ctx.measureText(String.fromCharCode(character)).width * f.scaleX);
	},

	web_gdi_draw_char__deps: ['$webFonts', '$webFontUse'],
	web_gdi_draw_char: function (font, character, x, y, bits, width, height, stride) {
		var f = webFonts.list[font];
		var ctx = webFontUse(font, width, height);
		ctx.setTransform(1, 0, 0, 1, 0, 0);
		ctx.fillStyle = '#000';
		ctx.fillRect(0, 0, width, height);
		ctx.fillStyle = '#fff';
		ctx.textBaseline = 'alphabetic';
		ctx.setTransform(f.scaleX, 0, 0, 1, x, y + f.ascent);
		ctx.fillText(String.fromCharCode(character), 0, 0);
		ctx.setTransform(1, 0, 0, 1, 0, 0);
		var pixels = ctx.getImageData(0, 0, width, height).data;
		for (var row = 0; row < height; row++) {
			var out = bits + row * stride;
			var at = row * width * 4;
			for (var col = 0; col < width; col++) {
				var value = pixels[at + col * 4 + 1];
				HEAPU8[out++] = value;
				HEAPU8[out++] = value;
				HEAPU8[out++] = value;
			}
		}
	},
});
