// A match of the native client as a player plays it, driven from inside its lobby page (the shell's --test-script, as the
// DevTools of WebView2 do not open under Proton): a new account of the stand, a room on a map with a bot, the start, the
// match on the screen; then Esc in the game (the run script presses it with xdotool when the log says PRESS-ESC),
// SURRENDER in the lobby's menu over the match, and the results. Every step goes to the shell's log as "page: TEST ...".
// The run script puts window.__nativeTest = { seconds, map } before it; with game (as 'contra') the room is of that game
// (the lobby's picker of games/next), and expectChecksum is the data checksum the engine must run it with; notKept, a version
// of that game that is not whole, which keptGames must not list. With watch (the
// login of the player of watch-host.mjs), W instead: WATCH on that player's match, a mod the shell lacks asked about first
// (watchAsk: it must be), the match as a spectator through the relay of the lobby, Esc, STOP WATCHING. With benchmark (a
// detail level, as 'low'), Q first: SETTINGS, BENCHMARK, a run at medium that Esc in the game stops (the run script presses
// it at PRESS-BENCH-ESC), a run at that level to its result, shown and sent as a report, the player's detail level kept;
// then the match as A has it, which shows the engine plays matches after a benchmark. In each, WINDOWS-CHECK <moment> (the
// lobby, the match, the menu over it, the results, a watched match, a benchmark): the run script counts the app's windows
// at the top then, which must be one for an app whose engine's window lives in the shell's (commandersNative.oneWindow).
(() => {
  if (window.top !== window || !location.protocol.startsWith('http') || sessionStorage.getItem('nativeTest') === 'ran')
    return;
  // Another page of the site (the front page, for a url without /app/): no test can start there, and the run says so.
  if (!location.pathname.startsWith('/app')) {
    window.commandersNative?.log(`TEST-FAILED not the lobby: ${location.href} (the lobby is under /app/)`);
    return;
  }
  sessionStorage.setItem('nativeTest', 'ran');
  const options = window.__nativeTest || { seconds: 45, map: 'tournament-desert' };
  const t0 = performance.now();
  const log = (text) => window.commandersNative?.log(`TEST ${((performance.now() - t0) / 1000).toFixed(1)} s ${text}`);
  const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
  // How long each wait may take: twice what the slowest of 19 green runs took (3 Nov), at least 10 s for a busy machine.
  // The engine's start may download the engine and the patch first: 90 s. A mod's switch: 120 s, until green runs of
  // it give its number.
  const WAIT = { engine: 90000, step: 10000, screen: 15000, game: 120000 };
  // An engine that stopped ends every wait at once, with what the shell said of it.
  let crashed = '';
  window.commandersNative?.addEventListener('crashed', (e) => { crashed = e.detail?.message || 'the engine stopped'; });
  const engineDown = () => crashed !== '' || window.commandersNative?.state === 'crashed';
  const until = async (find, ms, what) => {
    const end = performance.now() + ms;
    for (;;) {
      if (engineDown())
        throw new Error('the engine is down (' + (crashed || 'crashed') + ') while waiting for ' + what);
      const found = find();
      if (found)
        return found;
      if (performance.now() > end)
        throw new Error('no ' + what + ' within ' + ms / 1000 + ' s');
      await sleep(250);
    }
  };
  // A wait whose end the test can do without, but not a stopped engine.
  const perhaps = (promise) => promise.catch((error) => {
    if (engineDown())
      throw error;
    return null;
  });
  const button = (text) => [...document.querySelectorAll('button')].find((b) => b.textContent.trim() === text && !b.disabled);
  // A click of the real pointer, where a run on a desk gives it (desktop-session.sh reads CLICK-AT and clicks there with
  // xdotool): the page names the middle of the element in pixels of its window, and waits for what the click does. A
  // click that does nothing (a page over the match that the pointer never reaches, as under a grab of the game's window)
  // fails the test; the element is clicked by the page then, so that the run goes on to its end. Without a run that clicks
  // (options.realClicks false: the headless gamescope of the suite) it is the page's own click, as before.
  // A button of the lobby's page over the match (MatchOverlay.tsx), not one of the lobby under it of the same words.
  const inMenu = (text) => [...document.querySelectorAll('.match-overlay button')].find((b) => b.textContent.trim() === text && !b.disabled);
  const realClickFailures = [];
  const realClick = async (element, label, effect) => {
    if (!element) {
      realClickFailures.push(label);
      log('REAL-CLICK-MISSING ' + label + ': no such button');
      return;
    }
    if (!options.realClicks) {
      element.click();
      return;
    }
    const box = element.getBoundingClientRect();
    const ratio = window.devicePixelRatio || 1;
    log(`CLICK-AT ${label} ${Math.round((box.left + box.width / 2) * ratio)} ${Math.round((box.top + box.height / 2) * ratio)}`);
    if (await perhaps(until(effect, WAIT.step, 'what the real click on ' + label + ' does'))) {
      log('REAL-CLICK-OK ' + label);
      return;
    }
    realClickFailures.push(label);
    log('REAL-CLICK-FAILED ' + label + ': the click of the pointer did nothing, the page clicks it');
    element.click();
  };
  // React takes a value through the setter of the element's prototype and the event.
  const setValue = (el, value) => {
    Object.getOwnPropertyDescriptor(Object.getPrototypeOf(el), 'value').set.call(el, value);
    el.dispatchEvent(new Event(el.tagName === 'SELECT' ? 'change' : 'input', { bubbles: true }));
  };
  const native = () => { const n = window.commandersNative; return JSON.stringify({ state: n.state, dataChecksum: n.dataChecksum, protocol: n.protocolVersion, logicHz: n.logicHz, match: n.match }); };
  // The run script counts the app's windows at the top now (shell-run.sh polls its log each second).
  const windowsCheck = async (moment) => {
    log('WINDOWS-CHECK ' + moment);
    await sleep(2500);
  };

  // The settings of the engine as it sends them (10), for the check that they stay from one start to the next.
  let settings = '';
  const settingOf = (key) => (settings.match(new RegExp('^' + key + '=(-?\\d+)$', 'm')) || [])[1];
  // A line of the game's own chat line (13), as the shell hands it on.
  let chatLine = null;
  window.commandersNative?.addEventListener('frontend', (e) => {
    if (e.detail?.kind === 10)
      settings = new TextDecoder().decode(new Uint8Array(e.detail.payload));
    if (e.detail?.kind === 13)
      chatLine = new TextDecoder().decode(new Uint8Array(e.detail.payload).subarray(1));
  });

  // Q: the benchmark of the settings as the player runs it, with RUN THE BENCHMARK.
  const DETAIL_NAMES = { low: 'Low', medium: 'Medium', high: 'High', veryhigh: 'Very High' };
  const runBenchmarks = async () => {
    const api = window.commandersNative;
    // An app of before the benchmark (a kit's, in the suite) has none to run: the lobby says so, and Q is not its step.
    if (typeof api.runBenchmark !== 'function') {
      log('BENCHMARK-NONE this app has no runBenchmark: Q skipped');
      return;
    }
    let progress = null;
    api.addEventListener('benchmarkprogress', (e) => { progress = e.detail; });
    let report = null;
    api.addEventListener('problemreported', (e) => { if (e.detail?.reason === 'benchmark') report = e.detail; });
    // The engine's settings now: an empty settings message changes nothing and has the engine send them (10).
    const detailNow = async () => {
      settings = '';
      api.frontendSend(6, '');
      await until(() => settings, WAIT.step, 'the settings of the engine');
      return settingOf('StaticGameLOD');
    };
    const failure = () => {
      const line = document.body.innerText.split('\n').find((l) => l.includes('The benchmark did not run'));
      if (line)
        throw new Error(line.trim());
    };
    const before = await detailNow();
    log('BENCHMARK the detail level of the player: ' + before);
    (await until(() => button('SETTINGS'), WAIT.step, 'SETTINGS')).click();
    (await until(() => [...document.querySelectorAll('button.settings-section')].find((b) => b.textContent.trim() === 'BENCHMARK'),
      WAIT.step, 'the section BENCHMARK')).click();
    const run = async (detail, stop) => {
      // The detail of the benchmark: a group of buttons (Segmented, data-value low … veryhigh) since 6 Nov, a select before.
      const pick = await until(() => document.querySelector(`.settings-panel [role="radiogroup"] button[data-value="${detail}"]`)
        || document.querySelector('.settings-panel select.select'), WAIT.step, 'the detail of the benchmark');
      if (pick.tagName === 'SELECT')
        setValue(pick, detail);
      else if (pick.getAttribute('aria-checked') !== 'true')
        pick.click();
      progress = null;
      (await until(() => button('RUN THE BENCHMARK'), WAIT.step * 3, 'RUN THE BENCHMARK')).click();
      log(`BENCHMARK at ${detail}${stop ? ', which Esc stops' : ''}`);
      // The page shows the run before the error of the run before goes.
      await sleep(1000);
      // The recording comes first (25 MB, kept for the next run), then the engine loads its map.
      await until(() => { failure(); return progress; }, WAIT.game, 'the progress of the benchmark');
      log('BENCHMARK-PLAYS ' + JSON.stringify(progress) + ' ' + native());
      if (!stop)
        await windowsCheck('benchmark');
      if (stop) {
        await until(() => progress.seconds >= 5, WAIT.step * 2, '5 s of the benchmark');
        log('PRESS-BENCH-ESC');
        // The lobby says "Stopped before its end" for a stop in the game too; a lobby of before showed it as the run's error.
        await until(() => /Stopped before its end|stopped (with Esc|in the game) before its end/.test(document.body.innerText), WAIT.step * 3, 'the benchmark stopped');
        log('BENCHMARK-STOPPED ' + native());
      } else {
        // About two minutes of the recording, its progress logged every 20 s.
        let logged = 0;
        await until(() => {
          failure();
          if (progress && progress.seconds - logged >= 20) {
            logged = progress.seconds;
            log('BENCHMARK-PROGRESS ' + JSON.stringify(progress));
          }
          return [...document.querySelectorAll('.settings-panel .card')].find((c) => / FPS$/.test(c.querySelector('.h3')?.textContent || ''));
        }, 300000, 'the result of the benchmark');
      }
      await until(() => api.state === 'ready' && button('RUN THE BENCHMARK'), WAIT.step * 3, 'the engine ready after the benchmark');
    };
    await run('medium', true);
    const detail = String(options.benchmark);
    await run(detail, false);
    const result = api.lastBenchmark;
    const card = [...document.querySelectorAll('.settings-panel .card')].find((c) => / FPS$/.test(c.querySelector('.h3')?.textContent || ''));
    log('BENCHMARK-SHOWN ' + card.innerText.replace(/\s+/g, ' ').slice(0, 300));
    if (!result || !(result.fps > 0) || !(result.low1 > 0) || result.detail !== DETAIL_NAMES[detail] || !result.gpu || result.gpu === '?'
      || result.renderer !== 'd3d8' || !result.text)
      throw new Error('a result without what the page shows: ' + JSON.stringify(result).slice(0, 400));
    log('BENCHMARK-RESULT ' + result.text);
    await until(() => report, WAIT.step * 3, 'the report of the benchmark');
    if (!(report.status >= 200 && report.status < 300))
      throw new Error('the report of the benchmark did not go: ' + report.status);
    log('BENCHMARK-REPORTED ' + report.id);
    const after = await detailNow();
    if (after !== before)
      throw new Error(`the detail level of the player was ${before}, after the benchmark ${after}`);
    log('BENCHMARK-DETAIL-KEPT ' + after);
  };

  // W: the match of options.watch in the lobby's list, watched to its menu and STOP WATCHING.
  const watchMatch = async () => {
    const row = await until(() => [...document.querySelectorAll('.list-row.match')].find((r) => r.textContent.includes(options.watch)),
      WAIT.step * 3, 'the match of ' + options.watch + ' in the list');
    const watch = await until(() => [...row.querySelectorAll('button')].find((b) => b.textContent.trim() === 'WATCH' && !b.disabled),
      WAIT.step, 'an enabled WATCH on the match of ' + options.watch);
    watch.click();
    log('WATCH pressed');
    const dialog = await perhaps(until(() => document.querySelector('[role=dialog]'), 3000, 'a question before watching'));
    if (dialog) {
      log('WATCH asks: ' + dialog.textContent.replace(/\s+/g, ' ').trim().slice(0, 160));
      (await until(() => button('DOWNLOAD AND WATCH'), WAIT.step, 'DOWNLOAD AND WATCH')).click();
    } else if (options.watchAsk)
      throw new Error('WATCH on a match of a game the shell lacks asked nothing first');
    await until(() => window.commandersNative.match?.spectator === true, WAIT.game, 'the match as a spectator');
    log('watching: ' + native());
    await until(() => window.commandersNative.match?.shown, WAIT.game, 'the watched match on the screen');
    log('the watched match shows: ' + native());
    await windowsCheck('watch');
    await sleep(options.seconds * 1000);
    if (!window.commandersNative.match?.spectator)
      throw new Error('the watched match ended before its ' + options.seconds + ' s: ' + native());
    log('still watching after ' + options.seconds + ' s');
    log('PRESS-ESC');
    const stop = await until(() => button('STOP WATCHING'), WAIT.step, 'STOP WATCHING in the menu over the match');
    log('the menu of the lobby is over the watched match');
    stop.click();
    await sleep(500);
    // The menu asks to confirm, with a STOP WATCHING of its own.
    [...document.querySelectorAll('button')].filter((b) => b.textContent.trim() === 'STOP WATCHING' && !b.disabled).pop()?.click();
    await until(() => !window.commandersNative.match, WAIT.step * 3, 'the end of watching');
    log('STOPPED WATCHING ' + native());
  };

  (async () => {
    try {
      log('the lobby ' + location.href + ', bridge ' + native());
      (await until(() => button('Create one'), WAIT.engine, 'sign-in page (the engine up)')).click();
      log('the engine is up: ' + native() + ', the settings of the game in ' + window.commandersNative.userDataFolder
        + (window.commandersNative.userDataInGame ? ' (the game folder)' : ''));
      await until(() => settings, WAIT.step, 'the settings of the engine');
      log('SETTINGS Gamma=' + settingOf('Gamma') + ' StaticGameLOD=' + settingOf('StaticGameLOD'));
      if (options.expectGamma !== undefined)
        log(settingOf('Gamma') === String(options.expectGamma) ? 'SETTINGS-KEPT Gamma ' + options.expectGamma : 'SETTINGS-LOST Gamma ' + settingOf('Gamma') + ', not ' + options.expectGamma);
      if (options.setGamma !== undefined) {
        settings = '';
        window.commandersNative.frontendSend(6, `Gamma=${options.setGamma}\n`);
        await until(() => settings, WAIT.step, 'the settings after the change');
        log('SETTINGS-SET Gamma=' + settingOf('Gamma'));
      }
      const login = 'native' + Math.floor(Math.random() * 1e6);
      const password = 'pw' + Math.random().toString(36).slice(2) + 'Z9';
      await until(() => document.querySelectorAll('input[type=password]').length >= 2, WAIT.step, 'form of a new account');
      setValue(document.querySelector('input.input'), login);
      const secrets = document.querySelectorAll('input[type=password]');
      setValue(secrets[0], password);
      setValue(secrets[1], password);
      await sleep(200);
      button('CREATE AND SIGN IN').click();
      (await until(() => button('PLAY'), WAIT.step, 'PLAY')).click();
      log('signed in as ' + login);
      // What the lobby says of the app's version (UpdateBanner.tsx): an app of before that did not update itself is told
      // to download the new one. options.expectBanner: the run fails without it.
      const banner = await perhaps(until(() => document.querySelector('.update-banner'), 4000, 'the banner of the version of the app'));
      log(banner ? 'UPDATE-BANNER ' + banner.textContent.replace(/\s+/g, ' ').trim() + ' | ' + (banner.querySelector('a')?.href || '')
        : 'UPDATE-BANNER none');
      if (options.expectBanner && !banner)
        throw new Error('no banner of the version of the app');
      // One window: the app says whether its engine's window lives in the shell's (undefined for an app of before).
      log('ONE-WINDOW ' + window.commandersNative.oneWindow);
      await windowsCheck('lobby');
      if (options.benchmark) {
        await runBenchmarks();
        (await until(() => button('PLAY'), WAIT.step, 'PLAY')).click();
      }
      if (options.watch) {
        await watchMatch();
        log('TEST-DONE ' + native());
        return;
      }
      (await until(() => button('CREATE LOBBY'), WAIT.step, 'CREATE LOBBY')).click();
      const form = await until(() => document.querySelector('form.side-card'), WAIT.step, 'the form of a room');
      setValue(form.querySelector('input.input'), 'native client check');
      if (options.game && options.notKept) {
        // A version of the game that is not whole (native-mvp.sh's C plants one): the app must not take it for kept.
        const kept = await window.commandersNative.keptGames();
        log('KEPT ' + JSON.stringify(kept.map((k) => k.id + ' ' + k.version)));
        if (kept.some((k) => k.id === options.game && k.version === options.notKept))
          throw new Error(`the version ${options.notKept} of ${options.game}, which is not whole, is taken for kept`);
      }
      if (options.game) {
        // The picker shows a game by its name (GamePicker of the lobby), which need not hold its id ("C&C Tiberian Dawn
        // Redux" is tdredux): the option named as the site's catalog names the game of that id; without it in the
        // catalog, an option whose text holds the id.
        const catalog = await fetch('/api/games').then((r) => (r.ok ? r.json() : [])).catch(() => []);
        const name = (Array.isArray(catalog) ? catalog : catalog?.games || []).find((g) => g.id === options.game)?.name;
        const isGame = (o) => (name ? o.querySelector('.name')?.textContent.trim() === name : o.textContent.toLowerCase().includes(options.game));
        (await until(() => form.querySelector('.game-picker-button'), WAIT.step, 'the choice of the game')).click();
        (await until(() => [...form.querySelectorAll('.game-picker-option')].find(isGame), WAIT.step,
          'the game ' + options.game + (name ? ` (${name})` : ' (not in /api/games)'))).click();
        await sleep(500);
        log('the room is of ' + options.game);
      }
      // The map asked for, when the game has it; else the one the form chose.
      const select = [...form.querySelectorAll('select.select')].find((s) => s.querySelector(`option[value="${options.map}"]`));
      if (select)
        setValue(select, options.map);
      await sleep(300);
      form.querySelector('button.primary').click();
      if (options.game) {
        // The engine goes to the game of the room: its archives come first, their progress in the log every 10 s. The step
        // ends at once when the shell says the game cannot be had, or the engine stops.
        let progress = 'nothing yet';
        window.commandersNative.addEventListener('loadprogress', (e) => {
          const d = e.detail || {};
          progress = `${d.stage} ${d.file} ${d.totalBytes ? Math.floor((d.bytes / d.totalBytes) * 100) + '%' : Math.round(d.bytes / 1e6) + ' MB'}`;
        });
        const end = performance.now() + WAIT.game;
        let said = performance.now();
        for (;;) {
          const native = window.commandersNative;
          if (native.gameError?.id === options.game)
            throw new Error(`${options.game} cannot be had: ${native.gameError.message}`);
          if (engineDown())
            throw new Error(`the engine is down (${crashed || 'crashed'}) while going to ${options.game}`);
          if (native.game?.id === options.game && native.state === 'ready')
            break;
          if (performance.now() > end)
            throw new Error('no engine on ' + options.game + ' within ' + WAIT.game / 1000 + ' s, ' + progress);
          if (performance.now() - said > 10000) {
            log('loading ' + options.game + ': ' + progress);
            said = performance.now();
          }
          await sleep(500);
        }
        log(`the engine runs ${options.game} ${window.commandersNative.game?.version}, data ${window.commandersNative.dataChecksum}`);
        if (options.expectChecksum && window.commandersNative.dataChecksum !== options.expectChecksum)
          throw new Error(`the data checksum of ${options.game} is ${window.commandersNative.dataChecksum}, not ${options.expectChecksum}`);
      }
      for (let n = 0; n < (options.bots || 1); n++) {
        (await until(() => button('+ Bot'), WAIT.step, '+ Bot')).click();
        await sleep(800);
      }
      await sleep(700);
      // The servers of a stand may be shared with the tests of others: a start that finds them all busy is tried again, a
      // minute at most.
      for (let attempt = 1; ; attempt++) {
        (await until(() => button('START THE MATCH'), WAIT.step, 'START THE MATCH')).click();
        log('start, attempt ' + attempt);
        if (await perhaps(until(() => window.commandersNative.match, WAIT.step, 'the match of the engine')))
          break;
        const busy = document.body.textContent.includes('All game servers are busy');
        if (!busy || attempt >= 6)
          throw new Error('no match of the engine' + (busy ? ', the servers of the stand stayed busy' : ''));
        log('all game servers of the stand are busy: again');
      }
      log('the match started: ' + native());
      await until(() => window.commandersNative.match?.shown, WAIT.screen, 'the match on the screen');
      log('the match shows');
      await windowsCheck('match');
      await sleep(5000);
      if (options.radar) {
        log('PRESS-RADAR');
        await sleep(2000);
      }
      // The game's own chat line: the run types into the window of the game (Enter, the line, Enter).
      log('PRESS-CHAT');
      const line = await perhaps(until(() => chatLine, WAIT.step, 'a line of the chat line of the game'));
      log(line ? 'CHAT-SENT ' + line : 'CHAT-MISSING');
      await sleep(Math.max(0, options.seconds * 1000 - 5000));
      // The pointer over the game first, as a player's: a game that captures the cursor then holds it (Mouse::capture).
      log('PRESS-POINTER');
      await sleep(4000);
      log('PRESS-ESC');
      const menu = await perhaps(until(() => button('SURRENDER'), WAIT.step, 'the menu of the lobby over the match'));
      if (menu) {
        log('the menu of the lobby is over the match');
        await windowsCheck('menu');
        // The real pointer: SETTINGS, its BACK TO THE GAME, the menu again by Esc, then SURRENDER and its question.
        const settings = inMenu('SETTINGS');
        if (settings && options.realClicks) {
          await realClick(settings, 'SETTINGS', () => inMenu('BACK TO THE GAME'));
          await realClick(inMenu('BACK TO THE GAME'), 'BACK TO THE GAME', () => !document.querySelector('.match-overlay'));
          // The match again, then the menu again by Esc: the clicks after are on a menu that the pointer just reached.
          await until(() => !document.querySelector('.match-overlay') && window.commandersNative.match?.shown, WAIT.step, 'the match again');
          await sleep(3000);
          log('PRESS-POINTER');
          await sleep(4000);
          log('PRESS-ESC');
          await until(() => inMenu('SURRENDER'), WAIT.step, 'the menu of the lobby over the match again');
          await sleep(1500);
        }
        await realClick(inMenu('SURRENDER'), 'SURRENDER', () => document.querySelector('.confirm-leave button.btn.danger'));
        await sleep(500);
        await realClick([...document.querySelectorAll('.confirm-leave button.btn.danger')].pop(), 'SURRENDER (the question)',
          () => document.querySelector('.results'));
        log('surrendered from the menu');
      } else {
        log('no menu came: surrender through the bridge');
        await window.commandersNative.leaveMatch({ surrender: true });
      }
      const results = await until(() => document.querySelector('.results'), WAIT.step, 'the results');
      await sleep(2000);
      const rows = [...results.querySelectorAll('.result-row')].map((r) => r.textContent.replace(/\s+/g, ' ').slice(0, 140));
      log('RESULTS ' + results.querySelector('.h1')?.textContent + ' | ' + rows.join(' | '));
      await windowsCheck('results');
      if (realClickFailures.length)
        throw new Error('the real pointer did nothing on ' + realClickFailures.join(', '));
      log('TEST-DONE ' + native());
    } catch (error) {
      // What the page shows then, for a failure that a picture of every 20 s misses.
      const shown = (document.querySelector('main') || document.body)?.innerText.replace(/\s+/g, ' ').trim().slice(0, 400);
      log('the page shows: ' + (shown || '(nothing)'));
      log('TEST-FAILED ' + (error?.message || error) + ' ' + native());
    } finally {
      // The shell and its engine end by themselves, so that gamescope ends after them and is never killed mid-frame.
      await sleep(1000);
      window.commandersNative?.quit();
    }
  })();
})();
