// The budget table of docs/technical/world-coordinates.md 13.1, measured: what one run of the game reads
// for each of its lines, and the table over the runs. scripts/perf.mjs (budget) launches and gathers.

import { startTypeperf } from './capture.mjs';

const kMebibyte = 1024 * 1024;

// One typeperf line of the memory watch, as parseLoadLine answers one of the load watch's: the process's
// private bytes, and the dedicated bytes the driver says it holds, summed over its adapters.
export function parseMemoryLine(line, columns) {
	if (!line.startsWith('"')) return null;
	const cells = line.slice(1, -1).split('","');
	if (cells[0].startsWith('(PDH-CSV')) {
		const header = cells.map((name) => (name.includes('\\Process V2(') ? 'processMb' : name.includes('\\GPU Process Memory(') ? 'graphicsMb' : null));
		return header.includes('processMb') && header.includes('graphicsMb') ? { header } : { misaligned: true };
	}
	if (!columns) return null;
	if (cells.length !== columns.length) return { misaligned: true };
	const row = { processMb: 0, graphicsMb: 0 };
	cells.forEach((cell, i) => {
		const value = Number(cell);
		if (columns[i] !== null && Number.isFinite(value) && value > 0) row[columns[i]] += value / kMebibyte;
	});
	// A counter that reads nothing is no reading
	return row.processMb > 0 && row.graphicsMb > 0 ? { row } : null;
}

// Watches a game's memory once a second; take() answers the readings since the last take
export const startMemoryWatch = (gamePid, gameImage = 'world-sim') => startTypeperf([
	`\\Process V2(${gameImage}:${gamePid})\\Private Bytes`,
	`\\GPU Process Memory(pid_${gamePid}_*)\\Dedicated Usage`,
], parseMemoryLine);

const median = (values) => [...values].sort((a, b) => a - b)[Math.floor(values.length / 2)];
const mean = (values) => values.reduce((total, value) => total + value, 0) / values.length;

export function memoryReading(rows, pick) {
	if (rows.length === 0) throw new Error("the game's memory went unread (no typeperf readings)");
	const of = { typical: median, highest: (values) => Math.max(...values) }[pick];
	return { processMb: of(rows.map((row) => row.processMb)), graphicsMb: of(rows.map((row) => row.graphicsMb)) };
}

// The pans of a run, by the capture each is in, and what the table calls them
const kPans = { pan: 'Pan', turn: 'Sharp turn', explored: 'Pan over explored ground', colony: 'Pan over the colony' };

// The lines of the table for one run: [{ line, values, unit, digits }], a line's values read together. A run of one
// layer has only that one's.
// `views` and `pan` are captures. A frame is the median of its samples, with its graphics and main-thread
// times beside it, because at a light view the frame itself reads the 120 fps cap.
export function budgetLines({ loadSeconds, highestLoading, afterLoading, highestInPan, views = {}, routes = [], town, ...pans }) {
	const lines = [];
	const add = (line, unit, digits, ...values) => lines.push({ line, unit, digits, values });
	add('Loading Quick Start', 's', 2, mean(loadSeconds));
	if (highestInPan) {
		add("The process's memory: highest while loading / after loading / highest in the pan", 'MB', 0, highestLoading.processMb, afterLoading.processMb, highestInPan.processMb);
		add("The graphics card's memory: highest while loading / after loading / highest in the pan", 'MB', 0, highestLoading.graphicsMb, afterLoading.graphicsMb, highestInPan.graphicsMb);
	}
	for (const [view, capture] of Object.entries(views)) {
		for (const { scenario, samples } of capture.scenarios) {
			add(`Frame, ${view} at zoom ${scenario.replace('idle zoom=', '')}: whole / graphics card / main thread`, 'ms', 2,
				median(samples.map((sample) => sample.frameTimeMs)),
				median(samples.map((sample) => sample.gpuMs)),
				median(samples.map((sample) => sample.sceneUpdateMs + sample.sceneRenderMs)));
		}
	}
	for (const { name, realTimeMs, ticks } of routes) {
		const colonists = name.split('/')[1];
		const who = colonists === '1' ? 'one colonist' : `${colonists} at once`;
		add(`Route from asking to the first step, ${who}`, 'ms', 3, realTimeMs);
		add(`The same, ${who}`, 'game ticks', 1, ticks);
	}
	const scenarios = Object.entries(kPans).flatMap(([key, title]) => (pans[key]?.scenarios ?? []).map((scenario) => ({ title, ...scenario })));
	for (const { title, scenario, samples, unmade, covered } of scenarios) {
		const name = `${title} at zoom ${scenario.replace(/^.*zoom=/, '')}`;
		add(`${name}, unmade ground: worst / mean`, '% of the screen', 2, unmade.worstPct, unmade.meanPct);
		add(`${name}, frames with any`, `of ${unmade.frames}`, 0, unmade.framesWithUnmade);
		add(`${name}, frame: median / 99th percentile / longest`, 'ms', 1, unmade.frameMs.p50, unmade.frameMs.p99, unmade.frameMs.max);
		add(`${name}, of the median frame: update / render / graphics card`, 'ms', 2,
			median(samples.map((sample) => sample.sceneUpdateMs)),
			median(samples.map((sample) => sample.sceneRenderMs)),
			median(samples.map((sample) => sample.gpuMs)));
		add(`${name}, ground covered`, 'm/s', 0, covered.metres / covered.seconds);
	}
	if (town) add('Colonists at work: before the pans / after', `of ${town.atStart.of}`, 0, town.atStart.working, town.atEnd.working);
	return lines;
}

// How far the runs lie apart, as a share of their mean
function spreadPct(values) {
	const middle = mean(values);
	return middle === 0 ? 0 : (100 * (Math.max(...values) - Math.min(...values))) / middle;
}

// Why a budget's figures can't be used: a void run, or a machine found busy between or after runs. Empty when they can.
export function unusableReasons(runs, checks) {
	return [
		...runs.flatMap((run, i) => run.voidReasons.map((reason) => `run ${i + 1}: ${reason}`)),
		...checks.flatMap((check, i) => (check.verdict === 'busy' ? [`the machine was busy ${i === 0 ? 'before run 1' : `after run ${i}`}`] : [])),
	];
}

// One row a line, a column a run, and each value's spread, under a warning when there are reasons not to use it
export function budgetTable(runs, unusable = []) {
	const columns = runs.map(budgetLines);
	const rows = columns[0].map(({ line, digits, values }, row) => {
		const cells = columns.map((lines) => `${lines[row].values.map((value) => value.toFixed(digits)).join(' / ')} ${lines[row].unit}`);
		const apart = values.map((_, i) => `${spreadPct(columns.map((lines) => lines[row].values[i])).toFixed(0)}%`);
		return `| ${line} | ${cells.join(' | ')} | ${runs.length > 1 ? apart.join(' / ') : ''} |`;
	});
	const warning = unusable.length > 0 ? [`**Not to be used:** ${unusable.join('; ')}`, ''] : [];
	return [...warning, `| What | ${runs.map((_, i) => `Run ${i + 1}`).join(' | ')} | Apart |`, `|---|${runs.map(() => '---|').join('')}---|`, ...rows].join('\n');
}
