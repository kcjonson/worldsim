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

// The lines of the table for one run: [{ line, value, unit, digits }]. `views` and `pan` are captures;
// a frame is the median of its samples, its graphics and main-thread times apart, because at a light
// view the frame itself reads the 120 fps cap.
export function budgetLines({ loadSeconds, afterLoading, highestInPan, views, pan, routes }) {
	const lines = [];
	const add = (line, value, unit, digits) => lines.push({ line, value, unit, digits });
	add('Loading Quick Start', mean(loadSeconds), 's', 2);
	add("The process's memory, after loading", afterLoading.processMb, 'MB', 0);
	add("The process's memory, highest in the pan", highestInPan.processMb, 'MB', 0);
	add("The graphics card's memory, after loading", afterLoading.graphicsMb, 'MB', 0);
	add("The graphics card's memory, highest in the pan", highestInPan.graphicsMb, 'MB', 0);
	for (const [view, capture] of Object.entries(views)) {
		for (const { scenario, samples } of capture.scenarios) {
			const name = `Frame time, ${view} at zoom ${scenario.replace('idle zoom=', '')}`;
			add(`${name}: whole frame`, median(samples.map((sample) => sample.frameTimeMs)), 'ms', 2);
			add(`${name}: graphics card`, median(samples.map((sample) => sample.gpuMs)), 'ms', 2);
			add(`${name}: main thread`, median(samples.map((sample) => sample.sceneUpdateMs + sample.sceneRenderMs)), 'ms', 2);
		}
	}
	for (const { name, realTimeMs, ticks } of routes) {
		const colonists = name.split('/')[1];
		const who = `Route, asking to first step, ${colonists === '1' ? 'one colonist' : `${colonists} at once`}`;
		add(who, realTimeMs, 'ms', 2);
		add(`${who}, in game ticks`, ticks, '', 1);
	}
	for (const { scenario, unmade } of pan.scenarios) {
		const name = `Panning at zoom ${scenario.replace('pan zoom=', '')}`;
		add(`${name}: unmade ground, worst`, unmade.worstPct, '% of the screen', 1);
		add(`${name}: unmade ground, mean`, unmade.meanPct, '% of the screen', 2);
		add(`${name}: frames with any`, (100 * unmade.framesWithUnmade) / unmade.frames, `% of frames`, 1);
		add(`${name}: frame, median`, unmade.frameMs.p50, 'ms', 2);
		add(`${name}: frame, 99th percentile`, unmade.frameMs.p99, 'ms', 2);
		add(`${name}: frame, longest`, unmade.frameMs.max, 'ms', 1);
	}
	return lines;
}

// One row a line, a column a run, and how far the runs lie apart as a share of their mean
export function budgetTable(runs) {
	const columns = runs.map(budgetLines);
	const rows = columns[0].map(({ line, unit, digits }, i) => {
		const values = columns.map((lines) => lines[i].value);
		const middle = mean(values);
		const apart = middle === 0 ? 0 : (100 * (Math.max(...values) - Math.min(...values))) / middle;
		const cells = values.map((value) => `${value.toFixed(digits)}${unit ? ` ${unit}` : ''}`);
		return `| ${line} | ${cells.join(' | ')} | ${values.length > 1 ? `${apart.toFixed(0)}%` : ''} |`;
	});
	return [`| What | ${runs.map((_, i) => `Run ${i + 1}`).join(' | ')} | Apart |`, `|---|${runs.map(() => '---|').join('')}---|`, ...rows].join('\n');
}
