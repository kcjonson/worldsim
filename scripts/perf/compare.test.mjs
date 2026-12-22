// node --test scripts/perf/compare.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import test from 'node:test';
import { baseUnjudged, benchToMarkdown, compareBenchRuns, compareRuns, coverUnjudged, isNightFile, nightFileName, worstVerdict } from './compare.mjs';

function run(gpuMs, { isVoid = false, spikes33 = 0 } = {}) {
	const sample = { frameTimeMs: 8.33, p99Ms: 8.4, gpuMs, tileGpuMs: 0.5, spikes33, drawCalls: 60, triangles: 1000 };
	const scenario = (name) => ({ scenario: name, samples: Array.from({ length: 9 }, () => ({ ...sample })) });
	return { void: isVoid, voidReasons: [], scenarios: [scenario('idle zoom=3'), scenario('scroll zoom=3')] };
}

test('two runs a side within noise are clean', () => {
	assert.equal(compareRuns([run(2.00), run(2.02)], [run(2.01), run(2.03)]).verdict, 'clean');
});

test('past noise but under the major threshold is regressed', () => {
	const result = compareRuns([run(2.00), run(2.01)], [run(2.10), run(2.11)]);
	assert.equal(result.verdict, 'regressed');
});

test('past 10% and 0.25 ms on gpuMs is major', () => {
	assert.equal(compareRuns([run(2.00), run(2.01)], [run(2.60), run(2.61)]).verdict, 'major');
});

test('faster is clean', () => {
	assert.equal(compareRuns([run(2.60), run(2.61)], [run(2.00), run(2.01)]).verdict, 'clean');
});

test('one run a side flags only a major-sized step', () => {
	assert.equal(compareRuns([run(2.00)], [run(2.10)]).verdict, 'clean');
	assert.equal(compareRuns([run(2.00)], [run(2.60)]).verdict, 'major');
});

test('a loaded tip cannot confirm a regression, but still shows a clean result', () => {
	const worse = compareRuns([run(2.00), run(2.01)], [run(2.60, { isVoid: true }), run(2.61)]);
	assert.equal(worse.verdict, 'inconclusive');
	assert.equal(worse.found, 'major');
	assert.equal(compareRuns([run(2.00), run(2.01)], [run(2.00, { isVoid: true }), run(2.01)]).verdict, 'clean');
});

test('a loaded run supplies no noise, so it cannot hide a slower tip', () => {
	const result = compareRuns([run(2.00), run(2.01)], [run(3.00), run(4.00, { isVoid: true })]);
	assert.equal(result.verdict, 'inconclusive');
	assert.equal(result.found, 'major');
});

test('captures with no scenario in common are refused', () => {
	const other = run(2.00);
	for (const scenario of other.scenarios) scenario.scenario += ' elsewhere';
	assert.throws(() => compareRuns([run(2.00)], [other]), /share no scenario/);
});

test('a loaded base cannot confirm a clean result, but a regression against it stands', () => {
	assert.equal(compareRuns([run(2.00, { isVoid: true }), run(2.01)], [run(2.00), run(2.01)]).verdict, 'inconclusive');
	assert.equal(compareRuns([run(2.00, { isVoid: true }), run(2.01)], [run(2.60), run(2.61)]).verdict, 'major');
});

test('33 ms spikes in every tip scroll run and no base run is major', () => {
	const result = compareRuns([run(2.00), run(2.01)], [run(2.00, { spikes33: 3 }), run(2.01, { spikes33: 2 })]);
	assert.equal(result.verdict, 'major');
	assert.deepEqual(result.scenarios.filter((scenario) => scenario.newSpikes).map((scenario) => scenario.scenario), ['scroll zoom=3']);
});

const withCover = (capture, revealVerb) => ({ ...capture, revealVerb });

test('a cover capture of a base with no cover against a tip with one is unjudged, either way round', () => {
	const noCover = [withCover(run(2.00), false), withCover(run(2.01), false)];
	const cover = [withCover(run(3.00), true), withCover(run(3.01), true)];
	assert.match(coverUnjudged(noCover, cover), /base predates/);
	assert.match(coverUnjudged(cover, noCover), /tip has no/);
});

test('cover captures with the cover on both sides are judged like any other view', () => {
	const cover = (gpuMs) => [withCover(run(gpuMs), true), withCover(run(gpuMs + 0.01), true)];
	assert.equal(coverUnjudged(cover(2.0), cover(2.6)), null);
	assert.equal(compareRuns(cover(2.0), cover(2.6)).verdict, 'major');
});

test('captures from before revealVerb was recorded count as having no cover', () => {
	assert.equal(coverUnjudged([run(2.00)], [run(2.00)]), null);
	assert.match(coverUnjudged([run(2.00)], [withCover(run(2.00), true)]), /base predates/);
});

test('town captures of different bases, or of a base and none, are unjudged; colonist counts are not compared', () => {
	const town = (testBase) => [{ ...run(2.00), testBase }, { ...run(2.01), testBase }];
	const base = { buildings: 60, walls: 240, doors: 60, colonists: 15 };
	assert.equal(baseUnjudged(town(base), town({ ...base, colonists: 9 })), null);
	assert.match(baseUnjudged(town(base), town({ ...base, buildings: 52, walls: 208, doors: 52 })), /bases differ/);
	assert.match(baseUnjudged(town(base), [run(2.00)]), /no base/);
	assert.equal(baseUnjudged([run(2.00)], [run(2.01)]), null);
});

test('an unjudged cell never raises a night above clean', () => {
	assert.equal(worstVerdict(['unjudged']), 'clean');
	assert.equal(worstVerdict(['unjudged', 'clean']), 'clean');
	assert.equal(worstVerdict(['unjudged', 'regressed']), 'regressed');
	assert.equal(worstVerdict(['unjudged', 'major']), 'major');
});

const bench = (ms, isVoid = false) => ({ void: isVoid, benchmarks: [{ name: 'BM_Build', realTimeMs: ms }, { name: 'BM_Lookup', realTimeMs: 0.000004 }] });

test('benchmarks are judged by share of base, whatever their scale', () => {
	assert.equal(compareBenchRuns([bench(10.0), bench(10.1)], [bench(10.05), bench(10.15)]).verdict, 'clean');
	assert.equal(compareBenchRuns([bench(10.0), bench(10.1)], [bench(11.0), bench(11.1)]).verdict, 'regressed');
	assert.equal(compareBenchRuns([bench(10.0), bench(10.1)], [bench(13.0), bench(13.1)]).verdict, 'major');
	assert.equal(compareBenchRuns([bench(10.0), bench(10.1)], [bench(13.0, true), bench(13.1)]).verdict, 'inconclusive');
});

test('a benchmark skipped in any run is named and not judged', () => {
	const skipping = (ms) => ({ ...bench(ms), skipped: [{ name: 'BM_Real', message: 'no planet' }] });
	const result = compareBenchRuns([skipping(10.0), skipping(10.1)], [bench(10.0), bench(10.1)]);
	assert.deepEqual(result.skipped, ['BM_Real']);
	assert.equal(result.verdict, 'clean');
	assert.equal(compareBenchRuns([bench(10.0), bench(10.1)], [bench(10.0), bench(10.1)]).skipped.length, 0);
});

test('a benchmark with an errored repetition is an error with its side, not judged though its median row exists', () => {
	const errored = (ms) => ({ ...bench(ms), errors: [{ name: 'BM_Build', message: 'repetition 2 failed' }] });
	const result = compareBenchRuns([bench(10.0), bench(10.1)], [errored(13.0), errored(13.1)]);
	assert.deepEqual(result.cells.map((cell) => cell.benchmark), ['BM_Lookup']);
	assert.deepEqual(result.skipped, []);
	assert.deepEqual(result.errors, [{ name: 'BM_Build', message: 'repetition 2 failed', side: 'tip' }]);
	assert.match(benchToMarkdown('nav', result), /- BM_Build \(tip\): repetition 2 failed/);
});

test('a target whose every benchmark errored on the tip is inconclusive, never clean', () => {
	const broken = { benchmarks: [], errors: [{ name: 'BM_Build', message: 'mesh does not validate' }] };
	const result = compareBenchRuns([bench(10.0), bench(10.1)], [broken, broken]);
	assert.equal(result.verdict, 'inconclusive');
	assert.equal(result.found, null);
	assert.equal(result.errors.length, 1);
	assert.match(benchToMarkdown('nav', result), /^### nav benchmarks: inconclusive \(no benchmark could be judged, and the tip errored or skipped some\)\n/);
});

test('a target whose every benchmark was skipped is inconclusive too', () => {
	const skipped = { benchmarks: [], skipped: [{ name: 'BM_Real', message: 'no planet' }] };
	const result = compareBenchRuns([skipped, skipped], [skipped, skipped]);
	assert.equal(result.verdict, 'inconclusive');
	assert.equal(result.found, null);
	assert.deepEqual(result.skipped, ['BM_Real']);
});

test('a target that could be judged nowhere only because of the base is unjudged, and keeps nothing back', () => {
	const tip = [bench(10.0), bench(10.1)];
	const broken = { benchmarks: [], errors: [{ name: 'BM_Build', message: 'mesh does not validate' }] };
	const skipping = { benchmarks: [], skipped: [{ name: 'BM_Real', message: 'no planet' }] };
	const renamed = { benchmarks: [{ name: 'BM_Old', realTimeMs: 1 }], skipped: [{ name: 'BM_Real', message: 'no planet' }] };
	for (const base of [broken, skipping, renamed]) {
		const result = compareBenchRuns([base, base], tip);
		assert.equal(result.verdict, 'unjudged');
		assert.equal(result.found, null);
		assert.equal(worstVerdict([result.verdict]), 'clean');
		assert.match(benchToMarkdown('nav', result), /^### nav benchmarks: unjudged \(no benchmark could be judged, and the tip errored or skipped none; no verdict, no revert\)\n/);
	}
});

test('compare exits 1 and names an errored benchmark, and 0 without one', () => {
	const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'compare-errors-'));
	try {
		const write = (name, run) => {
			const file = path.join(folder, name);
			fs.writeFileSync(file, JSON.stringify(run));
			return file;
		};
		const base = write('base.json', bench(10));
		const tip = write('tip.json', { ...bench(10), errors: [{ name: 'BM_Seam', message: 'route differs' }] });
		const script = fileURLToPath(new URL('../perf.mjs', import.meta.url));
		const compare = (tipFile) => spawnSync(process.execPath, [script, 'compare', '--base', base, '--tip', tipFile], { encoding: 'utf8' });
		const failed = compare(tip);
		assert.equal(failed.status, 1, failed.stderr);
		assert.match(failed.stderr, /benchmarks errored: BM_Seam/);
		assert.deepEqual(JSON.parse(failed.stdout).benchmarks.run.errors, [{ name: 'BM_Seam', message: 'route differs', side: 'tip' }]);
		assert.equal(compare(base).status, 0);
	} finally {
		fs.rmSync(folder, { recursive: true, force: true });
	}
});

test('runs of different filters or repetitions are refused, naming both', () => {
	const ran = (filter, repetitions) => ({ ...bench(10), filter, repetitions });
	assert.throws(() => compareBenchRuns([ran(null, 3), ran(null, 3)], [ran('BM_RealChunksGround', 3), ran('BM_RealChunksGround', 3)]), /filter none.*filter BM_RealChunksGround/);
	assert.throws(() => compareBenchRuns([ran(null, 1), ran(null, 1)], [ran(null, 3), ran(null, 3)]), /1 repetition.*3 repetition/);
	assert.equal(compareBenchRuns([ran(null, 3), ran(null, 3)], [ran(null, 3), ran(null, 3)]).verdict, 'clean');
});

test("a night's files for a view are picked by the whole view name, not a prefix of another's", () => {
	const sha = '30320bc1b3fd0123456789';
	const names = ['river', 'river-cover'].flatMap((view) => [1, 2].map((run) => nightFileName(sha, view, run)));
	names.push('cff0919cc83e-river-1.json', '30320bc1b3fd-river-2.json.tmp');
	assert.deepEqual(names.filter((name) => isNightFile(name, sha, 'river')), ['30320bc1b3fd-river-1.json', '30320bc1b3fd-river-2.json']);
	assert.deepEqual(names.filter((name) => isNightFile(name, sha, 'river-cover')), ['30320bc1b3fd-river-cover-1.json', '30320bc1b3fd-river-cover-2.json']);
});
