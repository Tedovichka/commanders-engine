// The page's part of the check of the app with a lobby (macos/tools/app-check.sh, the shell's --test-script): a player of a
// lobby for tests goes through what the engine of the app must do, by the buttons of the lobby's own pages. @STEPS@ are
// the steps of this run, in order:
//   account   an account of this lobby, made for the run, its password told to nobody
//   match     a room with a computer player, START THE MATCH, the match shows and plays
//   save      Save and exit in the menu of Esc: the match ends as SAVED
//   resume    SAVES, RESUME, START THE MATCH: the match of the save shows and plays
//   surrender SURRENDER in the menu of Esc: the match ends
//   replay    REPLAYS, WATCH of the replay @REPLAY@: it shows, a click on the line of its bar jumps far ahead, STOP WATCHING
//   generals  C&C Generals of the page MODS: the app downloads it, its engine starts on it, a match of it shows and plays
// What the game's own window must get (a click, Esc) goes through the script, as "PROBE order ..." in the shell's log.
// Every line of it goes into that log as "page: PROBE ...".
(() => {
  if (window.top !== window || !window.commandersNative) return;
  const n = window.commandersNative;
  const STEPS = '@STEPS@'.split(' ').filter((s) => s);
  const REPLAY = '@REPLAY@';
  const log = (t) => n.log('PROBE ' + t);
  const order = (t) => log('order ' + t);
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  const text = (e) => (e.textContent || '').replace(/\s+/g, ' ').trim();
  const seen = (e) => e.getClientRects().length > 0;
  const until = async (what, seconds, check) => {
    for (let i = 0; i < seconds * 4; i++) {
      const value = await check();
      if (value) return value;
      await wait(250);
    }
    throw new Error(`no ${what} in ${seconds} s; the engine is ${n.state}, the page says: ${text(document.body).slice(0, 400)}`);
  };
  const button = (label, root = document) => [...root.querySelectorAll('button')].filter((b) => seen(b) && text(b) === label);
  const press = async (label, seconds = 30, last = false) => {
    const b = await until(`button ${label}`, seconds, () => {
      const all = button(label).filter((x) => !x.disabled);
      return all[last ? all.length - 1 : 0];
    });
    b.click();
    log(`pressed ${label}`);
  };
  const type = (input, value) => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, value);
    input.dispatchEvent(new Event('input', { bubbles: true }));
  };
  const shows = [];
  for (const name of ['matchstarted', 'matchshown', 'matchended', 'matchfailed', 'crashed'])
    n.addEventListener(name, (e) => { shows.push(name); log(`event ${name} ${JSON.stringify(e.detail)}`); });
  const ready = () => until('engine that is ready', 400, () => (n.state === 'crashed' ? Promise.reject(new Error('the engine stopped')) : n.state === 'ready' && n.dataChecksum));
  const shown = async (what, from) => {
    await until(`${what} that shows`, 180, () => (shows.slice(from).some((s) => s === 'matchfailed' || s === 'crashed')
      ? Promise.reject(new Error(`${what} failed`)) : shows.slice(from).includes('matchshown')));
    log(`${what} shows`);
  };
  // Esc to the game until the lobby shows the menu of the match over it.
  const menu = async () => {
    for (let i = 0; i < 5; i++) {
      order('esc');
      if (await until('menu', 6, () => document.querySelector('.overlay-page .key-hint')).then(() => true, () => false)) return;
    }
    throw new Error('Esc opened no menu of the match');
  };
  const results = async () => {
    const title = await until('results', 90, () => document.querySelector('.results .h1, .results h1, .results'));
    log(`results: ${text(title).slice(0, 160)}`);
    await press('MAIN MENU', 60);
    await until('games of the lobby', 30, () => button('SAVES').length > 0);
  };
  const start = async (what) => {
    const from = shows.length;
    await until('START THE MATCH', 120, () => button('START THE MATCH').some((b) => !b.disabled));
    await press('START THE MATCH');
    await shown(what, from);
  };
  const bot = async () => {
    await until('room', 60, () => button('+ Bot').length > 0);
    await until('game of the room', 400, () => !/LOADING THE GAME OF THE ROOM/.test(document.body.innerText));
    await wait(1500);
    button('+ Bot')[0].click();
    await wait(1500);
  };
  const steps = {
    account: async () => {
      log(`ready: data ${await ready()}, protocol ${n.protocolVersion}`);
      const link = await until('sign-in page', 90, () => [...document.querySelectorAll('button, a, span')].find((e) => seen(e) && text(e) === 'Create one'));
      link.click();
      await wait(500);
      const secret = Array.from(crypto.getRandomValues(new Uint8Array(12)), (b) => b.toString(36)).join('') + 'Z9';
      type(document.querySelector('input.input'), 'app' + Math.floor(Math.random() * 1e6));
      for (const input of document.querySelectorAll('input[type=password]')) type(input, secret);
      await press('CREATE AND SIGN IN');
      await until('PLAY', 60, () => button('PLAY').length > 0);
      log('signed in');
      await wait(4000);
    },
    match: async () => {
      await press('PLAY');
      await press('CREATE LOBBY');
      await wait(800);
      const form = document.querySelector('form.side-card');
      type(form.querySelector('input.input'), 'app check');
      form.querySelector('button.primary').click();
      await bot();
      await start('the match');
      await wait(35000);
    },
    save: async () => {
      await menu();
      await press('Save and exit');
      await until('match that ended', 60, () => shows[shows.length - 1] === 'matchended');
      await results();
    },
    resume: async () => {
      await wait(3000);
      await press('SAVES');
      await until('saved game', 30, () => document.querySelector('.saves .list-row'));
      document.querySelector('.saves .list-row').click();
      await press('RESUME');
      await start('the match of the save');
      await wait(12000);
    },
    surrender: async () => {
      await menu();
      await press('SURRENDER');
      await wait(500);
      await press('SURRENDER', 10, true);
      await results();
      await wait(3000);
    },
    replay: async () => {
      await press('REPLAYS');
      const list = (await (await fetch('/api/replays?sort=new')).json()).replays.filter((r) => r.canWatch);
      const at = list.findIndex((r) => r.matchId === REPLAY);
      if (at < 0) throw new Error('no such replay to watch');
      const watch = await until('WATCH of the replay', 60, () => document.querySelectorAll('button.replay-watch')[at]);
      const from = shows.length;
      watch.click();
      await shown('the replay', from);
      await wait(8000);
      log('replay before');
      await wait(4000);
      order('click @BAR@');
      for (let i = 1; i <= 5; i++) { await wait(3000); log(`replay ${i * 3} s after the click`); }
      await menu();
      await press('STOP WATCHING');
      await wait(500);
      await press('STOP WATCHING', 10, true);
      await until('replay that ended', 60, () => shows[shows.length - 1] === 'matchended');
      await wait(3000);
    },
    generals: async () => {
      await press('MODS', 60);
      const row = await until('row of Generals', 30, () => [...document.querySelectorAll('.cols-mods.list-row')].find((r) => /C&C Generals/.test(text(r))));
      row.click();
      await wait(1000);
      const card = document.querySelector('section.side-card');
      const get = [...card.querySelectorAll('button')].find((b) => /DOWNLOAD AND PLAY/.test(text(b)));
      log(`card of Generals: ${text(card).slice(-160)}`);
      if (get) get.click();
      const play = await until('PLAY of Generals', 400, () => [...card.ownerDocument.querySelectorAll('section.side-card button')].find((b) => /^PLAY /.test(text(b)) && !b.disabled));
      play.click();
      await wait(1000);
      const form = await until('form of the room', 30, () => document.querySelector('form.side-card'));
      type(form.querySelector('input.input'), 'app check generals');
      form.querySelector('button.primary').click();
      await bot();
      log(`the engine of the room: ${await ready()}, game ${JSON.stringify(n.game)}`);
      await start('the match of Generals');
      await wait(12000);
      log('generals plays');
      await wait(8000);
    },
  };
  (async () => {
    for (const step of STEPS) {
      try {
        log(`step ${step}`);
        await steps[step]();
        log(`step ${step} done`);
      } catch (e) {
        log(`step ${step} FAILED ${e && e.message ? e.message : e}`);
        break;
      }
    }
    log('end');
    await wait(500);
    n.quit();
  })();
})();
