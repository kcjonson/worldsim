// node --test scripts/perf/game.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { TakeTimeoutError, sceneFailure, waitForGame, withTimeout } from './game.mjs';

const loading = (state) => ({ scenes: [{ name: 'gameloading', state }] });

// A clock that moves only when the wait sleeps, so a timeout is a count of polls
function fakeClock() {
	let at = 0;
	return { now: () => at, wait: async (ms) => { at += ms; } };
}

test('a failed load reads as the scene and its errors, as an object or as text', () => {
	const state = { scene: 'gameloading', progress: 0.3, failed: true, errors: ['planet n=4096 is over the cap of 2048'] };
	const expected = 'the gameloading scene failed: planet n=4096 is over the cap of 2048';
	assert.equal(sceneFailure(loading(state)), expected);
	assert.equal(sceneFailure(loading(JSON.stringify(state))), expected);
	assert.equal(sceneFailure(loading({ failed: true, errors: [] })), 'the gameloading scene failed: no error given');
	assert.equal(sceneFailure(loading({ progress: 0.3, failed: false, errors: [] })), null);
	assert.equal(sceneFailure(null), null);
});

// The pre-migration build sat on the loading scene with failed:true for ever, and the take waited on it
test('the wait ends at once with the scene\'s error when the load fails', async () => {
	const clock = fakeClock();
	let reads = 0;
	await assert.rejects(waitForGame({
		readScene: async () => (++reads < 3 ? loading({ progress: 0.1, failed: false }) : loading({ failed: true, errors: ['the planet would not open'] })),
		ready: async () => false,
		exited: () => false,
		timeoutMs: 180000,
		...clock,
	}), /gameloading scene failed: the planet would not open/);
	assert.equal(reads, 3);
	assert.ok(clock.now() < 180000);
});

test('a launch that never gets ready times out, naming the last scene it saw', async () => {
	const error = await waitForGame({
		readScene: async () => loading({ progress: 0.42, failed: false }),
		ready: async () => false,
		exited: () => false,
		timeoutMs: 5000,
		...fakeClock(),
	}).catch((caught) => caught);
	assert.ok(error instanceof TakeTimeoutError);
	assert.match(error.message, /not ready after 5 s; the last scene was gameloading at 42%/);
});

test('a dev server that never answers, a game that exits, and a ready game', async () => {
	await assert.rejects(waitForGame({ readScene: async () => null, ready: async () => false, exited: () => false, timeoutMs: 2000, ...fakeClock() }), /its dev server never answered/);
	await assert.rejects(waitForGame({ readScene: async () => null, ready: async () => false, exited: () => true, timeoutMs: 2000, ...fakeClock() }), /exited before its scene was ready/);
	let polls = 0;
	await waitForGame({ readScene: async () => loading({ failed: false }), ready: async () => ++polls === 4, exited: () => false, timeoutMs: 60000, ...fakeClock() });
	assert.equal(polls, 4);
});

test('withTimeout passes a result through and rejects a promise that never settles', async () => {
	assert.equal(await withTimeout(Promise.resolve(7), 1000, 'unused'), 7);
	await assert.rejects(withTimeout(Promise.reject(new Error('its own error')), 1000, 'unused'), /its own error/);
	const error = await withTimeout(new Promise(() => {}), 10, 'idle zoom=3 stalled').catch((caught) => caught);
	assert.ok(error instanceof TakeTimeoutError);
	assert.equal(error.message, 'idle zoom=3 stalled');
});
