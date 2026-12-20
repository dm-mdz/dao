// node --test qi/public/engine/tools/motion/tests/ink.test.mjs
import test from 'node:test';
import assert from 'node:assert/strict';
import {seededRandom, mixSeed, boilStep, inkStroke, polygonPath, spring, reachTwoBone} from '../ink.mjs';

const box = [[0, 0], [200, 0], [200, 100], [0, 100], [0, 0]];

test('same seed gives the same drawing, another seed a different one', () => {
  assert.deepEqual(inkStroke(box, {seed: 17}), inkStroke(box, {seed: 17}));
  assert.notDeepEqual(inkStroke(box, {seed: 17}), inkStroke(box, {seed: 18}));
  const a = seededRandom(5), b = seededRandom(5);
  for (let i = 0; i < 20; i++) assert.equal(a(), b());
});

test('boil changes only at step boundaries and is independent of call order', () => {
  assert.equal(boilStep(0), 0);
  assert.equal(boilStep(0.11, 9), 0);
  assert.equal(boilStep(0.112, 9), 1);
  assert.equal(boilStep(1, 9), 9);
  const late = polygonPath(inkStroke(box, {seed: mixSeed(3, boilStep(2.5))}));
  polygonPath(inkStroke(box, {seed: mixSeed(3, boilStep(0.4))}));
  assert.equal(polygonPath(inkStroke(box, {seed: mixSeed(3, boilStep(2.5))})), late);
  assert.throws(() => boilStep(1, 0), RangeError);
});

test('ink line tapers at both ends and stays near its path', () => {
  const line = [[0, 0], [300, 0]];
  const polygon = inkStroke(line, {width: 10, wobble: 2, seed: 9});
  const half = polygon.length / 2;
  const widthAt = i => Math.hypot(polygon[i][0] - polygon[polygon.length - 1 - i][0], polygon[i][1] - polygon[polygon.length - 1 - i][1]);
  const middle = widthAt(Math.floor(half / 2));
  assert.ok(widthAt(0) < middle * 0.5, 'start is thinner than the middle');
  for (const [, y] of polygon) assert.ok(Math.abs(y) < 10, 'stays within width + wobble');
  assert.ok(inkStroke(line, {taper: 0, seed: 9}).every(p => Number.isFinite(p[0])));
  assert.throws(() => inkStroke([[0, 0]]), TypeError);
});

test('spring starts at 0, overshoots, settles at 1', () => {
  assert.equal(spring(0), 0);
  assert.equal(spring(-1), 0);
  const peak = Math.max(...Array.from({length: 200}, (_, i) => spring(i / 100)));
  assert.ok(peak > 1.05, 'bouncy default overshoots');
  assert.ok(Math.abs(spring(5) - 1) < 1e-3);
  assert.ok(Math.max(...Array.from({length: 200}, (_, i) => spring(i / 100, 1.2))) <= 1 + 1e-9, 'overdamped never overshoots');
});

test('two-bone arm lands on reachable targets and aims at unreachable ones', () => {
  const shoulder = [100, 200];
  for (const target of [[250, 120], [300, 260], [160, 300]]) {
    const r = reachTwoBone(shoulder, target, 120, 110, 1);
    assert.ok(r.reached);
    assert.ok(Math.hypot(r.hand[0] - target[0], r.hand[1] - target[1]) < 1e-6);
    assert.ok(Math.abs(Math.hypot(r.elbow[0] - shoulder[0], r.elbow[1] - shoulder[1]) - 120) < 1e-6);
  }
  const far = reachTwoBone(shoulder, [900, 200], 120, 110);
  assert.equal(far.reached, false);
  assert.ok(Math.abs(far.hand[1] - 200) < 1e-3 && far.hand[0] > 329 && far.hand[0] < 331);
  const up = reachTwoBone(shoulder, [250, 120], 120, 110, 1).elbow, down = reachTwoBone(shoulder, [250, 120], 120, 110, -1).elbow;
  assert.notDeepEqual(up, down);
});
