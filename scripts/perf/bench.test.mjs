// node --test scripts/perf/bench.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { benchArguments, exeRefusal, findsRootByMarker, isSnapshotExe, kRepoRootMarker, kSnapshotsFolder, readReport, repoRootAbove, runBenchmarks, snapshotRefusal, snapshotRoot, stageSnapshotRoot } from './bench.mjs';

const run = (name, ms, extra = {}) => ({ name, run_name: name, run_type: 'iteration', real_time: ms, cpu_time: ms, time_unit: 'ms', iterations: 1, ...extra });
const aggregate = (name, kind, ms) => ({ name: `${name}_${kind}`, run_name: name, run_type: 'aggregate', aggregate_name: kind, real_time: ms, cpu_time: ms, time_unit: 'ms', iterations: 5 });

test('one repetition reads the runs themselves', () => {
	const { benchmarks, skipped, errors } = readReport({ benchmarks: [run('BM_A', 2), run('BM_B', 3, { error_occurred: true })] }, 1);
	assert.deepEqual(benchmarks.map((entry) => [entry.name, entry.realTimeMs]), [['BM_A', 2]]);
	assert.deepEqual(skipped, []);
	assert.deepEqual(errors, [{ name: 'BM_B', message: '' }]);
});

test('repetitions read the median aggregate under the benchmark name', () => {
	const json = { benchmarks: [run('BM_A', 1), run('BM_A', 9), run('BM_A', 2), aggregate('BM_A', 'mean', 4), aggregate('BM_A', 'median', 2), aggregate('BM_A', 'stddev', 3)] };
	const { benchmarks } = readReport(json, 3);
	assert.deepEqual(benchmarks.map((entry) => [entry.name, entry.realTimeMs]), [['BM_A', 2]]);
});

test('a failed benchmark is an error with its message, neither a skip nor a time', () => {
	const { benchmarks, skipped, errors } = readReport({ benchmarks: [run('BM_B', 0, { error_occurred: true, error_message: 'no asset definitions' })] }, 1);
	assert.deepEqual(benchmarks, []);
	assert.deepEqual(skipped, []);
	assert.deepEqual(errors, [{ name: 'BM_B', message: 'no asset definitions' }]);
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
	const { benchmarks, errors } = readReport(json, 3);
	assert.deepEqual(errors, [{ name: 'BM_A', message: 'repetition failed' }]);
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
		const { benchmarks, skipped, errors } = readReport(json, repetitions);
		assert.deepEqual(errors, []);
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

test("an exe is a snapshot's by where it sits, under the snapshots folder, and nowhere else", () => {
	const at = (...parts) => path.resolve(path.sep, ...parts);
	assert.equal(isSnapshotExe(at('repo', 'perf-results', 'nightly', kSnapshotsFolder, 'sha', 'sim-benchmarks', 'sim-benchmarks.exe')), true);
	assert.equal(isSnapshotExe(at('repo', 'build', 'libs', 'sim', 'RelWithDebInfo', 'sim-benchmarks.exe')), false);
	assert.equal(isSnapshotExe(at('repo', kSnapshotsFolder, 'sim-benchmarks.exe')), false);
});

test("a snapshot's exe is launched only when the root above it is its own: unstaged or half staged, the checkout around it is refused by name", () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-own-root-'));
	try {
		// Snapshots live inside the main checkout, which has its own marker
		const checkout = path.join(root, 'checkout');
		const snapshot = path.join(checkout, 'perf-results', 'nightly', kSnapshotsFolder, 'sha');
		const exe = path.join(snapshot, 'sim-benchmarks', 'sim-benchmarks.exe');
		fs.mkdirSync(path.dirname(exe), { recursive: true });
		fs.writeFileSync(path.join(checkout, kRepoRootMarker), '');
		fs.mkdirSync(path.join(checkout, 'assets', 'config'), { recursive: true });
		assert.equal(repoRootAbove(exe), checkout);
		const unstaged = snapshotRefusal(exe);
		assert.ok(unstaged.includes(`under ${snapshot},`) && unstaged.includes(`is ${checkout}:`), unstaged);

		stageSnapshotRoot(path.join(checkout, 'assets'), snapshotRoot(exe));
		assert.equal(snapshotRefusal(exe), null);

		// A stage that stopped after removing the marker
		fs.rmSync(path.join(snapshot, kRepoRootMarker));
		assert.match(snapshotRefusal(exe), /must read the assets under/);

		// And with no marker anywhere above
		fs.rmSync(path.join(checkout, kRepoRootMarker));
		assert.match(snapshotRefusal(exe), /missing \(no marker/);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test("an exe in an unstaged snapshot folder is refused before any launch, by --exe's refusal and by runBenchmarks alike", async () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-refuse-'));
	try {
		const checkout = path.join(root, 'checkout');
		const exe = path.join(checkout, 'perf-results', 'nightly', kSnapshotsFolder, 'sha', 'sim-benchmarks', 'sim-benchmarks.exe');
		fs.mkdirSync(path.dirname(exe), { recursive: true });
		fs.writeFileSync(path.join(checkout, kRepoRootMarker), '');
		// A current exe, which holds the marker's name: the checkout's marker above it and its own bytes both pass
		fs.writeFileSync(exe, Buffer.from(`MZ no ${kRepoRootMarker} in any folder`));
		assert.equal(findsRootByMarker(exe), true);
		assert.match(exeRefusal(exe, true), /is a snapshot's and must read the assets under/);
		assert.match(exeRefusal(exe, false), /is a snapshot's and must read the assets under/);
		await assert.rejects(runBenchmarks({ exe, planet: 'none' }), /is a snapshot's and must read the assets under/);

		// Staged, --exe has nothing against it
		fs.mkdirSync(path.join(checkout, 'assets', 'config'), { recursive: true });
		stageSnapshotRoot(path.join(checkout, 'assets'), snapshotRoot(exe));
		assert.equal(exeRefusal(exe, true), null);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

test('an exe in a build tree is held to no root: runBenchmarks gets as far as launching it', async () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-build-tree-'));
	try {
		const checkout = path.join(root, 'checkout');
		const exe = path.join(checkout, 'build', 'libs', 'sim', 'RelWithDebInfo', 'no-such-benchmarks.exe');
		fs.mkdirSync(path.dirname(exe), { recursive: true });
		fs.writeFileSync(path.join(checkout, kRepoRootMarker), '');
		assert.equal(snapshotRefusal(exe), null);
		// Nothing refuses it for its root; what stops it is that there is no such file to launch
		await assert.rejects(runBenchmarks({ exe, planet: 'none' }), (error) => /does not exist/.test(error.message) && !/must read the assets under/.test(error.message));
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

// Loaded into perf.mjs with --import: a *-benchmarks exe is not launched, its report is BENCH_TEST_ROWS
const kFakeBenchmarkExe = `
import childProcess from 'node:child_process';
import { EventEmitter } from 'node:events';
import fs from 'node:fs';
import { syncBuiltinESMExports } from 'node:module';
const spawn = childProcess.spawn;
childProcess.spawn = (command, args, options) => {
	if (!/-benchmarks(\\.exe)?$/.test(command)) return spawn(command, args, options);
	const report = args.find((arg) => arg.startsWith('--benchmark_out=')).slice('--benchmark_out='.length);
	fs.writeFileSync(report, JSON.stringify({ benchmarks: JSON.parse(process.env.BENCH_TEST_ROWS) }));
	const child = Object.assign(new EventEmitter(), { kill() {} });
	setImmediate(() => child.emit('exit', 0));
	return child;
};
syncBuiltinESMExports();
`;

test('bench exits 1 and names an errored benchmark after writing its results, and 0 without one', () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-exit-'));
	try {
		const preload = path.join(root, 'fake.mjs');
		fs.writeFileSync(preload, kFakeBenchmarkExe);
		fs.writeFileSync(path.join(root, kRepoRootMarker), '');
		// The world target reads no assets, so its exe needs no marker name in it
		const exe = path.join(root, 'world-benchmarks.exe');
		fs.writeFileSync(exe, '');
		const out = path.join(root, 'out.json');
		const script = fileURLToPath(new URL('../perf.mjs', import.meta.url));
		const bench = (rows) => spawnSync(process.execPath, ['--import', pathToFileURL(preload).href, script, 'bench', '--exe', exe, '--out', out],
			{ encoding: 'utf8', env: { ...process.env, BENCH_TEST_ROWS: JSON.stringify(rows) } });

		const failed = bench([run('BM_A', 2), run('BM_Seam', 0, { error_occurred: true, error_message: 'route differs' })]);
		assert.equal(failed.status, 1, failed.stderr);
		assert.match(failed.stderr, /benchmarks errored: BM_Seam/);
		assert.deepEqual(JSON.parse(failed.stdout).errors, [{ name: 'BM_Seam', message: 'route differs' }]);
		assert.deepEqual(JSON.parse(fs.readFileSync(out, 'utf8')).benchmarks.map((entry) => entry.name), ['BM_A']);

		const clean = bench([run('BM_A', 2)]);
		assert.equal(clean.status, 0, clean.stderr);
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});

// A throwaway repo holding the scripts, so perf.mjs takes it for the main checkout, with the SHA's
// snapshot already made, so nothing is built
test('bench --refs exits 1 and names a benchmark that errored in a take, taken now or read back', () => {
	const root = fs.mkdtempSync(path.join(os.tmpdir(), 'bench-refs-'));
	try {
		const top = fileURLToPath(new URL('../..', import.meta.url));
		const repo = path.join(root, 'repo');
		for (const file of ['scripts/perf.mjs', 'scripts/perf', 'scripts/machine-load.mjs', 'libs/test-support/test-support/RepoRoot.cpp']) {
			fs.cpSync(path.join(top, file), path.join(repo, file), { recursive: true });
		}
		const git = (...args) => {
			const done = spawnSync('git', ['-C', repo, '-c', 'user.name=bench', '-c', 'user.email=bench@example.invalid', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' });
			assert.equal(done.status, 0, done.stderr);
			return done.stdout.trim();
		};
		git('init', '--quiet', '--initial-branch=main');
		git('add', '.');
		git('commit', '--quiet', '-m', 'scripts');
		git('remote', 'add', 'origin', repo);
		git('fetch', '--quiet', 'origin');
		git('worktree', 'add', '--quiet', '--detach', path.join('.claude', 'worktrees', 'perf-nightly'), 'main');

		const snapshot = path.join(repo, 'perf-results', 'nightly', kSnapshotsFolder, git('rev-parse', 'main'));
		fs.mkdirSync(path.join(snapshot, 'world-benchmarks'), { recursive: true });
		fs.writeFileSync(path.join(snapshot, 'world-benchmarks', '.complete'), '');
		fs.writeFileSync(path.join(snapshot, kRepoRootMarker), '');
		// runBenchmarks wants the file there; the preload stands in for launching it
		fs.writeFileSync(path.join(snapshot, 'world-benchmarks', `world-benchmarks${process.platform === 'win32' ? '.exe' : ''}`), '');
		const preload = path.join(root, 'fake.mjs');
		fs.writeFileSync(preload, kFakeBenchmarkExe);

		const rows = [run('BM_A', 2), run('BM_Seam', 0, { error_occurred: true, error_message: 'route differs' })];
		const bench = () => spawnSync(process.execPath, ['--import', pathToFileURL(preload).href, path.join(repo, 'scripts', 'perf.mjs'),
			'bench', '--refs', 'main', '--targets', 'world', '--runs', '1', '--no-idle-gate', '--night', path.join(root, 'night')],
		{ encoding: 'utf8', env: { ...process.env, BENCH_TEST_ROWS: JSON.stringify(rows) } });

		for (const reused of [undefined, true]) {
			const failed = bench();
			assert.equal(failed.status, 1, failed.stderr);
			assert.match(failed.stderr, /benchmarks errored: BM_Seam/);
			const output = JSON.parse(failed.stdout);
			assert.equal(output.taken[0].reused, reused);
			assert.deepEqual(output.errors, [{ name: 'BM_Seam', message: 'route differs' }]);
		}
	} finally {
		fs.rmSync(root, { recursive: true, force: true });
	}
});
