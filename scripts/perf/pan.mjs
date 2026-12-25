// A pan at full speed: how much of the screen shows ground that isn't there yet, frame by frame
// (docs/technical/world-coordinates.md 13.1).
//
// A line is one such pan: { name, x, y, zoom, seconds } and the way it goes, one of
//   east, south           straight on
//   legs                  one direction after another, [{ east, south, seconds }]
//   between: [west, east] to and fro between two eastings, setting out west
//
// panGame is everything the pan asks of the game, so the same pan runs over any other ground whose
// scene answers it. Places are metres east and south of the landing; the pan's speed is the game's own,
// the one a held movement key gives, which grows as the view zooms out.

// The zooms a player can reach that differ most: the farthest (zoom 0.25, the widest view and the
// fastest pan), and in to the default (3).
export const kPanZooms = [0.25, 0.5, 1, 3];
export const kPanSeconds = 20;
const kSettleTimeoutMs = 60000;
// Past the last unmade ground on screen, the chunks held beyond its edges are still being made
const kSettledMs = 3000;
export const kSettleLimitMs = kSettleTimeoutMs + 2 * kSettledMs;
// How often a line that turns by its place reads where it is
const kSteerMs = 50;
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export function panGame(getJson, base) {
	const control = (query) => getJson(`${base}/api/control?action=${query}`);
	return {
		stand: ({ x, y, zoom }) => control(`camera&x=${x}&y=${y}&zoom=${zoom}&panx=0&pany=0`),
		// east and south from -1 to 1, held until halt
		pan: ({ east, south }) => control(`camera&panx=${east}&pany=${south}`),
		// Where the camera is, as { x, y }
		place: async () => (await getJson(`${base}/api/state?what=camera`)).center,
		halt: () => control('camera&panx=0&pany=0'),
		// Every frame between the two, as [milliseconds, share of the screen whose ground wasn't drawn, 0 to 1]
		startRecording: () => control('unmadeground&op=start'),
		stopRecording: async () => (await control('unmadeground&op=stop')).frames,
	};
}

// Stands the camera at the pan's start until the whole screen's ground is made
export async function settleGround(game, at) {
	await game.stand(at);
	const deadline = Date.now() + kSettleTimeoutMs;
	for (;;) {
		await game.startRecording();
		await sleep(1000);
		const frames = await game.stopRecording();
		if (frames.length > 0 && frames.every(([, share]) => share === 0)) break;
		if (Date.now() > deadline) throw new Error(`the ground at ${at.x}, ${at.y} was not made after ${kSettleTimeoutMs / 1000} s`);
	}
	await sleep(kSettledMs);
}

// The first `seconds` of a recording, so every pan is as long however long its last sample took. Not the same ground:
// a frame over 250 ms moves the camera by 250 ms only (the App's maxFrameDelta), so a slower game covers less.
export function firstSeconds(frames, seconds) {
	let elapsed = 0;
	const end = frames.findIndex(([ms]) => (elapsed += ms) >= seconds * 1000);
	return end < 0 ? frames : frames.slice(0, end + 1);
}

// The ground a whole recording covered, along the camera's own places from its start to its end
export function metresAlong(places, frames) {
	let metres = 0;
	for (let i = 1; i < places.length; i++) metres += Math.hypot(places[i].x - places[i - 1].x, places[i].y - places[i - 1].y);
	return { metres, seconds: frames.reduce((sum, [ms]) => sum + ms, 0) / 1000 };
}

// The direction a line sets out in
export function setsOut({ east = 0, south = 0, legs, between }) {
	if (between) return { east: -1, south: 0 };
	return legs ? { east: legs[0].east, south: legs[0].south } : { east, south };
}

// Which way a line that goes to and fro heads next, from where it is
export function headingBetween([west, east], heading, x) {
	if (x <= west) return 1;
	return x >= east ? -1 : heading;
}

// Turns a line that has set out wherever it turns, until stop(), which answers the places it was read at on the way
export function steer(game, line, { steerMs = kSteerMs } = {}) {
	const places = [];
	let stopped = false;
	async function follow() {
		if (line.legs) {
			for (let leg = 1, elapsed = 0; leg < line.legs.length && !stopped; leg++) {
				elapsed += line.legs[leg - 1].seconds * 1000;
				while (!stopped && Date.now() - started < elapsed) await sleep(Math.min(steerMs, Math.max(1, elapsed - (Date.now() - started))));
				if (stopped) return;
				await game.pan(line.legs[leg]);
				places.push(await game.place());
			}
		} else if (line.between) {
			let { east } = setsOut(line);
			while (!stopped) {
				await sleep(steerMs);
				const at = await game.place();
				places.push(at);
				const next = headingBetween(line.between, east, at.x);
				if (next !== east && !stopped) await game.pan({ east: next, south: 0 });
				east = next;
			}
		}
	}
	const started = Date.now();
	let failure = null;
	const following = follow().catch((error) => { failure = error; });
	return {
		async stop() {
			stopped = true;
			await following;
			if (failure) throw failure;
			return places;
		},
	};
}

// { seconds, frames, framesWithUnmade, worstPct, meanPct, frameMs: { p50, p99, max } }. The mean is over the
// pan's time, so a long frame counts for as long as it stood on the screen. Percentiles are nearest-rank.
export function panSummary(frames) {
	if (frames.length === 0) throw new Error('the pan recorded no frame');
	const total = frames.reduce((sum, [ms]) => sum + ms, 0);
	const times = frames.map(([ms]) => ms).sort((a, b) => a - b);
	const rank = (share) => times[Math.max(0, Math.ceil(share * times.length) - 1)];
	return {
		seconds: total / 1000,
		frames: frames.length,
		framesWithUnmade: frames.filter(([, share]) => share > 0).length,
		worstPct: 100 * frames.reduce((worst, [, share]) => Math.max(worst, share), 0),
		meanPct: total > 0 ? (100 * frames.reduce((sum, [ms, share]) => sum + ms * share, 0)) / total : 0,
		frameMs: { p50: rank(0.5), p99: rank(0.99), max: times.at(-1) },
	};
}
