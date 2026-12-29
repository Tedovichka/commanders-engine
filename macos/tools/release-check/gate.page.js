// The page's part of the check of the macOS app of the site (macos/tools/release-check.sh, the shell's --test-script):
// the game as a player gives it to the app, through the lobby's own bridge, with no panel of the system. @STEPS@ are the
// steps of this run, in order:
//   gate     the app has no game: the shell says so, with what the player reads
//   refuse   the player chooses something that is no game (the shell takes the next of COMMANDERS_TEST_CHOICE): refused,
//            with what the player reads
//   choose   the player chooses the game: the engine starts on it and is ready
//   ready    the engine is ready with the game the app kept from the start before, nothing chosen
//   file     a file of the game for the page (the previews of the maps): its size, a part of it, the hash of all of it
//   version  what the app names of itself to the lobby, and the lobby's line about another version of the site
// Then the app closes. Every line of it goes into the shell's log as "page: PROBE ...".
(() => {
  if (window.top !== window || !window.commandersNative) return;
  const n = window.commandersNative;
  const STEPS = '@STEPS@'.split(' ').filter((s) => s);
  const log = (t) => n.log('PROBE ' + t);
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  const hex = (buffer) => Array.from(new Uint8Array(buffer), (b) => b.toString(16).padStart(2, '0')).join('');
  const until = async (what, seconds, check) => {
    for (let i = 0; i < seconds * 4; i++) {
      const value = await check();
      if (value) return value;
      await wait(250);
    }
    throw new Error('no ' + what + ' in ' + seconds + ' s, state ' + n.state);
  };
  const ready = () => until('engine that is ready', 240, async () => (n.state === 'ready' && n.dataChecksum ? n.dataChecksum : n.state === 'crashed' ? Promise.reject(new Error('the engine stopped')) : null));
  const steps = {
    // The lobby's own page asked for the engine when it loaded; the shell found no game for it.
    gate: async () => {
      const folder = await until('word of the shell on the game', 60, async () => {
        const f = await n.gameFolder();
        return f.error || f.found ? f : null;
      });
      log(`gate: found ${folder.found}; ${folder.error}`);
    },
    refuse: async () => {
      const folder = await n.chooseGameFolder();
      log(`refuse: found ${folder.found}; ${folder.error}`);
    },
    // A choice that is the game answers as the start of the engine does, one that is none with the folder and its error.
    choose: async () => {
      const reply = await n.chooseGameFolder().catch((e) => ({ error: String(e && e.message ? e.message : e) }));
      const folder = await n.gameFolder();
      log(`choose: found ${folder.found}, folder ${folder.folder}, Generals ${folder.generals}, ${folder.language} (${folder.source}); `
        + `${folder.error || reply.error || ''}`);
      if (folder.found) log(`choose: ready, data ${await ready()}, protocol ${n.protocolVersion}`);
    },
    ready: async () => {
      const data = await ready();
      const folder = await n.gameFolder();
      log(`ready: data ${data}, protocol ${n.protocolVersion}, folder ${folder.folder} (${folder.source})`);
    },
    file: async () => {
      for (const path of ['MapsZH.big', 'generals/INI.big']) {
        const url = await window.__native('gameFileUrl', [path]);
        if (!url) {
          log(`file: ${path} has no address`);
          continue;
        }
        const part = await fetch(url, { headers: { Range: 'bytes=1000-1999' } });
        const bytes = await part.arrayBuffer();
        const whole = await (await fetch(url)).arrayBuffer();
        log(`file: ${path} ${whole.byteLength} bytes, sha256 ${hex(await crypto.subtle.digest('SHA-256', whole))}; its bytes 1000-1999: status ${part.status}, `
          + `${bytes.byteLength} bytes, sha256 ${hex(await crypto.subtle.digest('SHA-256', bytes))}`);
      }
    },
    version: async () => {
      const index = await fetch('/download/index.json', { cache: 'no-store' }).then((r) => (r.ok ? r.json() : null)).catch(() => null);
      log(`version: platform ${n.platform}, bridge ${n.bridgeVersion}, the app names ${JSON.stringify(n.shellVersion)}, update ${JSON.stringify(n.update)}; `
        + `the site's version ${index && index.version}, its app for macOS ${JSON.stringify(index && index.mac)}`);
      // The lobby's own line about the app's version (its UpdateBanner), once the page had time to draw it.
      await wait(3000);
      const banner = document.querySelector('.update-banner');
      log(`version: the lobby's line: ${banner ? JSON.stringify(banner.textContent) + ', its link ' + ((banner.querySelector('a') || {}).href || 'none') : 'none'}`);
    },
  };
  (async () => {
    for (const step of STEPS) {
      try {
        await steps[step]();
      } catch (e) {
        log(`${step} FAILED ${e && e.message ? e.message : e}`);
        break;
      }
    }
    log('done');
    n.quit();
  })();
})();
