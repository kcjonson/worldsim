// node --test scripts/perf/capture.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { parseLoadLine, voidReasons } from './capture.mjs';

const context = { gamePid: 200, cpuCount: 10 };
const total = '"\\\\HOST\\Processor(_Total)\\% Processor Time"';
const game = '"\\\\HOST\\Process V2(world-sim:200)\\% Processor Time"';
const gpu = (pid) => `"\\\\HOST\\GPU Engine(pid_${pid}_luid_0x0_0x1_phys_0_eng_0_engtype_3D)\\Utilization Percentage"`;
const line = (cells) => cells.map((cell) => (cell.startsWith('"') ? cell : `"${cell}"`)).join(',');

test('a sample off P0 voids a scenario under the hold, and not one on its own clocks', () => {
	const scenario = (own) => ({ ...own, samples: [{ pstate: 'P2', foreignCpuPct: 1, foreignGpuPct: 1 }], foreignProcesses: [], processChecks: 1 });
	assert.deepEqual(voidReasons([scenario({}), scenario({ ownClocks: true })]), ['1 of 1 samples off P0']);
	assert.deepEqual(voidReasons([scenario({ ownClocks: true })]), []);
});

test("off the hold, other processes' GPU use counts as a share of the card at full clock", () => {
	const scenario = (own, foreignGpuPct, gpuClockMHz) => ({ ...own, samples: [{ pstate: 'P0', gpuClockMHz, gpuMaxClockMHz: 2000, foreignCpuPct: 1, foreignGpuPct }], foreignProcesses: [], processChecks: 1 });
	assert.deepEqual(voidReasons([scenario({ ownClocks: true }, 20, 500)]), []);
	assert.equal(voidReasons([scenario({ ownClocks: true }, 20, 1900)]).length, 1);
	assert.equal(voidReasons([scenario({}, 20, 500)]).length, 1);
});

test('the game is told from other load by PID', () => {
	const { header } = parseLoadLine(line(['"(PDH-CSV 4.0)"', total, game, gpu(100), gpu(200)]), null, context);
	const { row } = parseLoadLine(line(['11/16/2026 02:29:00.000', '12', '90', '5', '80']), header, context);
	assert.deepEqual(row, { foreignCpuPct: 3, foreignGpuPct: 5 });
});

test('real load on another process still counts', () => {
	const { header } = parseLoadLine(line(['"(PDH-CSV 4.0)"', total, game, gpu(100), gpu(200)]), null, context);
	const { row } = parseLoadLine(line(['11/16/2026 02:29:00.000', '40', '90', '70', '80']), header, context);
	assert.deepEqual(row, { foreignCpuPct: 31, foreignGpuPct: 70 });
});

test('the -1 of a counter whose process exited is no reading, so it hides no load', () => {
	const { header } = parseLoadLine(line(['"(PDH-CSV 4.0)"', total, game, gpu(100), gpu(101), gpu(102), gpu(200)]), null, context);
	const { row } = parseLoadLine(line(['11/16/2026 02:29:00.000', '12', '90', '15', '-1', '-1', '80']), header, context);
	assert.deepEqual(row, { foreignCpuPct: 3, foreignGpuPct: 15 });
	assert.equal(parseLoadLine(line(['11/16/2026 02:29:00.000', '-1', '90', '15', '0', '0', '80']), header, context), null);
});

// typeperf left Processor(_Total) out of its header but not its rows, so the game's GPU use read
// as another process's and the total CPU as nothing (the 2026-11-16 river voids)
test('a header that names fewer columns than its rows carry is never read against', () => {
	assert.deepEqual(parseLoadLine(line(['"(PDH-CSV 4.0)"', game, gpu(100), gpu(200)]), null, context), { misaligned: true });
	const { header } = parseLoadLine(line(['"(PDH-CSV 4.0)"', total, game, gpu(100)]), null, context);
	assert.deepEqual(parseLoadLine(line(['11/16/2026 02:29:00.000', '12', '90', '5', '80']), header, context), { misaligned: true });
});
