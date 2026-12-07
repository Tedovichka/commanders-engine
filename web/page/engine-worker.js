// The worker of the engine: it mounts the files of the game that the page hands it, File objects of the
// folder of the player, which Emscripten's WORKERFS reads in place and synchronously (FileReaderSync,
// which only a worker has), and runs the engine with the canvas of the page as an OffscreenCanvas. The
// engine draws a frame for each animation frame of this worker; the events of the page come in between.
// The page also hands it the archives of a mod (/mod, given to the game with -mod), the config of the
// match of a ticket, and custom maps, which go to /user/Maps (docs/web-port/MATCHES.md).
// TheSuperHackers @performance tedovichka 10/11/2026 With threads (commanders-mt.js, its memory shared) where the page
// is isolated from other origins, which a SharedArrayBuffer needs; the engine without them otherwise, or when the
// build of the page has none.
// The wasm of the engine's script: commanders-mt.wasm goes with commanders-mt.js.
let engineWasm = 'commanders.wasm';

async function loadEngine() {
	if (self.crossOriginIsolated && typeof SharedArrayBuffer !== 'undefined') {
		try {
			const module = await import('./commanders-mt.js');
			engineWasm = 'commanders-mt.wasm';
			post('log', { text: 'The engine runs with threads' });
			return module.default;
		} catch (e) {
			post('log', { text: 'The engine with threads did not load (' + e + '): the engine without them' });
		}
	}
	return (await import('./commanders.js')).default;
}

let engine = null;
let paused = false;
// TheSuperHackers @bugfix tedovichka 14/11/2026 The memory of the engine, for the size it had when it stopped: a report
// of a stop says it (an engine that cannot grow its memory, as on an iPad, stops when it needs more).
let engineMemory = null;

function memoryOf(instance, imports) {
	const memories = [...Object.values(instance.exports || {}), ...Object.values(imports || {}).flatMap((m) => Object.values(m || {}))];
	return memories.find((value) => value instanceof WebAssembly.Memory) || null;
}

// The line of the log of a stop: the size of the engine's memory then, and whether it has threads.
function memoryLine() {
	const bytes = engineMemory ? engineMemory.buffer.byteLength : 0;
	return 'The memory of the engine: ' + Math.round(bytes / 1048576) + ' MiB' + (engineWasm === 'commanders-mt.wasm' ? ', with threads' : ', without threads');
}

function post(type, fields) {
	postMessage(Object.assign({ type }, fields));
}

function makeDirectories(FS, path) {
	let current = '';
	for (const part of path.split('/').filter((p) => p)) {
		current += '/' + part;
		if (!FS.analyzePath(current).exists)
			FS.mkdir(current);
	}
}

// The device of WebGPU for the engine, or null for WebGL2: the adapter and the device come asynchronously,
// so they are asked for here, before the engine starts, which takes the device as it is (WebGpuDevice.cpp).
// The adapter is kept for as long as the worker lives: the device is lost when the browser lets go of the
// instance behind it.
// TheSuperHackers @feature tedovichka 17/11/2026 WebGPU is what the lobby asks for by default (WebGL2
// where there is none), so a browser that has navigator.gpu and cannot draw with it comes
// out of here on WebGL2, in this same start, with why: Chrome on Linux without its flags and a GPU on the browser's
// blocklist give no adapter, an adapter may be the one that draws on the CPU, a device may not draw. The device
// proves that it draws before the engine takes it (proveGpu), on a canvas of its own: the canvas of the game is left
// alone until then, since a canvas that had a context of WebGPU never gets one of WebGL2. A browser that does not
// answer the request within GPU_REQUEST_MS has no WebGPU either.
let gpuAdapter = null;
const GPU_REQUEST_MS = 20000;

async function requestGpu(format) {
	const none = (why, error) => {
		post('log', { text: 'WebGPU: ' + why + ', the game draws with WebGL2', error: !!error });
		return { device: null, why };
	};
	// The request that the wait gave up on: a device that comes after all is not the engine's.
	const request = { over: false };
	let timer = 0;
	const late = new Promise((resolve) => {
		timer = setTimeout(() => resolve(null), GPU_REQUEST_MS);
	});
	const found = await Promise.race([findGpu(format, none, request), late]);
	clearTimeout(timer);
	request.over = true;
	return found || none('no answer to the request of a device in ' + GPU_REQUEST_MS / 1000 + ' s', true);
}

async function findGpu(format, none, request) {
	const gpu = self.navigator && self.navigator.gpu;
	if (!gpu)
		return none('this browser has none');
	try {
		const adapter = await gpu.requestAdapter({ powerPreference: 'high-performance' });
		if (!adapter)
			return none('no adapter');
		const info = adapter.info || {};
		if (info.isFallbackAdapter || adapter.isFallbackAdapter)
			return none('the adapter draws on the CPU');
		const features = ['texture-compression-bc', 'timestamp-query'].filter((f) => adapter.features.has(f));
		const device = await adapter.requestDevice({ requiredFeatures: features });
		const failed = await proveGpu(device, format || gpu.getPreferredCanvasFormat());
		if (failed) {
			device.destroy();
			return none('the device did not draw its proof (' + failed + ')', true);
		}
		if (request.over) {
			device.destroy();
			return null;
		}
		gpuAdapter = adapter;
		post('log', { text: 'WebGPU: ' + [info.vendor, info.architecture, info.description].filter((t) => t).join(', ')
			+ (features.length > 0 ? ', ' + features.join(', ') : '') });
		let errors = 0;
		device.onuncapturederror = (e) => {
			if (errors === 0)
				post('problem', { reason: 'webgpu', text: 'WebGPU: ' + e.error.message });
			if (errors++ < 20)
				post('log', { text: 'WebGPU: ' + e.error.message, error: true });
		};
		device.lost.then((lost) => {
			if (lost.reason === 'destroyed')
				return;
			post('log', { text: 'WebGPU: the device was lost: ' + lost.message, error: true });
			post('crashed', { message: 'the graphics device was lost: ' + lost.message });
		});
		return { device, why: '' };
	} catch (e) {
		return none('it did not start (' + e + ')', true);
	}
}

// The proof that a device of WebGPU draws, '' when it does and what went wrong otherwise: a canvas of its own takes
// a context of WebGPU, is configured as the game's will be and drawn into; a triangle that covers the lower left half
// of a texture of 64 by 64, white on black, with a shader compiled and a pipeline made for it, is read back; and the
// device reports no error in all that. PROOF_MS at most: a device that never answers is none.
const PROOF_MS = 10000;
const PROOF_SIZE = 64;

async function proveGpu(device, format) {
	let timer = 0;
	const late = new Promise((resolve) => {
		timer = setTimeout(() => resolve('no answer in ' + PROOF_MS / 1000 + ' s'), PROOF_MS);
	});
	try {
		return await Promise.race([drawProof(device, format), late]);
	} catch (e) {
		return String((e && e.message) || e);
	} finally {
		clearTimeout(timer);
	}
}

async function drawProof(device, format) {
	if (typeof OffscreenCanvas === 'undefined')
		return 'no OffscreenCanvas';
	const context = new OffscreenCanvas(PROOF_SIZE, PROOF_SIZE).getContext('webgpu');
	if (!context)
		return 'a canvas gets no context of WebGPU';
	const scopes = ['validation', 'out-of-memory', 'internal'];
	for (const filter of scopes)
		device.pushErrorScope(filter);
	context.configure({ device, format, alphaMode: 'opaque', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_DST });
	const module = device.createShaderModule({ code: `
		@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
			var corners = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(1.0, -1.0), vec2f(-1.0, 1.0));
			return vec4f(corners[i], 0.0, 1.0);
		}
		@fragment fn fs() -> @location(0) vec4f {
			return vec4f(1.0, 1.0, 1.0, 1.0);
		}` });
	const texture = device.createTexture({ size: [PROOF_SIZE, PROOF_SIZE], format: 'rgba8unorm',
		usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
	const encoder = device.createCommandEncoder();
	// Into the canvas, in its format, and into the texture that is read back.
	for (const [target, targetFormat] of [[context.getCurrentTexture(), format], [texture, 'rgba8unorm']]) {
		const pipeline = device.createRenderPipeline({ layout: 'auto', vertex: { module, entryPoint: 'vs' },
			fragment: { module, entryPoint: 'fs', targets: [{ format: targetFormat }] } });
		const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(), clearValue: { r: 0, g: 0, b: 0, a: 1 },
			loadOp: 'clear', storeOp: 'store' }] });
		pass.setPipeline(pipeline);
		pass.draw(3);
		pass.end();
	}
	const buffer = device.createBuffer({ size: PROOF_SIZE * PROOF_SIZE * 4, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
	encoder.copyTextureToBuffer({ texture }, { buffer, bytesPerRow: PROOF_SIZE * 4, rowsPerImage: PROOF_SIZE }, [PROOF_SIZE, PROOF_SIZE]);
	device.queue.submit([encoder.finish()]);
	await buffer.mapAsync(GPUMapMode.READ);
	const pixels = new Uint8Array(buffer.getMappedRange());
	// A quarter of the way in from the lower left corner is inside the triangle, from the upper right one outside.
	const red = (x, y) => pixels[(y * PROOF_SIZE + x) * 4];
	const drawn = red(PROOF_SIZE / 4, PROOF_SIZE * 3 / 4) === 255 && red(PROOF_SIZE * 3 / 4, PROOF_SIZE / 4) === 0;
	buffer.unmap();
	buffer.destroy();
	texture.destroy();
	let error = '';
	for (let i = 0; i < scopes.length; i++) {
		const found = await device.popErrorScope();
		if (found && !error)
			error = found.message || String(found);
	}
	context.unconfigure();
	return error || (drawn ? '' : 'the picture read back is not the one drawn');
}

// The wasm of the engine, compiled as it streams in, as Emscripten does, with its bytes counted for the
// progress of the page (loadprogress, as commanders.wasm whichever it is): a copy of the answer is read beside it,
// so that the answer itself still goes to the compiler and the browser keeps its compiled code with the cached file.
// The result has the module too, which the engine with threads hands its threads.
const WASM_PROGRESS_MS = 100;

async function instantiateCounted(imports) {
	const url = new URL(engineWasm, import.meta.url).href;
	const response = await fetch(url, { credentials: 'same-origin' });
	if (!response.ok)
		throw new Error(engineWasm + ' did not come: ' + response.status);
	const counted = (async () => {
		const reader = response.clone().body.getReader();
		let bytes = 0;
		let postedAt = 0;
		for (;;) {
			const { done, value } = await reader.read();
			if (done)
				break;
			bytes += value.byteLength;
			const now = performance.now();
			if (now - postedAt >= WASM_PROGRESS_MS) {
				postedAt = now;
				post('loadprogress', { file: 'commanders.wasm', bytes });
			}
		}
		post('loadprogress', { file: 'commanders.wasm', bytes, done: true });
	})();
	let result;
	try {
		result = await WebAssembly.instantiateStreaming(response, imports);
	} catch (e) {
		// A server that does not call it application/wasm: the bytes, from the cache now.
		post('log', { text: 'The wasm did not compile as it came (' + e + '), it compiles whole', error: true });
		const again = await fetch(url, { credentials: 'same-origin' });
		result = await WebAssembly.instantiate(await again.arrayBuffer(), imports);
	}
	await counted;
	return result;
}

// TheSuperHackers @performance tedovichka 13/11/2026 The small reads of the player's files come from blocks of 256 KiB that
// the worker keeps the last 64 of (16 MiB). The engine reads its files through stdio in pieces of 1 KiB, and the tables
// of the .big archives a byte at a time, so the start makes thousands of reads; on Android each read of a picked file
// costs about 20 ms (the file is opened anew), and opening the archives took 63 s on the Android emulator instead of
// 0.5 s on a computer, minutes on a slow tablet. Reads of 64 KiB and more go to the file as they are.
const READ_BLOCK = 256 * 1024;
const READ_BLOCKS_KEPT = 64;
const READ_DIRECT = 64 * 1024;
const readBlocks = new Map();
const blobIds = new WeakMap();
let nextBlobId = 1;
let blockReader = null;

function readInBlocks(WORKERFS) {
	// An engine without the stream operations of WORKERFS (the fake of the page's tests) reads as it does.
	if (!WORKERFS || !WORKERFS.stream_ops || typeof WORKERFS.stream_ops.read !== 'function')
		return;
	const plain = WORKERFS.stream_ops.read;
	WORKERFS.stream_ops.read = function (stream, buffer, offset, length, position) {
		const node = stream.node;
		const blob = node.contents;
		if (position >= node.size)
			return 0;
		const end = Math.min(position + length, node.size);
		if (end - position >= READ_DIRECT || !(blob instanceof Blob))
			return plain.call(this, stream, buffer, offset, length, position);
		let id = blobIds.get(blob);
		if (!id) {
			id = nextBlobId++;
			blobIds.set(blob, id);
		}
		for (let at = position; at < end;) {
			const index = Math.floor(at / READ_BLOCK);
			const key = id + ':' + index;
			let block = readBlocks.get(key);
			if (block) {
				readBlocks.delete(key);
			} else {
				blockReader = blockReader || new FileReaderSync();
				const first = index * READ_BLOCK;
				block = new Uint8Array(blockReader.readAsArrayBuffer(blob.slice(first, Math.min(first + READ_BLOCK, node.size))));
				if (readBlocks.size >= READ_BLOCKS_KEPT)
					readBlocks.delete(readBlocks.keys().next().value);
			}
			// The order of the map is the order of use: the block just used goes last.
			readBlocks.set(key, block);
			const from = at - index * READ_BLOCK;
			const count = Math.min(end - at, block.length - from);
			buffer.set(block.subarray(from, from + count), offset + (at - position));
			at += count;
		}
		return end - position;
	};
}

async function start(msg) {
	const gpu = msg.gpu === 'webgpu' ? await requestGpu(msg.gpuFormat) : { device: null, why: '' };
	const gpuDevice = gpu.device;
	// What draws, for the page (web_engine_ready), and at once, with why not WebGPU when that was asked for: the page
	// tells the lobby, which keeps it, and starts the engine again on WebGL2 if a start on WebGPU stops (main.js).
	self.commandersRenderer = gpuDevice ? 'webgpu' : 'webgl';
	post('renderer', { renderer: self.commandersRenderer, why: gpu.why });
	const createEngine = await loadEngine();
	engine = await createEngine({
		canvas: msg.canvas,
		preinitializedWebGPUDevice: gpuDevice || undefined,
		gpuCanvasFormat: msg.gpuFormat || undefined,
		// TheSuperHackers @performance tedovichka 10/11/2026 The device and the canvas on a thread of their own, where the
		// engine has threads (dx8threaded.cpp), on WebGPU or WebGL2, unless the page says ?renderthread=0.
		commandersRenderThread: msg.renderThread !== false,
		print: (text) => post('log', { text }),
		printErr: (text) => post('log', { text, error: true }),
		instantiateWasm: (imports, done) => {
			instantiateCounted(imports).then((result) => {
				engineMemory = memoryOf(result.instance, imports);
				done(result.instance, result.module);
			}, (e) => {
				post('log', { text: 'The engine did not load: ' + e, error: true });
				post('crashed', { message: String(e) });
			});
			return {};
		},
	});
	const FS = engine.FS;
	readInBlocks(engine.WORKERFS);

	// The folders of both games under /game: zh and generals.
	makeDirectories(FS, '/game');
	if (msg.blobs.length > 0)
		FS.mount(engine.WORKERFS, { blobs: msg.blobs }, '/game');
	// For tests on one machine (?dev of the page): files that web/serve.py serves, read in pieces.
	for (const file of msg.lazy) {
		const path = '/game/' + file.name;
		const slash = path.lastIndexOf('/');
		makeDirectories(FS, path.slice(0, slash));
		FS.createLazyFile(path.slice(0, slash), path.slice(slash + 1), file.url, true, false);
	}
	// The mod, like the Community Patch: archives that the page fetched, which the game loads with -mod
	// over its own, from a folder of their own.
	const modArgs = [];
	if (msg.mod.length > 0) {
		makeDirectories(FS, '/mod');
		FS.mount(engine.WORKERFS, { blobs: msg.mod }, '/mod');
		modArgs.push('-mod', '/mod/');
	}
	// Files the page gives the engine before it starts, as the recording of a benchmark.
	for (const file of msg.files || []) {
		const slash = file.path.lastIndexOf('/');
		makeDirectories(FS, file.path.slice(0, slash));
		FS.writeFile(file.path, new Uint8Array(file.data));
	}
	// What the game writes: its options, replays and saved games, kept by the browser for this site
	// (IndexedDB), apart from the folder of the game, which is only read.
	makeDirectories(FS, '/user');
	try {
		FS.mount(engine.IDBFS, {}, '/user');
		await new Promise((resolve) => FS.syncfs(true, (error) => {
			if (error)
				post('log', { text: 'The saved settings did not load: ' + error, error: true });
			resolve();
		}));
		setInterval(() => saveUserFiles(), 15000);
	} catch (e) {
		post('log', { text: 'No IndexedDB: the settings last until the tab closes', error: true });
	}

	post('status', { text: 'The engine loads the game…' });
	const args = ['--zh', '/game/zh', '--generals', '/game/generals', '--language', msg.language, ...modArgs, ...msg.args];
	post('log', { text: 'main ' + args.join(' ') });
	try {
		engine.callMain(args);
	} catch (e) {
		// With the functions of the stack, as the error of a frame of the loop below.
		post('log', { text: 'The engine stopped: ' + (e && e.stack ? e.stack : e), error: true });
		post('log', { text: memoryLine(), error: true });
		post('crashed', { message: String(e) });
	}
}

// TheSuperHackers @bugfix tedovichka 13/11/2026 A promise of the engine's start that fails with nothing to await it would
// leave the page waiting without a word: it goes to the log, which a report of a start that hung carries.
self.addEventListener('unhandledrejection', (e) => {
	post('log', { text: 'Not handled in the engine: ' + (e.reason && e.reason.stack ? e.reason.stack : e.reason), error: true });
});

// What the engine throws in a frame of its loop, with the functions of the stack.
self.addEventListener('error', (e) => {
	post('log', { text: 'The engine stopped: ' + (e.error && e.error.stack ? e.error.stack : e.message), error: true });
	post('log', { text: memoryLine(), error: true });
	post('crashed', { message: e.message || String(e.error) });
});

// The match of a ticket: the engine reads the config of its authoritative client from a file, which
// lives in the memory of this worker only (it holds the join token).
function startMatch(msg) {
	if (msg.width > 0 && msg.height > 0)
		engine._web_set_resolution(msg.width, msg.height);
	engine.FS.writeFile('/tmp/match.cfg', msg.config);
	engine.ccall('web_start_match', 'number', ['string'], ['/tmp/match.cfg']);
}

// A new ticket for the match that goes on: the engine reads its config at once, and the file goes.
function reconnectMatch(msg) {
	if (!engine)
		return false;
	engine.FS.writeFile('/tmp/reconnect.cfg', msg.config);
	const done = engine.ccall('web_reconnect_match', 'number', ['string'], ['/tmp/reconnect.cfg']) !== 0;
	engine.FS.unlink('/tmp/reconnect.cfg');
	return done;
}

// The custom maps: under /user/Maps, where the game looks for the maps of the player.
const MAPS = '/user/Maps';

function addMaps(msg) {
	const FS = engine.FS;
	const added = [];
	for (const file of msg.files) {
		const path = MAPS + '/' + file.path;
		makeDirectories(FS, path.slice(0, path.lastIndexOf('/')));
		FS.writeFile(path, new Uint8Array(file.data));
		added.push(file.path);
	}
	engine._web_maps_changed();
	saveUserFiles();
	return added;
}

function listMaps() {
	const FS = engine.FS;
	const out = [];
	const walk = (dir, prefix) => {
		for (const name of FS.readdir(dir)) {
			if (name === '.' || name === '..')
				continue;
			const path = dir + '/' + name;
			if (FS.isDir(FS.stat(path).mode))
				walk(path, prefix + name + '/');
			else
				out.push(prefix + name);
		}
	};
	if (FS.analyzePath(MAPS).exists)
		walk(MAPS, '');
	return out;
}

function removeMaps(msg) {
	const FS = engine.FS;
	const removeTree = (path) => {
		if (FS.isDir(FS.stat(path).mode)) {
			for (const name of FS.readdir(path)) {
				if (name !== '.' && name !== '..')
					removeTree(path + '/' + name);
			}
			FS.rmdir(path);
		} else {
			FS.unlink(path);
		}
	};
	const removed = [];
	for (const folder of msg.folders) {
		const name = String(folder).replace(/\\/g, '/').replace(/^\/+|\/+$/g, '');
		if (!name || name.split('/').some((part) => part === '..' || part === '.'))
			continue;
		const path = MAPS + '/' + name;
		if (FS.analyzePath(path).exists) {
			removeTree(path);
			removed.push(name);
		}
	}
	engine._web_maps_changed();
	saveUserFiles();
	return removed;
}

// A file of the engine's own file system, beside the folders of the game, which are only read: for
// tests, like the actions that the trace of the client plays and the trace it writes.
function engineFilePath(path) {
	const name = String(path).replace(/\\/g, '/');
	if (!name.startsWith('/') || name.split('/').some((part) => part === '..' || part === '.') || /^\/game(\/|$)/.test(name))
		throw new Error('not a path of the engine to use: ' + path);
	return name;
}

function writeEngineFile(msg) {
	const FS = engine.FS;
	const path = engineFilePath(msg.path);
	makeDirectories(FS, path.slice(0, path.lastIndexOf('/')));
	FS.writeFile(path, new Uint8Array(msg.data));
	return path;
}

function readEngineFile(msg) {
	const FS = engine.FS;
	const path = engineFilePath(msg.path);
	return FS.analyzePath(path).exists ? FS.readFile(path) : null;
}

// A request of the page that it waits an answer for.
function reply(msg, work) {
	try {
		post('reply', { id: msg.id, result: work(msg) });
	} catch (e) {
		post('reply', { id: msg.id, error: String(e && e.message ? e.message : e) });
	}
}

// The files of the game in /user go to IndexedDB from time to time, when the page goes away, and before
// another engine takes the place of this one. then: called once what was written by now is there.
let saving = false;
let saveAgain = false;
const whenSaved = [];
function saveUserFiles(then) {
	if (then)
		whenSaved.push(then);
	if (!engine) {
		whenSaved.splice(0).forEach((done) => done());
		return;
	}
	if (saving) {
		saveAgain = true;
		return;
	}
	saving = true;
	engine.FS.syncfs(false, () => {
		saving = false;
		if (saveAgain) {
			saveAgain = false;
			saveUserFiles();
			return;
		}
		whenSaved.splice(0).forEach((done) => done());
	});
}

onmessage = (e) => {
	const msg = e.data;
	switch (msg.type) {
	case 'start':
		start(msg).catch((error) => {
			post('log', { text: 'The engine did not start: ' + error, error: true });
			post('crashed', { message: String(error) });
		});
		break;
	case 'resolution':
		// The frame changed its size in a match: the engine takes it as the options of the game would.
		if (engine)
			engine._web_set_resolution(msg.width, msg.height);
		break;
	case 'startMatch':
		if (engine)
			startMatch(msg);
		break;
	case 'leaveMatch':
		if (engine)
			engine._web_leave_match(msg.surrender ? 1 : 0);
		break;
	case 'reconnectMatch':
		reply(msg, reconnectMatch);
		break;
	case 'pause':
		if (engine && !paused)
			paused = engine._web_pause() !== 0;
		break;
	// The page went out of sight or came back: the engine's frames go on a timer without drawing, or with the screen.
	case 'visibility':
		if (engine && engine._web_page_hidden)
			engine._web_page_hidden(msg.hidden ? 1 : 0);
		break;
	case 'resume':
		if (engine && paused) {
			paused = false;
			engine._web_resume();
		}
		break;
	case 'addMaps':
		reply(msg, addMaps);
		break;
	case 'listMaps':
		reply(msg, listMaps);
		break;
	case 'removeMaps':
		reply(msg, removeMaps);
		break;
	case 'hasMap':
		reply(msg, () => engine.ccall('web_has_map', 'number', ['string'], [String(msg.folder)]) !== 0);
		break;
	case 'writeEngineFile':
		reply(msg, writeEngineFile);
		break;
	case 'readEngineFile':
		reply(msg, readEngineFile);
		break;
	case 'mouse':
		if (engine)
			engine._web_input_mouse(msg.message, msg.x, msg.y, msg.buttons, msg.wheel);
		break;
	case 'blur':
		// The page lost the focus: the keys that are down come up.
		if (engine)
			engine._web_input_release_keys();
		break;
	case 'mouseOutside':
		if (engine)
			engine._web_input_mouse_outside();
		break;
	// The fingers: the camera follows two of them and their pinch (main.js), and while they play the orders are the left
	// button's. An engine of before these has none of them.
	case 'cameraPan':
		if (engine && engine._web_input_camera_pan)
			engine._web_input_camera_pan(msg.fromX, msg.fromY, msg.toX, msg.toY);
		break;
	case 'cameraZoom':
		if (engine && engine._web_input_camera_zoom)
			engine._web_input_camera_zoom(msg.factor);
		break;
	case 'touchMode':
		if (engine && engine._web_input_touch_mode)
			engine._web_input_touch_mode(msg.on ? 1 : 0);
		break;
	// The pad of the page (main.js), whenever it changes. An engine of before it has none.
	case 'gamepad':
		if (engine && engine._web_input_gamepad)
			engine._web_input_gamepad(msg.buttons, msg.axes[0], msg.axes[1], msg.axes[2], msg.axes[3], msg.connected ? 1 : 0, msg.blocked ? 1 : 0);
		break;
	case 'key':
		if (engine)
			engine._web_input_key(msg.code, msg.down ? 1 : 0, msg.capsLock ? 1 : 0);
		break;
	case 'save':
		saveUserFiles(msg.reply ? () => post('saved', {}) : undefined);
		break;
	case 'profile':
		if (engine)
			engine._web_profile_frame();
		break;
	case 'selfCheck':
		// The color of test drawn and read back: the picture comes as a snapshot, the frames drawn as the reply.
		reply(msg, () => ({
			started: engine && !msg.inMatch ? engine._web_self_check(msg.argb >>> 0) !== 0 : false,
			framesDrawn: engine ? engine._web_frames_drawn() >>> 0 : 0,
		}));
		break;
	case 'freezeNetwork':
		if (engine)
			engine._web_tunnel_freeze(msg.ms);
		break;
	case 'testCrash':
		throw new Error('a test of the report of a stop of the engine');
	case 'logFrames':
		if (engine)
			engine._web_log_frames();
		break;
	case 'snapshot':
		// The engine reads its back buffer at its next Present and posts it (web_snapshot_ready).
		if (engine)
			engine._web_snapshot();
		break;
	case 'frontend':
		// A message of the lobby to LobbyFrontend. Settings it applies go to Options.ini, which then
		// goes to IndexedDB.
		if (engine) {
			const payload = new Uint8Array(msg.payload);
			engine.ccall('web_frontend_receive', null, ['number', 'array', 'number'], [msg.kind, payload, payload.length]);
			if (msg.kind === 6)
				setTimeout(saveUserFiles, 1000);
		}
		break;
	case 'audio-ended':
		if (engine)
			engine._web_audio_ended(msg.handle);
		break;
	}
};
