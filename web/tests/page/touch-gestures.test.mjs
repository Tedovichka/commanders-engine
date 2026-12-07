// The gestures of the fingers on the game (web/page/main.js): what a touch screen gives, turned into the mouse that the
// game takes and the camera. node --import ./web/tests/page/harness.mjs --test web/tests/page/*.test.mjs.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';

// The gestures are a block of main.js (the kit takes the page's files by their names): read from between its markers.
const page = readFileSync(new URL('../../page/main.js', import.meta.url), 'utf8');
const block = page.slice(page.indexOf('// ---- The gestures of the fingers ----'), page.indexOf('// ---- end of the gestures of the fingers ----'));
const { createTouchGestures, TOUCH_HOLD_MS } = new Function(`${block}\nreturn { createTouchGestures, TOUCH_HOLD_MS };`)();

const tap = (g, x, y, t) => [...g.down(1, x, y, t), ...g.up(1, x, y, t + 60)];

test('a tap is a click of the left button where the finger landed, then the cursor is out of the game', () => {
  const g = createTouchGestures();
  assert.deepEqual(g.down(1, 100, 100, 0), []);
  assert.deepEqual(g.move(1, 104, 103, 30), [], 'a finger that moved a little still taps');
  assert.deepEqual(g.up(1, 104, 103, 80), [
    { type: 'move', x: 100, y: 100 }, { type: 'leftDown', x: 100, y: 100 }, { type: 'leftUp', x: 100, y: 100 }, { type: 'outside' }]);
});

test('a second tap near the first and soon is a double click on the first one\'s point', () => {
  const g = createTouchGestures();
  tap(g, 100, 100, 0);
  assert.deepEqual(tap(g, 120, 110, 250), [
    { type: 'move', x: 100, y: 100 }, { type: 'leftDouble', x: 100, y: 100 }, { type: 'leftUp', x: 100, y: 100 }, { type: 'outside' }]);
  assert.equal(tap(g, 100, 100, 500)[1].type, 'leftDown', 'a third tap starts again');
});

test('taps far apart or late are clicks each', () => {
  const g = createTouchGestures();
  tap(g, 100, 100, 0);
  assert.equal(tap(g, 200, 100, 200)[1].type, 'leftDown', 'too far for a double');
  assert.equal(tap(g, 200, 100, 1000)[1].type, 'leftDown', 'too late for a double');
});

test('a finger that moves drags the box of the left button from where it landed, to where it lifts', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  assert.deepEqual(g.move(1, 150, 140, 40), [
    { type: 'move', x: 100, y: 100 }, { type: 'leftDown', x: 100, y: 100 }, { type: 'drag', x: 150, y: 140 }]);
  assert.deepEqual(g.move(1, 160, 150, 60), [{ type: 'drag', x: 160, y: 150 }]);
  assert.deepEqual(g.down(2, 300, 300, 70), [], 'one finger more does not end the box');
  assert.deepEqual(g.move(2, 330, 300, 80), []);
  assert.deepEqual(g.up(1, 165, 150, 90), [{ type: 'drag', x: 165, y: 150 }, { type: 'leftUp', x: 165, y: 150 }, { type: 'outside' }]);
  assert.deepEqual(g.up(2, 330, 300, 95), []);
  assert.equal(tap(g, 100, 100, 200)[1].type, 'leftDown', 'and then a tap is a click again, not a double');
});

test('a finger held still rests the cursor there, for a tooltip, and its lift clicks nothing', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  assert.equal(g.nextTimer(), TOUCH_HOLD_MS);
  assert.deepEqual(g.timer(TOUCH_HOLD_MS - 1), []);
  assert.deepEqual(g.timer(TOUCH_HOLD_MS), [{ type: 'move', x: 100, y: 100 }]);
  assert.equal(g.nextTimer(), null);
  assert.deepEqual(g.up(1, 100, 100, 900), [{ type: 'outside' }]);
});

test('a finger held still and then moved drags the box from where it landed', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.timer(TOUCH_HOLD_MS);
  assert.deepEqual(g.move(1, 140, 100, 600), [{ type: 'leftDown', x: 100, y: 100 }, { type: 'drag', x: 140, y: 100 }]);
});

test('two fingers that touch and lift still are a click of the right button between them', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  assert.deepEqual(g.down(2, 200, 120, 30), []);
  assert.equal(g.nextTimer(), null, 'two fingers rest no cursor');
  assert.deepEqual(g.up(1, 100, 100, 150), [{ type: 'move', x: 150, y: 110 }, { type: 'rightClick', x: 150, y: 110 }, { type: 'outside' }]);
  assert.deepEqual(g.up(2, 200, 120, 160), []);
});

test('two fingers held long and lifted still click nothing', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.down(2, 200, 100, 30);
  assert.deepEqual(g.up(1, 100, 100, 1000), [{ type: 'outside' }]);
});

test('two fingers that move take the camera along the point between them, and their pinch nearer or farther', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.down(2, 200, 100, 20);
  assert.deepEqual(g.move(1, 105, 100, 40), [], 'within the slop nothing moves');
  assert.deepEqual(g.move(1, 130, 100, 60), [
    { type: 'zoom', factor: 0.7 }, { type: 'pan', fromX: 150, fromY: 100, toX: 165, toY: 100 }]);
  assert.deepEqual(g.move(2, 230, 100, 80), [
    { type: 'zoom', factor: 100 / 70 }, { type: 'pan', fromX: 165, fromY: 100, toX: 180, toY: 100 }]);
  assert.deepEqual(g.move(1, 150, 130, 100), [
    { type: 'zoom', factor: Math.hypot(80, 30) / 100 }, { type: 'pan', fromX: 180, fromY: 100, toX: 190, toY: 115 }]);
  assert.deepEqual(g.up(1, 150, 130, 120), [{ type: 'outside' }], 'a camera that moved clicks nothing');
  assert.deepEqual(g.move(2, 260, 100, 130), [], 'the finger left over moves nothing');
  assert.deepEqual(g.up(2, 260, 100, 140), []);
  assert.equal(tap(g, 100, 100, 300)[1].type, 'leftDown');
});

test('two fingers that slide together without a pinch only pan', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.down(2, 200, 100, 10);
  assert.deepEqual(g.move(1, 100, 140, 30), [
    { type: 'zoom', factor: Math.hypot(100, 40) / 100 }, { type: 'pan', fromX: 150, fromY: 100, toX: 150, toY: 120 }]);
  assert.deepEqual(g.move(2, 200, 140, 40), [
    { type: 'zoom', factor: 100 / Math.hypot(100, 40) }, { type: 'pan', fromX: 150, fromY: 120, toX: 150, toY: 140 }]);
});

test('a third finger counts for nothing', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.down(2, 200, 100, 10);
  assert.deepEqual(g.down(3, 300, 300, 20), []);
  assert.deepEqual(g.move(3, 400, 300, 30), []);
  assert.deepEqual(g.up(3, 400, 300, 40), []);
  assert.equal(g.up(1, 100, 100, 100)[1].type, 'rightClick');
});

test('a touch the browser takes ends the box with the button up; a tap it takes clicks nothing', () => {
  const g = createTouchGestures();
  g.down(1, 100, 100, 0);
  g.move(1, 150, 150, 20);
  assert.deepEqual(g.cancel(1), [{ type: 'leftUp', x: 150, y: 150 }, { type: 'outside' }]);
  g.down(1, 100, 100, 100);
  assert.deepEqual(g.cancel(1), [{ type: 'outside' }]);
  assert.equal(tap(g, 100, 100, 300)[1].type, 'leftDown');
});
