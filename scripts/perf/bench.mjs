// One run of a Google Benchmark executable (a library's *-benchmarks target), with the rest of the
// machine watched the way a capture watches it. These time chunk and planet generation directly,
// which the frame capture sees only as scroll spikes. CPU-only: no game, no GPU hold.

import { spawn } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { startLoadSampler, startProcessWatch, voidReasons } from './capture.mjs';

const kToMs = { ns: 1e-6, us: 1e-3, ms: 1, s: 1e3 };
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// The executable's arguments: where it writes its report, how often it repeats, and which cases run
export function benchArguments({ report, repetitions, filter }) {
	const args = [`--benchmark_out=${report}`, '--benchmark_out_format=json'];
	if (repetitions > 1) args.push(`--benchmark_repetitions=${repetitions}`);
	if (filter) args.push(`--benchmark_filter=${filter}`);
	return args;
}

// The file that marks the top of a checkout. A benchmark reads <root>/assets, <root> being the nearest
// folder above its exe that holds the marker: for an exe in a build tree, the checkout it was built in.
// The name is the C++ constant's, read from where it is defined, so the script and the executables cannot disagree.
const kRepoRootSource = fileURLToPath(new URL('../../libs/test-support/test-support/RepoRoot.cpp', import.meta.url));
export const kRepoRootMarker = (() => {
	const found = /\bkRepoRootMarker\[\]\s*=\s*"([^"]+)"/.exec(fs.readFileSync(kRepoRootSource, 'utf8'));
	if (!found) throw new Error(`no kRepoRootMarker in ${kRepoRootSource}`);
	return found[1];
})();

// Whether the exe finds its root by the marker. The marker's name is an array with external linkage in
// RepoRoot.cpp, so it is whole, as plain bytes, in every executable that calls test_support::repoRoot();
// one without it was built before that and reads ..\assets from its working directory instead.
export const findsRootByMarker = (exe) => fs.readFileSync(exe).includes(Buffer.from(kRepoRootMarker, 'latin1'));

// Why a session's own exe is not run where it stands, or null when it can be. readsAssets: its
// benchmarks read assets/. Without the second refusal an older exe of such a target would run, load a
// folder that is not there, and report times for it. Which checkout the exe stands in is not checked:
// it reads that checkout's assets/, so one checkout's script can time another worktree's build.
export function exeRefusal(exe, readsAssets) {
	if (repoRootAbove(exe) === null) return `${exe} is not inside a checkout (no ${kRepoRootMarker} in any folder above it), so it has no assets/ to read`;
	if (readsAssets && !findsRootByMarker(exe)) {
		return `${exe} does not hold the name ${kRepoRootMarker}, so it was built before benchmarks found assets/ by it and would time loading a folder that is not there: rebuild it from a commit that has libs/test-support. `
			+ `If it was built from one, its toolchain has not kept kRepoRootMarker (RepoRoot.cpp) whole in the file, and findsRootByMarker (scripts/perf/bench.mjs) is what to fix`;
	}
	return null;
}

// The nearest folder above the exe that holds the marker, or null when none does
export function repoRootAbove(exe) {
	let folder = path.dirname(path.resolve(exe));
	for (;;) {
		if (fs.existsSync(path.join(folder, kRepoRootMarker))) return folder;
		const parent = path.dirname(folder);
		if (parent === folder) return null;
		folder = parent;
	}
}

// A bench snapshot keeps the exe in <sha>/<target>-benchmarks/, so <sha>/ is its root.
export const snapshotRoot = (exe) => path.dirname(path.dirname(path.resolve(exe)));

// Throws unless the root the exe will find is `root`. Snapshots sit inside the main checkout
// (perf-results/nightly/bench-builds/), which has a marker of its own: a snapshot without its marker,
// never staged or caught halfway through staging, would not fail, it would time the main checkout's
// live assets/ under the SHA's name.
export function assertRoot(exe, root) {
	const found = repoRootAbove(exe);
	if (found !== path.resolve(root)) {
		throw new Error(`${exe} must read the assets under ${path.resolve(root)}, but the root above it is ${found ?? 'missing (no marker in any folder above it)'}`);
	}
}

// Make a folder a snapshot's root: the SHA's assets/ copied to <root>/assets (never linked into a build
// directory the batch may delete; planets left out, since the planet comes from WORLDSIM_PLANET), then
// the marker, which is written last and so also says the copy finished. An exe built before the marker
// existed reads ..\assets from the directory it runs in, its own, which is the same folder.
export function stageSnapshotRoot(assets, root) {
	const to = path.join(root, 'assets');
	fs.rmSync(path.join(root, kRepoRootMarker), { force: true });
	fs.rmSync(to, { recursive: true, force: true });
	fs.cpSync(assets, to, { recursive: true, filter: (source) => path.relative(assets, source).split(path.sep)[0] !== 'planets' });
	fs.writeFileSync(path.join(root, kRepoRootMarker), '');
}

// The timed benchmarks and the skipped ones of a Google Benchmark JSON report. With repetitions
// above 1 the time is the median aggregate; with 1 it is the run itself. A benchmark that skipped
// itself (no planet to read) or failed is listed in skipped, with its message, and never enters
// benchmarks as a time.
export function readReport(json, repetitions) {
	const aggregated = repetitions > 1;
	const nameOf = (entry) => entry.run_name ?? entry.name;
	const skipped = [...new Map(json.benchmarks.filter((entry) => entry.skipped || entry.error_occurred)
		.map((entry) => [nameOf(entry), { name: nameOf(entry), message: entry.skip_message ?? entry.error_message ?? '' }])).values()];
	const benchmarks = json.benchmarks
		.filter((entry) => !entry.skipped && !entry.error_occurred
			&& (aggregated ? entry.run_type === 'aggregate' && entry.aggregate_name === 'median' : entry.run_type !== 'aggregate'))
		.map((entry) => ({
			name: nameOf(entry),
			realTimeMs: entry.real_time * kToMs[entry.time_unit],
			cpuTimeMs: entry.cpu_time * kToMs[entry.time_unit],
			iterations: entry.iterations,
		}));
	return { benchmarks, skipped };
}

// Answers { executable, when, void, voidReasons, benchmarks: [{ name, realTimeMs, cpuTimeMs, iterations }], skipped, samples }.
// realTimeMs is the one compared: the planet pipeline benchmark works on another thread.
// snapshot: the exe is a bench snapshot's and must read that snapshot's assets/; it is not run unless the root above
// it is the snapshot's own (assertRoot). That is the default, so a caller has to say an exe is not one: false is for an
// exe a session built, which reads the checkout it stands in and which exeRefusal has answered for.
// planet is the .wsplanet the planet-reading benchmarks load (WORLDSIM_PLANET), set for every target.
// repetitions: a target whose benchmarks are one cold iteration each needs several, or a run has no noise to judge by.
// stopAt: a Date; a run still going then is killed and throws, so the night counts it missing.
export async function runBenchmarks({ exe, snapshot = true, planet, repetitions = 1, filter, stopAt, log = console.log }) {
	if (snapshot) assertRoot(exe, snapshotRoot(exe));
	const report = path.join(os.tmpdir(), `bench-${process.pid}-${Date.now()}.json`);
	const args = benchArguments({ report, repetitions, filter });
	const child = spawn(exe, args, { cwd: path.dirname(exe), stdio: 'ignore', env: { ...process.env, WORLDSIM_PLANET: planet } });
	const exited = new Promise((resolve, reject) => {
		child.on('error', reject);
		child.on('exit', resolve);
	});
	let expired = false;
	let deadlineTimer = null;
	// After the spawn: typeperf resolves its process counters once, when it starts
	const image = path.basename(exe).replace(/\.exe$/i, '');
	const sampler = startLoadSampler(child.pid, image);
	const processWatch = startProcessWatch(image);
	const samples = [];
	let running = true;
	exited.then(() => { running = false; }, () => { running = false; });
	try {
		if (stopAt) deadlineTimer = setTimeout(() => { expired = true; child.kill(); }, Math.max(0, stopAt.getTime() - Date.now()));
		while (running) {
			await sleep(2000);
			samples.push({ pstate: null, ...sampler.read() });
		}
		const code = await exited;
		if (expired) throw new Error(`${image} was still running at the deadline`);
		if (code !== 0) throw new Error(`${image} exited with ${code}`);
	} finally {
		clearTimeout(deadlineTimer);
		sampler.stop();
		processWatch.stop();
		if (running) child.kill();
	}

	const json = JSON.parse(fs.readFileSync(report, 'utf8'));
	fs.rmSync(report, { force: true });
	const { benchmarks, skipped } = readReport(json, repetitions);
	for (const entry of skipped) log(`${entry.name.padEnd(48)} skipped: ${entry.message}`);
	for (const entry of benchmarks) log(`${entry.name.padEnd(48)} ${entry.realTimeMs.toPrecision(4)} ms`);

	const reasons = voidReasons([{ samples, ...processWatch.take() }], { gpu: false });
	return { executable: image, when: new Date().toISOString(), void: reasons.length > 0, voidReasons: reasons, filter: filter ?? null, repetitions, benchmarks, skipped, samples };
}
