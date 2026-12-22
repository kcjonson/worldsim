// node --test scripts/perf/planet.test.mjs
import assert from 'node:assert/strict';
import path from 'node:path';
import test from 'node:test';
import { bakeArgs, bakedPlanetPath, maxGridSubdivisionIn, planetChoice } from './planet.mjs';

test('the cap is read from PlanetParams.h as a git grep prints it', () => {
	assert.equal(maxGridSubdivisionIn('inline constexpr uint32_t kMaxGridSubdivision = 2048;\n'), 2048);
	assert.equal(maxGridSubdivisionIn('inline constexpr uint32_t kMaxGridSubdivision = 4096;'), 4096);
	assert.equal(maxGridSubdivisionIn(''), null);
});

// Before the world coordinates migration's step 17 the cap was 2048, and that build can't open the
// shared n=4096 planet
test('a SHA below the shared planet\'s n gets its own bake at its cap', () => {
	assert.deepEqual(planetChoice(4096), { shared: true });
	assert.deepEqual(planetChoice(8192), { shared: true });
	assert.deepEqual(planetChoice(2048), { shared: false, n: 2048 });
});

test('a bake is kept per SHA under the nightly planets folder, with Quick Start\'s seed', () => {
	const sha = '783e20c6c5237f9681c62b84f183b5cee46af504';
	assert.equal(bakedPlanetPath(path.join('nightly', 'planets'), sha, 2048), path.join('nightly', 'planets', `quickstart-n2048-${sha}.wsplanet`));
	assert.deepEqual(bakeArgs(2048, 'out.partial'), ['--n', '2048', '--seed', '424242', '--save-planet', 'out.partial']);
});
