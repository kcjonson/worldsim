// A pan at full speed over ground that has to be made: how much of the screen shows ground that isn't
// there yet, frame by frame (docs/technical/world-coordinates.md 13.1).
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

// The ground a whole recording covered, from the camera's own places at its two ends
export function metresBetween(from, to, frames) {
	return { metres: Math.hypot(to.x - from.x, to.y - from.y), seconds: frames.reduce((sum, [ms]) => sum + ms, 0) / 1000 };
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
