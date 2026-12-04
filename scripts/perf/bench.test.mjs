// node --test scripts/perf/bench.test.mjs
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { assertRoot, benchArguments, exeRefusal, findsRootByMarker, kRepoRootMarker, readReport, repoRootAbove, runBenchmarks, snapshotRoot, stageSnapshotRoot } from './bench.mjs';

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

test("the marker's name is the C++ constant's, and the checkout has a file of that name at its top", () => {
	const top = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
	assert.match(kRepoRootMarker, /^\.[\w-]+$/);
	assert.ok(fs.readFileSync(path.join(top, 'libs', 'test-support', 'test-support', 'RepoRoot.cpp'), 'utf8').includes(`kRepoRootMarker[] = "${kRepoRootMarker}"`));
	assert.ok(fs.existsSync(path.join(top, kRepoRootMarker)));
});

test('a snapshot exe is run only when the root above it is its own: unstaged or half staged, the checkout around it is refused by name', () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-own-root-'));
	try {
		// Snapshots live inside the main checkout, which has its own marker
		const checkout = path.join(root, 'checkout');
		const snapshot = path.join(checkout, 'perf-results', 'nightly', 'bench-builds', 'sha');
		const exe = path.join(snapshot, 'sim-benchmarks', 'sim-benchmarks.exe');
		fs.mkdirSync(path.dirname(exe), { recursive: true });
		fs.writeFileSync(path.join(checkout, kRepoRootMarker), '');
		fs.mkdirSync(path.join(checkout, 'assets', 'config'), { recursive: true });
		assert.equal(repoRootAbove(exe), checkout);
		let unstaged = '';
		try {
			assertRoot(exe, snapshotRoot(exe));
		} catch (error) {
			unstaged = error.message;
		}
		assert.ok(unstaged.includes(`under ${snapshot},`) && unstaged.includes(`is ${checkout}`), unstaged);

		stageSnapshotRoot(path.join(checkout, 'assets'), snapshotRoot(exe));
		assert.doesNotThrow(() => assertRoot(exe, snapshotRoot(exe)));

		// A stage that stopped after removing the marker
		fs.rmSync(path.join(snapshot, kRepoRootMarker));
		assert.throws(() => assertRoot(exe, snapshotRoot(exe)), /must read the assets under/);

		// And with no marker anywhere above
		fs.rmSync(path.join(checkout, kRepoRootMarker));
		assert.throws(() => assertRoot(exe, snapshotRoot(exe)), /missing \(no marker/);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test("runBenchmarks takes an exe for a snapshot's unless told otherwise, and refuses before it launches anything when the root above it is not the snapshot's own", async () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-refuse-'));
	try {
		const exe = path.join(root, 'sha', 'sim-benchmarks', 'no-such-benchmarks.exe');
		await assert.rejects(runBenchmarks({ exe, planet: 'none' }), /must read the assets under/);
		await assert.rejects(runBenchmarks({ exe, snapshot: true, planet: 'none' }), /must read the assets under/);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test('--exe refuses an exe outside a checkout, and an assets-reading exe built before the marker, which has no marker name in it', () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-exe-'));
	try {
		const folder = path.join(root, 'checkout', 'build', 'libs', 'sim', 'RelWithDebInfo');
		fs.mkdirSync(folder, { recursive: true });
		const older = path.join(folder, 'older-benchmarks.exe');
		const current = path.join(folder, 'sim-benchmarks.exe');
		fs.writeFileSync(older, Buffer.concat([Buffer.from([0x4d, 0x5a, 0, 1, 2]), Buffer.from('..\\assets'), Buffer.from([0, 255])]));
		fs.writeFileSync(current, Buffer.concat([Buffer.from([0x4d, 0x5a, 0, 1, 2]), Buffer.from(`no ${kRepoRootMarker} in any folder`), Buffer.from([0, 255])]));
		assert.equal(findsRootByMarker(older), false);
		assert.equal(findsRootByMarker(current), true);

		assert.match(exeRefusal(current, true), /not inside a checkout/);
		fs.writeFileSync(path.join(root, 'checkout', kRepoRootMarker), '');
		assert.equal(exeRefusal(current, true), null);
		assert.match(exeRefusal(older, true), /does not hold the name .* built before benchmarks found assets/);
		// A target that reads no assets (world, worldgen) never calls repoRoot(), and runs either way
		assert.equal(exeRefusal(older, false), null);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});
