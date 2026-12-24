// Times the round planet's ground against today's: GPU milliseconds a draw, at every zoom, on dry ground, edges, and a river,
// at three spots each. Each spot is a pair of views picked to have as much of them near an edge, under water, and near a shore;
// those shares are printed with the times, and a pair that is further apart than `tolerance` has `alike` false.
// Usage: node scripts/walk-times.mjs [--dir build/apps/world-sim/RelWithDebInfo] [--port 8167]
// Launches world-sim's walk scene behind the other windows, prints one JSON document, and closes the game.
// Read docs/testing/README.md, "Performance", first: the numbers mean nothing unless both machine readings say idle.

import { spawn } from 'node:child_process';
import path from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { parseArgs } from 'node:util';
import { readMachineLoad } from './machine-load.mjs';

const kTimeoutMs = 15 * 60 * 1000;

const { values } = parseArgs({
	options: { dir: { type: 'string', default: 'build/apps/world-sim/RelWithDebInfo' }, port: { type: 'string', default: '8167' } },
});
const base = `http://127.0.0.1:${values.port}`;

async function getJson(url) {
	const response = await fetch(url, { signal: AbortSignal.timeout(10_000) });
	if (!response.ok) throw new Error(`${url}: ${response.status} ${await response.text()}`);
	return response.json();
}

async function until(what, read, exited) {
	const deadline = Date.now() + kTimeoutMs;
	while (Date.now() < deadline) {
		if (exited()) throw new Error(`the game ended before ${what}`);
		const answer = await read().catch(() => null);
		if (answer) return answer;
		await sleep(500);
	}
	throw new Error(`gave up waiting for ${what}`);
}

if (await getJson(`${base}/api/state?what=scene`).catch(() => null)) throw new Error(`something already answers on port ${values.port}`);

const loadBefore = await readMachineLoad();
const folder = path.resolve(values.dir);
const game = spawn(
	path.join(folder, process.platform === 'win32' ? 'world-sim.exe' : 'world-sim'),
	['--scene=walk', '--background', '--no-settings', '--http-port', values.port],
	{ cwd: folder, stdio: 'ignore' },
);
let hasExited = false;
game.on('exit', () => { hasExited = true; });
game.on('error', () => { hasExited = true; });

let answer;
try {
	const exited = () => hasExited;
	await until('the ground was baked', async () => (await getJson(`${base}/api/state?what=walk`)).ready, exited);
	await getJson(`${base}/api/control?action=walktimes`);
	answer = await until('the times were taken', async () => {
		const state = await getJson(`${base}/api/state?what=walktimes`);
		process.stderr.write(`${state.times.length} of ${state.count} timed\r`);
		return state.running ? null : state;
	}, exited);
	if (answer.error) throw new Error(answer.error);
} finally {
	await fetch(`${base}/api/control?action=exit`).catch(() => {});
	if (!hasExited) await Promise.race([new Promise((resolve) => game.on('exit', resolve)), sleep(10_000)]);
	if (!hasExited) game.kill();
}
const loadAfter = await readMachineLoad();
const { tolerance, times } = answer;
const unlike = times.filter((entry) => !entry.alike);
process.stderr.write(`${times.length - unlike.length} of ${times.length} pairs of views are alike, to within ${tolerance} of a view\n`);
for (const { kind, zoom, new: ours, today } of unlike) {
	const shares = (side) => `edge ${side.edge}, water ${side.water}, shore ${side.shore}`;
	process.stderr.write(`not alike: ${kind} at zoom ${zoom}: ${shares(ours)} against today's ${shares(today)}\n`);
}
console.log(JSON.stringify({ loadBefore, loadAfter, tolerance, times }, null, '\t'));
