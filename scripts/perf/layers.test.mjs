// node --test scripts/perf/layers.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { colonyLines, exploredLines, kExploredMeters, newGroundLines, scoutSpots, siteOffsets, turnLines } from './layers.mjs';

const at = { x: -4000, y: 0 };

test('the pan over new ground is the one its numbers were taken with', () => {
	const lines = newGroundLines(at);
	assert.deepEqual(lines.map((line) => line.name), ['pan zoom=0.25', 'pan zoom=0.5', 'pan zoom=1', 'pan zoom=3']);
	assert.deepEqual(lines[0], { name: 'pan zoom=0.25', ...at, zoom: 0.25, seconds: 20, east: -1, south: 0 });
});

test('every line is as long, and the turn is as long as its legs', () => {
	const lines = [...newGroundLines(at), ...turnLines(at), ...exploredLines(at), ...colonyLines(at)];
	assert.ok(lines.every((line) => line.seconds === 20));
	assert.equal(turnLines(at)[0].legs.reduce((sum, leg) => sum + leg.seconds, 0), 20);
	assert.equal(new Set(lines.map((line) => line.name)).size, lines.length);
});

test('the places to build at are the cells\' corners, the middle ones first', () => {
	const offsets = siteOffsets();
	assert.equal(offsets.length, 64);
	assert.deepEqual(offsets.slice(0, 4), [[-7.5, -7.5], [-7.5, 7.5], [7.5, -7.5], [7.5, 7.5]]);
});

test('the scouts leave no gap along the way, and see something all along the edges of the farthest view', () => {
	const view = { width: 800, height: 450 };
	const spots = scoutSpots(at, view);
	const sightMeters = 30;
	const farthest = (x, y) => Math.min(...spots.map((spot) => Math.hypot(spot.x - x, spot.y - y)));
	for (let x = at.x - kExploredMeters - view.width / 2; x <= at.x + view.width / 2; x += 7) {
		for (let y = -80; y <= 80; y += 5) assert.ok(farthest(x, y) < sightMeters - 1, `${x}, ${y}`);
		for (const y of [-225, -112.5, 112.5, 225]) assert.ok(farthest(x, y) <= 35.1);
	}
});
