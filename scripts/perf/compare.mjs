// The perf verdict: base against tip, each a list of captures of one view taken the same night.
// docs/testing/nightly-perf-batch.md, R5. The numbers here are the thresholds that spec names.

export const kNoiseMultiple = 3;      // regressed: worse than base by more than this many times the noise
export const kMinDeltaMs = 0.02;      // and by at least this, so two identical runs don't make noise zero
export const kMajorDeltaMs = 0.25;    // major: worse by more than this
export const kMajorShare = 0.10;      // and by more than this share of base
export const kBenchMinShare = 0.05;   // a benchmark regressed: past the noise and by at least this share of base (two builds of
                                      // unchanged code differ by 2 to 3% from layout alone)
export const kBenchMajorShare = 0.25; // major: slower by more than this share

// A night's capture or benchmark file: <sha12>-<item>-<run>.json. An item's name can prefix another's
// (river, river-cover), so a night's files are picked by the whole name, never a prefix.
export const nightFileName = (sha, item, run) => `${sha.slice(0, 12)}-${item}-${run}.json`;
export const isNightFile = (name, sha, item) => name.startsWith(`${sha.slice(0, 12)}-${item}-`) && /^\d+\.json$/.test(name.slice(sha.slice(0, 12).length + item.length + 2));

const kTimings = ['frameTimeMs', 'p99Ms', 'gpuMs', 'tileGpuMs', 'tileMs', 'entityMs', 'updateMs', 'sceneUpdateMs', 'sceneRenderMs'];
const kMajorTimings = ['frameTimeMs', 'gpuMs', 'tileGpuMs'];
const kCounts = ['drawCalls', 'triangles', 'uprightDrawCalls', 'uprightTriangles', 'entityCount', 'chunks'];
const kWorstOfRun = ['p99Ms', 'spikes33', ...kCounts];

// Captures before the Node port were a bare array of scenarios
export function normalizeCapture(json) {
	return Array.isArray(json) ? { void: false, voidReasons: [], scenarios: json } : json;
}

function runValue(scenario, metric) {
	const values = scenario.samples.map((sample) => sample[metric]).filter((value) => Number.isFinite(value));
	if (values.length === 0) return null;
	if (kWorstOfRun.includes(metric)) return Math.max(...values);
	values.sort((a, b) => a - b);
	return values[Math.floor(values.length / 2)];
}

const mean = (values) => values.reduce((total, value) => total + value, 0) / values.length;
const spread = (values) => Math.max(...values) - Math.min(...values);

const numbers = (entries) => entries.map((entry) => entry.value);

// The spread between unloaded runs of one SHA. Load inflates a void run, and a spread that wide
// would pass a slower tip as clean. Null when neither SHA has two unloaded runs.
function noiseOf(...sides) {
	const spreads = sides
		.map((entries) => numbers(entries.filter((entry) => !entry.void)))
		.filter((values) => values.length > 1)
		.map(spread);
	return spreads.length > 0 ? Math.max(...spreads) : null;
}

// baseEntries and tipEntries: one { value, void } per run
function compareCell(baseEntries, tipEntries, metric) {
	const base = mean(numbers(baseEntries));
	const tip = mean(numbers(tipEntries));
	const delta = tip - base;
	const noise = noiseOf(baseEntries, tipEntries);
	const share = base > 0 ? delta / base : 0;
	const pastMajor = Math.abs(delta) > kMajorDeltaMs && Math.abs(share) > kMajorShare;
	// With no noise to measure against, only a step the size of a major one counts
	const moved = noise !== null ? Math.abs(delta) > Math.max(kNoiseMultiple * noise, kMinDeltaMs) : pastMajor;
	const regressed = moved && delta > 0;
	return {
		metric, base, tip, delta, share, noise,
		regressed,
		improved: moved && delta < 0,
		major: regressed && pastMajor && kMajorTimings.includes(metric),
	};
}

// baseRuns and tipRuns: captures (normalized) of the same view. Answers the cells that moved, the
// counts for context, and a verdict: "clean", "regressed", "major" or "inconclusive".
export function compareRuns(baseRuns, tipRuns) {
	const names = baseRuns[0].scenarios.map((scenario) => scenario.scenario)
		.filter((name) => [...baseRuns, ...tipRuns].every((run) => run.scenarios.some((scenario) => scenario.scenario === name)));
	// Nothing compared is not a clean result
	if (names.length === 0) throw new Error('the base and tip captures share no scenario, so there is nothing to compare');
	const find = (run, name) => run.scenarios.find((scenario) => scenario.scenario === name);
	const entriesOf = (runs, name, metric) => runs
		.map((run) => ({ value: runValue(find(run, name), metric), void: Boolean(run.void) }))
		.filter((entry) => entry.value !== null);
	const valuesOf = (runs, name, metric) => numbers(entriesOf(runs, name, metric));

	const scenarios = names.map((name) => {
		const cells = [];
		for (const metric of kTimings) {
			const baseEntries = entriesOf(baseRuns, name, metric);
			const tipEntries = entriesOf(tipRuns, name, metric);
			if (baseEntries.length > 0 && tipEntries.length > 0) cells.push(compareCell(baseEntries, tipEntries, metric));
		}
		const counts = {};
		for (const metric of kCounts) {
			const baseValues = valuesOf(baseRuns, name, metric);
			const tipValues = valuesOf(tipRuns, name, metric);
			if (baseValues.length > 0 && tipValues.length > 0) counts[metric] = { base: Math.max(...baseValues), tip: Math.max(...tipValues) };
		}
		// New 33 ms spikes while scrolling: every tip run spiked more than every base run
		let newSpikes = false;
		if (name.startsWith('scroll')) {
			const baseSpikes = valuesOf(baseRuns, name, 'spikes33');
			const tipSpikes = valuesOf(tipRuns, name, 'spikes33');
			newSpikes = baseSpikes.length > 0 && tipSpikes.length > 0 && Math.min(...tipSpikes) > Math.max(...baseSpikes);
			counts.spikes33 = { base: Math.max(...baseSpikes, 0), tip: Math.max(...tipSpikes, 0) };
		}
		return { scenario: name, cells, counts, newSpikes };
	});

	const anyMajor = scenarios.some((scenario) => scenario.newSpikes || scenario.cells.some((cell) => cell.major));
	const anyRegressed = scenarios.some((scenario) => scenario.cells.some((cell) => cell.regressed));
	return { ...settle(anyMajor ? 'major' : anyRegressed ? 'regressed' : 'clean', baseRuns, tipRuns), scenarios };
}

// Load only ever makes a run slower. A loaded tip can't confirm a regression, and a loaded
// base can't confirm there isn't one.
function settle(found, baseRuns, tipRuns) {
	const baseVoid = baseRuns.some((run) => run.void);
	const tipVoid = tipRuns.some((run) => run.void);
	const unconfirmed = (tipVoid && found !== 'clean') || (baseVoid && found === 'clean');
	return { verdict: unconfirmed ? 'inconclusive' : found, found, baseVoid, tipVoid, baseRuns: baseRuns.length, tipRuns: tipRuns.length };
}

// baseRuns and tipRuns: runs of one benchmark executable (scripts/perf/bench.mjs). One cell a
// benchmark, on real time. Benchmarks run from nanoseconds to seconds, so the thresholds are
// shares of base, where a frame capture's are milliseconds.
export function compareBenchRuns(baseRuns, tipRuns) {
	const runs = [...baseRuns, ...tipRuns];
	// Runs of different cases or repetitions time different things
	const setup = (run) => `filter ${run.filter ?? 'none'}, ${run.repetitions ?? 1} repetition(s)`;
	for (const run of runs) {
		if (setup(run) !== setup(runs[0])) throw new Error(`the runs differ in what they ran: ${setup(runs[0])} against ${setup(run)}`);
	}
	// A benchmark skipped or errored in any run, even one repetition of it (a median still comes from the others), is judged in none
	const errorsOf = (runs, side) => runs.flatMap((run) => (run.errors ?? []).map((entry) => ({ name: entry.name, message: entry.message, side })));
	const errors = [...new Map([...errorsOf(baseRuns, 'base'), ...errorsOf(tipRuns, 'tip')].map((entry) => [`${entry.side} ${entry.name}`, entry])).values()];
	const skipped = [...new Set(runs.flatMap((run) => (run.skipped ?? []).map((entry) => entry.name)))];
	const unjudged = [...skipped, ...errors.map((entry) => entry.name)];
	const names = baseRuns[0].benchmarks.map((entry) => entry.name)
		.filter((name) => !unjudged.includes(name) && runs.every((run) => run.benchmarks.some((entry) => entry.name === name)));
	if (names.length === 0 && unjudged.length === 0) throw new Error('the base and tip runs share no benchmark, so there is nothing to compare');
	const entriesOf = (runs, name) => runs.map((run) => ({ value: run.benchmarks.find((entry) => entry.name === name).realTimeMs, void: Boolean(run.void) }));

	const cells = names.map((name) => {
		const baseEntries = entriesOf(baseRuns, name);
		const tipEntries = entriesOf(tipRuns, name);
		const base = mean(numbers(baseEntries));
		const tip = mean(numbers(tipEntries));
		const delta = tip - base;
		const share = base > 0 ? delta / base : 0;
		const noise = noiseOf(baseEntries, tipEntries);
		const pastMajor = Math.abs(share) > kBenchMajorShare;
		const moved = noise !== null ? Math.abs(delta) > Math.max(kNoiseMultiple * noise, kBenchMinShare * base) : pastMajor;
		const regressed = moved && delta > 0;
		return { benchmark: name, base, tip, delta, share, noise, regressed, improved: moved && delta < 0, major: regressed && pastMajor };
	});

	const found = cells.some((cell) => cell.major) ? 'major' : cells.some((cell) => cell.regressed) ? 'regressed' : 'clean';
	const settled = settle(found, baseRuns, tipRuns);
	// With no benchmark judged, nothing was found, clean included. A tip at fault is retried the next night; a fault
	// only the base has would be there every night, so it is unjudged and the night goes on.
	if (cells.length === 0) {
		const tipAtFault = tipRuns.some((run) => run.errors?.length > 0 || run.skipped?.length > 0);
		Object.assign(settled, {
			verdict: tipAtFault ? 'inconclusive' : 'unjudged',
			found: null,
			reason: `no benchmark could be judged, and the tip errored or skipped ${tipAtFault ? 'some' : 'none'}`,
		});
	}
	return { ...settled, cells, skipped, errors };
}

// A cover capture of a base with no cover against a tip with one (or the reverse) differs in what
// is drawn, not in how fast it draws it. Answers why it can't be judged, or null when both sides
// have the same thing. Captures from before `revealVerb` was recorded count as having no cover.
export function coverUnjudged(baseRuns, tipRuns) {
	const baseCover = baseRuns.every((run) => run.revealVerb === true);
	const tipCover = tipRuns.every((run) => run.revealVerb === true);
	if (baseCover === tipCover) return null;
	return baseCover ? 'the tip has no player visibility cover and the base does' : 'the base predates the player visibility cover and the tip draws it';
}

// A town capture times the scripted base (/api/dev/test-base). Two captures of different bases, or one with a base and one
// without, time different scenes. Answers why it can't be judged, or null when no capture has a base or every base is the
// same size. Colonist counts are not compared: they walk off on their own.
export function baseUnjudged(baseRuns, tipRuns) {
	const runs = [...baseRuns, ...tipRuns];
	if (!runs.some((run) => run.testBase)) return null;
	const sizeOf = (run) => (run.testBase ? `${run.testBase.buildings} buildings, ${run.testBase.walls} walls, ${run.testBase.doors} doors` : 'no base');
	const sizes = [...new Set(runs.map(sizeOf))];
	return sizes.length === 1 ? null : `the captures' test bases differ (${sizes.join(' against ')})`;
}

// "unjudged" is a cell nothing could be decided about, by design: it never blocks a night or starts a revert
const kVerdictRank = ['unjudged', 'clean', 'regressed', 'inconclusive', 'major'];
export const worstVerdict = (verdicts) => verdicts.reduce((worst, verdict) => (kVerdictRank.indexOf(verdict) > kVerdictRank.indexOf(worst) ? verdict : worst), 'clean');

export const unjudgedToMarkdown = (name, reason) => `### ${name}: unjudged (${reason}; no verdict, no revert)`;

function heading(name, result) {
	if (result.verdict === 'unjudged') return unjudgedToMarkdown(name, result.reason);
	if (result.verdict !== 'inconclusive') return `### ${name}: ${result.verdict}`;
	const why = result.incomplete ?? result.reason ?? `${result.tipVoid ? 'tip' : 'base'} run was loaded`;
	return `### ${name}: inconclusive (${result.found === null ? '' : `found ${result.found}; `}${why})`;
}

// One row a benchmark
export function benchToMarkdown(target, result) {
	const time = (value) => (value === null ? 'n/a' : value.toPrecision(4));
	const lines = [
		heading(`${target} benchmarks`, result),
		'',
		`${result.baseRuns} base and ${result.tipRuns} tip runs. Real time in ms; \`!\` regressed, \`!!\` major, \`+\` improved.`,
		'',
		'| Benchmark | base | tip | change | noise |',
		'|---|---|---|---|---|',
	];
	for (const cell of result.cells) {
		const flag = cell.major ? ' `!!`' : cell.regressed ? ' `!`' : cell.improved ? ' `+`' : '';
		lines.push(`| ${cell.benchmark} | ${time(cell.base)} | ${time(cell.tip)} | ${(100 * cell.share).toFixed(1)}%${flag} | ${time(cell.noise)} |`);
	}
	if (result.errors.length > 0) lines.push('', 'Errored, a failure of the benchmark or of what it checks:', '', ...result.errors.map((entry) => `- ${entry.name} (${entry.side}): ${entry.message}`));
	if (result.skipped.length > 0) lines.push('', `Skipped, so not judged: ${result.skipped.join(', ')}.`);
	return lines.join('\n');
}

// One table per view: every scenario's major timings, flagged where they moved
export function toMarkdown(view, result) {
	const fixed = (value) => (value === null ? 'n/a' : value.toFixed(2));
	const lines = [
		heading(view, result),
		'',
		`${result.baseRuns} base and ${result.tipRuns} tip runs. Times in ms as base / tip (noise); \`!\` regressed, \`!!\` major, \`+\` improved.`,
		'',
		'| Scenario | frame p50 | gpuMs | tileGpuMs | draws | triangles | upright draws |',
		'|---|---|---|---|---|---|---|',
	];
	for (const scenario of result.scenarios) {
		const timing = (metric) => {
			const cell = scenario.cells.find((candidate) => candidate.metric === metric);
			if (!cell) return 'n/a';
			const flag = cell.major ? ' `!!`' : cell.regressed ? ' `!`' : cell.improved ? ' `+`' : '';
			return `${fixed(cell.base)} / ${fixed(cell.tip)} (${fixed(cell.noise)})${flag}`;
		};
		const count = (metric) => (scenario.counts[metric] ? `${scenario.counts[metric].base} / ${scenario.counts[metric].tip}` : 'n/a');
		lines.push(`| ${scenario.scenario}${scenario.newSpikes ? ' `!! new 33 ms spikes`' : ''} | ${timing('frameTimeMs')} | ${timing('gpuMs')} | ${timing('tileGpuMs')} | ${count('drawCalls')} | ${count('triangles')} | ${count('uprightDrawCalls')} |`);
	}
	const others = result.scenarios.flatMap((scenario) => scenario.cells
		.filter((cell) => (cell.regressed || cell.improved) && !['frameTimeMs', 'gpuMs', 'tileGpuMs'].includes(cell.metric))
		.map((cell) => `- ${scenario.scenario}, ${cell.metric}: ${fixed(cell.base)} to ${fixed(cell.tip)} (noise ${fixed(cell.noise)})`));
	if (others.length > 0) lines.push('', 'Other timings that moved:', ...others);
	return lines.join('\n');
}
