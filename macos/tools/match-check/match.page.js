// The page's part of the check of a match's way without a game server (macos/tools/match-check.sh, the shell's
// --test-script): a made-up ticket of the tunnel, on Tournament Tundra against an easy computer. The engine loads the
// map and says hello to the server through the shell's tunnel, whose other end (the stand-in of the check) rejects it;
// the match ends, the page hears of it and closes the app.
(() => {
  if (window.top !== window || !window.commandersNative) return;
  const n = window.commandersNative;
  const log = (t) => n.log('PROBE ' + t);
  // The direct way of the lobby, when the check has a stand-in for it: its address and the hash of its certificate.
  const direct = '@DIRECT_URL@' ? { directUrl: '@DIRECT_URL@', directCertificate: '@DIRECT_PIN@' } : {};
  const ticket = { matchId: '11111111-2222-3333-4444-555555555555', token: '0123456789ABCDEF', slot: 0, tunnel: true, logicFramesPerSecond: 30,
    ...direct, mapId: 'tournament tundra',
    gameOptions: 'US=0;M=00maps/tournament tundra;MC=15E28524;MS=114428;SD=12345678;C=100;SR=0;SC=10000;O=N;S=HTester,0,8088,TT,0,3,0,0,1:CE,1,2,1,1:X:X:X:X:X:X:;' };
  let started = false;
  for (const name of ['matchstarted', 'matchshown', 'matchended', 'matchfailed', 'crashed'])
    n.addEventListener(name, (e) => {
      log('event ' + name + ' ' + JSON.stringify(e.detail) + ', state ' + n.state);
      if (name === 'matchended' || name === 'matchfailed' || name === 'crashed') n.quit();
    });
  const go = async () => {
    if (started || n.state !== 'ready') return;
    started = true;
    log('ready: data ' + n.dataChecksum + ', protocol ' + n.protocolVersion);
    try {
      log('startMatch: ' + JSON.stringify(await n.startMatch(ticket, '', {})));
    } catch (e) {
      log('startMatch FAILED ' + (e && e.message ? e.message : e));
      n.quit();
    }
  };
  n.addEventListener('ready', go);
  go();
})();
