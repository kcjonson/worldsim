// The perf capture: drives the camera through a running world-sim's dev server and records
// /api/metrics, with the game's GPU hold on so the card stays at P0 (docs/technical/ground-textures.md,
// "Clock state"). Alongside each sample it records what the rest of the machine was doing, and marks
// the capture void when that was enough to move the numbers.

import { execFileSync, spawn } from 'node:child_process';
import os from 'node:os';
import { isBuilder, kGames, processNamesAsync } from '../machine-load.mjs';
import { withTimeout } from './game.mjs';
import { firstSeconds, kSettleLimitMs, metresAlong, panGame, panSummary, setsOut, settleGround, steer } from './pan.mjs';

export const kDefaultZooms = [20, 8, 3, 1.5, 0.75, 0.5, 0.25];
export const kForeignMaxPct = 10;
const kPanAnswerTimeoutMs = 30000;
const kSlowAnswerMs = 1000;
const kForeignSampleShare = 0.2; // void when more than this share of samples saw foreign load

const kTestBaseTimeoutMs = 60000; // the verb commits 60 buildings and spawns their colonists in one frame
// A scenario that takes this much longer than its samples' own spacing has stalled: a game that stops
// answering, or a sampler that hangs, ends the capture with an error rather than holding the night
const kScenarioStallSlackMs = 60000;
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function median(values) {
	const sorted = values.filter((value) => Number.isFinite(value)).sort((a, b) => a - b);
	return sorted.length > 0 ? sorted[Math.floor(sorted.length / 2)] : null;
}

async function getJson(url, timeoutMs = 5000) {
	const response = await fetch(url, { signal: AbortSignal.timeout(timeoutMs) });
	if (!response.ok) throw new Error(`${url} answered ${response.status}`);
	return response.json();
}

// A view an older build doesn't have answers null, so a bisect can measure SHAs from before it existed
async function getJsonIfPresent(url) {
	const response = await fetch(url, { signal: AbortSignal.timeout(5000) });
	if (response.status === 404) return null;
	if (!response.ok) throw new Error(`${url} answered ${response.status}`);
	return response.json();
}

// P-state and clocks, read-only; nulls where nvidia-smi isn't installed
function gpuClocks() {
	try {
		const line = execFileSync('nvidia-smi', ['--query-gpu=pstate,clocks.gr,clocks.mem,clocks.max.gr', '--format=csv,noheader'], { encoding: 'utf8', timeout: 10000 }).split('\n')[0];
		const [pstate, gr, mem, max] = line.split(',').map((part) => part.trim());
		return { pstate, gpuClockMHz: parseInt(gr, 10), memClockMHz: parseInt(mem, 10), gpuMaxClockMHz: parseInt(max, 10) };
	} catch {
		return { pstate: null, gpuClockMHz: null, memClockMHz: null, gpuMaxClockMHz: null };
	}
}

// typeperf's CSV header sometimes leaves out a counter its rows still carry (a counter it can't
// open when it starts, or now and then Processor(_Total) for no reason it gives), which shifts
// every value onto its neighbour's name: the game's GPU lands on another PID and the total CPU goes
// missing. So a header has to name the total and the game, and every row has to be as wide as it;
// otherwise typeperf is restarted, and after kMaxSamplerStarts the machine goes unread.
const kMaxSamplerStarts = 5;

// One typeperf line: { header: columns } or { row: sample } when it parses against `columns`,
// { misaligned: true } when it can't be trusted, and null for anything that isn't CSV
export function parseLoadLine(line, columns, { gamePid, cpuCount }) {
	if (!line.startsWith('"')) return null;
	const cells = line.slice(1, -1).split('","');
	if (cells[0].startsWith('(PDH-CSV')) {
		const header = cells.map((name) => {
			if (name.includes('\\Processor(_Total)')) return 'cpuTotal';
			if (name.includes('\\Process V2(')) return 'cpuGame';
			const pid = /GPU Engine\(pid_(\d+)_/.exec(name);
			if (pid) return Number(pid[1]) === gamePid ? 'gpuGame' : 'gpuForeign';
			return null;
		});
		const named = (key) => header.includes(key);
		return named('cpuTotal') && named('cpuGame') ? { header } : { misaligned: true };
	}
	if (!columns) return null;
	if (cells.length !== columns.length) return { misaligned: true };
	// A counter whose process has exited reads -1 from then on: it's no reading, not a negative one
	const sum = { cpuTotal: 0, cpuGame: 0, gpuForeign: 0 };
	let totalRead = false;
	cells.forEach((cell, i) => {
		const value = Number(cell);
		if (!(columns[i] in sum) || !Number.isFinite(value) || value < 0) return;
		sum[columns[i]] += value;
		if (columns[i] === 'cpuTotal') totalRead = true;
	});
	if (!totalRead) return null;
	return {
		row: {
			foreignCpuPct: Math.max(0, sum.cpuTotal - sum.cpuGame / cpuCount),
			foreignGpuPct: sum.gpuForeign,
		},
	};
}

// typeperf on `counters`, once a second until stopped. `parse(line, columns)` reads a line as
// parseLoadLine does. take() answers the rows since the last take: none if typeperf won't start or
// won't line up, or on anything but Windows.
export function startTypeperf(counters, parse) {
	const pending = [];
	let columns = null;
	let child = null;
	let starts = 0;
	let stopped = false;

	function start() {
		columns = null;
		child = null;
		if (stopped || starts >= kMaxSamplerStarts) return;
		starts++;
		const own = spawn('typeperf', [...counters, '-si', '1'], { stdio: ['ignore', 'pipe', 'ignore'] });
		child = own;
		own.on('error', () => { if (child === own) child = null; });
		let buffer = '';
		own.stdout.on('data', (chunk) => {
			if (child !== own) return;
			buffer += chunk.toString();
			const lines = buffer.split(/\r?\n/);
			buffer = lines.pop();
			for (const line of lines) {
				const parsed = parse(line, columns);
				if (!parsed) continue;
				if (parsed.misaligned) {
					own.kill();
					start();
					return;
				}
				if (parsed.header) columns = parsed.header;
				else pending.push(parsed.row);
			}
		});
	}

	if (process.platform === 'win32') start();
	return {
		take: () => pending.splice(0),
		stop() {
			stopped = true;
			if (child) child.kill();
		},
	};
}

// CPU and GPU use by everything that isn't the game, for the whole capture. The game is matched by
// PID (Process V2 names its instances image:pid), so another copy of the game counts as other load.
// With no readings read() answers nulls and the capture is void: nobody watched the machine.
export function startLoadSampler(gamePid, gameImage) {
	const context = { gamePid, cpuCount: os.cpus().length };
	const watch = startTypeperf([
		'\\Processor(_Total)\\% Processor Time',
		`\\Process V2(${gameImage}:${gamePid ?? '*'})\\% Processor Time`,
		'\\GPU Engine(*engtype_3D)\\Utilization Percentage',
	], (line, columns) => parseLoadLine(line, columns, context));
	return {
		// The mean since the last read
		read() {
			const rows = watch.take();
			if (rows.length === 0) return { foreignCpuPct: null, foreignGpuPct: null };
			const mean = (key) => Math.round(10 * rows.reduce((total, row) => total + row[key], 0) / rows.length) / 10;
			return { foreignCpuPct: mean('foreignCpuPct'), foreignGpuPct: mean('foreignGpuPct') };
		},
		stop: () => watch.stop(),
	};
}

// Other sessions' builds, tests and games; the one game being measured is allowed
function foreignProcesses(names, gameImage) {
	const found = new Set(names.filter(isBuilder));
	for (const game of kGames) {
		const count = names.filter((name) => name === game).length;
		if (count > (game === gameImage ? 1 : 0)) found.add(game);
	}
	return [...found];
}

// Polls the process list for the whole capture, so a build that starts and ends inside one
// scenario is still seen. take() answers what ran since the last take().
export function startProcessWatch(gameImage) {
	const seen = new Set();
	let checks = 0;
	let stopped = false;
	(async () => {
		while (!stopped) {
			const names = await processNamesAsync().catch(() => null);
			if (names) {
				checks++;
				for (const name of foreignProcesses(names, gameImage)) seen.add(name);
			}
			await sleep(1000);
		}
	})();
	return {
		take() {
			const taken = { foreignProcesses: [...seen], processChecks: checks };
			seen.clear();
			checks = 0;
			return taken;
		},
		stop() {
			stopped = true;
		},
	};
}

// Off the hold the card runs at a fraction of its clock, where the desktop alone reads as 10 to 25% of it. So that use
// is counted as its share of the card's full speed; work heavy enough to matter raises the clock and still counts.
function atFullClock(sample) {
	const share = sample.gpuClockMHz / sample.gpuMaxClockMHz;
	return share > 0 && share < 1 ? { ...sample, foreignGpuPct: sample.foreignGpuPct === null ? null : sample.foreignGpuPct * share } : sample;
}

// `gpu: false` for a CPU-only measurement, where other processes' GPU use doesn't count
export function voidReasons(scenarios, { gpu = true } = {}) {
	const reasons = [];
	const samples = scenarios.flatMap((scenario) => (scenario.ownClocks ? scenario.samples.map(atFullClock) : scenario.samples));
	const over = (sample) => sample.foreignCpuPct > kForeignMaxPct || (gpu && sample.foreignGpuPct > kForeignMaxPct);
	const read = (sample) => sample.foreignCpuPct !== null && (!gpu || sample.foreignGpuPct !== null);
	// A scenario on its own clocks ran without the hold, so the card sits where the driver puts it, as in play
	const held = scenarios.filter((scenario) => !scenario.ownClocks).flatMap((scenario) => scenario.samples);
	const offP0 = held.filter((sample) => sample.pstate !== null && sample.pstate !== 'P0').length;
	if (offP0 > 0) reasons.push(`${offP0} of ${held.length} samples off P0`);
	const loaded = samples.filter(over).length;
	if (loaded > samples.length * kForeignSampleShare) {
		reasons.push(`${loaded} of ${samples.length} samples saw other processes over ${kForeignMaxPct}% ${gpu ? 'CPU or GPU' : 'CPU'}`);
	}
	const processes = [...new Set(scenarios.flatMap((scenario) => scenario.foreignProcesses))];
	if (processes.length > 0) reasons.push(`other sessions' processes ran: ${processes.join(', ')}`);
	// Load nobody read is unknown, not low
	const unwatched = scenarios.filter((scenario) => scenario.processChecks === 0 || !scenario.samples.some(read)).length;
	if (unwatched > 0) reasons.push(`the rest of the machine went unread in ${unwatched} of ${scenarios.length} scenarios (no typeperf readings or no process list)`);
	return reasons;
}

// Captures against a world-sim already in the game scene on `port`. `zooms` and `scroll` scope it:
// a session timing its own change passes the zooms that change touches; the nightly batch passes neither.
// `reveal` turns player visibility off for the capture (the views far from any colonist would time a
// black frame otherwise); `reveal: false` measures the cover itself. A build from before the reveal
// verb answers 404 and draws no cover, which is the same frame; the result's `revealVerb` says whether
// the build had the verb, so a comparison can tell a cover capture of a build with no cover from one with it.
// `testBase: { buildings }` builds the scripted base (/api/dev/test-base) at x,y before anything is timed, and
// then pauses one settle interval. The verb refuses a second base on the same ground, so each capture needs a fresh
// launch. A build without the verb can't be captured at this view: the SHA being captured must contain it.
// `pan` is the lines (pan.mjs) of a pan at full speed, each a scenario, which
// carries `unmade`: how much of the screen showed ground not made yet, and the ground really covered (pan.mjs). It
// runs without the GPU hold, whose own work would be most of its frames. It needs a build with the unmadeground control.
export async function capture({
	port, x, y, gamePid = null, gameImage = 'world-sim', zooms = kDefaultZooms, scroll = true,
	settleMs = 1500, gpuHold = true, gpuHoldTarget = 0.8, reveal = true, testBase = null, pan = null, log = console.log,
	stallSlackMs = kScenarioStallSlackMs,
}) {
	const base = `http://127.0.0.1:${port}`;
	const control = (query) => getJson(`${base}/api/control?action=${query}`);
	const camera = (query) => control(`camera&${query}`);
	const sampler = startLoadSampler(gamePid, gameImage);
	const processWatch = startProcessWatch(gameImage);
	const scenarios = [];
	let revealVerb = false;
	let built = null;
	let holding = gpuHold;

	// `prepare` (the camera move and settle before it) counts toward the scenario's stall timeout
	function sampleScenario(name, { count = 9, intervalMs = 600, prepare = async () => {}, prepareMs = 0 } = {}) {
		const stallMs = prepareMs + count * intervalMs + stallSlackMs;
		return withTimeout(prepare().then(() => takeSamples(name, count, intervalMs)), stallMs, `${name} stalled: not done after ${Math.round(stallMs / 1000)} s`);
	}

	async function takeSamples(name, count, intervalMs) {
		const samples = [];
		for (let i = 0; i < count; i++) {
			await sleep(intervalMs);
			const metrics = await getJson(`${base}/api/metrics`);
			const uprights = await getJsonIfPresent(`${base}/api/state?what=uprights`);
			const hold = holding ? await getJson(`${base}/api/state?what=gpuhold`) : null;
			samples.push({
				fps: metrics.fps, frameTimeMs: metrics.frameTimeMs, frameTimeMaxMs: metrics.frameTimeMaxMs,
				p99Ms: metrics.frameTime1PercentLow, spikes16: metrics.spikeCount16ms, spikes33: metrics.spikeCount33ms,
				drawCalls: metrics.drawCalls, triangles: metrics.triangleCount, vertices: metrics.vertexCount,
				uprightDrawCalls: uprights?.uprightDrawCalls ?? null, uprightTriangles: uprights?.uprightTriangles ?? null,
				tileMs: metrics.tileRenderMs, entityMs: metrics.entityRenderMs, updateMs: metrics.updateMs,
				sceneUpdateMs: metrics.sceneUpdateMs, sceneRenderMs: metrics.sceneRenderMs, swapMs: metrics.swapBuffersMs,
				gpuMs: metrics.gpuRenderMs, tileGpuMs: metrics.tileGpuMs,
				entityCount: metrics.entityCount, chunks: metrics.visibleChunkCount,
				...gpuClocks(),
				holdPasses: hold?.passes ?? null, holdGpuMs: hold?.holdGpuMs ?? null,
				...sampler.read(),
			});
		}
		const scenario = { scenario: name, samples, ...processWatch.take() };
		const pick = (key) => samples.map((sample) => sample[key]);
		const fixed = (value, digits = 2) => (value === null ? '?' : value.toFixed(digits));
		log(`${name.padEnd(18)} frame p50=${fixed(median(pick('frameTimeMs')))}ms p99max=${fixed(Math.max(...pick('p99Ms')))}ms `
			+ `gpu=${fixed(median(pick('gpuMs')))}ms tileGpu=${fixed(median(pick('tileGpuMs')))}ms `
			+ `tris=${Math.max(...pick('triangles'))} upDraws=${median(pick('uprightDrawCalls')) ?? '?'} `
			+ `otherCpu=${fixed(median(pick('foreignCpuPct')), 1)}% otherGpu=${fixed(median(pick('foreignGpuPct')), 1)}%`);
		scenarios.push(scenario);
		return scenario;
	}

	try {
		// Vsync off so frame times show real cost (the 120 fps pacing cap still holds; gpuMs and
		// tileGpuMs show the cost under it)
		await control('vsync&value=0');
		revealVerb = (await getJsonIfPresent(`${base}/api/dev/reveal?on=${reveal ? 1 : 0}`)) !== null;
		if (gpuHold) {
			await control(`gpuhold&value=1&target=${gpuHoldTarget}`);
			await sleep(2000); // the hold settles and the driver raises the clocks
		} else {
			await sleep(500);
		}

		await camera(`x=${x}&y=${y}`);
		if (testBase) {
			const response = await fetch(`${base}/api/dev/test-base?at=${x},${y}&buildings=${testBase.buildings}`, { signal: AbortSignal.timeout(kTestBaseTimeoutMs) }).catch((error) => {
				if (error.name === 'TimeoutError') throw new Error(`/api/dev/test-base did not answer within ${kTestBaseTimeoutMs / 1000} s`);
				throw error;
			});
			if (response.status === 404) throw new Error('this build has no /api/dev/test-base: the SHA being captured must contain the test-base verb');
			const body = await response.text();
			if (!response.ok) throw new Error(`/api/dev/test-base answered ${response.status}: ${body}`);
			built = JSON.parse(body);
			log(`test base: ${built.buildings} buildings, ${built.walls.length} walls, ${built.doors.length} doors, ${built.colonists} colonists`);
			await sleep(settleMs);
		}
		for (const zoom of zooms) {
			await sampleScenario(`idle zoom=${zoom}`, {
				prepareMs: settleMs,
				prepare: async () => {
					await camera(`zoom=${zoom}`);
					await sleep(settleMs); // chunk loads and bakes settle
				},
			});
		}

		if (scroll) {
			// Scroll right at the default zoom into fresh chunks
			await sampleScenario('scroll zoom=3', {
				count: 25, intervalMs: 400, prepareMs: 1000,
				prepare: async () => {
					await camera(`x=${x}&y=${y}&zoom=3`);
					await sleep(1000);
					await camera('panx=1');
				},
			});
			await camera('panx=0&pany=0');

			// Scroll zoomed out into fresh chunks (heavy tiles)
			await sampleScenario('scroll zoom=0.75', {
				count: 25, intervalMs: 400, prepareMs: 2000,
				prepare: async () => {
					await camera(`x=${x}&y=${y - 2304}&zoom=0.75`);
					await sleep(2000);
					await camera('pany=-1');
				},
			});
			await camera('panx=0&pany=0');
		}

		if (pan) {
			if (holding) await control('gpuhold&value=0');
			holding = false;
			// A jump across the map can hold the game for seconds. That is told, and doesn't end the run.
			let slowestAnswerMs = 0;
			const game = panGame(async (url) => {
				const asked = Date.now();
				const answer = await getJson(url, kPanAnswerTimeoutMs);
				slowestAnswerMs = Math.max(slowestAnswerMs, Date.now() - asked);
				return answer;
			}, base);
			for (const line of pan) {
				let from = null;
				let steering = null;
				const scenario = await sampleScenario(line.name, {
					count: line.seconds, intervalMs: 1000, prepareMs: kSettleLimitMs,
					prepare: async () => {
						slowestAnswerMs = 0;
						await settleGround(game, line);
						if (slowestAnswerMs > kSlowAnswerMs) log(`${line.name}: the game stood still for ${(slowestAnswerMs / 1000).toFixed(1)} s on the way to its start, which no line counts`);
						sampler.read(); // the settling's load is not the pan's
						await game.pan(setsOut(line));
						await game.startRecording();
						from = await game.place();
						steering = steer(game, line);
					},
				}).finally(() => steering?.stop());
				const way = await steering.stop();
				const to = await game.place();
				const recorded = await game.stopRecording();
				await game.halt();
				const frames = firstSeconds(recorded, line.seconds);
				scenario.ownClocks = true;
				scenario.unmade = panSummary(frames);
				scenario.covered = metresAlong([from, ...way, to], recorded);
				const { worstPct, meanPct, framesWithUnmade, frameMs } = scenario.unmade;
				const { metres, seconds } = scenario.covered;
				log(`${''.padEnd(18)} unmade worst=${worstPct.toFixed(1)}% mean=${meanPct.toFixed(2)}% in ${framesWithUnmade} of ${frames.length} frames, `
					+ `frame p50=${frameMs.p50.toFixed(2)}ms p99=${frameMs.p99.toFixed(2)}ms max=${frameMs.max.toFixed(1)}ms, `
					+ `covered ${metres.toFixed(0)} m in ${seconds.toFixed(1)} s`);
			}
		}
	} finally {
		sampler.stop();
		processWatch.stop();
		if (holding) await control('gpuhold&value=0').catch(() => {});
		// A pan that failed leaves the game recording every frame; after one that didn't there is nothing to stop, a 400
		if (pan) await control('unmadeground&op=stop').catch(() => {});
		await control('vsync&value=1').catch(() => {});
		if (reveal) await getJsonIfPresent(`${base}/api/dev/reveal?on=0`).catch(() => {});
		await camera(`x=${x}&y=${y}&zoom=3&panx=0&pany=0`).catch(() => {});
	}

	const reasons = voidReasons(scenarios);
	const testBaseBuilt = built && { buildings: built.buildings, walls: built.walls.length, doors: built.doors.length, colonists: built.colonists };
	return { x, y, gpuHold, reveal, revealVerb, testBase: testBaseBuilt, when: new Date().toISOString(), void: reasons.length > 0, voidReasons: reasons, scenarios };
}
