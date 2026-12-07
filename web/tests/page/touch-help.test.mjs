// The help of the keys of the fingers over a match (web/page/main.js): where it puts the names of the keys and the gestures,
// and which words it shows. node --import ./web/tests/page/harness.mjs --test web/tests/page/*.test.mjs.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';

// The help is two blocks of main.js (the kit takes the page's files by their names): read from between their markers.
const page = readFileSync(new URL('../../page/main.js', import.meta.url), 'utf8');
const block = (start, end) => page.slice(page.indexOf(start), page.indexOf(end));
const { touchHelpPlaces, touchHelpCardTop } = new Function(`${block('// ---- The places of the help of the keys ----',
  '// ---- end of the places of the help of the keys ----')}\nreturn { touchHelpPlaces, touchHelpCardTop };`)();
const { touchHelpWords, TOUCH_HELP_TEXTS, TOUCH_HELP_GESTURES } = new Function(`${block('// ---- The help of the keys ----',
  '// ---- end of the help of the keys ----')}\nreturn { touchHelpWords, TOUCH_HELP_TEXTS, TOUCH_HELP_GESTURES };`)();

const box = (left, top, width, height) => ({ left, top, width, height, right: left + width, bottom: top + height });
const KEY = 40;
const GAP = 6;
const column = (left, top, count) => Array.from({ length: count }, (_, i) => box(left, top + i * (KEY + GAP), KEY, KEY));
const span = (keys) => box(keys[0].left, keys[0].top, keys.at(-1).right - keys[0].left, keys.at(-1).bottom - keys[0].top);

/**
 * The keys where index.html puts them on a screen of this size: the teams and the keys held in columns at 41 % of its
 * height, at its sides, the top row in the middle at the top; with the sizes of the words as a browser gives them, the
 * names of the teams 150 pixels wide on a low screen.
 */
function screen(width, height) {
  const middle = Math.round(height * 0.41);
  const teamKeys = column(8, middle - 112, 5);
  const held = column(width - 8 - KEY, middle - 89, 4);
  const top = Array.from({ length: 7 }, (_, i) => box(width / 2 - 158 + i * (KEY + GAP), 8, KEY, KEY));
  return {
    width, height, teams: span(teamKeys), held, heldColumn: span(held), top, hintTop: height - 26,
    sizes: { teams: { width: height < 500 ? 150 : 210, height: 68 }, held: held.map(() => ({ width: 190, height: 34 })),
      note: { width: 200, height: 32 }, top: top.map(() => ({ width: 60, height: 32 })) },
  };
}

const ipad = screen(1180, 820);
const phone = screen(852, 393);

test('the names of the top row hang under their keys, every other one lower, each on a stem down to it', () => {
  const places = touchHelpPlaces(ipad);
  assert.deepEqual(places.top.map((place) => place.top), [57, 91, 57, 91, 57, 91, 57]);
  places.top.forEach((place, i) => {
    assert.equal(place.left + 30, ipad.top[i].left + KEY / 2, 'in the middle under its key');
    assert.equal(places.stems[i].top, ipad.top[i].bottom + 2);
    assert.equal(places.stems[i].top + places.stems[i].height, place.top, 'the stem reaches its name');
  });
  assert.deepEqual(touchHelpPlaces(phone).top.slice(0, 2).map((place) => place.top), [57, 87], 'closer on a phone');
});

test('on a small phone the names of the top row stay: the teams\' goes lower, those of the keys held go shorter', () => {
  const small = screen(667, 375);
  small.sizes.teams = { width: 150, height: 84 };
  small.sizes.held = [190, 150, 150, 160].map((width) => ({ width, height: 34 }));
  small.sizes.top = [40, 70, 50, 40, 44, 36, 30].map((width) => ({ width, height: 32 }));
  const whole = touchHelpPlaces(small);
  assert.equal(whole.teams.top, 87 + 32 + 6, 'the name of the teams under the name of the control bar, along their column');
  assert.equal(whole.heldTouched, true, 'the menu and the help would lie on the name of Shift');
  assert.deepEqual(whole.topLeftOut, [false, false, false, false, false, true, true]);
  small.sizes.held = [110, 100, 105, 60].map((width) => ({ width, height: 32 }));
  const shorter = touchHelpPlaces(small);
  assert.equal(shorter.heldTouched, false);
  assert.deepEqual(shorter.topLeftOut, Array(7).fill(false));
  assert.equal(touchHelpPlaces(phone).heldTouched, false, 'a larger phone keeps the names whole');
  assert.equal(touchHelpPlaces(ipad).heldTouched, false);
});

test('a name of the top row that would still lie on a name at a side is left out with its stem', () => {
  const small = screen(667, 375);
  small.sizes.held = [110, 100, 105, 60].map((width) => ({ width, height: 32 }));
  small.sizes.top = [40, 70, 50, 40, 44, 36, 50].map((width) => ({ width, height: 32 }));
  assert.deepEqual(touchHelpPlaces(small).topLeftOut, [false, false, false, false, false, false, true], 'a longer name of the help');
});

test('the names of the keys held end just before their keys, level with them; those of the teams come after their bracket', () => {
  const places = touchHelpPlaces(ipad);
  places.held.forEach((place, i) => {
    assert.equal(place.left + 190 + 14, ipad.held[i].left);
    assert.equal(place.top + 17, ipad.held[i].top + KEY / 2);
    assert.equal(places.ticks[i].left + places.ticks[i].width, ipad.held[i].left - 3, 'a tick from the name to the key');
  });
  assert.equal(places.note.left + 200, ipad.heldColumn.right, 'the note on the keys held under their column, at its edge');
  assert.equal(places.note.top, ipad.heldColumn.bottom + 12);
  assert.deepEqual(places.bracket, { left: ipad.teams.right + 6, top: ipad.teams.top + 2, height: ipad.teams.height - 4 });
  assert.equal(places.teams.left, ipad.teams.right + 22);
  assert.equal(places.teams.top + 34, ipad.teams.top + ipad.teams.height / 2, 'level with the middle of the teams');
});

test('the gestures take the room between the names at the sides, in two columns, in one where the room is narrow', () => {
  const places = touchHelpPlaces(ipad);
  assert.equal(places.card.left, places.teams.left + 210 + 24);
  assert.equal(places.card.left + places.card.width, Math.min(...places.held.map((place) => place.left)) - 24);
  assert.equal(places.card.width, 600);
  assert.equal(places.card.oneColumn, false);
  const low = touchHelpPlaces(phone);
  assert.equal(low.card.width, 332);
  assert.equal(low.card.oneColumn, false, 'a phone held sideways: two narrow columns, which its height needs');
  const upright = touchHelpPlaces(screen(820, 1180));
  assert.equal(upright.card.width, 240);
  assert.equal(upright.card.oneColumn, true, 'an iPad held upright: one column, as it has the height');
});

test('the gestures stand level with the teams where there is room, else under the names at the top, and end above the hint', () => {
  const places = touchHelpPlaces(ipad);
  assert.equal(places.short, false);
  assert.equal(touchHelpCardTop(places.card, 240), ipad.teams.top + ipad.teams.height / 2 - 120);
  const low = touchHelpPlaces(phone);
  assert.equal(low.short, true, 'a phone held sideways has the smaller words');
  assert.equal(low.card.above, 87 + 32 + 8, 'under the lower names of the top row');
  assert.equal(touchHelpCardTop(low.card, 200), low.card.above, 'level with the teams it would cover the names at the top');
  assert.equal(low.card.below, phone.hintTop - 6, 'the card ends above the hint; a taller one scrolls down to there');
  assert.equal(touchHelpCardTop(low.card, 400), low.card.above, 'taller than the room: under the names at the top all the same');
});

test('the words of the lobby take the place of the English ones; what it lacks, or gives as no text, stays English', () => {
  const words = touchHelpWords({ help: 'Help', tap: 'Tap', close: 42, gestures: '', unknown: 'x', dir: 'rtl' });
  assert.equal(words.help, 'Help');
  assert.equal(words.tap, 'Tap');
  assert.equal(words.close, TOUCH_HELP_TEXTS.close);
  assert.equal(words.gestures, TOUCH_HELP_TEXTS.gestures);
  assert.equal('unknown' in words, false, 'only the words of the help');
  assert.equal(words.dir, 'rtl');
  assert.equal(touchHelpWords({ dir: 'up' }).dir, 'ltr');
  assert.deepEqual(touchHelpWords(null), TOUCH_HELP_TEXTS);
});

test('every key and every gesture that the help names has its words in English', () => {
  const held = [...page.matchAll(/\[DIK\.\w+, '(\w+)', '/g)].map((m) => m[1]);
  const named = [...page.matchAll(/touchHelp(?:Held|Top)\.push\(\['(\w+)'/g)].map((m) => m[1]);
  assert.deepEqual(held, ['shift', 'ctrl', 'alt']);
  assert.deepEqual(named, ['stop', 'chat', 'bar', 'camera', 'home', 'event', 'menu', 'help']);
  for (const name of [...held, 'stop'])
    assert.ok(TOUCH_HELP_TEXTS[name] && TOUCH_HELP_TEXTS[name + 'Note'], name);
  for (const name of named)
    assert.ok(TOUCH_HELP_TEXTS[name], name);
  for (const [name] of TOUCH_HELP_GESTURES)
    assert.ok(TOUCH_HELP_TEXTS[name] && TOUCH_HELP_TEXTS[name + 'Note'], name);
});
