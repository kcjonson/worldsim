// node --test scripts/perf/pan.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { firstSeconds, headingBetween, metresAlong, panSummary, setsOut, steer } from './pan.mjs';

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
	assert.deepEqual(metresAlong([{ x: -4000, y: 0 }, { x: -4300, y: 400 }], [[400, 0], [600, 0]]), { metres: 500, seconds: 1 });
	assert.equal(metresAlong([{ x: 0, y: 0 }, { x: -100, y: 0 }, { x: 0, y: 0 }], []).metres, 200);
});

// A camera that goes a metre each time it is read
function standIn() {
	const asked = [];
	const at = { x: 0, y: 0 };
	let heading = { east: 0, south: 0 };
	return {
		asked,
		pan: async ({ east, south }) => { heading = { east, south }; asked.push([east, south]); },
		place: async () => { at.x += heading.east; at.y += heading.south; return { ...at }; },
	};
}

test('a line to and fro sets out west and turns at each end', async () => {
	assert.deepEqual(setsOut({ between: [-8, 0] }), { east: -1, south: 0 });
	assert.deepEqual([-9, -8, -4, 0].map((x) => headingBetween([-8, 0], -1, x)), [1, 1, -1, -1]);
	const game = standIn();
	const line = { between: [-3, 0] };
	await game.pan(setsOut(line));
	const steering = steer(game, line, { steerMs: 1 });
	while (game.asked.length < 4) await new Promise((resolve) => setTimeout(resolve, 1));
	const places = await steering.stop();
	assert.deepEqual(game.asked.slice(0, 4), [[-1, 0], [1, 0], [-1, 0], [1, 0]]);
	assert.ok(places.every(({ x }) => x >= -3 && x <= 0));
});

test('a line of legs takes each in turn, and its failure is told when it stops', async () => {
	const game = standIn();
	const legs = [{ east: -1, south: 0, seconds: 0.01 }, { east: 0, south: 1, seconds: 0.01 }, { east: 0, south: 0, seconds: 0.01 }];
	const steering = steer(game, { legs }, { steerMs: 1 });
	while (game.asked.length < 2) await new Promise((resolve) => setTimeout(resolve, 1));
	assert.equal((await steering.stop()).length, 2);
	assert.deepEqual(game.asked, [[0, 1], [0, 0]]);
	const broken = steer({ place: async () => { throw new Error('gone'); } }, { between: [0, 1] }, { steerMs: 1 });
	await new Promise((resolve) => setTimeout(resolve, 20));
	await assert.rejects(broken.stop(), /gone/);
});
