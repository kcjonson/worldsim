// node --test scripts/perf/bench.test.mjs
import assert from 'node:assert/strict';
import test from 'node:test';
import { readReport } from './bench.mjs';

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

test('a skipped benchmark is named, never timed', () => {
	const skip = { skipped: true, skip_message: 'no planet (WORLDSIM_PLANET)', real_time: 0, cpu_time: 0 };
	for (const repetitions of [1, 3]) {
		const json = { benchmarks: [run('BM_Real', 0, skip), run('BM_Real', 0, skip), run('BM_A', 2), aggregate('BM_A', 'median', 2)] };
		const { benchmarks, skipped } = readReport(json, repetitions);
		assert.deepEqual(benchmarks.map((entry) => entry.name), ['BM_A']);
		assert.deepEqual(skipped, [{ name: 'BM_Real', message: 'no planet (WORLDSIM_PLANET)' }]);
	}
});
