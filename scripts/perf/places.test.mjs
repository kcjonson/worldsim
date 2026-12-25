// node --test scripts/perf/places.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { gameOf } from './places.mjs';

test('a game is told by how its camera view gives a place', () => {
	assert.equal(gameOf({ center: { x: 0, y: 0, point: { chunk: [4603, 3752], inChunk: [1, 2] } } }), 'flat');
	assert.equal(gameOf({ center: { x: 0, y: 0, point: { chunk: [6230, 4654], fromChunkMiddle: [1, 2] } } }), 'round');
	assert.throws(() => gameOf({ center: { x: 0, y: 0 } }), /neither/);
});
