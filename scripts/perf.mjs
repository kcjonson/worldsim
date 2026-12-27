// Perf tooling: the capture a session runs on its own change, and the steps of the nightly batch.
// docs/testing/README.md ("Performance") is the rule; docs/testing/nightly-perf-batch.md the batch.
//
//   capture   --port 8081 [--view river|river-cover|coast|desert|town | --x 26 --y 4] [--zooms 3,1.5] [--no-scroll]
//             [--pan] [--no-gpu-hold] [--no-reveal] [--out file]      against a world-sim you started with --no-settings,
//             in the game scene, with player visibility revealed unless --no-reveal (which times the cover);
//             river-cover is the river with the cover drawn, at zooms 3, 1.5 and 0.75, no scroll;
//             town is a scripted 60 walled buildings, built about 110 m from the landing by
//             /api/dev/test-base, with colonists, at zooms 0.25, 1, 3 and 8, no scroll; measure and
//             compare --night run it only when --views names it;
//             --pan adds a pan at full speed at each of the pan's zooms, counting the ground not made yet
//   budget    --game <folder of world-sim.exe> --bench <sim-benchmarks.exe> [--runs 2] [--port 8097] [--out file]
//             the table of docs/technical/world-coordinates.md 13.1: launches the game four times a run (loading, memory
//             and the pan over new ground; the pan over explored ground; the pan over the colony; the views), then
//             times a route from asking to the first step
//             --layer 1|2|3 runs one of the pans alone, in one launch a run and without --bench: 1 new ground,
//             2 ground explored earlier and out of sight, 3 the colony in sight and at work (perf/layers.mjs)
//   compare   --base a.json[,b.json] --tip c.json[,d.json] [--md file]
//             --night <dir> --base <sha> --tip <sha> [--views river,coast|none] [--bench world,assets,worldgen,sim]
//             [--runs 2]   (a night's views, targets and runs are what measure and bench were given;
//             fewer captures or runs than that is inconclusive; river-cover is "unjudged" when only
//             one of base and tip has the cover, and an unjudged cell never fails or reverts a night)
//   idle-wait [--until 06:00] [--interval-seconds 300] [--max-minutes n]
//   range                                       the perf-relevant merges since the last tested SHA
//   measure   --refs <base>,<tip> [--views river,river-cover,coast,desert] [--runs 2] [--stop-at 07:00] [--night <dir>]
//             --plan [--views ...] [--runs 2]     print the captures and launches a night would take, run nothing
//   bench     --refs <base>,<tip> --targets world,assets,worldgen,sim [--runs 2] [--stop-at 07:00] [--night <dir>]
//             --exe <a *-benchmarks executable> [--filter <benchmark_filter>] [--out file]      one run of one you
//             built (a target's repetitions, from kBenchTargets, apply, and --filter picks cases;
//             every run gets the shared planet in WORLDSIM_PLANET, and the exe reads the assets/
//             of the checkout it stands in, this one or another worktree's; refused for an exe with no
//             checkout above it, for an assets or sim exe that does not hold the root marker's name,
//             which is one built before benchmarks found assets/ by the marker, and for an exe in a
//             bench snapshot folder whose snapshot is not staged)
//   state     [--set-tested <sha>] [--open-regression '<json>'] [--close-regression <pr>]
//   setup                                       the batch's worktree and its first state
//
// Progress goes to stderr; stdout is one JSON document. idle-wait, measure and bench run for a long time.

import { execFileSync, spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { readMachineLoad } from './machine-load.mjs';
import { capture, kDefaultZooms } from './perf/capture.mjs';
import { budgetTable, memoryReading, startMemoryWatch, unusableReasons } from './perf/budget.mjs';
import { atWork, colonyLines, exploredLines, explore, kLayers, newGroundLines, settleTown, turnLines } from './perf/layers.mjs';
import { exeRefusal, kRepoRootMarker, kSnapshotsFolder, runBenchmarks, snapshotRoot, stageSnapshotRoot } from './perf/bench.mjs';
import { topScene, waitForGame, withTimeout } from './perf/game.mjs';
import { placeIn } from './perf/places.mjs';
import { bakeArgs, bakedPlanetPath, maxGridSubdivisionIn, planetChoice, removeBake, stagePlanet } from './perf/planet.mjs';
import { baseUnjudged, benchToMarkdown, compareBenchRuns, compareRuns, coverUnjudged, isNightFile, nightFileName, normalizeCapture, toMarkdown, unjudgedToMarkdown, worstVerdict } from './perf/compare.mjs';

// A view is a place plus capture options. `river-cover` is the river with the player visibility cover
// drawn (reveal off), so the cover's cost reads in its own cell and the river's stays comparable with
// history. Idle zooms only: the scroll scenarios walk off into black ground and mostly time chunk
// generation, which the river cell already does, and the cover's fills cost the same at any zoom.
// The places are in perf/places.mjs, on the n=4096 Quick Start planet: coast is the south shore of a lake north of the
// landing (its east scroll runs onto land, its north one over the lake), desert a grass and sand edge about 1.2 degrees
// north, town ground clear of the landing river. A SHA that opens an n=2048 bake (nightly-perf-batch.md, R4) stands at the
// same numbers in a different world.
const kViews = {
	river: { place: 'river' },
	'river-cover': { place: 'river', reveal: false, zooms: [3, 1.5, 0.75], scroll: false },
	coast: { place: 'coast' },
	desert: { place: 'desert' },
	town: { place: 'town', zooms: [0.25, 1, 3, 8], scroll: false, testBase: { buildings: 60 }, optIn: true },
};
const kNightlyViews = Object.keys(kViews).filter((view) => !kViews[view].optIn);
// What capture takes for a view, standing where the game on `port` has it
async function viewCapture(port, view) {
	const { place, optIn, ...own } = kViews[view];
	return { ...own, ...(await placeIn(port, place)) };
}
const kPerfPaths = [/^libs\/(world-view|world|sim|assets)\//, /^apps\/world-sim\//, /^assets\//];
const kNeverPerf = [/\.test\.cpp$/, /\.bench\.cpp$/, /\.md$/];
// Each library's Google Benchmark executable (<name>-benchmarks): the source it times (paths) and how
// many times the runner repeats it (repetitions; the median is the time). `world` samples chunks
// through worldgen's data, so a worldgen change reaches it too. `sim` links geometry, world and
// assets and loads the planet for its landing benches; its benchmarks are one cold iteration each,
// so it repeats where the others, which average many iterations themselves, run once.
const kBenchTargets = {
	world: { paths: [/^libs\/(world|worldgen)\//], repetitions: 1 },
	assets: { paths: [/^libs\/assets\//, /^assets\//], repetitions: 1 },
	worldgen: { paths: [/^libs\/worldgen\//], repetitions: 1 },
	'world-view': { paths: [/^libs\/(world-view|world|assets)\//, /^assets\//], repetitions: 1 },
	sim: { paths: [/^libs\/(sim|geometry|world|worldgen|assets)\//, /^assets\//], repetitions: 3, readsPlanet: true },
};
const kIdleChecksNeeded = 2;
const kBatchPort = 8097;
// A launch has this long to reach the game scene, and the capture after it this long. Closing the game
// is bounded on its own (the exit control's answer, then ten seconds). A capture's scenarios each have
// their own stall timeout (capture.mjs).
const kLaunchTimeoutMs = 180000;
const kTakeTimeoutMs = 20 * 60000;
const kSplashSettleMs = 3000;
// After loading, the chunks round the view go on being made for a while
const kGameSettleMs = 10000;
const kWindows = process.platform === 'win32';

const here = path.dirname(fileURLToPath(import.meta.url));
const git = (cwd, ...args) => execFileSync('git', args, { cwd, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
const mainRoot = path.dirname(git(here, 'rev-parse', '--path-format=absolute', '--git-common-dir'));
const nightlyDir = path.join(mainRoot, 'perf-results', 'nightly');
const buildTree = path.join(mainRoot, '.claude', 'worktrees', 'perf-nightly');
const statePath = path.join(nightlyDir, 'state.json');
const kSharedPlanet = path.join(mainRoot, 'planets', 'quickstart.wsplanet');
const bakedPlanetsDir = path.join(nightlyDir, 'planets');

const progress = (text) => console.error(`[${new Date().toTimeString().slice(0, 8)}] ${text}`);
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const emit = (value) => console.log(JSON.stringify(value, null, 2));

// GitHub's SSH endpoint times out now and then, and one bad minute shouldn't cost the night
async function fetchOrigin(cwd, ...refs) {
	for (let attempt = 1; ; attempt++) {
		try {
			git(cwd, 'fetch', '--quiet', 'origin', ...refs);
			return;
		} catch (error) {
			if (attempt === 3) throw error;
			progress(`git fetch failed, trying again (${attempt} of 3)`);
			await sleep(20000);
		}
	}
}

function fail(message) {
	console.error(message);
	process.exit(2);
}

function parseArgs(argv) {
	const options = {};
	for (let i = 0; i < argv.length; i++) {
		if (!argv[i].startsWith('--')) fail(`unexpected argument: ${argv[i]}`);
		const next = argv[i + 1];
		if (next === undefined || next.startsWith('--')) {
			options[argv[i].slice(2)] = true;
		} else {
			options[argv[i].slice(2)] = next;
			i++;
		}
	}
	return options;
}

// The next time the local clock reads HH:MM
function nextTime(text) {
	const match = /^(\d{1,2}):(\d{2})$/.exec(text);
	if (!match) fail(`not a time: ${text} (want HH:MM)`);
	const when = new Date();
	when.setHours(Number(match[1]), Number(match[2]), 0, 0);
	if (when <= new Date()) when.setDate(when.getDate() + 1);
	return when;
}

function readState() {
	return fs.existsSync(statePath) ? JSON.parse(fs.readFileSync(statePath, 'utf8')) : { lastTested: null, openRegressions: [] };
}

function writeState(state) {
	fs.mkdirSync(nightlyDir, { recursive: true });
	fs.writeFileSync(statePath, `${JSON.stringify(state, null, 2)}\n`);
}

function nightDir(options) {
	const now = new Date();
	const date = `${now.getFullYear()}-${String(now.getMonth() + 1).padStart(2, '0')}-${String(now.getDate()).padStart(2, '0')}`;
	const dir = options.night ? path.resolve(options.night) : path.join(nightlyDir, date);
	fs.mkdirSync(path.join(dir, 'captures'), { recursive: true });
	return dir;
}

function requireBuildTree() {
	if (!fs.existsSync(buildTree)) fail(`no batch worktree at ${buildTree}; run: node scripts/perf.mjs setup`);
}

// --- idle-wait ---

async function idleWait({ until, intervalSeconds = 300 }) {
	const checks = [];
	let streak = 0;
	for (;;) {
		const load = await readMachineLoad({ seconds: 5 });
		checks.push({ at: new Date().toISOString(), ...load });
		streak = load.verdict === 'idle' ? streak + 1 : 0;
		progress(`machine ${load.verdict}: cpu ${load.cpuPct}% gpu ${load.gpuPct ?? '?'}% ${load.processes.join(',')} (${streak} of ${kIdleChecksNeeded})`);
		if (streak >= kIdleChecksNeeded) return { idle: true, checks };
		if (Date.now() + intervalSeconds * 1000 > until.getTime()) return { idle: false, checks };
		await sleep(intervalSeconds * 1000);
	}
}

function waitOptions(options, untilDefault) {
	const until = options['max-minutes']
		? new Date(Date.now() + Number(options['max-minutes']) * 60000)
		: nextTime(typeof options.until === 'string' ? options.until : untilDefault);
	return { until, intervalSeconds: options['interval-seconds'] ? Number(options['interval-seconds']) : 300 };
}

// --- range ---

// The PR's text, which alone says whether a merge is a ground boundary: a range that couldn't read it
// is no range at all
async function prView(pr) {
	for (let attempt = 1; ; attempt++) {
		try {
			return JSON.parse(execFileSync('gh', ['pr', 'view', String(pr), '--json', 'title,url,body'], { cwd: buildTree, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], timeout: 60000 }));
		} catch (error) {
			if (attempt === 3) fail(`range: gh pr view ${pr} failed ${attempt} times, so PR #${pr}'s Perf: line is unread: ${String(error.stderr || error.message).trim()}`);
			await sleep(10000);
		}
	}
}

async function mergeInfo(sha) {
	const subject = git(buildTree, 'log', '-1', '--format=%s', sha);
	const prMatch = /Merge pull request #(\d+)/.exec(subject) ?? /\(#(\d+)\)$/.exec(subject);
	const pr = prMatch ? Number(prMatch[1]) : null;
	const files = git(buildTree, 'diff', '--name-only', `${sha}^1`, sha).split('\n').filter(Boolean);
	const perfFiles = files.filter((file) => kPerfPaths.some((pattern) => pattern.test(file)) && !kNeverPerf.some((pattern) => pattern.test(file)));
	const salalBump = /^[+-]\s*GIT_TAG/m.test(git(buildTree, 'diff', `${sha}^1`, sha, '--', 'CMakeLists.txt'));
	const timed = files.filter((file) => !kNeverPerf.some((pattern) => pattern.test(file)));
	const bench = Object.keys(kBenchTargets).filter((target) => salalBump || timed.some((file) => kBenchTargets[target].paths.some((pattern) => pattern.test(file))));
	// A benchmark that itself changed measures something else on each side
	const benchRewritten = Object.keys(kBenchTargets).filter((target) => files.some((file) => file.startsWith(`libs/${target}/`) && file.endsWith('.bench.cpp')));

	let title = subject;
	let url = null;
	let perfLine = null;
	if (pr !== null) {
		const view = await prView(pr);
		title = view.title;
		url = view.url;
		perfLine = /^\s*Perf:\s*(.+)$/mi.exec(view.body ?? '')?.[1].trim() ?? null;
	}

	const saysPerf = perfLine !== null && !/^none\b/i.test(perfLine);
	const why = [];
	if (perfFiles.length > 0) why.push(`touches ${perfFiles.length} perf-relevant file${perfFiles.length === 1 ? '' : 's'}`);
	if (salalBump) why.push('changes the salal GIT_TAG');
	if (saysPerf) why.push('its Perf: line names a cost');
	return { sha, pr, title, url, perfLine, salalBump, perfFiles: perfFiles.slice(0, 20), relevant: why.length > 0, why: why.join('; '), bench, benchRewritten };
}

async function range() {
	requireBuildTree();
	const state = readState();
	if (!state.lastTested) fail('no lastTested in state; run: node scripts/perf.mjs setup');
	await fetchOrigin(buildTree, 'main');
	const tip = git(buildTree, 'rev-parse', 'origin/main');
	const shas = git(buildTree, 'rev-list', '--first-parent', '--reverse', `${state.lastTested}..${tip}`).split('\n').filter(Boolean);
	const merges = [];
	for (const sha of shas) merges.push(await mergeInfo(sha));
	const benchRewritten = [...new Set(merges.flatMap((merge) => merge.benchRewritten))];
	return {
		base: state.lastTested, tip, merges,
		relevant: merges.filter((merge) => merge.relevant).map((merge) => merge.sha),
		benchTargets: [...new Set(merges.flatMap((merge) => merge.bench))].filter((target) => !benchRewritten.includes(target)),
		benchRewritten,
		openRegressions: state.openRegressions,
	};
}

// --- measure ---

class DeadlineError extends Error {}

// Runs a command to its end or to the deadline, whichever is first. At the deadline the whole
// process tree goes: killing cmake alone leaves ninja and the compilers holding the machine.
function runUntil(deadline, command, args, { cwd, log }) {
	return new Promise((resolve, reject) => {
		const child = spawn(command, args, { cwd, stdio: ['ignore', log, log], detached: !kWindows });
		const timer = setTimeout(() => {
			try {
				if (kWindows) execFileSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore' });
				else process.kill(-child.pid);
			} catch {
				// already gone
			}
			reject(new DeadlineError(`${command} was still running at the deadline`));
		}, Math.max(0, deadline.getTime() - Date.now()));
		child.on('error', (error) => {
			clearTimeout(timer);
			reject(error);
		});
		child.on('exit', (code) => {
			clearTimeout(timer);
			if (code === 0) resolve();
			else reject(new Error(`${command} exited with ${code}`));
		});
	});
}

// Checks the batch worktree out at a SHA and builds targets there, RelWithDebInfo
async function buildAt(sha, night, deadline, targets) {
	const logPath = path.join(night, `build-${sha.slice(0, 12)}.log`);
	const log = fs.openSync(logPath, 'a');
	const run = (...args) => runUntil(deadline, 'cmake', args, { cwd: buildTree, log });
	progress(`building ${targets.join(', ')} at ${sha.slice(0, 12)} (log: ${logPath})`);
	try {
		git(buildTree, 'checkout', '--quiet', '--detach', sha);
		if (!fs.existsSync(path.join(buildTree, 'build', 'CMakeCache.txt'))) await run('--preset', kWindows ? 'windows' : 'default');
		if (kWindows) await run('--build', 'build', '--config', 'RelWithDebInfo', '--target', ...targets);
		else await run('--build', 'build', '--target', ...targets);
	} finally {
		fs.closeSync(log);
	}
}

// Where a target's exe lands under the batch worktree's build
const builtDir = (...parts) => (kWindows ? path.join(buildTree, 'build', ...parts, 'RelWithDebInfo') : path.join(buildTree, 'build', ...parts));

// The benchmark executables of one SHA, each copied with its DLLs to bench-builds/<sha>/<target>-benchmarks/
// (never a bare <target>: bench-builds/<sha>/assets is the SHA's staged assets, which the `assets` target
// would share). Answers { target: exe path }.
async function benchSnapshot(sha, night, deadline, targets) {
	const dirOf = (target) => path.join(nightlyDir, kSnapshotsFolder, sha, `${target}-benchmarks`);
	const missing = targets.filter((target) => !fs.existsSync(path.join(dirOf(target), '.complete')));
	if (missing.length > 0) await buildAt(sha, night, deadline, missing.map((target) => `${target}-benchmarks`));
	for (const target of missing) {
		const exeName = `${target}-benchmarks${kWindows ? '.exe' : ''}`;
		const from = builtDir('libs', target);
		fs.rmSync(dirOf(target), { recursive: true, force: true });
		fs.mkdirSync(dirOf(target), { recursive: true });
		for (const name of fs.readdirSync(from)) {
			if (name === exeName || /\.(dll|so|dylib)$/i.test(name)) fs.copyFileSync(path.join(from, name), path.join(dirOf(target), name));
		}
		fs.writeFileSync(path.join(dirOf(target), '.complete'), `${new Date().toISOString()}\n`);
	}
	const exes = Object.fromEntries(targets.map((target) => [target, path.join(dirOf(target), `${target}-benchmarks${kWindows ? '.exe' : ''}`)]));
	// The SHA's assets and the root marker, once: a snapshot built before they were staged gets them on its next use
	const root = snapshotRoot(exes[targets[0]]);
	if (!fs.existsSync(path.join(root, kRepoRootMarker))) {
		if (missing.length === 0) git(buildTree, 'checkout', '--quiet', '--detach', sha);
		stageSnapshotRoot(path.join(buildTree, 'assets'), root);
	}
	return exes;
}

// The planet a SHA's build opens: the shared one, or for a build whose kMaxGridSubdivision is below
// the shared planet's n, its own bake at that cap with Quick Start's seed, made once and kept under
// perf-results/nightly/planets/. The bake is that SHA's worldgen-cli, run straight to a file of the
// batch's own: never the quickstart-planet target, which would rewrite the shared planet.
async function planetFor(sha, night, deadline) {
	let source = '';
	try {
		source = git(buildTree, 'grep', '-h', 'kMaxGridSubdivision =', sha, '--', '*.h');
	} catch (error) {
		// git grep exits 1 on no match; anything else (a SHA it can't read) is a failure of its own
		if (error.status !== 1) throw error;
	}
	const cap = maxGridSubdivisionIn(source);
	if (cap === null) throw new Error(`no kMaxGridSubdivision at ${sha.slice(0, 12)}: can't tell which planet it opens`);
	const choice = planetChoice(cap);
	if (choice.shared) return kSharedPlanet;
	const out = bakedPlanetPath(bakedPlanetsDir, sha, choice.n);
	if (fs.existsSync(out)) return out;

	await buildAt(sha, night, deadline, ['worldgen-cli']);
	const partial = `${out}.partial`;
	fs.mkdirSync(bakedPlanetsDir, { recursive: true });
	removeBake(partial);
	const logPath = path.join(night, `bake-${sha.slice(0, 12)}.log`);
	const log = fs.openSync(logPath, 'a');
	progress(`baking an n=${choice.n} planet for ${sha.slice(0, 12)}, whose cap is below the shared planet's (log: ${logPath})`);
	try {
		await runUntil(deadline, path.join(builtDir('apps', 'worldgen-cli'), kWindows ? 'worldgen-cli.exe' : 'worldgen-cli'), bakeArgs(choice.n, partial), { cwd: buildTree, log });
	} catch (error) {
		// A bake killed at the deadline, or failed, leaves its partial files (over a gigabyte at n=2048)
		removeBake(partial);
		throw error;
	} finally {
		fs.closeSync(log);
	}
	fs.renameSync(partial, out);
	return out;
}

// A copy of the SHA's world-sim build, with the planet it opens staged beside it. Never a bake from
// a later worldgen: that is a different world, and its timings compare with nothing.
async function snapshot(sha, night, deadline) {
	const dir = path.join(nightlyDir, 'builds', sha);
	const complete = path.join(dir, '.complete');
	if (!fs.existsSync(complete)) {
		await buildAt(sha, night, deadline, ['world-sim']);
		fs.rmSync(dir, { recursive: true, force: true });
		fs.cpSync(builtDir('apps', 'world-sim'), dir, { recursive: true, filter: (source) => !/\.(pdb|ilk|wsplanet)$/i.test(source) });
	}
	// Staged every time, so a snapshot made before its SHA had its own planet gets it now
	stagePlanet(await planetFor(sha, night, deadline), path.join(dir, 'assets', 'planets', 'quickstart.wsplanet'));
	if (!fs.existsSync(complete)) fs.writeFileSync(complete, `${new Date().toISOString()}\n`);
	return dir;
}

async function answers(url, timeoutMs = 2000) {
	try {
		return (await fetch(url, { signal: AbortSignal.timeout(timeoutMs) })).ok;
	} catch {
		return false;
	}
}

async function getJsonOrNull(url, timeoutMs = 2000) {
	try {
		const response = await fetch(url, { signal: AbortSignal.timeout(timeoutMs) });
		return response.ok ? await response.json() : null;
	} catch {
		return null;
	}
}

// Launches the snapshot's game, runs `body` once its game scene is ready, and closes the game by its
// port. It opens on the game scene, or with `throughSplash` on the splash, which readies the assets and the
// ground as for a player, and then on a Quick Start, whose loading `body` is told in seconds. A load that fails (the loading scene's `failed`), a launch that isn't ready in time, and a
// take that runs past its limit all fail the take with what the game said.
// `beforeLoad` is given the game's process id at the splash, a few seconds before Quick Start is asked for
async function withGame(dir, port, body, { throughSplash = false, beforeLoad = () => {} } = {}) {
	const base = `http://127.0.0.1:${port}`;
	if (await answers(`${base}/api/state?what=scene`)) throw new Error(`something already answers on port ${port}`);
	const child = spawn(path.join(dir, kWindows ? 'world-sim.exe' : 'world-sim'), [...(throughSplash ? [] : ['--scene=game']), '--no-settings', '--http-port', String(port)], { cwd: dir, stdio: 'ignore' });
	let exited = false;
	child.on('exit', () => { exited = true; });
	child.on('error', () => { exited = true; });
	const readScene = () => getJsonOrNull(`${base}/api/state?what=scene`);
	const waitFor = (ready, intervalMs) => waitForGame({ readScene, ready, exited: () => exited, timeoutMs: kLaunchTimeoutMs, intervalMs });
	const inGame = () => answers(`${base}/api/state?what=colonists`);
	try {
		let loadSeconds = null;
		if (throughSplash) {
			await waitFor(async () => topScene(await readScene())?.state?.done === true, 500);
			beforeLoad(child.pid);
			await sleep(kSplashSettleMs);
			const asked = Date.now();
			if (!(await answers(`${base}/api/control?action=scene&scene=game`))) throw new Error('the splash did not start the game');
			await waitFor(inGame, 20);
			loadSeconds = (Date.now() - asked) / 1000;
		} else {
			await waitFor(inGame, 500);
		}
		return await withTimeout(body(child.pid, loadSeconds), kTakeTimeoutMs, `the take was still running after ${kTakeTimeoutMs / 60000} min`);
	} finally {
		if (!exited) await answers(`${base}/api/control?action=exit`, 60000);
		for (let i = 0; i < 20 && !exited; i++) await sleep(500);
		// Ours by PID, when the port's exit didn't close it
		if (!exited) child.kill();
	}
}

// The options measure and bench share, and the start of their result
function nightRun(options, what) {
	requireBuildTree();
	if (typeof options.refs !== 'string') fail(`${what} needs --refs <ref>[,<ref>...]`);
	return {
		refs: options.refs.split(','),
		runs: options.runs ? Number(options.runs) : 2,
		stopAt: nextTime(typeof options['stop-at'] === 'string' ? options['stop-at'] : '07:00'),
		gate: !options['no-idle-gate'],
		force: Boolean(options.force),
		night: nightDir(options),
	};
}

// Builds every ref with `build(sha)`, which answers what a take needs, then puts the batch
// worktree back on main's tip. Stops at the deadline.
async function buildRefs({ refs, stopAt }, result, build) {
	// The refs are usually here already (range fetched them), so a fetch that fails costs nothing
	// unless one won't resolve, and that fails by itself below
	await fetchOrigin(buildTree).catch(() => progress('git fetch failed; going on with the refs this checkout has'));
	const built = {};
	try {
		for (const ref of refs) {
			const sha = git(buildTree, 'rev-parse', `${ref}^{commit}`);
			result.refs[ref] = sha;
			if (Date.now() > stopAt.getTime()) { result.stopped = 'deadline'; break; }
			try {
				built[sha] = await build(sha);
			} catch (error) {
				if (error instanceof DeadlineError) {
					progress(`build of ${sha.slice(0, 12)} stopped at the deadline`);
					result.stopped = 'deadline';
					break;
				}
				progress(`build of ${sha.slice(0, 12)} failed: ${error.message.split('\n')[0]}`);
				result.buildFailed.push(sha);
			}
		}
	} finally {
		// So the next command runs the current tooling
		git(buildTree, 'checkout', '--quiet', '--detach', 'origin/main');
	}
	return built;
}

// One take of every item (a view, a benchmark target) at every SHA, `runs` times, interleaved:
// every SHA's first run before any SHA's second. The machine is checked before each take, and a
// void one is redone once after it is idle again.
async function takeInterleaved({ runs, stopAt, gate, force, night }, result, { built, items, key, folder, take }) {
	const waitForIdle = async () => (await idleWait({ until: stopAt, intervalSeconds: 300 })).idle;
	fs.mkdirSync(path.join(night, folder), { recursive: true });
	for (let run = 1; run <= runs; run++) {
		for (const [sha, from] of Object.entries(built)) {
			items: for (const item of items) {
				const file = path.join(night, folder, nightFileName(sha, item, run));
				if (fs.existsSync(file) && !force) {
					result.taken.push({ sha, [key]: item, run, file, reused: true, void: JSON.parse(fs.readFileSync(file, 'utf8')).void });
					continue;
				}
				let taken = null;
				for (let attempt = 1; attempt <= 2; attempt++) {
					if (Date.now() > stopAt.getTime()) { result.stopped = 'deadline'; return; }
					if (gate && (await readMachineLoad({ seconds: 5 })).verdict !== 'idle' && !(await waitForIdle())) { result.stopped = 'never idle'; return; }
					progress(`${sha.slice(0, 12)} ${item} run ${run}${attempt > 1 ? ' (redo)' : ''}`);
					try {
						taken = await take(from, item);
					} catch (error) {
						// A build that won't launch or answer is a result for the report, not a reason to lose the night
						progress(`failed: ${error.message}`);
						result.taken.push({ sha, [key]: item, run, file: null, error: error.message });
						continue items;
					}
					if (!taken.void) break;
					progress(`void: ${taken.voidReasons.join('; ')}`);
				}
				fs.writeFileSync(file, `${JSON.stringify({ sha, [key]: item, run, ...taken }, null, 1)}\n`);
				result.taken.push({ sha, [key]: item, run, file, void: taken.void, voidReasons: taken.voidReasons });
			}
		}
	}
}

function measureViews(options) {
	const views = (typeof options.views === 'string' ? options.views : kNightlyViews.join(',')).split(',');
	for (const view of views) if (!(view in kViews)) fail(`unknown view: ${view}`);
	return views;
}

// What a night's measure would launch, without building or launching anything
function measurePlan(options) {
	const views = measureViews(options);
	const runs = options.runs ? Number(options.runs) : 2;
	const shas = typeof options.refs === 'string' ? options.refs.split(',').length : 2;
	const captures = views.map((view) => {
		const { zooms = kDefaultZooms, scroll = true, reveal = true } = kViews[view];
		return { view, cover: !reveal, zooms, scenarios: zooms.length + (scroll ? 2 : 0) };
	});
	return { views: captures, runs, shas, launches: views.length * runs * shas, scenarioTakes: captures.reduce((total, capture) => total + capture.scenarios, 0) * runs * shas };
}

async function measure(options) {
	if (options.plan) return measurePlan(options);
	const run = nightRun(options, 'measure');
	if (!fs.existsSync(kSharedPlanet)) fail(`no planet at ${kSharedPlanet}; bake it from the main checkout (CLAUDE.md, "Sharing the pre-generated world")`);
	const views = measureViews(options);
	const result = { night: run.night, views, runs: run.runs, refs: {}, taken: [], buildFailed: [], stopped: null };

	const built = await buildRefs(run, result, (sha) => snapshot(sha, run.night, run.stopAt));
	if (result.stopped) return result;
	await takeInterleaved(run, result, {
		built, items: views, key: 'view', folder: 'captures',
		take: (dir, view) => withGame(dir, kBatchPort, async (gamePid) => capture({ port: kBatchPort, gamePid, log: progress, ...(await viewCapture(kBatchPort, view)) })),
	});
	return result;
}

// --- bench ---

function benchTargets(text) {
	const targets = text.split(',');
	for (const target of targets) if (!(target in kBenchTargets)) fail(`unknown benchmark target: ${target} (have ${Object.keys(kBenchTargets).join(', ')})`);
	return targets;
}

// A benchmark that errored fails the command, after everything else it measured has been written and reported
function failOnBenchErrors(errors) {
	if (errors.length === 0) return;
	progress(`benchmarks errored: ${[...new Set(errors.map((entry) => entry.name))].join(', ')}`);
	process.exitCode = 1;
}

// A session's own --exe run repeats as the nightly does, by the target its file name carries
const benchTargetOf = (exe) => kBenchTargets[path.basename(exe).replace(/-benchmarks(\.exe)?$/i, '')] ?? { repetitions: 1 };

async function bench(options) {
	if (options.filter === true) fail('--filter needs a benchmark filter, such as BM_RealChunksGround');
	if (typeof options.filter === 'string' && typeof options.exe !== 'string') fail('--filter goes with --exe');
	const result = typeof options.exe === 'string' ? await benchExe(options) : await benchRefs(options);
	failOnBenchErrors(result.errors);
	return result;
}

// A session's own run: one executable it built, timed where it stands
async function benchExe(options) {
	const exe = path.resolve(options.exe);
	const target = benchTargetOf(options.exe);
	// A target timed for changes under assets/ is one whose benchmarks read them
	const refusal = exeRefusal(exe, target.paths?.some((pattern) => pattern.test('assets/')) ?? false);
	if (refusal !== null) fail(refusal);
	const filter = typeof options.filter === 'string' ? options.filter : undefined;
	const result = await runBenchmarks({ exe, planet: kSharedPlanet, repetitions: target.repetitions, filter, log: progress });
	const stamp = new Date().toISOString().slice(0, 19).replaceAll(':', '').replace('T', '-');
	const out = path.resolve(typeof options.out === 'string' ? options.out : path.join('perf-results', `bench-${stamp}.json`));
	fs.mkdirSync(path.dirname(out), { recursive: true });
	fs.writeFileSync(out, `${JSON.stringify(result, null, 1)}\n`);
	if (result.void) progress(`the machine was loaded during this run (${result.voidReasons.join('; ')}): a worse result from it is unconfirmed, and it sets no baseline`);
	return { file: out, void: result.void, voidReasons: result.voidReasons, errors: result.errors };
}

async function benchRefs(options) {
	const run = nightRun(options, 'bench');
	if (typeof options.targets !== 'string') fail('bench needs --targets <target>[,<target>...] or --exe <path>');
	const targets = benchTargets(options.targets);
	const result = { night: run.night, targets, runs: run.runs, refs: {}, taken: [], buildFailed: [], stopped: null, errors: [] };

	// Only a target that reads a planet can make a SHA bake one; the others are handed the shared one, unread
	const readsPlanet = targets.some((target) => kBenchTargets[target].readsPlanet);
	const built = await buildRefs(run, result, async (sha) => ({
		exes: await benchSnapshot(sha, run.night, run.stopAt, targets),
		planet: readsPlanet ? await planetFor(sha, run.night, run.stopAt) : kSharedPlanet,
	}));
	if (result.stopped) return result;
	await takeInterleaved(run, result, {
		built, items: targets, key: 'target', folder: 'bench',
		take: ({ exes, planet }, target) => runBenchmarks({ exe: exes[target], planet, repetitions: kBenchTargets[target].repetitions, stopAt: run.stopAt, log: progress }),
	});
	result.errors = result.taken.flatMap((entry) => (entry.file ? readJson(entry.file).errors ?? [] : []));
	return result;
}

// --- compare ---

const readJson = (file) => JSON.parse(fs.readFileSync(file, 'utf8'));

function compare(options) {
	if (typeof options.base !== 'string' || typeof options.tip !== 'string') fail('compare needs --base and --tip');
	// One entry a view or benchmark target: { kind, name, baseFiles, tipFiles }
	const sets = [];
	// What the night was asked to cover: this many runs a side of everything named. Zero outside
	// a night, where the files named are the whole comparison.
	let expectedRuns = 0;
	let mdPath = typeof options.md === 'string' ? path.resolve(options.md) : null;
	if (options.night) {
		const night = path.resolve(options.night);
		const base = git(buildTree, 'rev-parse', `${options.base}^{commit}`);
		const tip = git(buildTree, 'rev-parse', `${options.tip}^{commit}`);
		expectedRuns = options.runs ? Number(options.runs) : 2;
		const filesOf = (folder, sha, item) => {
			const dir = path.join(night, folder);
			if (!fs.existsSync(dir)) return [];
			return fs.readdirSync(dir).filter((name) => isNightFile(name, sha, item)).map((name) => path.join(dir, name));
		};
		const views = typeof options.views === 'string' ? options.views : kNightlyViews.join(',');
		for (const view of views === 'none' ? [] : views.split(',')) {
			if (!(view in kViews)) fail(`unknown view: ${view}`);
			sets.push({ kind: 'view', name: view, baseFiles: filesOf('captures', base, view), tipFiles: filesOf('captures', tip, view) });
		}
		for (const target of typeof options.bench === 'string' ? benchTargets(options.bench) : []) {
			sets.push({ kind: 'bench', name: target, baseFiles: filesOf('bench', base, target), tipFiles: filesOf('bench', tip, target) });
		}
		mdPath ??= path.join(night, `compare-${base.slice(0, 12)}-${tip.slice(0, 12)}.md`);
	} else {
		const baseFiles = options.base.split(',');
		const first = readJson(baseFiles[0]);
		const kind = 'benchmarks' in first ? 'bench' : 'view';
		const name = kind === 'bench' ? (first.executable ?? 'run').replace(/-benchmarks$/, '') : 'capture';
		sets.push({ kind, name, baseFiles, tipFiles: options.tip.split(',') });
	}
	if (sets.every((set) => set.baseFiles.length === 0 && set.tipFiles.length === 0)) fail('nothing to compare');

	const views = {};
	const benchmarks = {};
	const markdown = [];
	for (const { kind, name, baseFiles, tipFiles } of sets) {
		const into = kind === 'bench' ? benchmarks : views;
		const incomplete = baseFiles.length < expectedRuns || tipFiles.length < expectedRuns
			? `incomplete: base ${baseFiles.length} and tip ${tipFiles.length} of ${expectedRuns} runs`
			: null;
		if (baseFiles.length === 0 || tipFiles.length === 0) {
			markdown.push(`### ${name}${kind === 'bench' ? ' benchmarks' : ''}: inconclusive (${incomplete})`);
			into[name] = { verdict: 'inconclusive', found: null, incomplete };
			continue;
		}
		if (kind === 'view') {
			// A capture that left the cover on timed it, in a night or in a session's own pair of files
			const captures = [baseFiles, tipFiles].map((files) => files.map((file) => normalizeCapture(readJson(file))));
			const reason = (captures.flat().some((run) => run.reveal === false) ? coverUnjudged(...captures) : null) ?? baseUnjudged(...captures);
			if (reason) {
				markdown.push(unjudgedToMarkdown(name, reason));
				into[name] = { verdict: 'unjudged', found: null, reason, incomplete };
				continue;
			}
		}
		let result;
		try {
			result = kind === 'bench'
				? compareBenchRuns(baseFiles.map(readJson), tipFiles.map(readJson))
				: compareRuns(baseFiles.map((file) => normalizeCapture(readJson(file))), tipFiles.map((file) => normalizeCapture(readJson(file))));
		} catch (error) {
			fail(`${name}: ${error.message}`);
		}
		// Coverage the night asked for and didn't get can't pass as clean, or as only a minor
		// regression. A major step in what was measured stands.
		if (incomplete && result.verdict !== 'major') {
			result.verdict = 'inconclusive';
			result.incomplete = incomplete;
		}
		const summary = { verdict: result.verdict, found: result.found, reason: result.reason, baseVoid: result.baseVoid, tipVoid: result.tipVoid, incomplete };
		if (kind === 'bench') {
			markdown.push(benchToMarkdown(name, result));
			into[name] = {
				...summary,
				skipped: result.skipped,
				errors: result.errors,
				moved: result.cells
					.filter((cell) => cell.regressed || cell.improved)
					.map((cell) => ({ benchmark: cell.benchmark, baseMs: cell.base, tipMs: cell.tip, share: cell.share, noiseMs: cell.noise, major: cell.major, improved: cell.improved })),
			};
		} else {
			markdown.push(toMarkdown(name, result));
			into[name] = {
				...summary,
				newSpikes: result.scenarios.filter((scenario) => scenario.newSpikes).map((scenario) => scenario.scenario),
				moved: result.scenarios.flatMap((scenario) => scenario.cells
					.filter((cell) => cell.regressed || cell.improved)
					.map((cell) => ({ scenario: scenario.scenario, metric: cell.metric, base: cell.base, tip: cell.tip, noise: cell.noise, major: cell.major, improved: cell.improved }))),
				counts: Object.fromEntries(result.scenarios.map((scenario) => [scenario.scenario, scenario.counts])),
			};
		}
	}
	if (mdPath) fs.writeFileSync(mdPath, `${markdown.join('\n\n')}\n`);
	else console.error(markdown.join('\n\n'));
	const verdict = worstVerdict([...Object.values(views), ...Object.values(benchmarks)].map((entry) => entry.verdict));
	failOnBenchErrors(Object.values(benchmarks).flatMap((entry) => entry.errors ?? []));
	return { verdict, markdown: mdPath, views, benchmarks };
}

// --- capture, for a session's own change ---

function onlyGamePid() {
	if (!kWindows) return null;
	const rows = execFileSync('tasklist', ['/FO', 'CSV', '/NH', '/FI', 'IMAGENAME eq world-sim.exe'], { encoding: 'utf8' })
		.split('\n').filter((line) => line.startsWith('"world-sim.exe"'));
	return rows.length === 1 ? Number(rows[0].split('","')[1]) : null;
}

async function captureCommand(options) {
	const port = options.port ? Number(options.port) : 8081;
	if (typeof options.view === 'string' && !(options.view in kViews)) fail(`unknown view: ${options.view}`);
	// With no --view, the place --x and --y give, and the river's for one left out.
	const named = typeof options.view === 'string';
	const given = !named && options.x !== undefined && options.y !== undefined;
	const stand = given ? null : await viewCapture(port, named ? options.view : 'river');
	const place = named ? stand : { x: Number(options.x ?? stand.x), y: Number(options.y ?? stand.y) };
	const result = await capture({
		port, gamePid: onlyGamePid(), log: progress, ...place,
		zooms: typeof options.zooms === 'string' ? options.zooms.split(',').map(Number) : place.zooms ?? kDefaultZooms,
		scroll: !options['no-scroll'] && (place.scroll ?? true),
		gpuHold: !options['no-gpu-hold'],
		reveal: !options['no-reveal'] && (place.reveal ?? true),
		pan: options.pan ? newGroundLines(await placeIn(port, 'pan')) : null,
	});
	const stamp = new Date().toISOString().slice(0, 19).replaceAll(':', '').replace('T', '-');
	const out = path.resolve(typeof options.out === 'string' ? options.out : path.join('perf-results', `capture-${stamp}.json`));
	fs.mkdirSync(path.dirname(out), { recursive: true });
	fs.writeFileSync(out, `${JSON.stringify(result, null, 1)}\n`);
	if (result.void) progress(`the machine was loaded during this capture (${result.voidReasons.join('; ')}): a worse result from it is unconfirmed, and it sets no baseline`);
	return { file: out, void: result.void, voidReasons: result.voidReasons };
}

// --- budget ---

// Each part has its own launch: a pan leaves the game holding what it passed over, an exploration its seen ground, and a
// town its colonists, none of which the next part should be timed with. `layer` runs one of the pans alone.
async function budgetRun(dir, benchExe, port, layer) {
	const loadSeconds = [];
	const parts = {};
	const runs = (which) => layer === null || layer === which;
	const launch = (body) => withGame(dir, port, async (gamePid, seconds) => {
		loadSeconds.push(seconds);
		progress(`loaded in ${seconds.toFixed(2)} s`);
		return body(gamePid);
	}, { throughSplash: true });
	const panOver = (gamePid, lines, reveal) => capture({ port, x: lines[0].x, y: lines[0].y, gamePid, zooms: [], scroll: false, gpuHold: false, reveal, pan: lines, log: progress });
	if (runs(1)) Object.assign(parts, await newGroundRun(dir, port, loadSeconds, panOver));
	if (runs(2)) {
		await launch(async (gamePid) => {
			const at = await placeIn(port, 'pan');
			await sleep(kGameSettleMs);
			parts.exploration = await explore(port, at, progress);
			await sleep(kGameSettleMs);
			parts.explored = await panOver(gamePid, exploredLines(at), false);
		});
	}
	if (runs(3)) {
		await launch(async (gamePid) => {
			const at = await placeIn(port, 'town');
			await sleep(kGameSettleMs);
			parts.town = await settleTown(port, at, progress);
			parts.colony = await panOver(gamePid, colonyLines(at), false);
			parts.town.atEnd = await atWork(port);
			progress(`${parts.town.atEnd.working} of ${parts.town.atEnd.of} colonists still at work`);
		});
	}
	if (layer === null) {
		parts.views = await launch(async (gamePid) => {
			const captures = {};
			for (const view of kNightlyViews) {
				progress(view);
				captures[view] = await capture({ port, gamePid, log: progress, ...(await viewCapture(port, view)), scroll: false });
			}
			return captures;
		});
		const bench = await runBenchmarks({ exe: benchExe, planet: kSharedPlanet, repetitions: kBenchTargets.sim.repetitions, filter: 'BM_OrderToFirstStep', log: progress });
		if (bench.benchmarks.length === 0) throw new Error(`no route was timed: ${bench.errors.map((entry) => entry.message).join('; ') || 'this build has no BM_OrderToFirstStep'}`);
		parts.routes = bench.benchmarks;
		parts.benchVoidReasons = bench.voidReasons;
	}
	const { benchVoidReasons = [], ...measured } = parts;
	const reasonsOf = (name, taken) => (taken?.voidReasons ?? []).map((reason) => `${name}: ${reason}`);
	const voidReasons = [
		...['pan', 'turn', 'explored', 'colony'].flatMap((name) => reasonsOf(name, measured[name])),
		...Object.entries(measured.views ?? {}).flatMap(([view, taken]) => reasonsOf(view, taken)),
		...benchVoidReasons.map((reason) => `routes: ${reason}`),
	];
	return { loadSeconds, ...measured, void: voidReasons.length > 0, voidReasons };
}

async function newGroundRun(dir, port, loadSeconds, panOver) {
	let memory = null;
	return withGame(dir, port, async (gamePid, seconds) => {
		loadSeconds.push(seconds);
		progress(`loaded in ${seconds.toFixed(2)} s`);
		const highestLoading = memoryReading(memory.take(), 'highest');
		await sleep(kGameSettleMs);
		memory.take();
		await sleep(5000);
		const afterLoading = memoryReading(memory.take(), 'typical');
		const at = await placeIn(port, 'pan');
		const pan = await panOver(gamePid, newGroundLines(at), true);
		const highestInPan = memoryReading(memory.take(), 'highest');
		return { highestLoading, afterLoading, highestInPan, pan, turn: await panOver(gamePid, turnLines(at), true) };
	}, { throughSplash: true, beforeLoad: (gamePid) => { memory = startMemoryWatch(gamePid); } }).finally(() => memory?.stop());
}

async function budget(options) {
	const layer = 'layer' in options ? Number(options.layer) : null;
	if (layer !== null && (options.layer === true || !kLayers.includes(layer))) fail(`--layer is one of ${kLayers.join(', ')}`);
	if (typeof options.game !== 'string' || (layer === null && typeof options.bench !== 'string')) fail('budget needs --game <folder of world-sim.exe>, and --bench <sim-benchmarks.exe> or --layer <1|2|3>');
	const dir = path.resolve(options.game);
	const benchExe = layer === null ? path.resolve(options.bench) : null;
	const refusal = benchExe === null ? null : exeRefusal(benchExe, true);
	if (refusal !== null) fail(refusal);
	const planet = path.join(dir, 'assets', 'planets', 'quickstart.wsplanet');
	if (!fs.existsSync(planet)) fail(`no planet staged at ${planet}`);
	const checks = [await readMachineLoad({ seconds: 5 })];
	if (checks[0].verdict === 'busy') fail(`the machine is busy: ${JSON.stringify(checks[0])}`);
	// Loading is timed with the planet in the file cache, as it is once a player has started a game
	for await (const _ of fs.createReadStream(planet, { highWaterMark: 1 << 24 }));
	const runs = [];
	for (let run = 1; run <= (options.runs ? Number(options.runs) : 2); run++) {
		progress(`run ${run}`);
		runs.push(await budgetRun(dir, benchExe, options.port ? Number(options.port) : kBatchPort, layer));
		await sleep(3000);
		checks.push(await readMachineLoad({ seconds: 5 }));
	}
	const unusable = unusableReasons(runs, checks);
	const table = budgetTable(runs, unusable);
	console.error(`\n${table}\n`);
	const stamp = new Date().toISOString().slice(0, 19).replaceAll(':', '').replace('T', '-');
	const out = path.resolve(typeof options.out === 'string' ? options.out : path.join('perf-results', `budget-${stamp}.json`));
	fs.mkdirSync(path.dirname(out), { recursive: true });
	fs.writeFileSync(out, `${JSON.stringify({ commit: git(benchExe === null ? dir : path.dirname(benchExe), 'rev-parse', 'HEAD'), layer, checks, unusable, runs, table }, null, 1)}\n`);
	return { file: out, machine: checks.map((check) => check.verdict), unusable };
}

// --- state, setup ---

function stateCommand(options) {
	const state = readState();
	if (typeof options['set-tested'] === 'string') state.lastTested = git(buildTree, 'rev-parse', `${options['set-tested']}^{commit}`);
	if (typeof options['open-regression'] === 'string') state.openRegressions.push({ found: new Date().toISOString().slice(0, 10), ...JSON.parse(options['open-regression']) });
	if (options['close-regression']) state.openRegressions = state.openRegressions.filter((entry) => String(entry.pr) !== String(options['close-regression']));
	if (Object.keys(options).length > 0) writeState(state);
	return state;
}

async function setup() {
	await fetchOrigin(mainRoot, 'main');
	const created = !fs.existsSync(buildTree);
	if (created) git(mainRoot, 'worktree', 'add', '--detach', buildTree, 'origin/main');
	const state = readState();
	if (!state.lastTested) {
		state.lastTested = git(mainRoot, 'rev-parse', 'origin/main');
		writeState(state);
	}
	return { buildTree, createdBuildTree: created, nightlyDir, state };
}

const [command, ...rest] = process.argv.slice(2);
const options = parseArgs(rest);
switch (command) {
	case 'capture': emit(await captureCommand(options)); break;
	case 'compare': emit(compare(options)); break;
	case 'idle-wait': {
		const waited = await idleWait(waitOptions(options, '06:00'));
		emit(waited);
		process.exitCode = waited.idle ? 0 : 3;
		break;
	}
	case 'range': emit(await range()); break;
	case 'measure': emit(await measure(options)); break;
	case 'bench': emit(await bench(options)); break;
	case 'budget': emit(await budget(options)); break;
	case 'state': emit(stateCommand(options)); break;
	case 'setup': emit(await setup()); break;
	default: fail('usage: node scripts/perf.mjs capture|compare|idle-wait|range|measure|bench|budget|state|setup (see the header of this file)');
}
