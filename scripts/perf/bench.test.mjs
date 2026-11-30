// node --test scripts/perf/bench.test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { assetsBesideExe, benchArguments, readReport, stageBenchAssets } from './bench.mjs';

const run = (name, ms, extra = {}) => ({ name, run_name: name, run_type: 'iteration', real_time: ms, cpu_time: ms, time_unit: 'ms', iterations: 1, ...extra });
const aggregate = (name, kind, ms) => ({ name: `${name}_${kind}`, run_name: name, run_type: 'aggregate', aggregate_name: kind, real_time: ms, cpu_time: ms, time_unit: 'ms', iterations: 5 });

test('one repetition reads the runs themselves', () => {
	const { benchmarks, skipped } = readReport({ benchmarks: [run('BM_A', 2), run('BM_B', 3, { error_occurred: true })] }, 1);
	assert.deepEqual(benchmarks.map((entry) => [entry.name, entry.realTimeMs]), [['BM_A', 2]]);
	assert.deepEqual(skipped, [{ name: 'BM_B', message: '' }]);
});

test('repetitions read the median aggregate under the benchmark name', () => {
	const json = { benchmarks: [run('BM_A', 1), run('BM_A', 9), run('BM_A', 2), aggregate('BM_A', 'mean', 4), aggregate('BM_A', 'median', 2), aggregate('BM_A', 'stddev', 3)] };
	const { benchmarks } = readReport(json, 3);
	assert.deepEqual(benchmarks.map((entry) => [entry.name, entry.realTimeMs]), [['BM_A', 2]]);
});

test('a failed benchmark is named with its message, never timed', () => {
	const { benchmarks, skipped } = readReport({ benchmarks: [run('BM_B', 0, { error_occurred: true, error_message: 'no asset definitions' })] }, 1);
	assert.deepEqual(benchmarks, []);
	assert.deepEqual(skipped, [{ name: 'BM_B', message: 'no asset definitions' }]);
});

test('the arguments carry repetitions and filter only when a target has them', () => {
	assert.deepEqual(benchArguments({ report: 'r.json', repetitions: 1 }), ['--benchmark_out=r.json', '--benchmark_out_format=json']);
	assert.deepEqual(benchArguments({ report: 'r.json', repetitions: 3, filter: '-BM_SightForest' }),
		['--benchmark_out=r.json', '--benchmark_out_format=json', '--benchmark_repetitions=3', '--benchmark_filter=-BM_SightForest']);
});

test("an exe's assets are the folder its ..\\assets names, in a snapshot and in a build tree alike", () => {
	const at = (...parts) => path.resolve(path.sep, ...parts);
	assert.equal(assetsBesideExe(at('nightly', 'sha', 'sim', 'sim-benchmarks.exe')), at('nightly', 'sha', 'assets'));
	assert.equal(assetsBesideExe(at('repo', 'build', 'libs', 'sim', 'RelWithDebInfo', 'sim-benchmarks.exe')), at('repo', 'build', 'libs', 'sim', 'assets'));
});

test("a snapshot gets the SHA's assets as copies, without planets", () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-assets-'));
	try {
		const from = path.join(root, 'checkout-assets');
		fs.mkdirSync(path.join(from, 'world'), { recursive: true });
		fs.mkdirSync(path.join(from, 'planets'), { recursive: true });
		fs.writeFileSync(path.join(from, 'world', 'Tree.xml'), '<a/>');
		fs.writeFileSync(path.join(from, 'planets', 'quickstart.wsplanet'), 'big');
		const to = path.join(root, 'sha', 'assets');
		fs.mkdirSync(to, { recursive: true });
		fs.writeFileSync(path.join(to, 'stale.xml'), 'old');
		stageBenchAssets(from, to);
		assert.deepEqual(fs.readdirSync(to), ['world']);
		assert.equal(fs.readFileSync(path.join(to, 'world', 'Tree.xml'), 'utf8'), '<a/>');
		assert.equal(fs.lstatSync(path.join(to, 'world')).isSymbolicLink(), false);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test('one errored repetition names the benchmark and keeps its median row for compare to drop', () => {
	const json = { benchmarks: [run('BM_A', 2), run('BM_A', 0, { error_occurred: true, error_message: 'repetition failed' }), run('BM_A', 2), aggregate('BM_A', 'median', 2)] };
	const { benchmarks, skipped } = readReport(json, 3);
	assert.deepEqual(skipped, [{ name: 'BM_A', message: 'repetition failed' }]);
	assert.deepEqual(benchmarks.map((entry) => entry.name), ['BM_A']);
});

test("staging into <sha>/assets leaves the <target>-benchmarks folders beside it alone, the assets target's included", () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-snap-'));
	try {
		for (const target of ['assets', 'sim']) {
			const folder = path.join(root, 'sha', `${target}-benchmarks`);
			fs.mkdirSync(folder, { recursive: true });
			fs.writeFileSync(path.join(folder, `${target}-benchmarks.exe`), 'exe');
			fs.writeFileSync(path.join(folder, '.complete'), 'x');
			assert.equal(assetsBesideExe(path.join(folder, `${target}-benchmarks.exe`)), path.join(root, 'sha', 'assets'));
		}
		const from = path.join(root, 'checkout-assets');
		fs.mkdirSync(path.join(from, 'config'), { recursive: true });
		fs.writeFileSync(path.join(from, 'config', 'a.xml'), '<a/>');
		stageBenchAssets(from, path.join(root, 'sha', 'assets'));
		stageBenchAssets(from, path.join(root, 'sha', 'assets'));
		for (const target of ['assets', 'sim']) {
			assert.deepEqual(fs.readdirSync(path.join(root, 'sha', `${target}-benchmarks`)).sort(), ['.complete', `${target}-benchmarks.exe`]);
		}
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test('a skipped benchmark is named, never timed', () => {
	const skip = { skipped: true, skip_message: 'no planet (WORLDSIM_PLANET)', real_time: 0, cpu_time: 0 };
	for (const repetitions of [1, 3]) {
		const json = { benchmarks: [run('BM_Real', 0, skip), run('BM_Real', 0, skip), run('BM_A', 2), aggregate('BM_A', 'median', 2)] };
		const { benchmarks, skipped } = readReport(json, repetitions);
		assert.deepEqual(benchmarks.map((entry) => entry.name), ['BM_A']);
		assert.deepEqual(skipped, [{ name: 'BM_Real', message: 'no planet (WORLDSIM_PLANET)' }]);
	}
});
