// The page of the browser port: the player picks the folder of the installed game, the page finds the
// archives of both games in it and hands their File objects to the worker of the engine, which reads
// them in place (engine-worker.js). Nothing of the folder leaves this tab. The page then forwards the
// mouse and the keys on the canvas to the worker.
//
// The engine plays the matches of the authoritative servers of Commanders Online: window.commanders is
// the API for the lobby in the browser (docs/web-port/MATCHES.md).
//
// With ?embed=1 it is the page in the frame of the lobby: the picker of the folder, then the game alone.
//
// For tests on a local machine only: with ?dev the page takes the folder that web/serve.py serves from
// the disk of the same machine (--game), instead of a folder picked by hand, and shows a panel to start
// a match from a ticket.

// ---- The files of the folders of the games ----
// In this file, not a module of its own: the kit takes the files of the page by their names (make-kit.sh), and the
// page test (game-files.test.mjs) reads this block between its markers.
// The files of the folders of the games that the engine takes, as the engine itself chooses them (BIGFileSystem's
// isGameArchive, FileSystem::isForeignLoose): at the top of each folder the archives of the game, by their names in every
// edition (the lobby's gameFiles.json, Steam's) and those of each language; under it the loose files the game reads, its
// cursors, water, movies, the scripts it ships and the maps of Maps. Archives of mods installed into the game folder
// (Contra's !ContraXBeta2_*.big), the mods kept in CommandersOnlineData and a mod's loose INI, texts or windows are not
// taken: on 4 Nov a Community Patch game in a browser on Windows ended on Contra's ai_markers.ini. Neither are they kept
// in the browser's copy of the game. A mod comes only as the engine's mod (/mod).

const GAME_ARCHIVES = new Set([
  // Zero Hour
  'audiozh.big', 'inizh.big', 'mapszh.big', 'music.big', 'musiczh.big', 'patchdata.big', 'patchini.big', 'patchwindow.big',
  'patchzh.big', 'shaderszh.big', 'speechzh.big', 'terrainzh.big', 'textureszh.big', 'w3dzh.big', 'windowzh.big', 'genseczh.big',
  // Generals
  'audio.big', 'ini.big', 'patch.big', 'speech.big', 'terrain.big', 'textures.big', 'w3d.big', 'window.big', 'gensec.big',
  'maps.big', 'shaders.big',
]);
const GAME_LANGUAGES = ['arabic', 'brazilian', 'chinese', 'english', 'french', 'german', 'italian', 'korean', 'polish', 'russian', 'spanish'];

/** Whether an archive at the top of a folder of the games is one of the game's: <language>ZH.big, Audio<language>ZH.big,
 *  Speech<language>ZH.big, W3D<language>ZH.big, and the same without ZH for Generals, besides those above. */
function isGameArchive(name) {
  const n = name.toLowerCase();
  return GAME_ARCHIVES.has(n) || GAME_LANGUAGES.some((l) => ['', 'audio', 'speech', 'w3d'].some((kind) => n === kind + l + 'zh.big' || n === kind + l + '.big'));
}

/** Whether a loose file of a folder of the games, by its path in it (Data/Cursors/x.ani), is one the game reads. */
function isGameLoose(path) {
  const p = path.replace(/\\/g, '/').toLowerCase();
  return /^data\/(cursors|waterplane|movies)\//.test(p) || /^data\/[^/]+\/movies\//.test(p)
    || /^data\/scripts\/(multiplayerscripts\.scb|skirmishscripts\.scb|scripts\.ini)$/.test(p) || p.startsWith('maps/');
}

/** Whether a file of a folder of the games, by its path in it, is one the engine takes. */
function isGameFile(path) {
  return path.includes('/') ? isGameLoose(path) : isGameArchive(path);
}
// ---- end of the files of the folders of the games ----

const statusLine = document.getElementById('status');
const logView = document.getElementById('log');
const startView = document.getElementById('start');
const startError = document.getElementById('startError');
const screenView = document.getElementById('screen');
let canvas = document.getElementById('canvas');
const pickButton = document.getElementById('pick');
const pickInput = document.getElementById('pickInput');
const toggleLog = document.getElementById('toggleLog');

// The languages of Zero Hour as its language archives name them, English last: an installation of
// another language may have the English archives too (as CommunityPatch.Languages of the lobby).
const LANGUAGES = ['arabic', 'brazilian', 'chinese', 'french', 'german', 'italian', 'korean', 'polish', 'russian', 'spanish', 'english'];
// The folders of an install that the engine never reads: videos, programs and tools around the game.
const SKIPPED_FOLDERS = /^(movies|mss|manuals|redistinstallers|_commonredist|steamapps|support|__installer)$/i;

let worker = null;
let gameWidth = 800;
let gameHeight = 600;

function setStatus(text) {
	statusLine.textContent = text;
}

const MAX_LOG_LINES = 2000;
// All the lines of the log, as many as a report of a problem takes: the view keeps the last ones only.
const MAX_REPORT_LINES = 20000;
const logLines = [];

// What draws, as the log of the engine names it first: "WebGL: ANGLE (...)" or "WebGPU: vendor, architecture".
let gpuInfo = '';

function log(text, isError) {
	logLines.push(isError ? '! ' + text : text);
	if (!gpuInfo && /^(WebGL|WebGPU): /.test(text) && !/draws with WebGL2|did not start|has none|no adapter|lost|error/i.test(text))
		gpuInfo = text.replace(/^Web(GL|GPU): /, '');
	if (benchmark && benchmark.measuring && text.startsWith('Frames:'))
		benchmark.lines.push([performance.now(), text]);
	if (logLines.length > MAX_REPORT_LINES)
		logLines.splice(0, logLines.length - MAX_REPORT_LINES);
	const line = document.createElement('div');
	line.textContent = text;
	if (isError)
		line.className = 'error';
	logView.appendChild(line);
	while (logView.childNodes.length > MAX_LOG_LINES)
		logView.removeChild(logView.firstChild);
	logView.scrollTop = logView.scrollHeight;
}

function showStartError(text) {
	startError.textContent = text;
	startError.classList.remove('hidden');
}

// ----------------------------------------------------------------------------------------------
// The folder of the game
// ----------------------------------------------------------------------------------------------

// The files under a directory handle of the File System Access API, as { path, file }.
async function listDirectory(handle, prefix, out, depth) {
	for await (const [name, entry] of handle.entries()) {
		if (entry.kind === 'directory') {
			if (depth < 4 && !SKIPPED_FOLDERS.test(name))
				await listDirectory(entry, prefix + name + '/', out, depth + 1);
		} else {
			out.push({ path: prefix + name, file: entry });
		}
	}
}

function dirOf(path) {
	const slash = path.lastIndexOf('/');
	return slash < 0 ? '' : path.slice(0, slash + 1);
}

function baseName(path) {
	return path.slice(path.lastIndexOf('/') + 1);
}

function depthOf(path) {
	return path.split('/').length;
}

// Where the archives of both games are in a list of paths, and the files of each that the engine reads:
// the archives of the game in its folder, and the loose files of Data/ and Maps/ the game reads there (isGameFile above).
function findGame(paths) {
	const lower = paths.map((p) => p.toLowerCase());
	const shallowest = (candidates) => candidates.sort((a, b) => depthOf(a) - depthOf(b) || a.length - b.length)[0];

	const zhIndex = shallowest(lower.filter((p) => baseName(p) === 'inizh.big'));
	if (zhIndex === undefined)
		return { error: 'This folder has no archives of the game (INIZH.big). Choose the folder the game is installed in.' };
	const zhRoot = dirOf(zhIndex);

	const generalsIndexes = lower.filter((p) => baseName(p) === 'ini.big' && lower.includes(dirOf(p) + 'w3d.big'));
	const generalsIndex = shallowest(generalsIndexes);
	if (generalsIndex === undefined)
		return { error: 'The archives of the base game (INI.big and W3D.big) are missing: the expansion needs them. Choose a folder that holds both.' };
	const generalsRoot = dirOf(generalsIndex);

	const inZhRoot = new Set(lower.filter((p) => dirOf(p) === zhRoot).map(baseName));
	const language = LANGUAGES.find((l) => inZhRoot.has(l + 'zh.big')) || 'english';

	const files = [];
	const take = (root, mount) => {
		paths.forEach((path, i) => {
			const p = lower[i];
			if (!p.startsWith(root))
				return;
			const rest = path.slice(root.length);
			const restLower = p.slice(root.length);
			const inRoot = !rest.includes('/');
			// The archives of the other game, when it lies inside this one, are its own.
			if (root === zhRoot && generalsRoot.startsWith(zhRoot) && generalsRoot !== zhRoot && p.startsWith(generalsRoot))
				return;
			// The archives and loose files of the game, as the engine takes them (isGameFile).
			if (isGameFile(rest))
				files.push({ index: i, name: mount + '/' + rest });
		});
	};
	take(zhRoot, 'zh');
	take(generalsRoot, 'generals');
	return { files, language };
}

async function startFromHandles(entries) {
	const found = findGame(entries.map((e) => e.path));
	if (found.error) {
		showStartError(found.error);
		return;
	}
	setStatus('Reading the list of files…');
	const blobs = [];
	for (const f of found.files) {
		const entry = entries[f.index];
		// A handle of showDirectoryPicker gives its File; a File, also of another window, is one.
		const file = typeof entry.file.getFile === 'function' ? await entry.file.getFile() : entry.file;
		blobs.push({ name: f.name, data: file });
	}
	start({ blobs, language: found.language });
}

// The folder of the game that the player picked, as a FileSystemDirectoryHandle (commanders.gameFolder), kept in
// IndexedDB of this site: the lobby, of the same origin, reads it there or here, and asks the browser for writing
// into it, as for a mod, without a picker of its own. Database GAME_FOLDER_DB, store 'handles', key 'gameFolder'.
// A folder given as files, by the <input> of the page or of the lobby, has no handle.
const GAME_FOLDER_DB = 'commanders-page';

function gameFolderStore(mode, work) {
	return new Promise((resolve, reject) => {
		const open = indexedDB.open(GAME_FOLDER_DB, 1);
		open.onupgradeneeded = () => open.result.createObjectStore('handles');
		open.onerror = () => reject(open.error);
		open.onsuccess = () => {
			const db = open.result;
			const request = work(db.transaction('handles', mode).objectStore('handles'));
			request.onsuccess = () => { resolve(request.result); db.close(); };
			request.onerror = () => { reject(request.error); db.close(); };
		};
	});
}

async function keepGameFolder(handle) {
	commanders.gameFolder = handle;
	try {
		await gameFolderStore('readwrite', (store) => store.put(handle, 'gameFolder'));
	} catch (e) {
		log('The folder of the game is not kept for the next visit: ' + e, true);
	}
}

// The folder of the last visit, until a folder is picked; the browser asks again before reading it.
const keptGameFolder = (typeof indexedDB !== 'undefined' ? gameFolderStore('readonly', (store) => store.get('gameFolder')) : Promise.resolve(null))
	.then((handle) => {
		if (handle && !commanders.gameFolder)
			commanders.gameFolder = handle;
		return handle || null;
	}, () => null);

// The engine on the files of a folder handle, which becomes commanders.gameFolder.
async function startFromFolder(handle) {
	await keepGameFolder(handle);
	setStatus('Looking through the folder…');
	const entries = [];
	await listDirectory(handle, '', entries, 0);
	await startFromHandles(entries);
}

// The folder of the last visit again, when the browser lets the page read it, asked on this click.
async function reuseGameFolder() {
	const handle = await keptGameFolder;
	if (!handle || !handle.queryPermission)
		return null;
	let state = await handle.queryPermission({ mode: 'read' });
	if (state === 'prompt')
		state = await handle.requestPermission({ mode: 'read' }).catch(() => 'denied');
	return state === 'granted' ? handle : null;
}

pickButton.addEventListener('click', async () => {
	startError.classList.add('hidden');
	audioContext();
	if (window.showDirectoryPicker) {
		let handle = await reuseGameFolder();
		if (!handle) {
			try {
				handle = await window.showDirectoryPicker({ id: 'game', mode: 'read' });
			} catch (e) {
				return; // the player closed the picker
			}
		}
		pickButton.disabled = true;
		await startFromFolder(handle);
		pickButton.disabled = false;
	} else {
		pickInput.click();
	}
});

pickInput.addEventListener('change', async () => {
	const entries = Array.from(pickInput.files).map((file) => {
		// webkitRelativePath starts with the name of the picked folder.
		const path = file.webkitRelativePath.split('/').slice(1).join('/');
		return { path, file };
	}).filter((e) => !e.path.split('/').slice(0, -1).some((d) => SKIPPED_FOLDERS.test(d)));
	await startFromHandles(entries);
});

async function startFromDevServer() {
	const response = await fetch('devdata/index.json');
	if (!response.ok) {
		showStartError('web/serve.py serves no folder of the game (--game).');
		return;
	}
	const index = await response.json();
	const found = findGame(index.files.map((f) => f.path));
	if (found.error) {
		showStartError(found.error);
		return;
	}
	const lazy = found.files.map((f) => ({ name: f.name, url: 'devdata/' + index.files[f.index].path.split('/').map(encodeURIComponent).join('/') }));
	// ?dev=blob takes the way of a picked folder: Blobs that WORKERFS reads, here fetched whole first,
	// without the sounds, which the memory of blobs of a tab does not hold all of.
	if (pageParams.get('dev') === 'blob') {
		setStatus('Loading the files from the local server…');
		const blobs = [];
		for (const f of lazy) {
			if (!/(audio|speech|music)[a-z]*\.big$/i.test(f.name))
				blobs.push({ name: f.name, data: await (await fetch(f.url)).blob() });
		}
		start({ blobs, language: found.language });
		return;
	}
	start({ lazy, language: found.language });
}

// ----------------------------------------------------------------------------------------------
// The engine
// ----------------------------------------------------------------------------------------------

// The files of the folder of the game, kept for a new start of the engine, as with another mod.
let gameFiles = null;

function start(files) {
	gameFiles = files;
	startView.classList.add('hidden');
	screenView.style.display = 'flex';
	logView.classList.remove('hidden');
	toggleLog.classList.remove('hidden');
	launchEngine();
}

// The sizes of the files of this engine, from files.json beside the page that a kit writes; {} without it.
let engineSizes = null;
function engineFileSizes() {
	if (!engineSizes) {
		engineSizes = fetch(new URL('files.json', import.meta.url))
			.then((response) => (response.ok ? response.json() : {}))
			.then((index) => (index && index.files) || {}, () => ({}));
	}
	return engineSizes;
}

// The downloads of a launch, the archives of the patch and the wasm of the engine, for the gate of the lobby:
// loadprogress { stage: 'download', bytes, totalBytes, file } at most about four times a second and at the last
// byte, then { stage: 'starting' } once all of it is in and the engine starts. bytes counts over all of them,
// totalBytes is the sum of their sizes, 0 when a size is not known, as on a page outside a kit.
const LOAD_PROGRESS_MS = 250;
let loadProgress = null;

function beginLoadProgress(files) {
	const total = files.every((f) => f.size > 0) ? files.reduce((sum, f) => sum + f.size, 0) : 0;
	loadProgress = { total, bytes: new Map(files.map((f) => [f.name, 0])), file: files.length > 0 ? files[0].name : '', firedAt: performance.now() };
	// The total at once, before the first byte.
	fire('loadprogress', { stage: 'download', bytes: 0, totalBytes: total, file: loadProgress.file });
	return loadProgress;
}

function loadedBytes(progress) {
	let sum = 0;
	for (const bytes of progress.bytes.values())
		sum += bytes;
	return sum;
}

// The bytes of a file so far, into the progress of its launch while that is the launch of now.
function countLoadProgress(progress, file, bytes) {
	if (!progress || progress !== loadProgress)
		return;
	progress.bytes.set(file, bytes);
	progress.file = file;
	const now = performance.now();
	if (now - progress.firedAt < LOAD_PROGRESS_MS)
		return;
	progress.firedAt = now;
	fire('loadprogress', { stage: 'download', bytes: loadedBytes(progress), totalBytes: progress.total, file });
}

function endLoadProgress(progress) {
	if (!progress || progress !== loadProgress)
		return;
	loadProgress = null;
	const bytes = loadedBytes(progress);
	fire('loadprogress', { stage: 'download', bytes, totalBytes: progress.total, file: progress.file });
	fire('loadprogress', { stage: 'starting', bytes, totalBytes: progress.total, file: '' });
}

// TheSuperHackers @performance tedovichka 10/11/2026 The device and the canvas on a thread of their own (dx8threaded.cpp),
// where the engine has threads: by default in the browsers of Chromium, where it was tried, whose worker of a worker
// takes the canvas; ?renderthread=1 asks for it in the others, ?renderthread=0 keeps the device on the engine's thread.
function renderThreadWanted() {
	const asked = pageParams.get('renderthread');
	if (asked === '0' || asked === '1')
		return asked === '1';
	return !!(navigator.userAgentData && navigator.userAgentData.brands.some((b) => b.brand === 'Chromium'));
}

// TheSuperHackers @bugfix tedovichka 13/11/2026 A start that hangs says so. Once its downloads are in, until the engine is
// ready, a worker that sends nothing (no line of its log, no status) for 180 s (?startwatch=<s> for tests) is taken for
// hung: the page reports it with its log (reason start-stalled), stops the engine and tells the lobby, whose gate then
// says why instead of a bar that never ends. On an Android tablet the start stood still for ten minutes (13 Nov 2026);
// the slowest start seen on the Android emulator said nothing for 45 s, its downloads included.
const START_SILENCE_S = 180;
let lastWorkerMessageAt = 0;
let startWatch = 0;

function watchStart(watched) {
	clearInterval(startWatch);
	const asked = Number(pageParams.get('startwatch'));
	const limit = asked > 0 ? asked : START_SILENCE_S;
	lastWorkerMessageAt = performance.now();
	startWatch = setInterval(() => {
		if (worker !== watched || commanders.state !== 'loading') {
			clearInterval(startWatch);
			return;
		}
		// The downloads show progress of their own, and a slow network is no hang; a hidden tab may hold the engine back.
		if (loadProgress || document.hidden) {
			lastWorkerMessageAt = performance.now();
			return;
		}
		const silent = Math.round((performance.now() - lastWorkerMessageAt) / 1000);
		if (silent < limit)
			return;
		clearInterval(startWatch);
		const last = logLines.length > 0 ? logLines[logLines.length - 1] : '';
		log('The engine has said nothing for ' + silent + ' s while it started: the start is taken for hung', true);
		void reportProblem('start-stalled', 'The start hung: nothing from the engine for ' + silent + ' s after its downloads; its last line: ' + last);
		worker.terminate();
		worker = null;
		setStatus('Error');
		crashed('the start hung', 'start-stalled');
	}, 5000);
}

// TheSuperHackers @bugfix tedovichka 14/11/2026 A start that is not ready after START_SLOW_S reports itself once, with
// where it stands, and goes on: the watch of silence above lets downloads and any line of the log go on for ever, and an
// Android tablet's start with a folder ran endlessly (14 Nov 2026) without a word. ?startslow=<s> for tests.
const START_SLOW_S = 300;
let launches = 0;

function watchStartSlow() {
	const launch = ++launches;
	const asked = Number(pageParams.get('startslow'));
	const limit = asked > 0 ? asked : START_SLOW_S;
	const started = performance.now();
	setTimeout(() => {
		if (launch !== launches || commanders.state !== 'loading')
			return;
		const where = loadProgress
			? 'its downloads at ' + loadedBytes(loadProgress) + ' of ' + loadProgress.total + ' bytes (' + loadProgress.file + ')'
			: 'its downloads in';
		const last = logLines.length > 0 ? logLines[logLines.length - 1] : '';
		void reportProblem('start-slow', 'The start goes on after ' + Math.round((performance.now() - started) / 1000) + ' s, ' + where
			+ (document.hidden ? ', the page hidden' : '') + '; its last line: ' + last);
	}, limit * 1000);
}

// ---- The start on WebGPU ----
// TheSuperHackers @feature tedovichka 17/11/2026 WebGPU is what the lobby asks for by default (WebGL2
// where there is none): a start on it that fails must come out on WebGL2 by itself, and
// the lobby must hear of it, to ask for WebGL2 from then on.
// - A browser that gives no WebGPU that draws (no adapter, one that draws on the CPU, a device that fails its proof,
//   no context for the canvas) starts on WebGL2 at once (engine-worker.js, web_library.js), and says why (the message
//   renderer).
// - An engine that stops or hangs while it starts on WebGPU starts again on WebGL2, once (stopped).
// - A start on WebGPU that never ends, a tab that crashes or that the browser ends, cannot say so: it leaves a mark in
//   the storage of the tab while it goes on in sight, and the next start in the tab that finds the mark is on WebGL2.
//   The mark goes once the engine is up or stops, and when the page goes away or out of sight: a tab closed or left
//   while it loads is no failure of WebGPU.
// What the page says of it once the engine is up: commanders.renderer, what draws; commanders.webGpuFailure, why
// WebGPU does not though this start asked for it, '' otherwise; commanders.webGpuStopped, when that was a start that
// stopped, hung or never ended, which the lobby does not try again by itself.
// deps: storage() (the tab's own, sessionStorage; it may throw), hidden() (the page is out of sight), log(text, error).
const WEBGPU_START_KEY = 'commanders.webgpuStart';

function createWebGpuStart(deps) {
	// The renderer the launch that runs was asked for, and what its engine draws with as far as it said.
	let asked = '';
	let draws = '';
	// Why the engine of the launch does not draw with WebGPU, as its worker or its device said.
	let why = '';
	// The engine of the launch starts on WebGPU and is not up yet.
	let starting = false;
	// A start on WebGPU that stopped in this page, or never ended before it in this tab: no launch of the page asks again.
	let stop = '';

	function mark(on) {
		try {
			if (on)
				deps.storage().setItem(WEBGPU_START_KEY, '1');
			else
				deps.storage().removeItem(WEBGPU_START_KEY);
		} catch (e) {
			// No storage: a start that never ends is tried again.
		}
	}

	function unended() {
		try {
			return deps.storage().getItem(WEBGPU_START_KEY) !== null;
		} catch (e) {
			return false;
		}
	}

	return {
		// A launch asked for a renderer: the one its worker is asked for, WebGL2 for WebGPU that stopped a start here or
		// left one unended.
		launch(renderer) {
			asked = renderer;
			draws = '';
			why = '';
			starting = false;
			if (asked !== 'webgpu')
				return asked;
			if (!stop && unended())
				stop = 'the start on WebGPU before this one never ended';
			mark(false);
			if (!stop)
				return 'webgpu';
			deps.log('WebGPU: ' + stop + ', the game draws with WebGL2');
			return 'webgl';
		},
		// What the engine of the launch draws with (the message renderer of its worker or its device), and why not
		// WebGPU; loading: it is not up yet.
		drawsWith(renderer, reason, loading) {
			draws = renderer === 'webgpu' ? 'webgpu' : 'webgl';
			if (reason)
				why = reason;
			starting = draws === 'webgpu' && loading;
			mark(starting && !deps.hidden());
		},
		// The engine stopped (crashed, closed, or said nothing for too long): true when it was starting on WebGPU, and
		// the page starts it again, on WebGL2. Not a launch with files of its own (a benchmark), whose bytes are the
		// worker's now.
		stopped(message, loading, ownFiles) {
			const again = starting && loading && !ownFiles;
			starting = false;
			mark(false);
			if (!again)
				return false;
			stop = 'the start on WebGPU stopped (' + message + ')';
			deps.log('WebGPU: ' + stop + ': the game starts again with WebGL2', true);
			return true;
		},
		// The engine is up: what draws, as its worker says it at the end (an older one says it only then), and what the
		// page tells of WebGPU.
		ready(renderer) {
			starting = false;
			mark(false);
			const now = draws || renderer || '';
			const failure = asked === 'webgpu' && now !== 'webgpu' ? (stop || why || 'it did not start') : '';
			return { renderer: now, webGpuFailure: failure, webGpuStopped: failure !== '' && stop !== '' };
		},
		// The page went out of sight or came back, or goes away.
		visibility() {
			if (starting)
				mark(!deps.hidden());
		},
		leave() {
			mark(false);
		},
		// For a report: what was asked, what draws, and why not WebGPU.
		facts() {
			return { asked: asked || 'webgl', draws, why: stop || why };
		},
	};
}
// ---- end of the start on WebGPU ----

const webGpuStart = createWebGpuStart({ storage: () => sessionStorage, hidden: () => document.hidden, log: (text, error) => log(text, error) });
addEventListener('pagehide', () => webGpuStart.leave());
document.addEventListener('visibilitychange', () => webGpuStart.visibility());
// The options of the launch that runs, for the one on WebGL2 after it.
let lastLaunch = null;

// The engine that stops while it starts on WebGPU starts again on WebGL2, once: true when it does.
function startsAgainOnWebGl(message, reason) {
	if (!webGpuStart.stopped(message, commanders.state === 'loading', !lastLaunch || (lastLaunch.files || []).length > 0))
		return false;
	void reportProblem('webgpu-start', 'The start on WebGPU stopped' + (reason ? ' (' + reason + ')' : '') + ': ' + message
		+ '; the game starts again with WebGL2');
	void launchEngine(lastLaunch);
	return true;
}

// A new engine: a worker of its own, on a canvas of its own, since a canvas goes to one worker only.
// options: gpu (the renderer of this start), args (more arguments), files ([{ path, data }] for its file
// system before it starts) and noLogicRate (the rate of the logic from a config it starts with).
async function launchEngine(options = {}) {
	lastLaunch = options;
	const gpu = webGpuStart.launch(options.gpu || pageParams.get('gpu') || '');
	let retired = null;
	if (worker) {
		retired = retireEngine(worker);
		worker = null;
		stopAllAudio();
		for (const waiter of requests.values())
			waiter.reject(new Error('the engine started again'));
		requests.clear();
	}
	if (canvas.dataset.used) {
		const fresh = document.createElement('canvas');
		fresh.width = gameWidth;
		fresh.height = gameHeight;
		fresh.tabIndex = 0;
		canvas.replaceWith(fresh);
		canvas = fresh;
		fitCanvas();
	}
	canvas.dataset.used = '1';
	commanders.state = 'loading';
	watchStartSlow();
	// The cursors of the last engine are not those of the next.
	cursorFiles.clear();
	useCursor(0);

	let mod = [];
	if (modUrls.length > 0 || modFromPage) {
		setStatus('Loading the Community Patch…');
		try {
			if (modFromPage) {
				const index = modFromPage;
				modFromPage = null;
				modUrls = await modEntries(index);
			}
		} catch (e) {
			log('The Community Patch did not load: ' + e, true);
			setStatus('Error');
			crashed('the Community Patch did not load: ' + e);
			return;
		}
	}
	const downloads = modWanted(modUrls, gameFiles.language).filter((e) => !e.data).map((e) => ({ name: e.name, size: e.size }));
	// The engine with threads, where the page is isolated and its build has one (engine-worker.js), downloads
	// commanders-mt.wasm, under the name of the engine's wasm all the same.
	const engineSizes = await engineFileSizes();
	const wasmSize = (self.crossOriginIsolated && engineSizes['commanders-mt.wasm']) || engineSizes['commanders.wasm'] || 0;
	downloads.push({ name: 'commanders.wasm', size: wasmSize });
	const progress = beginLoadProgress(downloads);
	if (modUrls.length > 0) {
		try {
			mod = await loadMod(modUrls, gameFiles.language, progress);
		} catch (e) {
			log('The Community Patch did not load: ' + e, true);
			setStatus('Error');
			crashed('the Community Patch did not load: ' + e);
			return;
		}
	}
	// The new engine reads Options.ini from IndexedDB: what the one before wrote goes there first.
	await retired;
	setStatus('Starting the engine…');
	worker = new Worker(new URL('engine-worker.js', import.meta.url), { type: 'module' });
	worker.onmessage = onWorkerMessage;
	watchStart(worker);
	worker.onerror = (e) => {
		log('Error in the worker: ' + (e.message || e), true);
		setStatus('Error');
		crashed(e.message || String(e));
	};

	const offscreen = canvas.transferControlToOffscreen();
	const args = pageParams.get('args');
	const engineArgs = args ? args.split(' ').filter((a) => a) : [];
	if (embedded)
		engineArgs.unshift('--embed', '1');
	// The modern renderer of the engine (docs/modern-render/PLAN.md): ?modern=0 draws as before, for a comparison.
	// Another number is the sum of the parts of it that are on (DX8Modern::Feature).
	if (/^[0-9]+$/.test(pageParams.get('modern') || ''))
		engineArgs.unshift('--modern', pageParams.get('modern'));
	// The threads of the engine's pool beside its own (three at most, as without this): ?pool=0 keeps its work on the
	// engine's thread, for a comparison.
	if (/^[0-3]$/.test(pageParams.get('pool') || ''))
		engineArgs.unshift('--pool', pageParams.get('pool'));
	if (!options.noLogicRate)
		engineArgs.unshift('-logicFramesPerSecond', String(commanders.logicHz));
	engineArgs.push(...(options.args || []));
	const files = options.files || [];
	worker.postMessage({
		type: 'start',
		canvas: offscreen,
		blobs: gameFiles.blobs || [],
		lazy: gameFiles.lazy || [],
		mod,
		language: gameFiles.language,
		args: engineArgs,
		files,
		// The renderer: ?gpu=webgpu for WebGPU, WebGL2 otherwise (docs/web-port/PLAN.md), and for WebGPU that stopped a
		// start here (webGpuStart).
		gpu,
		// The format of the canvas on WebGPU, for tests: rgba8unorm, as on Linux.
		gpuFormat: pageParams.get('gpuformat') || '',
		// The device on a thread of its own (dx8threaded.cpp) where the engine has threads (renderThreadWanted).
		renderThread: renderThreadWanted(),
	}, [offscreen, ...files.map((f) => f.data)]);
	canvas.focus();
}

// An engine that gives way to a new one: what it wrote goes to IndexedDB, and then it stops. The settings
// that the lobby gave it a moment before (the worker saves them a second after) are the next engine's from
// its start, not only once the lobby gives them again. At most a second; its other messages go nowhere.
function retireEngine(old) {
	return new Promise((resolve) => {
		const stop = () => {
			old.terminate();
			resolve();
		};
		old.onmessage = (e) => {
			if (e.data && e.data.type === 'saved')
				stop();
		};
		old.onerror = null;
		old.postMessage({ type: 'save', reply: true });
		setTimeout(stop, 1000);
	});
}

function onWorkerMessage(e) {
	lastWorkerMessageAt = performance.now();
	const msg = e.data;
	switch (msg.type) {
	case 'log':
		log(msg.text, msg.error);
		break;
	case 'status':
		setStatus(msg.text);
		break;
	case 'loadprogress':
		countLoadProgress(loadProgress, msg.file, msg.bytes);
		if (msg.done)
			endLoadProgress(loadProgress);
		break;
	case 'renderer':
		webGpuStart.drawsWith(msg.renderer, msg.why, commanders.state === 'loading');
		break;
	case 'ready':
		endLoadProgress(loadProgress);
		setStatus('The game is running');
		// What draws: the device may have gone to WebGL2 after its worker asked for WebGPU (the message renderer).
		Object.assign(commanders, webGpuStart.ready(msg.renderer));
		log('The checksum of the data of the game: ' + msg.dataChecksum + ', protocol ' + msg.protocolVersion + ', ' + commanders.renderer
			+ (commanders.webGpuFailure ? ' (WebGPU: ' + commanders.webGpuFailure + ')' : ''));
		commanders.protocolVersion = msg.protocolVersion || 0;
		commanders.build = msg.build || null;
		engineReady(msg.dataChecksum);
		break;
	case 'match':
		onMatchEvent(msg.kind, msg.value, msg.message);
		break;
	case 'snapshot':
		onSnapshot(msg);
		break;
	case 'reply':
		onReply(msg);
		break;
	case 'problem':
		reportProblem(msg.reason, msg.text);
		break;
	case 'benchmark':
		onBenchmark(msg.json, msg.done);
		break;
	case 'frontend':
		onFrontendMessage(msg.kind, new Uint8Array(msg.payload));
		break;
	case 'crashed':
		setStatus('Engine error');
		crashed(msg.message);
		break;
	case 'resize':
		gameWidth = msg.width;
		gameHeight = msg.height;
		fitCanvas();
		break;
	case 'audio-pcm':
	case 'audio-encoded':
	case 'audio-play':
	case 'audio-stop':
	case 'audio-set':
		onAudio(msg);
		break;
	case 'cursor':
		setCursor(msg);
		break;
	case 'gamma':
		applyGamma(new Uint16Array(msg.ramp));
		break;
	case 'cursorFile':
		addCursorFile(msg.id, new Uint8Array(msg.data));
		break;
	case 'cursorUse':
		useCursor(msg.id);
		break;
	case 'cursorShow':
		cursorShown = msg.show;
		canvasCursor(cursorShown && cursorCss ? cursorCss : 'none');
		break;
	case 'padCursor':
		showPadCursor(msg);
		break;
	case 'quit':
		// A game that closes while it starts on WebGPU did not start: again on WebGL2.
		if (startsAgainOnWebGl('the game closed while it started', 'quit'))
			break;
		setStatus('The game has closed');
		worker.postMessage({ type: 'save' });
		// Nothing in the lobby closes the engine: one that does so by itself stopped, and the gate says it instead of
		// waiting for a start that never comes.
		if (embedded) {
			crashed('the game closed by itself');
			break;
		}
		commanders.state = 'quit';
		fire('quit', {});
		break;
	}
}

// ----------------------------------------------------------------------------------------------
// window.commanders: what the lobby in the browser drives the engine with (docs/web-port/MATCHES.md)
// ----------------------------------------------------------------------------------------------

const pageParams = new URLSearchParams(location.search);
const embedded = !!pageParams.get('embed');
// The lobby whose tunnel takes the datagrams of the game to its server: the WebSocket at /play/{match}.
// A page that the site serves is beside its lobby.
let lobbyUrl = pageParams.get('lobby') || (location.protocol === 'https:' ? location.origin : 'https://play.commanders-online.net');
// The archives of the mod that the engine loads with -mod, as { name, url } or { name, data }; with
// ?mod= the page takes them from that index before the first start.
let modUrls = [];
let modFromPage = pageParams.get('mod');
// The calls that wait for the engine to be up, the start of a match, its end, and the replies of the worker.
let readyWaiters = [];
let matchWaiter = null;
let endWaiters = [];
let leaving = null;
let nextRequest = 1;
const requests = new Map();

const commanders = new EventTarget();
// canSpectate: the page plays the tickets of spectators, the broadcast of the relay of the lobby.
Object.assign(commanders, { version: 1, state: 'idle', dataChecksum: '', match: null, protocolVersion: 0, renderer: '', webGpuFailure: '', webGpuStopped: false,
	build: null, canSpectate: true, gameFolder: null });
window.commanders = commanders;
// The frames the logic steps a second (?logicHz=, 10 to 60, 30 by default), which the engine takes when it
// starts (-logicFramesPerSecond), as its server has them: not a rate of drawing, which follows the display.
const logicRate = (value) => Math.min(60, Math.max(10, Math.round(Number(value) || 30)));
commanders.logicHz = logicRate(new URLSearchParams(location.search).get('logicHz'));

function fire(name, detail) {
	commanders.dispatchEvent(new CustomEvent(name, { detail }));
}

function hex8(value) {
	return (value >>> 0).toString(16).toUpperCase().padStart(8, '0');
}

function whenReady() {
	if (commanders.state === 'ready' || commanders.state === 'match')
		return Promise.resolve(commanders.dataChecksum);
	if (commanders.state === 'idle')
		return Promise.reject(new Error('no game folder yet'));
	if (commanders.state !== 'loading')
		return Promise.reject(new Error('the engine is ' + commanders.state));
	return new Promise((resolve, reject) => readyWaiters.push({ resolve, reject }));
}

// A request to the worker that it answers with a 'reply' of the same id.
function request(type, fields, transfer) {
	if (!worker)
		return Promise.reject(new Error('the engine does not run'));
	const id = nextRequest++;
	return new Promise((resolve, reject) => {
		requests.set(id, { resolve, reject });
		worker.postMessage(Object.assign({ type, id }, fields), transfer || []);
	});
}

function onReply(msg) {
	const waiter = requests.get(msg.id);
	if (!waiter)
		return;
	requests.delete(msg.id);
	if (msg.error)
		waiter.reject(new Error(msg.error));
	else
		waiter.resolve(msg.result);
}

// A field of a ticket of the lobby, which comes as JSON in camelCase, or as the record in PascalCase.
function ticketField(ticket, name, fallback) {
	const pascal = name[0].toUpperCase() + name.slice(1);
	const value = ticket[name] !== undefined ? ticket[name] : ticket[pascal];
	return value === undefined || value === null ? fallback : value;
}

// LobbyRoutes.GameTunnelUrl at the lobby, as ws:// or wss://, as GameTunnel.cs of the lobby app makes it.
function tunnelUrl(matchId, token) {
	const url = new URL('/play/' + String(matchId).replace(/[-{}]/g, '').toLowerCase() + '?token=' + encodeURIComponent(token), lobbyUrl);
	url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
	return url.href;
}

// The relay of the lobby for a spectator, on the site of the lobby: /relay/{match}/watch/{user}.
function relayUrl(path) {
	const url = new URL(path, lobbyUrl);
	return new URL(url.pathname + url.search, lobbyUrl).href;
}

// The config of the authoritative client for a ticket, as GameClientConfig.Build of the lobby: the
// browser reaches the game server only through the tunnel of the lobby, and a spectator watches the
// broadcast of the relay of the lobby. A config of the lobby given with the ticket is taken as it is, with
// the tunnel added when it has none, and its relay at the address of the lobby as the browser reaches it.
function clientConfig(ticket, configText, options) {
	const matchId = ticketField(ticket, 'matchId', '');
	const token = ticketField(ticket, 'token', '');
	if (configText) {
		if (/^\s*watch=/m.test(configText))
			return configText.replace(/^(\s*watch=)(.*)$/m, (line, key, value) => key + relayUrl(value.trim()));
		if (/^\s*tunnel=/m.test(configText))
			return configText;
		const configToken = /^\s*token=(.*)$/m.exec(configText);
		if (!matchId || !(token || configToken))
			throw new Error('the config has no tunnel, and no ticket says which match it is');
		return 'tunnel=' + tunnelUrl(matchId, token || configToken[1].trim()) + '\n' + configText;
	}
	if (!matchId || !token)
		throw new Error('the ticket has no matchId or token');
	const spectator = !!ticketField(ticket, 'spectator', false);
	const relayPath = ticketField(ticket, 'relayPath', '');
	const lines = [
		spectator && relayPath ? 'watch=' + relayUrl(relayPath) : 'tunnel=' + tunnelUrl(matchId, token),
		'token=' + token,
		'slot=' + ticketField(ticket, 'slot', 0),
		'gameOptions=' + ticketField(ticket, 'gameOptions', ''),
	];
	if (spectator)
		lines.push('spectator=1');
	if (options.cameraHeight !== undefined && options.cameraHeight !== 100)
		lines.push('cameraHeight=' + options.cameraHeight);
	if (options.smoothMotion === false)
		lines.push('smoothMotion=0');
	if (options.maxFps > 0)
		lines.push('maxFps=' + options.maxFps);
	return lines.join('\n') + '\n';
}

commanders.whenReady = whenReady;

commanders.setLobby = (url) => {
	lobbyUrl = new URL(url, location.href).href;
};

// Starts the match of a ticket of the lobby (an object, or its JSON). Resolves when the engine has
// taken it and goes to its server, rejects when it could not.
commanders.startMatch = async (ticket, clientConfigText, options) => {
	if (typeof ticket === 'string')
		ticket = ticket.trim() ? JSON.parse(ticket) : {};
	ticket = ticket || {};
	const config = clientConfig(ticket, clientConfigText || '', options || {});
	await whenReady();
	if (commanders.state === 'match' || matchWaiter)
		throw new Error('a match is on already');
	commanders.match = {
		matchId: ticketField(ticket, 'matchId', ''),
		slot: ticketField(ticket, 'slot', 0),
		spectator: !!ticketField(ticket, 'spectator', false),
		mapId: ticketField(ticket, 'mapId', ''),
		shown: false,
	};
	leaving = null;
	commanders.resume();
	const started = new Promise((resolve, reject) => { matchWaiter = { resolve, reject }; });
	const [width, height] = matchResolution(options || {});
	worker.postMessage({ type: 'startMatch', config, width, height });
	return started;
};

// The resolution of a match: { width, height } of the options, or in the frame of the lobby the size
// of the frame in pixels of the screen, at least the 800x600 that the game is made for and at most 8192
// on a side, in the proportions of the frame. 0 keeps the resolution as it is.
function matchResolution(options) {
	if (options.width > 0 && options.height > 0)
		return [Math.round(options.width), Math.round(options.height)];
	const ratio = window.devicePixelRatio || 1;
	const width = screenView.clientWidth * ratio;
	const height = screenView.clientHeight * ratio;
	if (!embedded || width === 0 || height === 0)
		return [0, 0];
	const scale = Math.min(Math.max(1, 800 / width, 600 / height), 8192 / width, 8192 / height);
	return [Math.round(width * scale / 2) * 2, Math.round(height * scale / 2) * 2];
}

// In a match in the frame of the lobby the resolution follows the frame as it changes, as when the
// player goes full screen; the engine takes it between frames once the map is loaded, so it is asked
// again when the match shows.
let resolutionTimer = 0;
function followFrame() {
	if (!embedded || !worker || commanders.state !== 'match')
		return;
	clearTimeout(resolutionTimer);
	resolutionTimer = setTimeout(() => {
		const [width, height] = matchResolution({});
		if (width > 0 && height > 0)
			worker.postMessage({ type: 'resolution', width, height });
	}, 250);
}
new ResizeObserver(followFrame).observe(screenView);

// The resolution of the game, set by the lobby, in a match or not: the engine takes it between frames
// as its options would, but not while a map loads.
commanders.setResolution = (width, height) => {
	if (!worker || !(width >= 640 && height >= 480))
		return false;
	worker.postMessage({ type: 'resolution', width: Math.round(width), height: Math.round(height) });
	return true;
};

// Leaves the match, or gives it up with { surrender: true }. Resolves when it has ended.
// TheSuperHackers @bugfix tedovichka 09/11/2026 An engine that hangs in a match never ends it: an iPad's that froze as
// the benchmark connected left STOP on "STOPPING THE BENCHMARK…" until the page was loaded again, and its log went with
// it. When the match has not ended LEAVE_TIMEOUT_MS after the request, the page sends the report of the log, ends the
// match for the lobby as one that the player left, and starts the engine again.
const LEAVE_TIMEOUT_MS = 10000;
let leaveWatchdog = 0;
commanders.leaveMatch = (options) => {
	if (commanders.state !== 'match')
		return Promise.resolve();
	leaving = { surrender: !!(options && options.surrender) };
	worker.postMessage({ type: 'leaveMatch', surrender: leaving.surrender });
	const asked = worker;
	const askedMatch = commanders.match;
	clearTimeout(leaveWatchdog);
	leaveWatchdog = setTimeout(() => {
		if (commanders.state === 'match' && worker === asked && commanders.match === askedMatch)
			abandonHungMatch();
	}, LEAVE_TIMEOUT_MS);
	return new Promise((resolve) => endWaiters.push(resolve));
};

// The match of an engine that did not leave it: the report of the log as it is, then a new engine, and the end of the
// match for whoever waits for it, as one that the player left.
function abandonHungMatch() {
	const match = commanders.match;
	log(`The engine did not leave the match in ${LEAVE_TIMEOUT_MS / 1000} s: it hangs, and the page starts it again`, true);
	void reportProblem('hung', 'The engine hung in a match' + (match && match.spectator ? ' as a spectator' : '') + ' and did not leave it');
	const detail = Object.assign({}, match || {}, { reason: leaving && leaving.surrender ? 'surrendered' : 'left', hung: true });
	commanders.match = null;
	leaving = null;
	matchRejection = null;
	frontendOverlay = false;
	benchmark = null;
	if (matchWaiter)
		matchWaiter.reject(new Error('the engine hung'));
	matchWaiter = null;
	// The new engine first: the state is no longer that of a match when the lobby hears of its end.
	void launchEngine();
	const waiters = endWaiters;
	endWaiters = [];
	waiters.forEach((resolve) => resolve(detail));
	fire('matchended', detail);
}

// A new ticket of the lobby for the match that goes on, as after the lobby restarted and the tunnel went
// with it: the client connects again with it and the world stays on the screen. Resolves with true when it
// does, false when there is nothing to connect again (no match, another match or slot, a link that ended
// already): the lobby then joins the match again as after connectionLost.
commanders.reconnect = async (ticket, clientConfigText, options) => {
	if (typeof ticket === 'string')
		ticket = ticket.trim() ? JSON.parse(ticket) : {};
	ticket = ticket || {};
	const config = clientConfig(ticket, clientConfigText || '', options || {});
	const match = commanders.match;
	if (commanders.state !== 'match' || !match || leaving)
		return false;
	const matchId = ticketField(ticket, 'matchId', '');
	if (matchId && match.matchId && String(matchId).toLowerCase() !== String(match.matchId).toLowerCase())
		return false;
	return !!(await request('reconnectMatch', { config }));
};

// The archives that the engine loads as its mod, like the Community Patch: a list of URLs, of
// { name, url } or of { name, data: Blob }, or the URL of an index (docs/web-port/MATCHES.md). The
// archives of the other languages are left out. The engine takes a mod when it starts, so a running
// one starts again; resolves with the checksum of the data when it is up.
commanders.useMod = async (archives) => {
	if (commanders.state === 'match')
		throw new Error('not during a match');
	modUrls = await modEntries(archives);
	if (!gameFiles)
		return null;
	launchEngine();
	return whenReady();
};

// Custom maps, as the lobby hands them out: [{ path: 'MyMap/MyMap.map', data }] with data an
// ArrayBuffer, a typed array or a Blob, under Maps of the user data of the game, kept by the browser.
commanders.addMaps = async (files) => {
	const out = [];
	for (const file of files) {
		const path = String(file.path || file.name || '').replace(/\\/g, '/').replace(/^\/+/, '');
		if (!path || path.split('/').some((part) => part === '..' || part === '.' || part === ''))
			throw new Error('a map file without a proper path: ' + file.path);
		let data = file.data;
		if (data instanceof Blob)
			data = await data.arrayBuffer();
		else if (ArrayBuffer.isView(data))
			data = data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength);
		out.push({ path, data });
	}
	await whenReady();
	return request('addMaps', { files: out }, out.map((f) => f.data));
};

// The custom maps that the game has, as paths under Maps.
commanders.listMaps = async () => {
	await whenReady();
	return request('listMaps', {});
};

commanders.removeMaps = async (folders) => {
	await whenReady();
	return request('removeMaps', { folders });
};

// Whether a match on the custom map of this folder would find it, as the engine looks for it (its map cache,
// by the map's path in the game options), not whether its files are there.
commanders.hasMap = async (folder) => {
	await whenReady();
	return request('hasMap', { folder: String(folder) });
};

// A file of the engine's own file system, for tests: the actions a trace of the client plays
// (-clientTraceActions of ?args=), written before startMatch, and the trace it writes, read during the
// match or after it. data: a string, an ArrayBuffer, a typed array or a Blob.
commanders.writeEngineFile = async (path, data) => {
	await whenReady();
	if (typeof data === 'string')
		data = new TextEncoder().encode(data);
	if (data instanceof Blob)
		data = await data.arrayBuffer();
	const bytes = ArrayBuffer.isView(data) ? data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength) : data.slice(0);
	return request('writeEngineFile', { path, data: bytes }, [bytes]);
};

// The bytes of a file of the engine's own file system as a Uint8Array, or null when there is none.
commanders.readEngineFile = async (path) => {
	await whenReady();
	return request('readEngineFile', { path });
};

// A file of the folder of the game, as a Blob, or null: the lobby reads the previews of the maps from
// MapsZH.big. The path is in the folder of the expansion, or in that of the base game after generals/.
// The lobby in the game, LobbyFrontend of the engine, as on the desktop (Lobby.Client GameFrontend.cs):
// in embed mode the page carries its messages, with the types and payloads of its connection. Each
// message of the game is a 'frontend' event { kind, payload: Uint8Array }; frontendSend(kind, payload)
// hands one to the game, with a Uint8Array, an ArrayBuffer, an array of bytes or a string as UTF-8.
commanders.FRONTEND = {
	TO_LOBBY: { HELLO: 1, MATCH_ENDED: 7, RESIZE: 8, SHOW_PAGE: 9, SETTINGS: 10, LOADING: 11, WAITING: 12 },
	TO_GAME: { QUIT: 3, LEAVE_MATCH: 4, OVERLAY: 5, SETTINGS: 6, SURRENDER: 7, CHAT: 8, VOTE: 9 },
	PAGE: { SETTINGS: 1, PLAYERS: 2, MENU: 3, CHAT_EVERYONE: 4, CHAT_ALLIES: 5 },
};
// While the lobby covers the match (an overlay of 1), the canvas takes no input: the keys, Esc too,
// are the lobby's.
let frontendOverlay = false;

commanders.frontendSend = (kind, payload) => {
	let bytes;
	if (typeof payload === 'string')
		bytes = new TextEncoder().encode(payload);
	else if (payload instanceof ArrayBuffer)
		bytes = new Uint8Array(payload.slice(0));
	else if (ArrayBuffer.isView(payload))
		bytes = new Uint8Array(payload.buffer.slice(payload.byteOffset, payload.byteOffset + payload.byteLength));
	else
		bytes = Uint8Array.from(payload || []);
	if (kind === commanders.FRONTEND.TO_GAME.OVERLAY) {
		frontendOverlay = bytes.length > 0 && bytes[0] !== 0 && commanders.state === 'match';
		if (frontendOverlay)
			sendMouseOutside();
	}
	if (!worker)
		return false;
	worker.postMessage({ type: 'frontend', kind, payload: bytes.buffer }, [bytes.buffer]);
	return true;
};

function onFrontendMessage(kind, payload) {
	if (kind === commanders.FRONTEND.TO_LOBBY.MATCH_ENDED)
		frontendOverlay = false;
	fire('frontend', { kind, payload });
	// The server steps another rate of the logic (MatchEnded reason 3, its rate and ours), or speaks another
	// version of the protocol (reason 4, its version, 0xFFFFFFFF when it did not say, and ours): the end of
	// the match that follows says so. For another rate the engine then starts again at the rate of the server;
	// another protocol means another version of the site, which the page has to load again.
	if (kind === commanders.FRONTEND.TO_LOBBY.MATCH_ENDED && payload.length >= 9 && (payload[0] === 3 || payload[0] === 4)) {
		const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
		const theirs = view.getUint32(1, true);
		const ours = view.getUint32(5, true);
		matchRejection = payload[0] === 3
			? { reason: 'frameRate', serverRate: theirs, engineRate: ours }
			: { reason: 'protocol', serverProtocol: theirs === 0xFFFFFFFF ? null : theirs, engineProtocol: ours };
	}
}

// Why the server rejected the engine, until the end of the match reports it.
let matchRejection = null;

// The rate of the logic of the next start of the engine, as a match ticket gives it: an engine that runs at
// another rate starts again, out of a match only. Resolves with the checksum of the data when it is up.
commanders.setLogicHz = async (rate) => {
	const wanted = logicRate(rate);
	if (wanted === commanders.logicHz)
		return whenReady();
	if (commanders.state === 'match')
		throw new Error('not during a match');
	commanders.logicHz = wanted;
	if (!gameFiles)
		return null;
	launchEngine();
	return whenReady();
};

commanders.readGameFile = async (path) => {
	if (!gameFiles)
		return null;
	const wanted = String(path).replace(/\\/g, '/').replace(/^\/+/, '').toLowerCase();
	const names = /^(zh|generals)\//.test(wanted) ? [wanted] : ['zh/' + wanted, 'generals/' + wanted];
	for (const name of names) {
		const blob = (gameFiles.blobs || []).find((b) => b.name.toLowerCase() === name);
		if (blob)
			return blob.data;
		const lazy = (gameFiles.lazy || []).find((l) => l.name.toLowerCase() === name);
		if (lazy) {
			const response = await fetch(lazy.url);
			return response.ok ? response.blob() : null;
		}
	}
	return null;
};

// The lobby picks the folder of the game itself and hands its files over: the FileList of an
// <input webkitdirectory>, or [{ path, file }] with the paths inside the picked folder. Resolves
// once the engine starts on them; rejects with the reason when the folder holds no game.
// The lobby picks the folder of the game with showDirectoryPicker and hands over its handle: the engine starts on its
// files as useFolder does, and the handle becomes commanders.gameFolder, kept for the next visit. Rejects with the
// reason when the folder holds no game, or the browser does not let the page read it.
commanders.useGameFolder = async (handle) => {
	if (!handle || handle.kind !== 'directory')
		throw new Error('no folder');
	if (handle.queryPermission && (await handle.queryPermission({ mode: 'read' })) !== 'granted')
		throw new Error('the browser does not let the page read the folder');
	const entries = [];
	await listDirectory(handle, '', entries, 0);
	const found = findGame(entries.map((e) => e.path));
	if (found.error)
		throw new Error(found.error);
	audioContext();
	await keepGameFolder(handle);
	await startFromHandles(entries);
};

commanders.useFolder = async (files) => {
	// Files of the window of the lobby are not instances of the File of this frame: told by their fields.
	const entries = Array.from(files, (f) => ('file' in f && 'path' in f
		? f
		: { path: f.webkitRelativePath.split('/').slice(1).join('/'), file: f })).filter((e) => !e.path.split('/').slice(0, -1).some((d) => SKIPPED_FOLDERS.test(d)));
	const found = findGame(entries.map((e) => e.path));
	if (found.error)
		throw new Error(found.error);
	audioContext();
	await startFromHandles(entries);
};

// ----------------------------------------------------------------------------------------------
// The game data kept in the browser
// ----------------------------------------------------------------------------------------------

// The files of the game that the engine reads, copied into the private file system of this site in this
// browser (OPFS), so that a player who comes back need not choose the folder again. They stay on this
// computer: nothing goes to the site. The manifest is written last, so a copy that stopped halfway is no
// copy. Each file keeps the hash of the lobby's check of a folder (gameCheck.ts): the SHA-256 of the
// SHA-256 of each 16 MiB of it, made while it is copied.
const STORE = 'commanders-game';
const STORE_VERSION = 1;
const STORE_PIECE = 16 * 1024 * 1024;

async function storeFolder(create) {
	return (await navigator.storage.getDirectory()).getDirectoryHandle(STORE, { create });
}

// The handle of a file of the store by its name, as zh/Data/INI/GameData.ini.
async function storeFile(folder, name, create) {
	const parts = name.split('/');
	for (const part of parts.slice(0, -1))
		folder = await folder.getDirectoryHandle(part, { create });
	return folder.getFileHandle(parts[parts.length - 1], { create });
}

// TheSuperHackers @bugfix tedovichka 14/11/2026 The writing of a file of the store. Chromium and Firefox give the page
// createWritable; WebKit (Safari, and every browser of iOS and iPadOS, Brave too) has none, only createSyncAccessHandle in a
// worker: KEEP IT on an iPad stopped at "createWritable is not a function" (14 Nov 2026). There a worker of the page writes
// each file, a piece at a time, at the path the page names; it finds the file itself from the private root of the site.
const STORE_WRITER = `
const files = new Map();
async function handleOf(path) {
	let folder = await navigator.storage.getDirectory();
	for (const part of path.slice(0, -1))
		folder = await folder.getDirectoryHandle(part, { create: true });
	return folder.getFileHandle(path[path.length - 1], { create: true });
}
onmessage = async (e) => {
	const { op, id, seq } = e.data;
	try {
		if (op === 'open') {
			const access = await (await handleOf(e.data.path)).createSyncAccessHandle();
			access.truncate(0);
			files.set(id, { access, at: 0 });
		} else if (op === 'write') {
			const file = files.get(id);
			const bytes = new Uint8Array(e.data.data);
			for (let done = 0; done < bytes.length; )
				done += file.access.write(bytes.subarray(done), { at: file.at + done });
			file.at += bytes.length;
		} else if (op === 'close') {
			const file = files.get(id);
			file.access.flush();
			file.access.close();
			files.delete(id);
		}
		postMessage({ seq, ok: true });
	} catch (error) {
		postMessage({ seq, ok: false, error: String(error && error.message ? error.message : error) });
	}
};`;
let storeWriterWorker = null;
let storeWriterNext = 0;
const storeWriterWaiters = new Map();

function storeWriterCall(message) {
	if (!storeWriterWorker) {
		storeWriterWorker = new Worker(URL.createObjectURL(new Blob([STORE_WRITER], { type: 'text/javascript' })));
		storeWriterWorker.onmessage = (e) => {
			const waiter = storeWriterWaiters.get(e.data.seq);
			storeWriterWaiters.delete(e.data.seq);
			if (waiter)
				e.data.ok ? waiter.resolve() : waiter.reject(new Error(e.data.error));
		};
	}
	return new Promise((resolve, reject) => {
		const seq = ++storeWriterNext;
		storeWriterWaiters.set(seq, { resolve, reject });
		storeWriterWorker.postMessage({ ...message, seq });
	});
}

// { write(piece), close() } of a file of the store by its name, as zh/Data/INI/GameData.ini.
async function storeWriter(folder, name) {
	const handle = await storeFile(folder, name, true);
	if (typeof handle.createWritable === 'function') {
		const writable = await handle.createWritable();
		return { write: (piece) => writable.write(piece), close: () => writable.close() };
	}
	const id = ++storeWriterNext;
	const path = [STORE, ...name.split('/')];
	await storeWriterCall({ op: 'open', id, path });
	return {
		// A copy of the piece goes over, not the piece: the page counts its bytes after the write. Not instanceof ArrayBuffer:
		// the pieces of the files that the lobby handed over are of the lobby's window, whose ArrayBuffer is another one.
		write: (piece) => storeWriterCall({ op: 'write', id, data: typeof piece === 'string' ? new TextEncoder().encode(piece).buffer : piece }),
		close: () => storeWriterCall({ op: 'close', id }),
	};
}

async function readStoreManifest() {
	if (!navigator.storage || !navigator.storage.getDirectory)
		return null;
	try {
		const manifest = JSON.parse(await (await (await storeFolder(false)).getFileHandle('manifest.json')).getFile().then((f) => f.text()));
		return manifest.version === STORE_VERSION ? manifest : null;
	} catch (e) {
		return null;
	}
}

function hexOf(bytes) {
	return Array.from(new Uint8Array(bytes), (b) => b.toString(16).padStart(2, '0')).join('');
}

// The hash of gameCheck.ts, piece by piece: each piece goes to work(piece) as it is read.
async function pieceHash(file, work) {
	const count = Math.max(1, Math.ceil(file.size / STORE_PIECE));
	const digests = new Uint8Array(count * 32);
	for (let i = 0; i < count; ++i) {
		const piece = await file.slice(i * STORE_PIECE, (i + 1) * STORE_PIECE).arrayBuffer();
		digests.set(new Uint8Array(await crypto.subtle.digest('SHA-256', piece)), i * 32);
		await work(piece);
	}
	return hexOf(await crypto.subtle.digest('SHA-256', digests));
}

// What this browser keeps: { language, storedAt, bytes, persisted, files: [{ name, size, hash }], leftOut }, or
// null; leftOut names the archives the copy was made without, as the music.
commanders.hasStoredData = async () => {
	const manifest = await readStoreManifest();
	if (!manifest)
		return null;
	const persisted = navigator.storage.persisted ? await navigator.storage.persisted() : false;
	return { language: manifest.language, storedAt: manifest.storedAt, bytes: manifest.bytes, persisted, files: manifest.files, leftOut: manifest.leftOut || [] };
};

// Keeps the files of the folder the engine runs on, in place of what was kept. Asks the browser to keep
// them for good first (navigator.storage.persist(), which some browsers ask the player for). Events
// 'storeprogress' tell { file, bytes, totalBytes }. Resolves with { persisted, bytes, files, leftOut }.
// options.leaveOut: base names of archives the copy goes without, any case, as ['music.big', 'musiczh.big']
// for a browser that gives the site too little room: they are not written nor counted, and a game started from
// the copy plays without them, its music silent.
let storing = null;
commanders.storeData = (options = {}) => {
	if (storing)
		return storing;
	storing = (async () => {
		if (!navigator.storage || !navigator.storage.getDirectory)
			throw new Error('this browser keeps no files for a site');
		if (!gameFiles || !gameFiles.blobs || gameFiles.blobs.length === 0 || gameFiles.stored)
			throw new Error('the engine runs on no chosen folder to keep');
		const leaveOut = new Set((options.leaveOut || []).map((name) => baseName(String(name)).toLowerCase()));
		const blobs = gameFiles.blobs.filter((b) => !leaveOut.has(baseName(b.name).toLowerCase()));
		const leftOut = gameFiles.blobs.filter((b) => !blobs.includes(b)).map((b) => b.name);
		const totalBytes = blobs.reduce((sum, b) => sum + b.data.size, 0);
		const persisted = navigator.storage.persist ? await navigator.storage.persist() : false;
		const root = await navigator.storage.getDirectory();
		await root.removeEntry(STORE, { recursive: true }).catch(() => {});
		if (navigator.storage.estimate) {
			// What is free once the copy before is gone, against what this copy writes.
			const estimate = await navigator.storage.estimate();
			log(`Keeping the game: ${Math.round(totalBytes / 1e6)} MB in ${blobs.length} files${leftOut.length ? ' without ' + leftOut.join(', ') : ''}; `
				+ `the browser gives this site ${Math.round(estimate.quota / 1e6)} MB, ${Math.round(estimate.usage / 1e6)} MB of it used`);
			if (estimate.quota - estimate.usage < totalBytes)
				throw new Error(`the browser gives this site ${Math.round((estimate.quota - estimate.usage) / 1e6)} MB, the game needs ${Math.round(totalBytes / 1e6)} MB`);
		}
		const folder = await root.getDirectoryHandle(STORE, { create: true });
		try {
			const files = [];
			let bytes = 0;
			for (const blob of blobs) {
				const writable = await storeWriter(folder, blob.name);
				const hash = await pieceHash(blob.data, async (piece) => {
					await writable.write(piece);
					bytes += piece.byteLength;
					fire('storeprogress', { file: blob.name, bytes, totalBytes });
				});
				await writable.close();
				files.push({ name: blob.name, size: blob.data.size, hash });
			}
			const manifest = { version: STORE_VERSION, language: gameFiles.language, storedAt: new Date().toISOString(), bytes: totalBytes, files, leftOut };
			const writable = await storeWriter(folder, 'manifest.json');
			await writable.write(JSON.stringify(manifest));
			await writable.close();
			log(`The game is kept in this browser: ${files.length} files, ${Math.round(totalBytes / 1e6)} MB${leftOut.length ? ', without ' + leftOut.join(', ') : ''}`
				+ `${persisted ? '' : ', which the browser may clear when it needs room'}`);
			return { persisted, bytes: totalBytes, files: files.length, leftOut };
		} catch (e) {
			await root.removeEntry(STORE, { recursive: true }).catch(() => {});
			throw e;
		}
	})();
	return storing.finally(() => { storing = null; });
};

// Starts the engine on the kept files, as useFolder does on a folder. Every file must have the size of
// the manifest; with { verify: true } its hash is made again and compared (events 'verifyprogress'
// tell { file, bytes, totalBytes }), which reads all of them. Rejects when nothing is kept or a file is
// not whole: the folder is then chosen again.
commanders.useStoredData = async (options) => {
	const manifest = await readStoreManifest();
	if (!manifest)
		throw new Error('this browser keeps no game');
	const folder = await storeFolder(false);
	const blobs = [];
	// A copy kept before (3 Nov) may hold files of the folder that are not the game's, as a mod's archives: not taken.
	const files = manifest.files.filter((entry) => isGameFile(entry.name.slice(entry.name.indexOf('/') + 1)));
	if (files.length < manifest.files.length)
		log(`The kept game has ${manifest.files.length - files.length} files that are not of the game: left out`);
	for (const entry of files) {
		const file = await (await storeFile(folder, entry.name, false)).getFile();
		if (file.size !== entry.size)
			throw new Error(`the kept file ${entry.name} is not whole: choose the folder of the game again`);
		blobs.push({ name: entry.name, data: file });
	}
	if (options && options.verify) {
		let bytes = 0;
		for (let i = 0; i < blobs.length; ++i) {
			const hash = await pieceHash(blobs[i].data, async (piece) => {
				bytes += piece.byteLength;
				fire('verifyprogress', { file: blobs[i].name, bytes, totalBytes: manifest.bytes });
			});
			if (hash !== files[i].hash)
				throw new Error(`the kept file ${blobs[i].name} changed: choose the folder of the game again`);
		}
	}
	if (manifest.leftOut && manifest.leftOut.length > 0)
		log('The kept game is without ' + manifest.leftOut.join(', ') + ': it plays without them');
	audioContext();
	start({ blobs, language: manifest.language, stored: true });
	return { language: manifest.language, bytes: manifest.bytes, files: files.length, leftOut: manifest.leftOut || [] };
};

commanders.clearStoredData = async () => {
	if (navigator.storage && navigator.storage.getDirectory)
		await (await navigator.storage.getDirectory()).removeEntry(STORE, { recursive: true }).catch(() => {});
};

// The engine stands still while the player is in the lobby: no frames, no sound. A paused engine
// that is still loading stops once it is up; a match resumes it, and a match cannot pause.
commanders.paused = false;
commanders.pause = () => {
	if (commanders.state === 'match')
		return false;
	commanders.paused = true;
	if (worker && commanders.state === 'ready')
		worker.postMessage({ type: 'pause' });
	if (audio)
		audio.ctx.suspend();
	return true;
};
commanders.resume = () => {
	if (!commanders.paused)
		return;
	commanders.paused = false;
	if (worker)
		worker.postMessage({ type: 'resume' });
	if (audio)
		audio.ctx.resume();
};

function onMatchEvent(kind, value, message) {
	const match = commanders.match || { matchId: '', slot: 0, spectator: false, mapId: '', shown: false };
	switch (kind) {
	case 'started':
		commanders.state = 'match';
		commanders.match = match;
		log('The match starts: ' + (match.matchId || 'from the command line'));
		if (matchWaiter)
			matchWaiter.resolve(match);
		matchWaiter = null;
		fire('matchstarted', match);
		break;
	case 'failed':
		commanders.match = null;
		log('The match did not start' + (message ? ': ' + message : ''), true);
		if (message)
			match.message = message;
		if (matchWaiter)
			matchWaiter.reject(new Error('the engine did not take the match' + (message ? ': ' + message : '')));
		matchWaiter = null;
		fire('matchfailed', match);
		break;
	case 'shown':
		match.shown = true;
		fire('matchshown', match);
		followFrame();
		break;
	case 'ended':
	case 'connectionLost':
	case 'surrendered':
	case 'left':
	case 'rejected': {
		const rejection = matchRejection;
		matchRejection = null;
		const rates = rejection && rejection.reason === 'frameRate' ? rejection : null;
		// The player who left left, from the page or from the menu of the match; else a match whose server went silent
		// or dropped the client lost its connection.
		const reason = kind === 'rejected' ? 'rejected' : rejection ? rejection.reason : leaving ? (leaving.surrender ? 'surrendered' : 'left')
			: kind === 'surrendered' || kind === 'left' || kind === 'connectionLost' ? kind : 'normal';
		const detail = Object.assign({}, match, rejection || {}, { reason });
		if (rates) {
			log(`The server steps ${rates.serverRate} frames of the logic a second, this engine ${rates.engineRate}: the engine starts again at ${rates.serverRate}`, true);
		} else if (rejection) {
			log(`The server speaks version ${rejection.serverProtocol ?? '?'} of the protocol, this engine ${rejection.engineProtocol}: the site has a newer version, to load again`, true);
		} else if (kind === 'rejected') {
			detail.serverChecksum = hex8(value);
			detail.dataChecksum = commanders.dataChecksum;
			log('The server rejected the data of the game: it has ' + detail.serverChecksum + ', this game ' + commanders.dataChecksum, true);
		} else {
			log('The match ended: ' + reason);
		}
		commanders.state = 'ready';
		commanders.match = null;
		leaving = null;
		clearTimeout(leaveWatchdog);
		frontendOverlay = false;
		const waiters = endWaiters;
		endWaiters = [];
		waiters.forEach((resolve) => resolve(detail));
		fire('matchended', detail);
		if (rates)
			commanders.setLogicHz(rates.serverRate);
		break;
	}
	}
}

// reason: a word for the lobby where it has a text of its own for the stop, as start-stalled.
function crashed(message, reason) {
	if (startsAgainOnWebGl(message, reason))
		return;
	loadProgress = null;
	const wasMatch = commanders.match;
	const wasState = commanders.state;
	commanders.state = 'crashed';
	commanders.match = null;
	const error = new Error('the engine stopped: ' + message);
	readyWaiters.forEach((w) => w.reject(error));
	readyWaiters = [];
	if (matchWaiter)
		matchWaiter.reject(error);
	matchWaiter = null;
	for (const waiter of requests.values())
		waiter.reject(error);
	requests.clear();
	fire('crashed', { message: String(message), match: wasMatch, reason: reason || '' });
	// TheSuperHackers @bugfix tedovichka 14/11/2026 Every stop of the engine goes to the lobby as a report by itself, not
	// only one in a match: at the start, at the gate, in a match. An iPad's engine stopped at the gate with "Out of bounds
	// memory access" (10 Nov 2026) and left nothing but the player's screenshot. The report has the log of the engine,
	// with the stack of the error and the size of its memory among the last lines (engine-worker.js), so it goes a second
	// later, when the lines the worker sent after the error are in. A start that hung reports itself (start-stalled).
	if (reason !== 'start-stalled') {
		const where = wasMatch ? 'in a match' : wasState === 'loading' ? 'while it started' : 'outside a match (' + wasState + ')';
		setTimeout(() => reportProblem('crashed', 'The engine stopped ' + where + ': ' + message), 1000);
	}
	const waiters = endWaiters;
	endWaiters = [];
	waiters.forEach((resolve) => resolve({ reason: 'crashed' }));
}

// ----------------------------------------------------------------------------------------------
// Reports of problems that the page sends by itself, as the button of the lobby sends one: a zip of the log of
// the engine and of what the page knows (the browser, the renderer, the match) to the lobby (POST
// /api/reports, the form of ReportUpload). One for each reason a page sends; the lobby limits them too.
// ----------------------------------------------------------------------------------------------

const reportedProblems = new Set();
// The sign-in of the player in the lobby, for the reports to carry: the lobby gives it (setReportAuth).
let reportToken = null;

// The CRC-32 of a zip, and a zip that stores its files as they are.
const crcTable = new Uint32Array(256).map((_, n) => {
	let c = n;
	for (let k = 0; k < 8; k++)
		c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
	return c >>> 0;
});
function crc32(bytes) {
	let c = 0xFFFFFFFF;
	for (let i = 0; i < bytes.length; i++)
		c = crcTable[(c ^ bytes[i]) & 0xFF] ^ (c >>> 8);
	return (c ^ 0xFFFFFFFF) >>> 0;
}
function storedZip(files) {
	const encoder = new TextEncoder();
	const parts = [];
	const central = [];
	let offset = 0;
	for (const [name, text] of files) {
		const nameBytes = encoder.encode(name);
		const data = encoder.encode(text);
		const crc = crc32(data);
		const local = new DataView(new ArrayBuffer(30));
		local.setUint32(0, 0x04034B50, true);
		local.setUint16(4, 20, true);
		local.setUint32(14, crc, true);
		local.setUint32(18, data.length, true);
		local.setUint32(22, data.length, true);
		local.setUint16(26, nameBytes.length, true);
		parts.push(local.buffer, nameBytes, data);
		const entry = new DataView(new ArrayBuffer(46));
		entry.setUint32(0, 0x02014B50, true);
		entry.setUint16(4, 20, true);
		entry.setUint16(6, 20, true);
		entry.setUint32(16, crc, true);
		entry.setUint32(20, data.length, true);
		entry.setUint32(24, data.length, true);
		entry.setUint16(28, nameBytes.length, true);
		entry.setUint32(42, offset, true);
		central.push(entry.buffer, nameBytes);
		offset += 30 + nameBytes.length + data.length;
	}
	const size = central.reduce((n, p) => n + p.byteLength, 0);
	const end = new DataView(new ArrayBuffer(22));
	end.setUint32(0, 0x06054B50, true);
	end.setUint16(8, files.length, true);
	end.setUint16(10, files.length, true);
	end.setUint32(12, size, true);
	end.setUint32(16, offset, true);
	return new Blob([...parts, ...central, end.buffer], { type: 'application/zip' });
}

// The version of the page: the commit in its path on the site (/engine/<commit>/, or /engine/<commit>-<engine>/ for a mod
// with an engine of its own), or "dev".
const pageVersion = (/\/engine\/([0-9a-f]+(?:-[a-z0-9]+)?)\//.exec(location.pathname) || [])[1] || 'dev';

function reportProblem(reason, text) {
	log('A problem the page reports: ' + text, true);
	if (reportedProblems.has(reason))
		return Promise.resolve(null);
	reportedProblems.add(reason);
	return sendReport(reason, text, []);
}

// A report to the lobby: report.json with the facts of the page, the log of the engine, and more files.
function sendReport(reason, text, moreFiles) {
	const facts = {
		reason, text, time: new Date().toISOString(), page: pageVersion, url: location.href.replace(/token=[^&]*/g, 'token=…'),
		userAgent: navigator.userAgent, platform: navigator.platform, language: navigator.language,
		screen: { width: screen.width, height: screen.height, devicePixelRatio: window.devicePixelRatio },
		canvas: { width: canvas.width, height: canvas.height, clientWidth: canvas.clientWidth, clientHeight: canvas.clientHeight },
		renderer: commanders.renderer || webGpuStart.facts().draws || webGpuStart.facts().asked, rendererAsked: webGpuStart.facts().asked,
		webgpu: !!navigator.gpu, webGpuFailure: webGpuStart.facts().why, logicHz: commanders.logicHz,
		state: commanders.state, dataChecksum: commanders.dataChecksum, match: commanders.match, build: commanders.build,
		// What tells a device and its engine apart: an iPad says Macintosh and has touch points; the page isolated from
		// other origins runs the engine with threads.
		isolated: self.crossOriginIsolated === true, cores: navigator.hardwareConcurrency || 0,
		deviceMemory: navigator.deviceMemory || 0, touchPoints: navigator.maxTouchPoints || 0,
	};
	const zip = storedZip([['report.json', JSON.stringify(facts, null, 1)], ['engine-log.txt', logLines.join('\n')], ...moreFiles]);
	const form = new FormData();
	form.append('report', zip, 'report.zip');
	form.append('note', `Sent by the engine page by itself: ${reason}. ${text}`.slice(0, 1000));
	const headers = { 'X-Client-Version': 'web-engine ' + pageVersion };
	if (reportToken)
		headers.Authorization = 'Bearer ' + reportToken;
	return fetch(lobbyUrl.replace(/\/+$/, '') + '/api/reports', { method: 'POST', body: form, credentials: 'include', headers }).then(async (response) => {
		const answer = response.ok ? await response.json().catch(() => ({})) : null;
		log(response.ok ? 'The report of the problem went to the lobby: ' + (answer.id || answer.Id || '') : 'The report of the problem did not go: ' + response.status, !response.ok);
		const detail = { reason, id: answer ? (answer.id || answer.Id || '') : '', status: response.status };
		fire('problemreported', detail);
		return detail;
	}, (e) => {
		log('The report of the problem did not go: ' + e, true);
		return null;
	});
}

// A report of a problem with the log of the engine, as the page sends by itself, for the lobby, as for its
// button "Report a problem": resolves with { reason, id, status }, or null when it did not go or one of the
// same reason went already.
commanders.reportProblem = (reason, text) => reportProblem(String(reason || 'player'), String(text || ''));

// The token of the player's sign-in in the lobby, which the reports then carry (Authorization: Bearer), so
// that the lobby knows whose they are; null at the sign-out.
commanders.setReportAuth = (token) => {
	reportToken = token ? String(token) : null;
};

// ----------------------------------------------------------------------------------------------
// The benchmark: a recorded broadcast that the engine plays as a spectator, with no server, the camera on
// the script of the recording (AuthoritativeClient). The engine measures its frames; the page adds what
// the device did, what draws, the browser and the detail, and reports the result to the lobby.
// ----------------------------------------------------------------------------------------------

const DETAIL_LEVELS = { low: 0, medium: 1, high: 2, veryhigh: 3 };
const DETAIL_NAMES = ['Low', 'Medium', 'High', 'Very High'];
const BENCHMARK_WARMUP_SECONDS = 3;
let benchmark = null;

// Runs the benchmark of the recording at url (its file, gzipped or not) and resolves with its result.
// options: renderer ('webgpu' or 'webgl', the page's by default), detail (0 to 3 or low, medium, high,
// very high; the player's by default), width and height (the resolution of the run), report (true: the
// result goes to the lobby as a report), restore (start the engine as it was afterwards; true in the frame
// of the lobby). The engine starts again for the run. Events: benchmarkprogress { seconds, of, fps } and
// benchmarkresult (the result).
commanders.runBenchmark = async (url, options = {}) => {
	if (!gameFiles)
		throw new Error('the folder of the game is not there yet');
	if (commanders.state === 'match')
		throw new Error('not during a match');
	if (benchmark)
		throw new Error('a benchmark runs already');
	const address = new URL(url, location.href);
	const renderer = options.renderer === 'webgpu' || options.renderer === 'webgl' ? options.renderer : pageParams.get('gpu') === 'webgpu' ? 'webgpu' : 'webgl';
	let detail = typeof options.detail === 'number' ? options.detail : DETAIL_LEVELS[String(options.detail || '').toLowerCase().replace(/[\s_-]/g, '')];
	if (!(detail >= 0 && detail <= 3))
		detail = -1;
	const name = address.pathname.split('/').pop().replace(/\.gz$/, '') || 'benchmark.bin';
	// The run counts from here, so that stopBenchmark() also ends it while the recording comes.
	const run = { name, url: address.href, renderer, detail, measuring: false, lines: [], measureFrom: 0,
		report: options.report !== false, restore: options.restore === undefined ? embedded : !!options.restore,
		abort: new AbortController(), launched: false, stopped: false };
	const done = new Promise((resolve, reject) => {
		run.resolve = resolve;
		run.reject = reject;
	});
	benchmark = run;
	let data;
	try {
		const response = await fetch(address, { signal: run.abort.signal });
		if (!response.ok)
			throw new Error(`the benchmark ${address} did not come: ${response.status}`);
		data = await response.arrayBuffer();
		const bytes = new Uint8Array(data, 0, 2);
		if (bytes[0] === 0x1F && bytes[1] === 0x8B)
			data = await new Response(new Blob([data]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
		// TheSuperHackers @feature tedovichka 10/11/2026 options.seconds: the result after so many seconds of the recording
		// (benchmarkSeconds of its config), for the short runs of the tests.
		if (options.seconds > 0) {
			const head = new TextEncoder().encode(`benchmarkSeconds=${Math.round(options.seconds)}\n`);
			const joined = new Uint8Array(head.length + data.byteLength);
			joined.set(head, 0);
			joined.set(new Uint8Array(data), head.length);
			data = joined.buffer;
		}
	} catch (e) {
		if (benchmark === run)
			benchmark = null;
		run.reject(e);
		return done;
	}
	if (run.stopped)
		return done;
	const path = '/bench/' + name;
	// No sound: the battle of a benchmark is loud. The engine that starts after it sounds as before.
	const args = ['-authoritativeClient', path, '--mute', '1'];
	if (detail >= 0)
		args.push('--detail', String(detail));
	if (options.width > 0 && options.height > 0)
		args.push('--resolution', `${Math.round(options.width)}x${Math.round(options.height)}`);
	log(`The benchmark ${name}: ${(data.byteLength / 1048576).toFixed(1)} MB, ${renderer}, detail ${detail >= 0 ? DETAIL_NAMES[detail] : 'of the player'}`);
	run.launched = true;
	launchEngine({ gpu: renderer, args, files: [{ path, data }], noLogicRate: true });
	return done;
};

// TheSuperHackers @feature tedovichka 05/11/2026 The engine runs a benchmark in a match that a game server plays, as a
// spectator: the config of a ticket with benchmark=, recordedSeconds=, cameraOrbit= and detail= (startMatch), the result as
// for a recording ('benchmarkresult'), and the engine leaves the match at its end.
commanders.benchmarkMatch = true;

// Ends the benchmark that runs at once, from the recording's download to its last frame: no result and no
// report, the promise of runBenchmark rejects with Error('stopped'), and an engine that started for the run
// starts again as it was. Nothing without a run. True when it stopped one.
commanders.stopBenchmark = () => {
	const run = benchmark;
	if (!run || !run.abort)
		return false;
	benchmark = null;
	run.stopped = true;
	run.abort.abort();
	log(`The benchmark ${run.name} stopped`);
	setStatus('Benchmark stopped');
	run.reject(new Error('stopped'));
	if (run.launched)
		launchEngine();
	return true;
};

// The frames of the engine's log over the measured part of the run, as averages weighted by their frames:
// what the device drew and uploaded and what the GPU took (the engine measures the frames themselves).
function benchmarkDeviceAverages(lines, from) {
	let frames = 0, draws = 0, upload = 0, engineMs = 0, gpuFrames = 0, gpuMs = 0, last = from, lastFrames = 0;
	const rings = { uniforms: 0, records: 0, stream: 0 };
	for (const [time, text] of lines) {
		const main = /Frames: ([0-9.]+) (?:per|a) second, the engine ([0-9.]+) ms each.*each frame ([0-9]+) draws.* ([0-9.]+) KB uploaded/.exec(text);
		if (main) {
			const count = Number(main[1]) * Math.max(0, time - last) / 1000;
			last = time;
			frames += count;
			engineMs += Number(main[2]) * count;
			draws += Number(main[3]) * count;
			upload += Number(main[4]) * count;
			lastFrames = count;
			continue;
		}
		// WebGPU's rings, after the line of the same frames.
		const ring = /Frames: WebGPU gives each frame ([0-9.]+) KB of uniform blocks, ([0-9.]+) KB of draw records and ([0-9.]+) KB of its stream/.exec(text);
		if (ring) {
			rings.uniforms += Number(ring[1]) * lastFrames;
			rings.records += Number(ring[2]) * lastFrames;
			rings.stream += Number(ring[3]) * lastFrames;
			continue;
		}
		const gpu = /Frames: the GPU took ([0-9.]+) ms each, ([0-9]+) of them measured/.exec(text);
		if (gpu) {
			gpuFrames += Number(gpu[2]);
			gpuMs += Number(gpu[1]) * Number(gpu[2]);
		}
	}
	const round = (value) => Math.round(value * 100) / 100;
	return {
		gpuMs: gpuFrames > 0 ? { avg: round(gpuMs / gpuFrames) } : null,
		drawsPerFrame: frames > 0 ? { avg: Math.round(draws / frames) } : null,
		uploadKBPerFrame: frames > 0 ? { avg: Math.round(upload / frames) } : null,
		ringsKBPerFrame: frames > 0 && rings.uniforms + rings.records + rings.stream > 0
			? { uniforms: Math.round(rings.uniforms / frames), records: Math.round(rings.records / frames), stream: Math.round(rings.stream / frames) } : null,
		engineMsPerFrame: frames > 0 ? { avg: round(engineMs / frames) } : null,
	};
}

// The result as a line of text, to show and to copy.
// The build of the engine in a few words: its commit, a star when it had uncommitted changes, and the branch.
function buildName(build) {
	if (!build || !build.short || build.short === 'unknown')
		return 'of no known commit';
	return build.short + (build.uncommitted ? '*' : '') + (build.branch ? ' (' + build.branch + ')' : '');
}

function benchmarkText(result) {
	const ms = (m) => (m ? m.avg : '?');
	return `${result.benchmark}: ${result.fps} fps, 1% low ${result.low1}, 0.1% low ${result.low01}; frame ${result.frameMs ? result.frameMs.avg : '?'} ms`
		+ ` (p99 ${result.frameMs ? result.frameMs.p99 : '?'}), CPU ${result.cpuMs ? result.cpuMs.avg : '?'} ms, GPU ${ms(result.gpuMs)} ms;`
		+ ` ${ms(result.drawsPerFrame)} draws and ${ms(result.uploadKBPerFrame)} KB a frame; ${result.width}x${result.height}, ${result.detail},`
		+ ` ${result.renderer} on ${result.gpu || '?'}; ${result.browser}; engine ${buildName(result.build)}`;
}

function onBenchmark(json, done) {
	let message;
	try {
		message = JSON.parse(json);
	} catch (e) {
		log('A benchmark message the page does not read: ' + json, true);
		return;
	}
	if (!benchmark)
		benchmark = { name: message.benchmark || '?', resolve: () => {}, reject: () => {}, measuring: false, lines: [], report: false, restore: false };
	if (!done) {
		const progress = message.progress || {};
		// After the warm-up of the engine the window of the device's figures starts afresh.
		if (!benchmark.measuring && progress.seconds >= BENCHMARK_WARMUP_SECONDS) {
			benchmark.measuring = true;
			benchmark.measureFrom = performance.now();
			commanders.logFrames();
			benchmark.lines = [];
		}
		fire('benchmarkprogress', progress);
		return;
	}
	const run = benchmark;
	commanders.logFrames();
	setTimeout(() => {
		// Stopped in the meantime: no result.
		if (run.stopped)
			return;
		const result = Object.assign({}, message, benchmarkDeviceAverages(run.lines, run.measureFrom), {
			renderer: commanders.renderer || run.renderer, gpu: gpuInfo, browser: navigator.userAgent,
			detail: run.detail >= 0 ? DETAIL_NAMES[run.detail] : 'of the player', page: pageVersion, build: commanders.build,
		});
		benchmark = null;
		result.text = benchmarkText(result);
		window.commandersBenchmarkResult = result;
		console.log('BENCHMARK RESULT ' + JSON.stringify(result));
		log('The benchmark: ' + result.text);
		setStatus('Benchmark: ' + result.fps + ' fps');
		commanders.lastBenchmark = result;
		fire('benchmarkresult', result);
		if (run.report)
			sendReport('benchmark', result.text, [['benchmark.json', JSON.stringify(result, null, 1)]]);
		run.resolve(result);
		if (run.restore)
			launchEngine();
	}, 500);
}

// The text of the last result for the clipboard, from a click of the player (the browser asks for one).
commanders.copyBenchmark = () => (commanders.lastBenchmark ? navigator.clipboard.writeText(commanders.lastBenchmark.text) : Promise.resolve());

// ?benchmark=<name>&renderer=webgpu&detail=high&autostart=1 (and width, height, seconds): the benchmark of the site at
// /benchmark/<name>.bin once the engine is up, for runs without the lobby; the result is also on
// window.commandersBenchmarkResult and in the console.
let benchmarkAutostarted = false;
function autostartBenchmark() {
	const name = pageParams.get('benchmark');
	if (!name || !pageParams.get('autostart') || benchmarkAutostarted)
		return;
	benchmarkAutostarted = true;
	const file = /\.(bin|gz)$/.test(name) ? name : name + '.bin';
	commanders.runBenchmark(pageParams.get('benchmarkUrl') || '/benchmark/' + file, {
		renderer: pageParams.get('renderer') || undefined, detail: pageParams.get('detail') || undefined,
		width: Number(pageParams.get('width')) || 0, height: Number(pageParams.get('height')) || 0,
		seconds: Number(pageParams.get('seconds')) || 0, report: pageParams.get('report') !== '0', restore: false,
	}).catch((e) => log('The benchmark did not run: ' + e, true));
}

function engineReady(dataChecksum) {
	commanders.state = 'ready';
	commanders.dataChecksum = dataChecksum;
	if (commanders.paused)
		worker.postMessage({ type: 'pause' });
	if (document.visibilityState === 'hidden')
		worker.postMessage({ type: 'visibility', hidden: true });
	readyWaiters.forEach((w) => w.resolve(dataChecksum));
	readyWaiters = [];
	fire('ready', { dataChecksum });
	autostartBenchmark();
}

// The archives of a mod as { name, url } or { name, data }, from a list or from the URL of an index.
async function modEntries(archives) {
	if (!archives)
		return [];
	if (typeof archives === 'string') {
		const indexUrl = new URL(archives, document.baseURI);
		const response = await fetch(indexUrl);
		if (!response.ok)
			throw new Error('the index of the mod did not load: ' + response.status);
		const index = await response.json();
		// The sizes of the archives, which a kit writes beside them: the site sends them compressed and in
		// chunks, with no length that counts the bytes the page reads.
		const sizes = index.sizes || {};
		const sizeOf = (name) => sizes[name] || sizes[name.replace(/\.copatch$/i, '.big')] || 0;
		// A mod's index has its files beside its archives: mod.ini, how the engine runs it (tools/mods/make-mod-index.py).
		const listed = index.archives ? index.archives.concat(Array.isArray(index.files) ? index.files : []) : index.files || [];
		archives = listed.map((a) => typeof a === 'string'
			? { name: baseName(a), url: new URL(a, indexUrl).href, size: sizeOf(baseName(a)) }
			: { name: a.name || baseName(a.url), url: new URL(a.url || a.name, indexUrl).href, size: a.size || sizeOf(a.name || baseName(a.url)) });
	}
	return archives.map((a) => typeof a === 'string'
		? { name: decodeURIComponent(baseName(new URL(a, document.baseURI).pathname)), url: new URL(a, document.baseURI).href }
		: { name: a.name || baseName(a.url), url: a.url && new URL(a.url, document.baseURI).href, data: a.data, size: a.size || 0 });
}

// Whether an archive of the Community Patch is for all languages or for the one of the game
// (CommunityPatch.BelongsTo of the lobby): the game would load the archives of every language. The Tedovichka Patch
// has its texts in one archive for each language too (tools/tedovichka-patch/build-overlay.py).
const LANGUAGE_ARCHIVES = ['600_900_SuperPatch_CoreAudio', '600_900_SuperPatch_CoreLang', '550_TedovichkaPatch_Lang'];
function belongsTo(archive, language) {
	const name = archive.replace(/\.[^.]*$/, '').toLowerCase();
	for (const prefix of LANGUAGE_ARCHIVES) {
		const p = prefix.toLowerCase();
		if (name.startsWith(p) && name.length > p.length)
			return name.slice(p.length) === language.toLowerCase();
	}
	return true;
}

// The archives of the mod that the game of this language loads: the kit names them .copatch, the game .big. And mod.ini
// of a mod, which the engine reads from the folder of -mod: the loose files of the game folder that it hides (Data/ of
// the player's folder is in the engine's file system). And the cursors of the Community Patch (the files of its index,
// from v223 on), which the engine reads as files from Data/Cursors of the folder of -mod and never from an archive: the
// patch's ForceAttackGround is SCCAttack7.ani, which no game folder has (9 Nov 2026: no cursor for a force attack on the
// ground). Their names are their paths in that folder. TheSuperHackers @bugfix tedovichka 23/12/2026 And the edits of the
// INI files that mod.ini names (Edits = generals-edits.ini, the mod of C&C Generals' own data), which the engine reads
// from the same folder: every .ini at the top of the files of the index, as mod.ini. On staging v360 they never reached
// /mod/ and the engine of a Generals room stopped at its weapons.
function modWanted(entries, language) {
	return entries
		.map((e) => Object.assign({}, e, { name: e.name.replace(/\.copatch$/i, '.big') }))
		.filter((e) => (/\.big$/i.test(e.name) && belongsTo(e.name, language)) || /^[^/\\]+\.ini$/i.test(e.name)
			|| /^data\/cursors\/[^/\\]+\.ani$/i.test(e.name));
}

// The archives of the mod for the worker, fetched whole, their bytes counted into the progress of the launch.
async function loadMod(entries, language, progress) {
	const wanted = modWanted(entries, language);
	const out = [];
	let loaded = 0;
	for (const entry of wanted) {
		setStatus('Loading the Community Patch: ' + (++loaded) + ' of ' + wanted.length + '…');
		let data = entry.data;
		if (!data) {
			const response = await fetch(entry.url);
			if (!response.ok)
				throw new Error(entry.name + ': ' + response.status);
			const reader = response.body.getReader();
			const chunks = [];
			let bytes = 0;
			for (;;) {
				const { done, value } = await reader.read();
				if (done)
					break;
				chunks.push(value);
				bytes += value.byteLength;
				countLoadProgress(progress, entry.name, bytes);
			}
			data = new Blob(chunks);
		}
		out.push({ name: entry.name, data: data instanceof Blob ? data : new Blob([data]) });
	}
	log('Community Patch: ' + out.map((e) => e.name).join(', '));
	return out;
}

// ----------------------------------------------------------------------------------------------
// Sound: WebAudio, which a worker does not have. The engine sends each file once, then plays, stops and
// sets the volume of its sounds by their handles; it hears back when a sound has ended.
// ----------------------------------------------------------------------------------------------
let audio = null;

function audioContext() {
	if (!audio) {
		const ctx = new AudioContext();
		audio = { ctx, buffers: new Map(), voices: new Map() };
	}
	return audio;
}

// Browsers start sound only after the player has done something on the page.
function resumeAudio() {
	if (audio && audio.ctx.state !== 'running' && !commanders.paused)
		audio.ctx.resume();
}
document.addEventListener('pointerdown', resumeAudio, true);
document.addEventListener('keydown', resumeAudio, true);

function onAudio(msg) {
	const a = audioContext();
	switch (msg.type) {
	case 'audio-pcm': {
		const buffer = a.ctx.createBuffer(msg.channels, Math.max(1, msg.frames), msg.rate);
		const pcm = new Int16Array(msg.data);
		for (let c = 0; c < msg.channels; c++) {
			const out = buffer.getChannelData(c);
			for (let i = 0; i < msg.frames; i++)
				out[i] = pcm[i * msg.channels + c] / 32768;
		}
		a.buffers.set(msg.name, buffer);
		break;
	}
	case 'audio-encoded':
		a.buffers.set(msg.name, a.ctx.decodeAudioData(msg.data).catch((e) => {
			log('A sound does not decode: ' + msg.name, true);
			return null;
		}));
		break;
	case 'audio-play': {
		const old = a.voices.get(msg.handle);
		if (old)
			stopVoice(old);
		const voice = { handle: msg.handle, name: msg.name, stopped: false, volume: msg.volume, pan: msg.pan };
		a.voices.set(msg.handle, voice);
		Promise.resolve(a.buffers.get(msg.name)).then((buffer) => {
			if (voice.stopped)
				return;
			if (!buffer) {
				endVoice(voice);
				return;
			}
			const source = new AudioBufferSourceNode(a.ctx, { buffer, playbackRate: msg.rate > 0 ? msg.rate : 1 });
			voice.gain = new GainNode(a.ctx, { gain: voice.volume });
			voice.panner = new StereoPannerNode(a.ctx, { pan: voice.pan });
			source.connect(voice.gain).connect(voice.panner).connect(a.ctx.destination);
			source.onended = () => endVoice(voice);
			voice.source = source;
			source.start();
		});
		break;
	}
	case 'audio-stop': {
		const voice = a.voices.get(msg.handle);
		if (voice) {
			stopVoice(voice);
			a.voices.delete(msg.handle);
		}
		break;
	}
	case 'audio-set': {
		const voice = a.voices.get(msg.handle);
		if (voice) {
			voice.volume = msg.volume;
			voice.pan = msg.pan;
			if (voice.gain) {
				voice.gain.gain.value = msg.volume;
				voice.panner.pan.value = msg.pan;
			}
		}
		break;
	}
	}
}

// For a look from the console: the state of the sound.
window.commandersAudio = () => audio ? { state: audio.ctx.state, files: audio.buffers.size, playing: audio.voices.size,
	voices: Array.from(audio.voices.values(), (v) => v.name.replace(/^.*[\\/]/, '') + ' ' + Math.round(v.volume * 1000) / 1000) } : null;

function stopAllAudio() {
	if (!audio)
		return;
	for (const voice of audio.voices.values())
		stopVoice(voice);
	audio.voices.clear();
}

function stopVoice(voice) {
	voice.stopped = true;
	if (voice.source) {
		voice.source.onended = null;
		try { voice.source.stop(); } catch (e) {}
	}
}

function endVoice(voice) {
	if (voice.stopped || audio.voices.get(voice.handle) !== voice)
		return;
	audio.voices.delete(voice.handle);
	worker.postMessage({ type: 'audio-ended', handle: voice.handle });
}

// The cursor of the game, which its device sets as a hardware cursor: the cursor of the canvas.
let cursorCss = '';
let cursorShown = false;
function setCursor(msg) {
	const image = document.createElement('canvas');
	image.width = msg.width;
	image.height = msg.height;
	image.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(msg.data), msg.width, msg.height), 0, 0);
	cursorCss = 'url(' + image.toDataURL() + ') ' + msg.hotX + ' ' + msg.hotY + ', auto';
	if (cursorShown)
		canvasCursor(cursorCss);
}

// The cursor of the canvas as the game sets it. While the pad has the cursor (GameClient/Gamepad.h) the canvas shows
// none, since a page cannot move the pointer, and the page draws the cursor of the game where the pad put it instead.
let canvasCursorCss = 'none';
const padCursor = { on: false, x: 0, y: 0 };
const padCursorView = document.createElement('img');
padCursorView.id = 'padCursor';
padCursorView.alt = '';
padCursorView.style.cssText = 'position:absolute;left:0;top:0;pointer-events:none;display:none;z-index:4;image-rendering:pixelated';
screenView.appendChild(padCursorView);

function canvasCursor(css) {
	canvasCursorCss = css;
	canvas.style.cursor = padCursor.on ? 'none' : css;
	drawPadCursor();
}

function showPadCursor(msg) {
	padCursor.on = msg.on;
	padCursor.x = msg.x;
	padCursor.y = msg.y;
	canvas.style.cursor = padCursor.on ? 'none' : canvasCursorCss;
	drawPadCursor();
}

// The picture of the cursor of the canvas at the place of the pad, its hot spot on the point.
function drawPadCursor() {
	const match = padCursor.on && /url\((?:"|')?(.*?)(?:"|')?\)\s+(\d+)\s+(\d+)/.exec(canvasCursorCss);
	if (!match) {
		padCursorView.style.display = 'none';
		return;
	}
	if (padCursorView.getAttribute('src') !== match[1])
		padCursorView.src = match[1];
	const rect = canvas.getBoundingClientRect();
	const around = screenView.getBoundingClientRect();
	const x = rect.left - around.left + (padCursor.x + 0.5) * rect.width / gameWidth - Number(match[2]);
	const y = rect.top - around.top + (padCursor.y + 0.5) * rect.height / gameHeight - Number(match[3]);
	padCursorView.style.transform = 'translate(' + Math.round(x) + 'px, ' + Math.round(y) + 'px)';
	padCursorView.style.display = 'block';
}
window.addEventListener('resize', drawPadCursor);

// The cursors of the game as on the desktop: the animated cursors of Windows (.ani) of Data/Cursors,
// which the engine hands over once each, shown as the cursor of the canvas frame by frame at the pace
// of the file, as Windows animates them (WebCursor.cpp).
const cursorFiles = new Map();
let cursorId = 0;
let cursorStep = 0;
let cursorTimer = 0;

// The gamma of the options of the game. Direct3D sets the gamma ramp of the screen, which a page has
// not: the canvas shows through the ramp instead, as an SVG filter, and without one while it is straight.
function applyGamma(ramp) {
	let straight = true;
	for (let i = 0; i < 768 && straight; i++)
		straight = Math.abs(ramp[i] - (i & 255) * 257) < 512;
	if (straight) {
		canvas.style.filter = '';
		return;
	}
	let svg = document.getElementById('gammaFilter');
	if (!svg) {
		svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
		svg.id = 'gammaFilter';
		svg.setAttribute('width', '0');
		svg.setAttribute('height', '0');
		svg.style.position = 'absolute';
		svg.innerHTML = '<filter id="gameGamma" color-interpolation-filters="sRGB"><feComponentTransfer>'
			+ '<feFuncR type="table"/><feFuncG type="table"/><feFuncB type="table"/></feComponentTransfer></filter>';
		document.body.appendChild(svg);
	}
	// 33 points of each channel, between which the filter goes in straight lines.
	const table = (offset) => Array.from({ length: 33 }, (_, k) => (ramp[offset + Math.min(255, k * 8)] / 65535).toFixed(4)).join(' ');
	const functions = svg.querySelectorAll('feFuncR, feFuncG, feFuncB');
	functions.forEach((f, channel) => f.setAttribute('tableValues', table(channel * 256)));
	canvas.style.filter = 'url(#gameGamma)';
}

// For a look from the console: the GPU time of each draw call of the next frame, into the log.
window.commandersProfileFrame = () => worker && worker.postMessage({ type: 'profile' });
// For tests: the datagrams of the match through the tunnel of the lobby go neither way for ms milliseconds,
// as on a network that froze; the tunnel and the client then do what they do then.
commanders.freezeNetwork = (ms) => worker && worker.postMessage({ type: 'freezeNetwork', ms: Number(ms) || 0 });

// For tests: the worker throws, as an engine that stops, and the page reports it as it reports any stop.
commanders.testCrash = () => worker && worker.postMessage({ type: 'testCrash' });

// The costs of the frames since the last "Frames:" lines of the log, into the log now, counted afresh
// from here: a test measures one setting from one call to the next.
commanders.logFrames = () => worker && worker.postMessage({ type: 'logFrames' });

// The picture of the next frame as a PNG, as the engine has it before the gamma: for tests where the
// browser shows no screenshot of the canvas, as headless Chromium on Linux with WebGPU.
const snapshotWaiters = [];
commanders.snapshot = async () => {
	await whenReady();
	if (!worker)
		throw new Error('the engine does not run');
	return new Promise((resolve, reject) => {
		snapshotWaiters.push({ resolve, reject });
		worker.postMessage({ type: 'snapshot' });
	});
};

function onSnapshot(msg) {
	// The color of test of a check of the engine, in the middle of its picture.
	if (selfCheckWaiter) {
		const at = ((msg.height >> 1) * msg.width + (msg.width >> 1)) * 4;
		const bytes = new Uint8Array(msg.data);
		selfCheckWaiter([bytes[at], bytes[at + 1], bytes[at + 2]]);
		selfCheckWaiter = null;
	}
	const waiters = snapshotWaiters.splice(0);
	const picture = new OffscreenCanvas(msg.width, msg.height);
	picture.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(msg.data), msg.width, msg.height), 0, 0);
	picture.convertToBlob({ type: 'image/png' }).then(
		(blob) => waiters.forEach((w) => w.resolve(blob)),
		(e) => waiters.forEach((w) => w.reject(e)));
}

// For a look from the console: the cursors of the game, and which one shows at which step.
window.commandersCursors = () => ({ shown: cursorId, step: cursorStep, cursors: Array.from(cursorFiles, ([id, c]) => ({ id, frames: c.frames, steps: c.steps })) });

function addCursorFile(id, bytes) {
	try {
		cursorFiles.set(id, parseAnimatedCursor(bytes));
	} catch (e) {
		log('A cursor of the game does not read: ' + e.message, true);
		return;
	}
	if (id === cursorId)
		useCursor(id);
}

function useCursor(id) {
	clearTimeout(cursorTimer);
	cursorId = id;
	cursorStep = 0;
	const cursor = cursorFiles.get(id);
	if (!cursor) {
		canvasCursor('none');
		return;
	}
	const show = () => {
		const step = cursor.steps[cursorStep];
		canvasCursor(cursor.frames[step.frame]);
		if (cursor.steps.length > 1) {
			cursorTimer = setTimeout(() => {
				cursorStep = (cursorStep + 1) % cursor.steps.length;
				show();
			}, step.ms);
		}
	};
	show();
}

// A RIFF ACON file: its frames as CSS cursors, and its steps, each a frame and how long it shows.
function parseAnimatedCursor(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const tag = (at) => String.fromCharCode(bytes[at], bytes[at + 1], bytes[at + 2], bytes[at + 3]);
	if (tag(0) !== 'RIFF' || tag(8) !== 'ACON')
		throw new Error('no animated cursor');
	let displayRate = 10;
	let rates = null;
	let sequence = null;
	const frames = [];
	const chunks = (from, to, visit) => {
		for (let at = from; at + 8 <= to;) {
			const size = view.getUint32(at + 4, true);
			visit(tag(at), at + 8, size);
			at += 8 + size + (size & 1);
		}
	};
	const dwords = (at, size) => Array.from({ length: size >> 2 }, (_, i) => view.getUint32(at + i * 4, true));
	chunks(12, bytes.length, (id, at, size) => {
		if (id === 'anih')
			displayRate = view.getUint32(at + 28, true) || 10;
		else if (id === 'rate')
			rates = dwords(at, size);
		else if (id === 'seq ')
			sequence = dwords(at, size);
		else if (id === 'LIST' && tag(at) === 'fram')
			chunks(at + 4, at + size, (sub, from, length) => {
				if (sub === 'icon')
					frames.push(cursorFrame(bytes.subarray(from, from + length)));
			});
	});
	if (frames.length === 0)
		throw new Error('no frames');
	const count = sequence ? sequence.length : frames.length;
	const steps = [];
	for (let i = 0; i < count; i++) {
		const frame = sequence ? sequence[i] : i;
		// The rates are in jiffies, sixtieths of a second.
		steps.push({ frame: frame < frames.length ? frame : 0, ms: ((rates && rates[i]) || displayRate) * 1000 / 60 });
	}
	return { frames, steps };
}

// One frame, a CUR file: its first picture with the hot spot, as a CSS cursor.
function cursorFrame(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const isCursor = view.getUint16(2, true) === 2;
	const hotX = isCursor ? view.getUint16(10, true) : 0;
	const hotY = isCursor ? view.getUint16(12, true) : 0;
	const length = view.getUint32(14, true);
	const offset = view.getUint32(18, true);
	const image = bytes.subarray(offset, offset + length);
	let url;
	if (image[0] === 0x89 && image[1] === 0x50) {
		url = 'data:image/png;base64,' + btoa(String.fromCharCode(...image));
	} else {
		url = dibToDataUrl(image);
	}
	return 'url(' + url + ') ' + hotX + ' ' + hotY + ', auto';
}

// The picture of an icon: a DIB of twice its height, the colors bottom up and then the AND mask,
// whose set bits are the transparent pixels. A picture of 32 bits with alpha takes its alpha instead.
function dibToDataUrl(dib) {
	const view = new DataView(dib.buffer, dib.byteOffset, dib.byteLength);
	const headerSize = view.getUint32(0, true);
	const width = view.getInt32(4, true);
	const height = view.getInt32(8, true) / 2;
	const bits = view.getUint16(14, true);
	const used = view.getUint32(32, true);
	const paletteSize = bits <= 8 ? (used || (1 << bits)) : 0;
	const palette = headerSize;
	const colors = palette + paletteSize * 4;
	const colorStride = ((width * bits + 31) >> 5) << 2;
	const mask = colors + colorStride * height;
	const maskStride = ((width + 31) >> 5) << 2;
	const pixels = new ImageData(width, height);
	let alphaUsed = false;
	if (bits === 32) {
		for (let i = 0; i < width * height; i++)
			alphaUsed = alphaUsed || dib[colors + i * 4 + 3] !== 0;
	}
	for (let y = 0; y < height; y++) {
		const row = colors + (height - 1 - y) * colorStride;
		const maskRow = mask + (height - 1 - y) * maskStride;
		for (let x = 0; x < width; x++) {
			let b, g, r, a = 255;
			if (bits === 32 || bits === 24) {
				const at = row + x * (bits >> 3);
				b = dib[at]; g = dib[at + 1]; r = dib[at + 2];
				if (alphaUsed)
					a = dib[at + 3];
			} else {
				const bit = x * bits;
				const index = (dib[row + (bit >> 3)] >> (8 - bits - (bit & 7))) & ((1 << bits) - 1);
				const at = palette + index * 4;
				b = dib[at]; g = dib[at + 1]; r = dib[at + 2];
			}
			if (!alphaUsed && mask + maskStride * height <= dib.length && (dib[maskRow + (x >> 3)] >> (7 - (x & 7))) & 1)
				a = 0;
			const out = (y * width + x) * 4;
			pixels.data[out] = r;
			pixels.data[out + 1] = g;
			pixels.data[out + 2] = b;
			pixels.data[out + 3] = a;
		}
	}
	const picture = document.createElement('canvas');
	picture.width = width;
	picture.height = height;
	picture.getContext('2d').putImageData(pixels, 0, 0);
	return picture.toDataURL();
}

toggleLog.addEventListener('click', () => logView.classList.toggle('hidden'));

// The picture of the game, as large as the room for it allows, in the proportions of its resolution.
function fitCanvas() {
	const width = screenView.clientWidth;
	const height = screenView.clientHeight;
	if (width === 0 || height === 0)
		return;
	const scale = Math.min(width / gameWidth, height / gameHeight);
	canvas.style.width = Math.floor(gameWidth * scale) + 'px';
	canvas.style.height = Math.floor(gameHeight * scale) + 'px';
}
new ResizeObserver(fitCanvas).observe(screenView);

// What the game wrote goes to the storage of the browser before the page goes away. A hidden page has the engine run its
// frames on a timer without drawing: Chrome on macOS slows the frames of a hidden page to a few a second, and the server
// of a match dropped the player who switched to another tab (14 Nov 2026).
document.addEventListener('visibilitychange', () => {
	if (worker && document.visibilityState === 'hidden')
		worker.postMessage({ type: 'save' });
	if (worker && commanders.state !== 'loading')
		worker.postMessage({ type: 'visibility', hidden: document.visibilityState === 'hidden' });
});

// ----------------------------------------------------------------------------------------------
// Input: the mouse as the messages of a window, the keys as scan codes of DirectInput
// ----------------------------------------------------------------------------------------------

const WM_MOUSEMOVE = 0x0200;
const WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202, WM_LBUTTONDBLCLK = 0x0203;
const WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205, WM_RBUTTONDBLCLK = 0x0206;
const WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208, WM_MBUTTONDBLCLK = 0x0209;
const WM_MOUSEWHEEL = 0x020A;
const MK_LBUTTON = 1, MK_RBUTTON = 2, MK_SHIFT = 4, MK_CONTROL = 8, MK_MBUTTON = 16;
const DOWN = [WM_LBUTTONDOWN, WM_MBUTTONDOWN, WM_RBUTTONDOWN];
const UP = [WM_LBUTTONUP, WM_MBUTTONUP, WM_RBUTTONUP];
const DBLCLK = [WM_LBUTTONDBLCLK, WM_MBUTTONDBLCLK, WM_RBUTTONDBLCLK];
const DOUBLE_CLICK_MS = 500; // GetDoubleClickTime of compat/
const lastDown = [null, null, null];

function gamePosition(clientX, clientY) {
	const rect = canvas.getBoundingClientRect();
	const x = Math.floor((clientX - rect.left) * gameWidth / rect.width);
	const y = Math.floor((clientY - rect.top) * gameHeight / rect.height);
	return [Math.max(0, Math.min(gameWidth - 1, x)), Math.max(0, Math.min(gameHeight - 1, y))];
}

function mouseKeys(e) {
	return (e.buttons & 1 ? MK_LBUTTON : 0) | (e.buttons & 2 ? MK_RBUTTON : 0) | (e.buttons & 4 ? MK_MBUTTON : 0)
		| (e.shiftKey ? MK_SHIFT : 0) | (e.ctrlKey ? MK_CONTROL : 0);
}

function sendMouse(message, e, wheel) {
	sendMouseAt(message, e.clientX, e.clientY, mouseKeys(e), wheel);
}

function sendMouseAt(message, clientX, clientY, buttons, wheel) {
	if (!worker || frontendOverlay)
		return;
	const [x, y] = gamePosition(clientX, clientY);
	worker.postMessage({ type: 'mouse', message, x, y, buttons, wheel: wheel || 0 });
}

// The cursor is outside the window of the game until the pointer moves over the canvas, as when it leaves,
// the tab loses the focus or the lobby covers the match: the game does not scroll at the edge where it was.
function sendMouseOutside() {
	if (worker)
		worker.postMessage({ type: 'mouseOutside' });
}

// ---- The gestures of the fingers ----
// In this file, not a module of its own: the kit takes the files of the page by their names, and the page test
// (touch-gestures.test.mjs) reads this block between its markers.
// The fingers on the game as the mouse that the game takes, in the pixels of the page:
// - a tap: a click of the left button where the finger landed, a unit chosen or an order given as by the mouse;
// - a second tap near the first and soon after it: a double click, all the units of that kind on the screen;
// - a finger that moves: the box of the left button from where it landed (one finger more does not end it);
// - a finger held still: the cursor rests there, for the tooltip of a button of the game, and its lift clicks nothing;
// - two fingers that touch and lift without moving: a click of the right button between them, as the right button of
//   the game: no choice, a command or a building put away, the camera over a point of the radar;
// - two fingers that move: the camera follows the point between them, and their pinch takes it nearer or farther.
// A gesture gives a list of what to do: { type: move | leftDown | drag | leftUp | leftDouble | rightClick, x, y },
// { type: pan, fromX, fromY, toX, toY }, { type: zoom, factor } (nearer above 1), { type: outside }.
const TOUCH_SLOP = 10; // a finger that moved less is still where it landed
const TOUCH_DOUBLE_MS = 400; // the second tap of a double at most this long after the first
const TOUCH_DOUBLE_DISTANCE = 32; // and at most this far from it
const TOUCH_HOLD_MS = 450; // a finger held still this long rests the cursor
const TOUCH_TWO_TAP_MS = 400; // two fingers lifted within this of the second's touch, still: the right button

function createTouchGestures() {
	// idle; pending: one finger, which may still tap; hold: it rests the cursor; box: it drags the box;
	// two: two fingers, which tap or move the camera; done: what is left of a gesture, until every finger is up.
	let state = 'idle';
	const fingers = new Map(); // pointer id -> { x, y, startX, startY }
	let first = null; // the finger of a tap, a hold or a box: { id, x, y } where it landed
	let holdAt = null;
	let two = null; // { ids, at, moved, midX, midY, spread }
	let lastTap = null; // { x, y, t } of the last tap, for a double

	const distance = (ax, ay, bx, by) => Math.hypot(ax - bx, ay - by);
	const ended = () => {
		state = fingers.size > 0 ? 'done' : 'idle';
		first = null;
		holdAt = null;
		two = null;
	};
	const between = () => {
		const a = fingers.get(two.ids[0]);
		const b = fingers.get(two.ids[1]);
		return { x: (a.x + b.x) / 2, y: (a.y + b.y) / 2, spread: distance(a.x, a.y, b.x, b.y) };
	};

	return {
		down(id, x, y, t) {
			fingers.set(id, { x, y, startX: x, startY: y });
			if (state === 'idle') {
				state = 'pending';
				first = { id, x, y };
				holdAt = t + TOUCH_HOLD_MS;
				return [];
			}
			if ((state === 'pending' || state === 'hold') && fingers.size === 2) {
				const out = state === 'hold' ? [{ type: 'outside' }] : [];
				state = 'two';
				holdAt = null;
				lastTap = null;
				two = { ids: [first.id, id], at: t, moved: false };
				Object.assign(two, between());
				two.midX = two.x;
				two.midY = two.y;
				return out;
			}
			return [];
		},

		move(id, x, y) {
			const finger = fingers.get(id);
			if (!finger)
				return [];
			finger.x = x;
			finger.y = y;
			if ((state === 'pending' || state === 'hold') && id === first.id) {
				if (distance(x, y, first.x, first.y) <= TOUCH_SLOP)
					return [];
				const out = state === 'pending' ? [{ type: 'move', x: first.x, y: first.y }] : [];
				state = 'box';
				holdAt = null;
				lastTap = null;
				return [...out, { type: 'leftDown', x: first.x, y: first.y }, { type: 'drag', x, y }];
			}
			if (state === 'box' && id === first.id)
				return [{ type: 'drag', x, y }];
			if (state !== 'two' || !two.ids.includes(id))
				return [];
			if (!two.moved) {
				const still = two.ids.every((other) => {
					const f = fingers.get(other);
					return distance(f.x, f.y, f.startX, f.startY) <= TOUCH_SLOP;
				});
				if (still)
					return [];
				two.moved = true;
			}
			const now = between();
			const out = [];
			if (two.spread > 0 && now.spread > 0 && now.spread !== two.spread)
				out.push({ type: 'zoom', factor: now.spread / two.spread });
			if (now.x !== two.midX || now.y !== two.midY)
				out.push({ type: 'pan', fromX: two.midX, fromY: two.midY, toX: now.x, toY: now.y });
			two.midX = now.x;
			two.midY = now.y;
			two.spread = now.spread;
			return out;
		},

		up(id, x, y, t) {
			const finger = fingers.get(id);
			if (!finger)
				return [];
			fingers.delete(id);
			let out = [];
			if (state === 'pending' && id === first.id) {
				const double = lastTap && t - lastTap.t <= TOUCH_DOUBLE_MS && distance(first.x, first.y, lastTap.x, lastTap.y) <= TOUCH_DOUBLE_DISTANCE;
				const at = double ? lastTap : first;
				out = [{ type: 'move', x: at.x, y: at.y }, { type: double ? 'leftDouble' : 'leftDown', x: at.x, y: at.y },
					{ type: 'leftUp', x: at.x, y: at.y }, { type: 'outside' }];
				lastTap = double ? null : { x: first.x, y: first.y, t };
			} else if (state === 'hold' && id === first.id) {
				out = [{ type: 'outside' }];
			} else if (state === 'box' && id === first.id) {
				out = [{ type: 'drag', x, y }, { type: 'leftUp', x, y }, { type: 'outside' }];
			} else if (state === 'two' && two.ids.includes(id)) {
				const other = fingers.get(two.ids[0] === id ? two.ids[1] : two.ids[0]);
				if (!two.moved && t - two.at <= TOUCH_TWO_TAP_MS) {
					const mx = other ? (other.x + finger.x) / 2 : finger.x;
					const my = other ? (other.y + finger.y) / 2 : finger.y;
					out = [{ type: 'move', x: mx, y: my }, { type: 'rightClick', x: mx, y: my }];
				}
				out.push({ type: 'outside' });
			} else {
				if (state === 'done' && fingers.size === 0)
					state = 'idle';
				return [];
			}
			ended();
			return out;
		},

		// The browser took the touch (a gesture of the system): a box ends where it was, as the game needs the button up.
		cancel(id) {
			const finger = fingers.get(id);
			if (!finger)
				return [];
			fingers.delete(id);
			if (state === 'idle' || state === 'done') {
				if (fingers.size === 0)
					state = 'idle';
				return [];
			}
			const out = state === 'box' && id === first.id ? [{ type: 'leftUp', x: finger.x, y: finger.y }] : [];
			if (state === 'box' && id !== first.id)
				return [];
			if (state === 'two' && !two.ids.includes(id))
				return [];
			out.push({ type: 'outside' });
			ended();
			return out;
		},

		// The time has come for a finger held still: the cursor rests where it landed.
		timer(t) {
			if (state !== 'pending' || holdAt === null || t < holdAt)
				return [];
			state = 'hold';
			holdAt = null;
			lastTap = null;
			return [{ type: 'move', x: first.x, y: first.y }];
		},

		/** When timer is to be called, or null. */
		nextTimer() {
			return state === 'pending' ? holdAt : null;
		},
	};
}
// ---- end of the gestures of the fingers ----

// What the gestures of the fingers do: the mouse of the game, the camera, nothing while the lobby covers the match.
const touchGestures = createTouchGestures();
let touchTimer = 0;
let touchPlaying = false;
let touchHelp = null; // the help of the keys of the fingers (createTouchHelp), once the keys are made

function runTouch(actions) {
	for (const action of actions) {
		switch (action.type) {
		case 'move': sendMouseAt(WM_MOUSEMOVE, action.x, action.y, 0); break;
		case 'leftDown': sendMouseAt(WM_LBUTTONDOWN, action.x, action.y, MK_LBUTTON); break;
		case 'leftDouble': sendMouseAt(WM_LBUTTONDBLCLK, action.x, action.y, MK_LBUTTON); break;
		case 'drag': sendMouseAt(WM_MOUSEMOVE, action.x, action.y, MK_LBUTTON); break;
		case 'leftUp': sendMouseAt(WM_LBUTTONUP, action.x, action.y, 0); break;
		case 'rightClick':
			sendMouseAt(WM_RBUTTONDOWN, action.x, action.y, MK_RBUTTON);
			sendMouseAt(WM_RBUTTONUP, action.x, action.y, 0);
			break;
		case 'pan':
			if (worker && !frontendOverlay) {
				const [fromX, fromY] = gamePosition(action.fromX, action.fromY);
				const [toX, toY] = gamePosition(action.toX, action.toY);
				worker.postMessage({ type: 'cameraPan', fromX, fromY, toX, toY });
			}
			break;
		case 'zoom':
			if (worker && !frontendOverlay)
				worker.postMessage({ type: 'cameraZoom', factor: action.factor });
			break;
		case 'outside': sendMouseOutside(); break;
		}
	}
	clearTimeout(touchTimer);
	const at = touchGestures.nextTimer();
	if (at !== null)
		touchTimer = setTimeout(() => runTouch(touchGestures.timer(performance.now())), Math.max(0, at - performance.now()));
}

// The fingers give the left button only, so while they play the game takes its orders from the left button, whatever
// its options say; the mouse brings the player's setting back (web_input_touch_mode). Said at every touch: options that
// the lobby gives again in the meantime set the setting of the player again.
function touchMode(on) {
	if (!worker || (!on && !touchPlaying))
		return;
	touchPlaying = on;
	worker.postMessage({ type: 'touchMode', on });
	showTouchKeys();
}

function onTouch(e) {
	e.preventDefault();
	if (e.type === 'pointerdown') {
		if (frontendOverlay)
			return;
		canvas.focus();
		touchMode(true);
		runTouch(touchGestures.down(e.pointerId, e.clientX, e.clientY, performance.now()));
	} else if (e.type === 'pointermove') {
		runTouch(touchGestures.move(e.pointerId, e.clientX, e.clientY, performance.now()));
	} else if (e.type === 'pointerup') {
		runTouch(touchGestures.up(e.pointerId, e.clientX, e.clientY, performance.now()));
	} else if (e.type === 'pointercancel') {
		runTouch(touchGestures.cancel(e.pointerId, performance.now()));
	}
}

screenView.addEventListener('pointermove', (e) => {
	if (e.pointerType === 'touch')
		onTouch(e);
	else
		sendMouse(WM_MOUSEMOVE, e);
});
// A finger leaves after each lift: the gestures say when the cursor is outside.
screenView.addEventListener('pointerleave', (e) => {
	if (e.pointerType !== 'touch')
		sendMouseOutside();
});
screenView.addEventListener('pointercancel', (e) => {
	if (e.pointerType === 'touch')
		onTouch(e);
	else
		sendMouseOutside();
});
// Safari zooms the page with two fingers whatever its viewport says: the fingers are the game's.
for (const type of ['gesturestart', 'gesturechange'])
	document.addEventListener(type, (e) => e.preventDefault());
window.addEventListener('blur', () => {
	sendMouseOutside();
	// The keys that are down come up: the chat of the lobby over the game, say, takes the focus and their ups.
	if (worker)
		worker.postMessage({ type: 'blur' });
	releaseTouchHolds();
});
// The frame has the focus again, as when the lobby gives it back after its chat: the keys go to the game at once.
window.addEventListener('focus', () => canvas.focus());
screenView.addEventListener('pointerdown', (e) => {
	if (e.pointerType === 'touch') {
		onTouch(e);
		return;
	}
	if (e.button > 2 || frontendOverlay)
		return;
	touchMode(false);
	canvas.focus();
	e.target.setPointerCapture(e.pointerId);
	// As Windows: the second press near the first within the double click time is a double click.
	const now = performance.now();
	const last = lastDown[e.button];
	const double = last && now - last.time < DOUBLE_CLICK_MS && Math.abs(e.clientX - last.x) < 4 && Math.abs(e.clientY - last.y) < 4;
	lastDown[e.button] = double ? null : { time: now, x: e.clientX, y: e.clientY };
	sendMouse(double ? DBLCLK[e.button] : DOWN[e.button], e);
	e.preventDefault();
});
screenView.addEventListener('pointerup', (e) => {
	if (e.pointerType === 'touch') {
		onTouch(e);
		return;
	}
	if (e.button > 2)
		return;
	sendMouse(UP[e.button], e);
	e.preventDefault();
});
screenView.addEventListener('wheel', (e) => {
	sendMouse(WM_MOUSEWHEEL, e, e.deltaY < 0 ? 120 : -120);
	e.preventDefault();
}, { passive: false });
screenView.addEventListener('contextmenu', (e) => e.preventDefault());

// KeyboardEvent.code to the scan codes of DirectInput (DIK_*), which the game takes its keys as.
const DIK = {
	Escape: 0x01, Digit1: 0x02, Digit2: 0x03, Digit3: 0x04, Digit4: 0x05, Digit5: 0x06, Digit6: 0x07, Digit7: 0x08,
	Digit8: 0x09, Digit9: 0x0A, Digit0: 0x0B, Minus: 0x0C, Equal: 0x0D, Backspace: 0x0E, Tab: 0x0F,
	KeyQ: 0x10, KeyW: 0x11, KeyE: 0x12, KeyR: 0x13, KeyT: 0x14, KeyY: 0x15, KeyU: 0x16, KeyI: 0x17, KeyO: 0x18, KeyP: 0x19,
	BracketLeft: 0x1A, BracketRight: 0x1B, Enter: 0x1C, ControlLeft: 0x1D,
	KeyA: 0x1E, KeyS: 0x1F, KeyD: 0x20, KeyF: 0x21, KeyG: 0x22, KeyH: 0x23, KeyJ: 0x24, KeyK: 0x25, KeyL: 0x26,
	Semicolon: 0x27, Quote: 0x28, Backquote: 0x29, ShiftLeft: 0x2A, Backslash: 0x2B,
	KeyZ: 0x2C, KeyX: 0x2D, KeyC: 0x2E, KeyV: 0x2F, KeyB: 0x30, KeyN: 0x31, KeyM: 0x32,
	Comma: 0x33, Period: 0x34, Slash: 0x35, ShiftRight: 0x36, NumpadMultiply: 0x37, AltLeft: 0x38, Space: 0x39,
	CapsLock: 0x3A, F1: 0x3B, F2: 0x3C, F3: 0x3D, F4: 0x3E, F5: 0x3F, F6: 0x40, F7: 0x41, F8: 0x42, F9: 0x43, F10: 0x44,
	NumLock: 0x45, ScrollLock: 0x46, Numpad7: 0x47, Numpad8: 0x48, Numpad9: 0x49, NumpadSubtract: 0x4A,
	Numpad4: 0x4B, Numpad5: 0x4C, Numpad6: 0x4D, NumpadAdd: 0x4E, Numpad1: 0x4F, Numpad2: 0x50, Numpad3: 0x51,
	Numpad0: 0x52, NumpadDecimal: 0x53, IntlBackslash: 0x56, F11: 0x57, F12: 0x58,
	NumpadEnter: 0x9C, ControlRight: 0x9D, NumpadDivide: 0xB5, PrintScreen: 0xB7, AltRight: 0xB8, Pause: 0xC5,
	Home: 0xC7, ArrowUp: 0xC8, PageUp: 0xC9, ArrowLeft: 0xCB, ArrowRight: 0xCD, End: 0xCF, ArrowDown: 0xD0,
	PageDown: 0xD1, Insert: 0xD2, Delete: 0xD3, MetaLeft: 0xDB, MetaRight: 0xDC, ContextMenu: 0xDD,
};

function sendKey(e, down) {
	// F11 is the full screen of the browser, which the game does not use.
	if (e.code === 'F11')
		return;
	const code = DIK[e.code];
	if (!worker || code === undefined || frontendOverlay)
		return;
	if (down && e.repeat)
		return; // the game repeats keys itself
	worker.postMessage({ type: 'key', code, down, capsLock: e.getModifierState('CapsLock') });
	// The keys of the game that the browser would take for itself.
	if (!(e.metaKey && !down))
		e.preventDefault();
}

// Esc closes the help of the keys of the fingers where it is open, and goes no further: neither its down nor its up.
let escapeClosedHelp = false;
screenView.addEventListener('keydown', (e) => {
	if (e.code === 'Escape' && touchHelp?.isOpen()) {
		touchHelp.close();
		escapeClosedHelp = true;
		e.preventDefault();
		return;
	}
	sendKey(e, true);
});
screenView.addEventListener('keyup', (e) => {
	if (e.code === 'Escape' && escapeClosedHelp) {
		escapeClosedHelp = false;
		e.preventDefault();
		return;
	}
	sendKey(e, false);
});
screenView.addEventListener('focusout', () => {
	// The keys that are down when the canvas loses the focus come up, as when Windows takes them away.
	if (worker)
		worker.postMessage({ type: 'blur' });
	releaseTouchHolds();
});

// ---- The pad ----
// Only a page reads a gamepad (the Gamepad API is not in workers): the page hands the engine its state whenever it
// changes, the buttons in the standard layout (a bit each, GamepadState of GameClient/Gamepad.h) and the sticks, and the
// engine plays it (Gamepad.cpp). The page keeps the pad while the lobby covers the match, outside a match, and while the
// page is hidden, when no frame of it would tell the engine that a stick came back to the middle.
const PAD_BUTTONS = 17;
const PAD_TRIGGER_DOWN = 0.4; // a trigger, a button of the mouse, goes down past this part of its way
const PAD_TRIGGER_UP = 0.25; // and comes up under this one, so that a finger resting near one point does not click again and again
let padFrame = 0;
let padSent = '';

// TheSuperHackers @bugfix tedovichka 14/11/2026 A pad the browser has no layout for (Gamepad.mapping '') hands over its
// buttons and axes in the order of its own report. The GameSir G7 Pro as a HID pad (3537:1022, the driver hid-generic)
// has on Linux 15 buttons, A B C X Y Z LB RB LT RT Select Start Home L3 R3, and the axes X Y Z Rz Gas Brake and a hat:
// read as the standard layout, its RT was Menu (the menu of the match), its LT View (the radar, which then held the
// cursor), and its cross nothing. PAD_LAYOUTS has the layouts that such pads come in, by their numbers of buttons and
// axes: a standard place for each button (-1: none), the axes of the sticks, those of the triggers (at rest at -1) and
// those of the hat of the cross. A pad of another layout keeps its buttons in their places, and its right stick only
// if both its axes were in the middle when the page first saw it: an axis of a trigger rests at an end.
const PAD_LAYOUTS = [
	// Linux, a HID pad of the layout of Android: the kernel gives its 15 buttons the codes BTN_A to BTN_THUMBR (A B C X Y Z
	// LB RB LT RT Select Start Home L3 R3), its sticks the axes X Y and Z Rz, its triggers Gas (RT) and Brake (LT), its
	// cross a hat. GameSir, 8BitDo and others in their HID or Android mode.
	{ buttons: 15, axes: 8, map: [0, 1, -1, 2, 3, -1, 4, 5, 6, 7, 8, 9, 16, 10, 11], sticks: [0, 1, 2, 3], triggers: [5, 4], hat: [6, 7] },
	// Linux, an Xbox 360 pad of the xpad driver that the browser does not know: A B X Y LB RB Back Start Guide L3 R3, the
	// triggers on the axes Z and Rz, the cross a hat.
	{ buttons: 11, axes: 8, map: [0, 1, 2, 3, 4, 5, 8, 9, 16, 10, 11], sticks: [0, 1, 3, 4], triggers: [2, 5], hat: [6, 7] },
];
const padMemos = new Map(); // what the page keeps of each pad, by its place and name

// The pad in the standard layout: a bit of each button down (GamepadState of GameClient/Gamepad.h) and the sticks.
function readPad(pad) {
	const key = pad.index + ' ' + pad.id;
	let memo = padMemos.get(key);
	if (!memo) {
		memo = { triggers: [false, false], low: [], rightStick: Math.abs(pad.axes[2] || 0) < 0.3 && Math.abs(pad.axes[3] || 0) < 0.3 };
		padMemos.set(key, memo);
	}
	const standard = pad.mapping === 'standard';
	const layout = standard ? null : PAD_LAYOUTS.find((l) => pad.buttons.length === l.buttons && pad.axes.length === l.axes);
	const values = new Array(PAD_BUTTONS).fill(0);
	pad.buttons.forEach((button, i) => {
		const place = layout ? layout.map[i] : i;
		if (!button || place < 0 || place >= PAD_BUTTONS)
			return;
		// A trigger by how far it went, any other button by whether it is down.
		const trigger = place === 6 || place === 7;
		const value = trigger ? (button.value || (button.pressed ? 1 : 0)) : (button.pressed ? 1 : button.value);
		values[place] = Math.max(values[place], value);
	});
	const axis = (i) => pad.axes[i] || 0;
	let sticks = [0, 1, 2, 3];
	if (layout) {
		sticks = layout.sticks;
		// An axis of a trigger counts once it has been seen at rest, at its end: before its first move a browser may have
		// it at 0, which would be half its way.
		layout.triggers.forEach((i, t) => {
			if (axis(i) < -0.9)
				memo.low[i] = true;
			if (memo.low[i])
				values[6 + t] = Math.max(values[6 + t], (axis(i) + 1) / 2);
		});
		const [hatX, hatY] = layout.hat;
		values[12] = Math.max(values[12], axis(hatY) < -0.5 ? 1 : 0);
		values[13] = Math.max(values[13], axis(hatY) > 0.5 ? 1 : 0);
		values[14] = Math.max(values[14], axis(hatX) < -0.5 ? 1 : 0);
		values[15] = Math.max(values[15], axis(hatX) > 0.5 ? 1 : 0);
	}
	let buttons = 0;
	for (let i = 0; i < PAD_BUTTONS; i++) {
		let down = values[i] > 0.5;
		if (i === 6 || i === 7) {
			const t = i - 6;
			memo.triggers[t] = memo.triggers[t] ? values[i] >= PAD_TRIGGER_UP : values[i] > PAD_TRIGGER_DOWN;
			down = memo.triggers[t];
		}
		if (down)
			buttons |= 1 << i;
	}
	const useRight = standard || !!layout || memo.rightStick;
	const axes = [axis(sticks[0]), axis(sticks[1]), useRight ? axis(sticks[2]) : 0, useRight ? axis(sticks[3]) : 0];
	return { buttons, axes };
}

// TheSuperHackers @bugfix tedovichka 14/11/2026 The pad the player used last: the one whose state changed latest
// (Gamepad.timestamp), one of the standard layout first among equals. On a Linux desktop with Steam a virtual "Microsoft X-Box
// 360 pad" of Steam (28de:11ff) stays connected and never moves; it came before the player's own pad, and the first pad
// of the standard layout was that silent one.
function gamepadOf() {
	const pads = navigator.getGamepads ? Array.from(navigator.getGamepads()) : [];
	let best = null;
	for (const pad of pads) {
		if (!pad || !pad.connected)
			continue;
		if (!best || pad.timestamp > best.timestamp || (pad.timestamp === best.timestamp && pad.mapping === 'standard' && best.mapping !== 'standard'))
			best = pad;
	}
	return best;
}

function sendPad() {
	const pad = gamepadOf();
	const state = { buttons: 0, axes: [0, 0, 0, 0], connected: !!pad,
		blocked: frontendOverlay || document.visibilityState === 'hidden' || commanders.state !== 'match' };
	if (pad) {
		const read = readPad(pad);
		state.buttons = read.buttons;
		// A step of 1/256 of a stick, so that its noise at rest sends nothing.
		for (let i = 0; i < 4; i++)
			state.axes[i] = Math.round(read.axes[i] * 256) / 256;
	}
	const sent = JSON.stringify(state);
	if (worker && sent !== padSent) {
		padSent = sent;
		worker.postMessage({ type: 'gamepad', ...state });
	}
	return pad;
}

function padLoop() {
	padFrame = 0;
	if (sendPad())
		padFrame = requestAnimationFrame(padLoop);
}

function startPad() {
	if (!padFrame)
		padFrame = requestAnimationFrame(padLoop);
}

window.addEventListener('gamepadconnected', startPad);
window.addEventListener('gamepaddisconnected', () => {
	sendPad();
	startPad();
});
document.addEventListener('visibilitychange', () => {
	sendPad();
	if (document.visibilityState === 'visible')
		startPad();
});
startPad();

// ---- The places of the help of the keys ----
// Where the help of the keys of the fingers puts its words, in pixels of the screen of the game, from the boxes of the
// keys and the sizes of the words: the names of the teams after their bracket, those of the keys held before each key,
// those of the top row under it, every other one lower so that neighbours do not touch, and the gestures in the middle,
// between the names at the sides, below those of the top row and above the hint at the foot; in one column where narrow.
// The name of the teams goes lower along their column where a name of the top row would lie on it. A name of the top row
// that would lie on a name of a key held says so (heldTouched): the help makes those shorter (createTouchHelp) and asks
// again; one that still would is left out with its stem, as on a small phone that of the help.
const TOUCH_HELP_GAP = 24; // between the names at a side and the gestures
const TOUCH_HELP_TWO_COLUMNS = 280; // gestures narrower than this are in one column: an iPad held upright
const TOUCH_HELP_SHORT = 500; // a screen lower than this has the smaller words: a phone held sideways

function touchHelpPlaces({ width, height, teams, held, heldColumn, top, hintTop, sizes }) {
	const short = height < TOUCH_HELP_SHORT;
	const middle = (box) => box.top + box.height / 2;
	const area = (place, size) => ({ left: place.left, top: place.top, right: place.left + size.width, bottom: place.top + size.height });
	const meet = (a, b) => a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;

	const step = short ? 30 : 34;
	const stems = [];
	const topPlaces = top.map((box, i) => {
		const y = box.bottom + 8 + (i % 2) * step;
		const centre = box.left + box.width / 2;
		stems.push({ left: centre - 0.75, top: box.bottom + 2, height: y - box.bottom - 1 });
		return { left: centre - sizes.top[i].width / 2, top: y + 1 };
	});
	const topAreas = topPlaces.map((place, i) => area(place, sizes.top[i]));

	const teamsPlace = { left: teams.right + 22, top: middle(teams) - sizes.teams.height / 2 };
	const teamsRight = teamsPlace.left + sizes.teams.width;
	const over = topAreas.filter((a) => a.left < teamsRight && teamsPlace.left < a.right && a.bottom > teamsPlace.top);
	if (over.length > 0)
		teamsPlace.top = Math.min(Math.max(...over.map((a) => a.bottom + 6)), teams.bottom - sizes.teams.height);
	const heldPlaces = held.map((box, i) => ({ left: box.left - 14 - sizes.held[i].width, top: middle(box) - sizes.held[i].height / 2 }));
	const heldAreas = heldPlaces.map((place, i) => area(place, sizes.held[i]));
	const teamsArea = area(teamsPlace, sizes.teams);
	const topLeftOut = topAreas.map((a) => meet(a, teamsArea) || heldAreas.some((h) => meet(a, h)));
	const below = Math.max(0, ...topAreas.filter((_, i) => !topLeftOut[i]).map((a) => a.bottom));

	const from = teamsRight + TOUCH_HELP_GAP;
	const to = Math.min(...heldPlaces.map((place) => place.left)) - TOUCH_HELP_GAP;
	return {
		short,
		bracket: { left: teams.right + 6, top: teams.top + 2, height: teams.height - 4 },
		teams: teamsPlace,
		held: heldPlaces,
		ticks: held.map((box) => ({ left: box.left - 10, top: middle(box) - 0.75, width: 7 })),
		note: { left: heldColumn.right - sizes.note.width, top: heldColumn.bottom + 12 },
		stems,
		top: topPlaces,
		topLeftOut,
		heldTouched: topAreas.some((a) => heldAreas.some((h) => meet(a, h))),
		card: { left: from, width: Math.max(0, to - from), oneColumn: to - from < TOUCH_HELP_TWO_COLUMNS,
			above: below + (short ? 8 : 14), middle: middle(teams), below: hintTop - (short ? 6 : 10) },
	};
}

/** The top of the gestures once their height is known: level with the middle of the teams where there is room, else just
 *  under the names of the top row; and above the hint, which a taller card scrolls down to. */
function touchHelpCardTop(card, height) {
	return Math.max(card.above, Math.min(card.middle - height / 2, card.below - height));
}
// ---- end of the places of the help of the keys ----

// ---- The help of the keys ----
// The help of the keys of the fingers, which the key with the question mark at the end of the top row opens: the match
// dimmed under the keys, next to each key its name, and in the middle the gestures on the field. The match plays on under
// it, as nothing pauses one of the network; a touch anywhere closes it and does nothing else, and so does Esc. Its words
// are the lobby's, in the lobby's language (commanders.setTouchHelp); English until the lobby gives them.
const TOUCH_HELP_TEXTS = {
	dir: 'ltr',
	help: 'Help',
	close: 'Tap the screen to close',
	gestures: 'Gestures on the field',
	teams: 'Teams 1–5',
	teamsTap: 'tap: choose the team',
	teamsTwice: 'twice: the camera goes to it',
	teamsHold: 'hold: make the chosen units this team',
	shift: 'Add to the choice',
	shiftNote: 'add or take out a unit',
	ctrl: 'Fire at a point',
	ctrlNote: 'fire where you tap',
	alt: 'Waypoints',
	altNote: 'a path of several points',
	stop: 'Stop',
	stopNote: 'stop the chosen units',
	heldNote: 'Shift, Ctrl, Alt: tap to turn on, tap again to turn off.',
	chat: 'Chat',
	bar: 'Control bar',
	camera: 'Camera',
	home: 'Base',
	event: 'Event',
	menu: 'Menu',
	tap: 'Tap',
	tapNote: 'choose, or give an order',
	double: 'Double tap',
	doubleNote: 'all of that kind on the screen',
	drag: 'Drag',
	dragNote: 'a box to choose units',
	hold: 'Hold',
	holdNote: 'the tip, as under the mouse',
	twoTap: 'Two fingers: tap',
	twoTapNote: 'cancel',
	twoDrag: 'Two fingers: drag',
	twoDragNote: 'move the camera',
	pinch: 'Pinch',
	pinchNote: 'zoom in and out',
	radar: 'Radar',
	radarNote: 'an order, or the camera',
};

// The gestures in the help in their order, with their pictures: a dot is where a finger lands.
const TOUCH_HELP_GESTURES = (() => {
	const dot = (x, y, r = 2.2) => `<circle cx="${x}" cy="${y}" r="${r}" fill="currentColor" stroke="none"/>`;
	return [
		['tap', dot(11, 11, 2.6) + '<circle cx="11" cy="11" r="6.5"/>'],
		['double', dot(11, 11) + '<circle cx="11" cy="11" r="5.2"/><circle cx="11" cy="11" r="8.6" opacity=".5"/>'],
		['drag', '<rect x="3" y="3" width="16" height="16" rx="1" stroke-dasharray="2.6 2.4" stroke-width="1.6"/>' + dot(6, 6) + '<path d="M9 9l7 7M16 11.5V16h-4.5"/>'],
		['hold', dot(11, 11, 2.6) + '<path d="M11 3.5a7.5 7.5 0 1 1-7.5 7.5"/>'],
		['twoTap', dot(6.5, 11, 2.1) + dot(15.5, 11, 2.1) + '<circle cx="6.5" cy="11" r="4.6"/><circle cx="15.5" cy="11" r="4.6"/>'],
		['twoDrag', dot(5, 7) + dot(5, 15) + '<path d="M9 7h9M15.5 4.5 18 7l-2.5 2.5M9 15h9M15.5 12.5 18 15l-2.5 2.5"/>'],
		['pinch', dot(9.5, 12.5) + dot(12.5, 9.5) + '<path d="M7 15l-4 4M3 15.5V19h3.5M15 7l4-4M15.5 3H19v3.5"/>'],
		['radar', '<rect x="3" y="3" width="16" height="16" rx="2"/>' + dot(13.5, 8.5, 2) + '<path d="M6.5 15.5h3M8 14v3" stroke-width="1.6"/>'],
	];
})();

/** The words of the help: those the lobby gives as text in place of the English ones, the others English; rtl or ltr. */
function touchHelpWords(given) {
	const words = { ...TOUCH_HELP_TEXTS };
	for (const name of Object.keys(TOUCH_HELP_TEXTS)) {
		const value = given?.[name];
		if (typeof value === 'string' && value !== '')
			words[name] = value;
	}
	words.dir = words.dir === 'rtl' ? 'rtl' : 'ltr';
	return words;
}

/**
 * The help over the screen of the game (view), under its keys (keys): teams is the column of the teams, heldColumn that of
 * the keys held; held are its keys and top those of the top row, each [its name among the words, the button, the key of the
 * keyboard], the help's own key the last of the top row. Returns { open, close, isOpen, setTexts }.
 */
function createTouchHelp({ view, keys, teams, heldColumn, held, top }) {
	let words = touchHelpWords(null);
	let parts = null;
	const help = document.createElement('div');
	help.id = 'touchHelp';
	help.className = 'hidden';
	help.setAttribute('role', 'dialog');
	help.setAttribute('aria-label', words.help);
	view.insertBefore(help, keys);
	const helpKey = top[top.length - 1][1];
	const isOpen = () => !help.classList.contains('hidden');

	// The fingers on the help are not the game's, and the touch that ends on it closes it.
	for (const type of ['pointerdown', 'pointermove', 'pointercancel', 'wheel', 'contextmenu'])
		help.addEventListener(type, (e) => e.stopPropagation());
	help.addEventListener('contextmenu', (e) => e.preventDefault());
	help.addEventListener('pointerup', (e) => {
		e.stopPropagation();
		e.preventDefault();
		close();
	});

	const make = (tag, className, text) => {
		const element = document.createElement(tag);
		if (className)
			element.className = className;
		if (text !== undefined)
			element.textContent = text;
		return element;
	};

	function build() {
		help.replaceChildren();
		help.dir = words.dir;
		const add = (element) => help.appendChild(element);
		const bracket = add(make('div', 'bracket'));
		const teamsLabel = add(make('div', 'label teams'));
		teamsLabel.append(make('b', '', words.teams), ...[words.teamsTap, words.teamsTwice, words.teamsHold].map((line) => make('span', '', line)));
		const heldLabels = held.map(([name, , keyName]) => {
			const label = add(make('div', 'label held'));
			const title = make('b', '', words[name]);
			if (keyName)
				title.append(' ', make('kbd', '', keyName));
			label.append(title, make('span', '', words[name + 'Note']));
			return label;
		});
		const ticks = held.map(() => add(make('div', 'tick')));
		const note = add(make('div', 'label note', words.heldNote));
		const stems = top.map(() => add(make('div', 'stem')));
		const topLabels = top.map(([name, , keyName]) => {
			const label = add(make('div', 'label top'));
			label.append(make('b', '', words[name]));
			if (keyName)
				label.append(make('kbd', '', keyName));
			return label;
		});
		const card = add(make('div', 'card'));
		const grid = make('div', 'grid');
		card.append(make('h3', '', words.gestures), grid);
		for (const [name, picture] of TOUCH_HELP_GESTURES) {
			const gesture = grid.appendChild(make('div', 'gesture'));
			// The pictures are this page's own.
			gesture.appendChild(make('span', 'picture')).innerHTML = '<svg width="22" height="22" viewBox="0 0 22 22" fill="none" stroke="currentColor" '
				+ 'stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' + picture + '</svg>';
			gesture.appendChild(make('div')).append(make('b', '', words[name]), make('span', '', words[name + 'Note']));
		}
		const hint = add(make('div', 'hint', words.close));
		parts = { bracket, teamsLabel, heldLabels, ticks, note, stems, topLabels, card, hint };
	}

	function place() {
		const frame = view.getBoundingClientRect();
		const box = (element) => {
			const r = element.getBoundingClientRect();
			return { left: r.left - frame.left, top: r.top - frame.top, right: r.right - frame.left, bottom: r.bottom - frame.top, width: r.width, height: r.height };
		};
		const size = (element) => ({ width: element.offsetWidth, height: element.offsetHeight });
		help.classList.toggle('short', frame.height < TOUCH_HELP_SHORT);
		// The names left out the last time are measured as well: the screen may have turned.
		for (const label of parts.topLabels)
			label.classList.remove('hidden');
		const measured = () => touchHelpPlaces({
			width: frame.width, height: frame.height, teams: box(teams), heldColumn: box(heldColumn),
			held: held.map(([, button]) => box(button)), top: top.map(([, button]) => box(button)), hintTop: box(parts.hint).top,
			sizes: { teams: size(parts.teamsLabel), held: parts.heldLabels.map(size), note: size(parts.note), top: parts.topLabels.map(size) },
		});
		help.classList.remove('compact');
		let places = measured();
		// Names of the top row on those of the keys held, on a small screen: these shorter, their names alone, in two lines.
		if (places.heldTouched) {
			help.classList.add('compact');
			places = measured();
		}
		const put = (element, at) => {
			for (const [name, value] of Object.entries(at))
				element.style[name] = value + 'px';
		};
		put(parts.bracket, places.bracket);
		put(parts.teamsLabel, places.teams);
		parts.heldLabels.forEach((label, i) => put(label, places.held[i]));
		parts.ticks.forEach((tick, i) => put(tick, places.ticks[i]));
		put(parts.note, places.note);
		parts.stems.forEach((stem, i) => {
			put(stem, places.stems[i]);
			stem.classList.toggle('hidden', places.topLeftOut[i]);
		});
		parts.topLabels.forEach((label, i) => {
			put(label, places.top[i]);
			label.classList.toggle('hidden', places.topLeftOut[i]);
		});
		const { card } = places;
		parts.card.classList.toggle('one', card.oneColumn);
		parts.card.style.maxHeight = '';
		put(parts.card, { left: card.left, width: card.width });
		const cardTop = touchHelpCardTop(card, parts.card.offsetHeight);
		put(parts.card, { top: cardTop, maxHeight: Math.max(0, card.below - cardTop) });
	}

	function open() {
		help.classList.remove('hidden');
		build();
		place();
		helpKey.classList.add('on');
	}

	function close() {
		if (!isOpen())
			return;
		help.classList.add('hidden');
		help.replaceChildren();
		parts = null;
		helpKey.classList.remove('on');
	}

	// A turn of the device lays it out again.
	window.addEventListener('resize', () => {
		if (isOpen())
			place();
	});

	return {
		open,
		close,
		isOpen,
		setTexts(given) {
			words = touchHelpWords(given);
			help.setAttribute('aria-label', words.help);
			helpKey.setAttribute('aria-label', words.help);
			if (isOpen()) {
				build();
				place();
			}
		},
	};
}
// ---- end of the help of the keys ----

// ----------------------------------------------------------------------------------------------
// The keys of the fingers: what a match takes from the keyboard, as buttons over it once a finger plays
// ----------------------------------------------------------------------------------------------
// At the left the teams 1 to 5: a press chooses one (pressed twice, as the key, the camera goes to it), a press held
// makes the choice that team as soon as it is held long enough, the button lit a moment. At the right the keys held:
// Shift (units added to the choice, or taken out of it), Ctrl
// (fire at the point), Alt (waypoints); each held until pressed again; and Stop. At the top the chat, the control bar
// shown or put away (F9), the camera back to its height and angle (a click of the middle button), the command center
// (H), the place of the last event (Space), the menu (Esc), and last the help of them all (createTouchHelp). Not buttons
// that take the focus: the keys go to the game.
const TOUCH_TEAM_HOLD_MS = 450;
const touchKeysView = document.createElement('div');
touchKeysView.id = 'touchKeys';
touchKeysView.className = 'hidden';
screenView.appendChild(touchKeysView);
// The fingers on the buttons are not the game's: the gestures under them see nothing.
for (const type of ['pointerdown', 'pointermove', 'pointerup', 'pointercancel'])
	touchKeysView.addEventListener(type, (e) => e.stopPropagation());

const TOUCH_ICONS = {
	shift: '<path d="M11 4v14M4 11h14"/>',
	ctrl: '<circle cx="11" cy="11" r="6"/><path d="M11 2v5M11 15v5M2 11h5M15 11h5"/>',
	alt: '<circle cx="5" cy="17" r="2"/><circle cx="17" cy="5" r="2"/><path d="M6.5 15.5 11 11l-2-2 6.5-2.5"/>',
	stop: '<rect x="6" y="6" width="10" height="10" rx="1"/>',
	chat: '<path d="M4 5h14v9H9l-4 3v-3H4z"/>',
	bar: '<rect x="3" y="4" width="16" height="14" rx="1"/><path d="M3 13h16"/>',
	camera: '<path d="M3 8V3h5M14 3h5v5M19 14v5h-5M8 19H3v-5"/><circle cx="11" cy="11" r="2"/>',
	home: '<path d="M3 11 11 4l8 7M6 9v9h10V9"/>',
	event: '<path d="M11 4v9M11 16v2"/>',
	menu: '<path d="M4 6h14M4 11h14M4 16h14"/>',
	help: '<path d="M7.6 8.2a3.4 3.4 0 1 1 4.9 3.1c-.9.4-1.5 1.1-1.5 2.1v.6"/><path d="M11 17.2v.3"/>',
};

// A button of a key: onPress when the finger lifts. With onHold, a finger held on it for TOUCH_TEAM_HOLD_MS does onHold
// there and then, the button lit a moment to say so, and its lift does nothing more.
function touchButton(parent, label, content, onPress, onHold = null) {
	const button = document.createElement('div');
	button.setAttribute('role', 'button');
	button.setAttribute('aria-label', label);
	if (content.startsWith('<'))
		button.innerHTML = '<svg width="22" height="22" viewBox="0 0 22 22" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' + content + '</svg>';
	else
		button.textContent = content;
	let closing = false; // the touch closes the help of the keys, and does nothing else
	let holdTimer = 0;
	let held = false; // the hold did it: the lift does nothing
	button.addEventListener('pointerdown', (e) => {
		e.preventDefault();
		closing = touchHelp !== null && touchHelp.isOpen();
		if (closing)
			return;
		held = false;
		button.classList.add('pressed');
		if (onHold) {
			clearTimeout(holdTimer);
			holdTimer = setTimeout(() => {
				held = true;
				onHold();
				button.classList.remove('pressed');
				button.classList.add('done');
				setTimeout(() => button.classList.remove('done'), 300);
			}, TOUCH_TEAM_HOLD_MS);
		}
	});
	button.addEventListener('pointerup', (e) => {
		e.preventDefault();
		clearTimeout(holdTimer);
		button.classList.remove('pressed');
		if (closing) {
			closing = false;
			touchHelp.close();
			return;
		}
		if (!held)
			onPress();
		held = false;
	});
	button.addEventListener('pointercancel', () => {
		clearTimeout(holdTimer);
		closing = false;
		held = false;
		button.classList.remove('pressed');
	});
	parent.appendChild(button);
	return button;
}

function sendTouchKey(code, down) {
	if (worker && !frontendOverlay)
		worker.postMessage({ type: 'key', code, down, capsLock: false });
}

function pressTouchKey(code) {
	sendTouchKey(code, true);
	sendTouchKey(code, false);
}

// The keys held by their buttons: down while the button is on.
const touchHolds = [];
function releaseTouchHolds() {
	for (const hold of touchHolds) {
		if (hold.on) {
			hold.on = false;
			hold.button.classList.remove('on');
			sendTouchKey(hold.code, false);
		}
	}
}

const touchTeams = document.createElement('div');
touchTeams.className = 'touch-column left';
for (let team = 1; team <= 5; team++) {
	const code = DIK['Digit' + team];
	// A tap chooses the team, as its key. Held, the choice becomes the team at once, as Ctrl with the key (unless the
	// button of Ctrl holds it already); the keyboard of the port gives the game the Ctrl in a frame of its own
	// (WebInput.cpp), else the key would come without it.
	touchButton(touchTeams, 'Team ' + team, String(team), () => pressTouchKey(code), () => {
		const ctrl = touchHolds.find((hold) => hold.code === DIK.ControlLeft);
		if (!ctrl.on)
			sendTouchKey(DIK.ControlLeft, true);
		pressTouchKey(code);
		if (!ctrl.on)
			sendTouchKey(DIK.ControlLeft, false);
	});
}
touchKeysView.appendChild(touchTeams);

// The keys at the right and at the top as the help of the keys names them: [its name among the words of the help, the
// button, the key of the keyboard].
const touchHelpHeld = [];
const touchHelpTop = [];

const touchHeld = document.createElement('div');
touchHeld.className = 'touch-column right';
for (const [code, name, keyName, label, icon] of [[DIK.ShiftLeft, 'shift', 'Shift', 'Add to the choice', TOUCH_ICONS.shift],
	[DIK.ControlLeft, 'ctrl', 'Ctrl', 'Fire at the point', TOUCH_ICONS.ctrl], [DIK.AltLeft, 'alt', 'Alt', 'Waypoints', TOUCH_ICONS.alt]]) {
	const hold = { code, on: false, button: null };
	hold.button = touchButton(touchHeld, label, icon, () => {
		hold.on = !hold.on;
		hold.button.classList.toggle('on', hold.on);
		sendTouchKey(code, hold.on);
	});
	touchHolds.push(hold);
	touchHelpHeld.push([name, hold.button, keyName]);
}
touchHelpHeld.push(['stop', touchButton(touchHeld, 'Stop', TOUCH_ICONS.stop, () => pressTouchKey(DIK.KeyS)), 'S']);
touchKeysView.appendChild(touchHeld);

const touchTop = document.createElement('div');
touchTop.className = 'touch-row';
// The chat: the lobby opens its line over the game within the touch (touchchat), so that the keyboard of the screen comes
// up with it, as a phone or a tablet shows it only for a focus that a touch makes; Enter through the game would open the
// line a frame later, without the keyboard. A lobby that does not take it gets the Enter.
touchHelpTop.push(['chat', touchButton(touchTop, 'Chat', TOUCH_ICONS.chat, () => {
	if (commanders.dispatchEvent(new CustomEvent('touchchat', { cancelable: true })))
		pressTouchKey(DIK.Enter);
}), 'Enter']);
touchHelpTop.push(['bar', touchButton(touchTop, 'Control bar', TOUCH_ICONS.bar, () => pressTouchKey(DIK.F9)), 'F9']);
touchHelpTop.push(['camera', touchButton(touchTop, 'Camera back', TOUCH_ICONS.camera, () => {
	// A click of the middle button in the middle of the screen: the camera's height, angle and pitch as they start.
	const rect = canvas.getBoundingClientRect();
	const x = rect.left + rect.width / 2;
	const y = rect.top + rect.height / 2;
	sendMouseAt(WM_MOUSEMOVE, x, y, 0);
	sendMouseAt(WM_MBUTTONDOWN, x, y, MK_MBUTTON);
	sendMouseAt(WM_MBUTTONUP, x, y, 0);
	sendMouseOutside();
}), '']);
touchHelpTop.push(['home', touchButton(touchTop, 'Command center', TOUCH_ICONS.home, () => pressTouchKey(DIK.KeyH)), 'H']);
touchHelpTop.push(['event', touchButton(touchTop, 'Last event', TOUCH_ICONS.event, () => pressTouchKey(DIK.Space)), 'Space']);
touchHelpTop.push(['menu', touchButton(touchTop, 'Menu', TOUCH_ICONS.menu, () => pressTouchKey(DIK.Escape)), 'Esc']);
const touchHelpKey = touchButton(touchTop, TOUCH_HELP_TEXTS.help, TOUCH_ICONS.help, () => touchHelp.open());
touchHelpKey.classList.add('help');
touchHelpTop.push(['help', touchHelpKey, '']);
touchKeysView.appendChild(touchTop);

touchHelp = createTouchHelp({ view: screenView, keys: touchKeysView, teams: touchTeams, heldColumn: touchHeld, held: touchHelpHeld, top: touchHelpTop });
// The words of the help of the keys in the language of the lobby, by the names of TOUCH_HELP_TEXTS (docs/web-port/MATCHES.md).
commanders.setTouchHelp = (texts) => touchHelp.setTexts(texts);

// The buttons show in a match, once a finger played it, and not while the lobby covers it.
function showTouchKeys() {
	const shown = touchPlaying && commanders.state === 'match' && !frontendOverlay;
	if (!shown) {
		releaseTouchHolds();
		touchHelp?.close();
	}
	touchKeysView.classList.toggle('hidden', !shown);
}
setInterval(showTouchKeys, 250);

// A check of the engine for the lobby before a match: the version of its protocol, its data, what draws, and,
// out of a match, a color of test that its device draws and reads back. Resolves with { protocol,
// dataChecksum, renderer, gpu, drawnFrames, ok, problems }.
const SELF_CHECK_COLOR = [0x20, 0x80, 0xC0];
let selfCheckWaiter = null;
commanders.selfCheck = async () => {
	const problems = [];
	const result = { protocol: commanders.protocolVersion, dataChecksum: commanders.dataChecksum, renderer: commanders.renderer, gpu: gpuInfo,
		drawnFrames: 0, ok: false, problems };
	if (commanders.state !== 'ready' && commanders.state !== 'match') {
		problems.push('the engine is ' + commanders.state);
		return result;
	}
	if (!commanders.protocolVersion)
		problems.push('the engine said no version of its protocol');
	if (commanders.state === 'ready') {
		const pixel = new Promise((resolve) => {
			selfCheckWaiter = resolve;
			setTimeout(() => resolve(null), 5000);
		});
		const argb = (0xFF << 24 | SELF_CHECK_COLOR[0] << 16 | SELF_CHECK_COLOR[1] << 8 | SELF_CHECK_COLOR[2]) >>> 0;
		const answer = await request('selfCheck', { argb });
		result.drawnFrames = answer.framesDrawn;
		const got = answer.started ? await pixel : null;
		selfCheckWaiter = null;
		if (!answer.started)
			problems.push('the device of the engine is not there');
		else if (!got)
			problems.push('the device of the engine gave no picture back');
		else if (got.some((value, i) => Math.abs(value - SELF_CHECK_COLOR[i]) > 3))
			problems.push(`the device of the engine drew ${got.join(',')} for ${SELF_CHECK_COLOR.join(',')}`);
	} else {
		result.drawnFrames = (await request('selfCheck', { argb: 0, inMatch: true }).catch(() => ({ framesDrawn: 0 }))).framesDrawn;
	}
	result.ok = problems.length === 0;
	return result;
};

// The keys to the game, as the lobby gives the focus back to its frame after its chat over the game.
commanders.focus = () => {
	window.focus();
	canvas.focus();
};

// ----------------------------------------------------------------------------------------------
// The panel for tests (?dev or ?panel): a match from a ticket pasted by hand, the patch, maps
// ----------------------------------------------------------------------------------------------

function setUpDevPanel() {
	const panel = document.getElementById('devPanel');
	const field = (id) => document.getElementById(id);
	panel.classList.remove('hidden');
	field('devLobby').value = lobbyUrl;
	field('devMod').value = pageParams.get('mod') || '';
	const show = () => {
		field('devState').textContent = commanders.state + (commanders.paused ? ' (paused)' : '') + (commanders.dataChecksum ? ' · data ' + commanders.dataChecksum : '')
			+ (commanders.match ? ' · match ' + (commanders.match.matchId || '?') + ', slot ' + commanders.match.slot : '');
	};
	const text = new TextDecoder();
	commanders.addEventListener('frontend', (e) => {
		const { kind, payload } = e.detail;
		const textual = kind === 10 || kind === 12;
		log('commanders: frontend ' + kind + ' ' + (textual ? JSON.stringify(text.decode(payload)) : Array.from(payload).join(',')));
	});
	['ready', 'matchstarted', 'matchshown', 'matchended', 'matchfailed', 'crashed', 'quit'].forEach((name) =>
		commanders.addEventListener(name, (e) => {
			log('commanders: ' + name + ' ' + JSON.stringify(e.detail));
			show();
		}));
	const report = (promise) => promise.then(show, (e) => {
		log('commanders: ' + e.message, true);
		show();
	});
	field('devStart').addEventListener('click', () => {
		commanders.setLobby(field('devLobby').value.trim() || lobbyUrl);
		report(commanders.startMatch(field('devTicket').value, field('devConfig').value.trim()));
	});
	field('devLeave').addEventListener('click', () => report(commanders.leaveMatch()));
	field('devSurrender').addEventListener('click', () => report(commanders.leaveMatch({ surrender: true })));
	field('devModApply').addEventListener('click', () => {
		const index = field('devMod').value.trim();
		report(commanders.useMod(index || null));
	});
	field('devMaps').addEventListener('change', () => {
		// The picked folder holds the folders of the maps, or is the folder of one map.
		const picked = Array.from(field('devMaps').files);
		const files = picked.map((file) => {
			const parts = file.webkitRelativePath.split('/');
			return { path: (parts.length > 2 ? parts.slice(1) : parts).join('/'), data: file };
		});
		report(commanders.addMaps(files).then((result) => log('commanders: maps: ' + JSON.stringify(result))));
	});
	field('devPause').addEventListener('click', () => {
		commanders.pause();
		show();
	});
	field('devResume').addEventListener('click', () => {
		commanders.resume();
		show();
	});
	field('devListMaps').addEventListener('click', () =>
		report(commanders.listMaps().then((maps) => log('commanders: maps of the game: ' + JSON.stringify(maps)))));
	show();
}

if (pageParams.has('dev') || pageParams.has('panel'))
	setUpDevPanel();
if (pageParams.has('dev'))
	startFromDevServer();
