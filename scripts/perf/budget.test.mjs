// node --test scripts/perf/budget.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { budgetTable, memoryReading, parseMemoryLine, unusableReasons } from './budget.mjs';

const line = (cells) => cells.map((cell) => `"${cell}"`).join(',');
const kMebibyte = 1024 * 1024;
const processName = '\\\\HOST\\Process V2(world-sim:200)\\Private Bytes';
const graphicsName = (adapter) => `\\\\HOST\\GPU Process Memory(pid_200_luid_0x0_${adapter}_phys_0)\\Dedicated Usage`;

test("a memory reading sums the game's adapters, and one that doesn't line up or reads nothing is none", () => {
	const { header } = parseMemoryLine(line(['(PDH-CSV 4.0)', processName, graphicsName('0x1'), graphicsName('0x2')]), null);
	assert.deepEqual(parseMemoryLine(line(['01:00', 900 * kMebibyte, 500 * kMebibyte, 20 * kMebibyte]), header), { row: { processMb: 900, graphicsMb: 520 } });
	assert.deepEqual(parseMemoryLine(line(['01:00', 1, 2, 3, 4]), header), { misaligned: true });
	assert.equal(parseMemoryLine(line(['01:00', 900 * kMebibyte, ' ', '-1']), header), null);
	assert.deepEqual(parseMemoryLine(line(['(PDH-CSV 4.0)', processName]), null), { misaligned: true });
	const rows = [{ processMb: 1, graphicsMb: 9 }, { processMb: 5, graphicsMb: 2 }, { processMb: 3, graphicsMb: 4 }];
	assert.deepEqual(memoryReading(rows, 'typical'), { processMb: 3, graphicsMb: 4 });
	assert.deepEqual(memoryReading(rows, 'highest'), { processMb: 5, graphicsMb: 9 });
	assert.throws(() => memoryReading([], 'highest'), /unread/);
});

test('the table has a row a line, a column a run, and how far the runs lie apart', () => {
	const run = (load, gpuMs) => ({
		loadSeconds: [load, load + 1],
		highestLoading: { processMb: 950, graphicsMb: 600 },
		afterLoading: { processMb: 900, graphicsMb: 500 },
		highestInPan: { processMb: 1000, graphicsMb: 700 },
		views: { river: { scenarios: [{ scenario: 'idle zoom=3', samples: [1, 2, 9].map((times) => ({ frameTimeMs: 8, gpuMs: gpuMs * times, sceneUpdateMs: 1, sceneRenderMs: 2 })) }] } },
		routes: [{ name: 'BM_OrderToFirstStep/20/iterations:64/manual_time', realTimeMs: 5, ticks: 3 }],
		pan: { scenarios: [{ scenario: 'pan zoom=0.25', samples: [{ sceneUpdateMs: 4, sceneRenderMs: 5, gpuMs: 6 }], unmade: { worstPct: 50, meanPct: 0, framesWithUnmade: 1, frames: 4, frameMs: { p50: 8, p99: 20, max: 40 } }, covered: { metres: 1500, seconds: 2 } }] },
	});
	const rows = budgetTable([run(4, 1), run(6, 1.5)]).split('\n');
	assert.equal(rows[0], '| What | Run 1 | Run 2 | Apart |');
	assert.ok(rows.includes('| Loading Quick Start | 4.50 s | 6.50 s | 36% |'));
	assert.ok(rows.includes('| Frame, river at zoom 3: whole / graphics card / main thread | 8.00 / 2.00 / 3.00 ms | 8.00 / 3.00 / 3.00 ms | 0% / 40% / 0% |'));
	assert.ok(rows.includes('| Route from asking to the first step, 20 at once | 5.000 ms | 5.000 ms | 0% |'));
	assert.ok(rows.includes('| Pan at zoom 0.25, unmade ground: worst / mean | 50.00 / 0.00 % of the screen | 50.00 / 0.00 % of the screen | 0% / 0% |'));
	assert.ok(rows.includes('| Pan at zoom 0.25, frames with any | 1 of 4 | 1 of 4 | 0% |'));
	assert.ok(rows.includes('| Pan at zoom 0.25, ground covered | 750 m/s | 750 m/s | 0% |'));
	assert.ok(rows.includes('| Pan at zoom 0.25, of the median frame: update / render / graphics card | 4.00 / 5.00 / 6.00 ms | 4.00 / 5.00 / 6.00 ms | 0% / 0% / 0% |'));
	assert.match(budgetTable([run(4, 1)], ['run 1: loaded']), /^\*\*Not to be used:\*\* run 1: loaded\n\n\| What /);
});

test('a run of one layer has its lines and no other', () => {
	const { pan } = { pan: { scenarios: [{ scenario: 'colony zoom=3', samples: [{ sceneUpdateMs: 4, sceneRenderMs: 5, gpuMs: 6 }], unmade: { worstPct: 0, meanPct: 0, framesWithUnmade: 0, frames: 4, frameMs: { p50: 8, p99: 20, max: 40 } }, covered: { metres: 130, seconds: 2 } }] } };
	const rows = budgetTable([{ loadSeconds: [12], colony: pan, town: { atStart: { working: 9, of: 18 }, atEnd: { working: 8, of: 18 } } }]).split('\n').slice(2);
	assert.equal(rows.length, 7);
	assert.ok(rows.slice(1, 6).every((row) => row.startsWith('| Pan over the colony at zoom 3, ')));
	assert.equal(rows[6], '| Colonists at work: before the pans / after | 9 / 8 of 18 |  |');
});

test('a void run or a busy check makes the figures unusable', () => {
	const idle = { verdict: 'idle' };
	const clean = { voidReasons: [] };
	assert.deepEqual(unusableReasons([clean, clean], [idle, { verdict: 'mostly-idle' }, idle]), []);
	assert.deepEqual(unusableReasons([clean, { voidReasons: ['pan: loaded'] }], [idle, idle, { verdict: 'busy' }]), ['run 2: pan: loaded', 'the machine was busy after run 2']);
});
