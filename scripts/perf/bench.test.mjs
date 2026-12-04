// node --test scripts/perf/bench.test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { benchArguments, kRepoRootMarker, readReport, repoRootAbove, snapshotRoot, stageSnapshotRoot } from './bench.mjs';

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

test("an exe's root is the nearest folder above it with the marker: its checkout from a build tree, none outside one", () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-root-'));
	try {
		const checkout = path.join(root, 'checkout');
		const worktree = path.join(checkout, '.claude', 'worktrees', 'one');
		for (const folder of [checkout, worktree]) {
			fs.mkdirSync(path.join(folder, 'build', 'libs', 'sim', 'RelWithDebInfo'), { recursive: true });
			fs.writeFileSync(path.join(folder, kRepoRootMarker), '');
		}
		assert.equal(repoRootAbove(path.join(checkout, 'build', 'libs', 'sim', 'RelWithDebInfo', 'sim-benchmarks.exe')), checkout);
		assert.equal(repoRootAbove(path.join(worktree, 'build', 'libs', 'sim', 'RelWithDebInfo', 'sim-benchmarks.exe')), worktree);
		fs.mkdirSync(path.join(root, 'elsewhere'));
		assert.equal(repoRootAbove(path.join(root, 'elsewhere', 'sim-benchmarks.exe')), null);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test("a snapshot's root is the <sha> folder above each target's folder", () => {
	const at = (...parts) => path.resolve(path.sep, ...parts);
	assert.equal(snapshotRoot(at('nightly', 'sha', 'sim-benchmarks', 'sim-benchmarks.exe')), at('nightly', 'sha'));
	assert.equal(snapshotRoot(at('nightly', 'sha', 'assets-benchmarks', 'assets-benchmarks.exe')), at('nightly', 'sha'));
});

test("a snapshot gets the SHA's assets as copies, without planets, and the marker that makes it the exes' root", () => {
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
		stageSnapshotRoot(from, path.join(root, 'sha'));
		assert.deepEqual(fs.readdirSync(to), ['world']);
		assert.equal(fs.readFileSync(path.join(to, 'world', 'Tree.xml'), 'utf8'), '<a/>');
		assert.equal(fs.lstatSync(path.join(to, 'world')).isSymbolicLink(), false);
		assert.equal(repoRootAbove(path.join(root, 'sha', 'sim-benchmarks', 'sim-benchmarks.exe')), path.join(root, 'sha'));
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

test("staging a snapshot's root leaves the <target>-benchmarks folders in it alone, the assets target's included", () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-snap-'));
	try {
		for (const target of ['assets', 'sim']) {
			const folder = path.join(root, 'sha', `${target}-benchmarks`);
			fs.mkdirSync(folder, { recursive: true });
			fs.writeFileSync(path.join(folder, `${target}-benchmarks.exe`), 'exe');
			fs.writeFileSync(path.join(folder, '.complete'), 'x');
			assert.equal(snapshotRoot(path.join(folder, `${target}-benchmarks.exe`)), path.join(root, 'sha'));
		}
		const from = path.join(root, 'checkout-assets');
		fs.mkdirSync(path.join(from, 'config'), { recursive: true });
		fs.writeFileSync(path.join(from, 'config', 'a.xml'), '<a/>');
		stageSnapshotRoot(from, path.join(root, 'sha'));
		stageSnapshotRoot(from, path.join(root, 'sha'));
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
