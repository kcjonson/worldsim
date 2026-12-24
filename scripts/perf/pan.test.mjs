// node --test scripts/perf/pan.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { firstSeconds, metresBetween, panSummary } from './pan.mjs';

test('the unmade share is averaged over time, and its worst and its frames are counted', () => {
	const summary = panSummary([[10, 0], [10, 0], [30, 0.5], [10, 0.1], [40, 0]]);
	assert.equal(summary.frames, 5);
	assert.equal(summary.framesWithUnmade, 2);
	assert.equal(summary.worstPct, 50);
	assert.equal(summary.meanPct, 16);
	assert.equal(summary.seconds, 0.1);
	assert.deepEqual(summary.frameMs, { p50: 10, p99: 40, max: 40 });
	assert.throws(() => panSummary([]), /no frame/);
});

test('a pan is cut to its length by its own frames, and a short one is kept whole', () => {
	const frames = [[400, 0], [400, 0.1], [400, 0.2], [400, 0.3]];
	assert.deepEqual(firstSeconds(frames, 1), frames.slice(0, 3));
	assert.deepEqual(firstSeconds(frames, 5), frames);
});

test('the ground covered is the camera\'s own, over the whole recording', () => {
	assert.deepEqual(metresBetween({ x: -4000, y: 0 }, { x: -4300, y: 400 }, [[400, 0], [600, 0]]), { metres: 500, seconds: 1 });
});
