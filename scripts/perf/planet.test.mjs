// node --test scripts/perf/planet.test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { bakeArgs, bakedPlanetPath, maxGridSubdivisionIn, planetChoice, removeBake, stagePlanet } from './planet.mjs';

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

const scratch = () => fs.mkdtempSync(path.join(os.tmpdir(), 'perf-planet-'));
const read = (file) => fs.readFileSync(file, 'utf8');
const sameFile = (a, b) => {
	const [x, y] = [fs.statSync(a, { bigint: true }), fs.statSync(b, { bigint: true })];
	return x.ino === y.ino && x.dev === y.dev;
};

// A staged name hard-linked to the shared planet is that file: writing through it rewrote the shared
// planet once (a bake through a junction). Restaging only ever unlinks and links names.
test('staging never writes through to a planet a staged name shares', () => {
	const dir = scratch();
	try {
		const shared = path.join(dir, 'shared.wsplanet');
		const bake = path.join(dir, 'bake.wsplanet');
		const staged = path.join(dir, 'snapshot', 'assets', 'planets', 'quickstart.wsplanet');
		fs.writeFileSync(shared, 'shared n=4096');
		fs.writeFileSync(bake, 'bake n=2048');

		stagePlanet(shared, staged);
		assert.ok(sameFile(shared, staged));
		stagePlanet(shared, staged);
		assert.ok(sameFile(shared, staged));

		stagePlanet(bake, staged);
		assert.ok(sameFile(bake, staged));
		assert.equal(read(shared), 'shared n=4096');
		assert.equal(read(staged), 'bake n=2048');

		stagePlanet(shared, staged);
		assert.equal(read(bake), 'bake n=2048');
		assert.equal(read(shared), 'shared n=4096');
		assert.ok(sameFile(shared, staged));
	} finally {
		fs.rmSync(dir, { recursive: true, force: true });
	}
});

test('a stopped bake leaves neither its partial name nor the .tmp the save writes first', () => {
	const dir = scratch();
	try {
		const partial = path.join(dir, 'quickstart-n2048-sha.wsplanet.partial');
		fs.writeFileSync(partial, 'x');
		fs.writeFileSync(`${partial}.tmp`, 'x');
		removeBake(partial);
		assert.deepEqual(fs.readdirSync(dir), []);
		removeBake(partial);
	} finally {
		fs.rmSync(dir, { recursive: true, force: true });
	}
});
