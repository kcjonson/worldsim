// The three kinds of ground a player pans over, as lines for the capture's pan (pan.mjs), and what each needs first:
//   1, new        nobody has been there: every chunk is made as the view comes to it. Player visibility is off.
//   2, explored   seen earlier and out of everybody's sight: the shading over it is drawn, and its chunks, given back
//                 when the colonists left, are made again
//   3, the colony in sight and simulated: a town with its colonists at work
// Both games answer the same verbs, so both get their ground the same way.

import { kPanSeconds, kPanZooms } from './pan.mjs';

export const kLayers = [1, 2, 3];
const kTurnZoom = 0.25;
const kExploredZooms = [0.25, 0.5, 1, 3];
const kColonyZooms = [1, 3, 8];
// At the farthest zoom 20 s of pan go 16 km, so there it turns round at the west end and comes back over ground given
// back behind it. The other zooms never pass the end.
export const kExploredMeters = 8000;
// How far each side of the town's middle the view's middle goes
const kColonySwingMeters = 60;

const kTurnLegs = [
	{ east: -1, south: 0, seconds: 7 },
	{ east: 1, south: 0, seconds: 6 },
	{ east: 0, south: 1, seconds: 5 },
	{ east: 0, south: 0, seconds: 2 },
];

export const newGroundLines = ({ x, y }) => kPanZooms.map((zoom) => ({ name: `pan zoom=${zoom}`, x, y, zoom, seconds: kPanSeconds, east: -1, south: 0 }));
export const turnLines = ({ x, y }) => [{ name: `turn zoom=${kTurnZoom}`, x, y, zoom: kTurnZoom, seconds: kPanSeconds, legs: kTurnLegs }];
export const exploredLines = ({ x, y }) => kExploredZooms.map((zoom) => ({ name: `explored zoom=${zoom}`, x, y, zoom, seconds: kPanSeconds, between: [x - kExploredMeters, x] }));
export const colonyLines = ({ x, y }) => kColonyZooms.map((zoom) => ({ name: `colony zoom=${zoom}`, x, y, zoom, seconds: kPanSeconds, between: [x - kColonySwingMeters, x + kColonySwingMeters] }));

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function until(what, timeoutMs, ready) {
	const deadline = Date.now() + timeoutMs;
	for (;;) {
		if (await ready()) return;
		if (Date.now() > deadline) throw new Error(`${what} after ${timeoutMs / 1000} s`);
		await sleep(100);
	}
}

async function getJson(url) {
	const response = await fetch(url, { signal: AbortSignal.timeout(30000) });
	const text = await response.text();
	if (!response.ok) throw Object.assign(new Error(`${url} answered ${response.status}: ${text}`), { refused: response.status === 400 });
	return JSON.parse(text);
}

// --- layer 2 ---

// A colonist sees 30 m. Rows this far apart leave no gap in a band about 220 m wide: all that a view shows at zoom 1 and
// closer, half of one at zoom 0.5, and a quarter at the farthest zoom, where the rest is black.
const kBandStepMeters = 40;
const kBandRows = [-2, -1, 0, 1, 2];
// Along the farthest view's two edges, near enough together that every chunk on the screen has seen ground in it
// or beside it, which is what makes a game make it
const kEdgeStepMeters = 100;
const kScouts = 60;
// Where a tree or a rock stands on the spot, a step aside will do
const kAside = [[0, 0], [4, 0], [-4, 0], [0, 4], [0, -4], [8, 8], [-8, 8], [8, -8], [-8, -8]];
const kMostMissedShare = 0.03;

// The spots to be looked at from, so that a view this many metres wide and high, going from x to the stretch's west end,
// shows seen ground: in columns, west to east
export function scoutSpots({ x, y }, { width, height }) {
	const west = x - kExploredMeters - width / 2;
	const east = x + width / 2;
	const spots = [];
	const row = (south, step) => {
		for (let at = west; at < east + step; at += step) spots.push({ x: at, y: y + south });
	};
	for (const south of kBandRows) row(south * kBandStepMeters, kBandStepMeters);
	for (const south of [-height / 2, height / 2]) row(south, kEdgeStepMeters);
	return spots.sort((a, b) => a.x - b.x || a.y - b.y);
}

// Has the stretch seen by colonists put down along it, and takes them away again: the landing's crew never leaves home, and
// what the scouts saw stays seen. Answers how many spots there were and how many nobody could stand near.
export async function explore(port, at, log) {
	const base = `http://127.0.0.1:${port}`;
	const dev = (query) => getJson(`${base}/api/dev/${query}`);
	const { zoom, window, pixelsPerMeter } = await getJson(`${base}/api/state?what=camera`);
	const perMeter = pixelsPerMeter * (Math.min(...kExploredZooms) / zoom);
	const spots = scoutSpots(at, { width: window.width / perMeter, height: window.height / perMeter });
	const putDown = async (spot, query) => {
		for (const [east, south] of kAside) {
			try {
				return { spot: { x: spot.x + east, y: spot.y + south }, answer: await dev(query(`${spot.x + east},${spot.y + south}`)) };
			} catch (error) {
				if (!error.refused) throw error;
			}
		}
		return null;
	};
	const scouts = [];
	const { answer } = (await putDown(at, (place) => `colonist?at=${place}&n=${kScouts}&name=Scout`)) ?? {};
	if (!answer) throw new Error(`nobody can stand at ${at.x}, ${at.y}`);
	scouts.push(...answer.entities);
	let missed = 0;
	const seen = async ({ x, y }) => (await dev(`visibility?x=${x}&y=${y}`)).seen;
	for (let first = 0; first < spots.length; first += scouts.length) {
		const stood = await Promise.all(spots.slice(first, first + scouts.length).map((spot, i) => putDown(spot, (place) => `teleport?colonist=${scouts[i]}&to=${place}`)));
		missed += stood.filter((one) => one === null).length;
		let waiting = stood.filter((one) => one !== null).map((one) => one.spot);
		await until(`the scouts at ${JSON.stringify(waiting[0])} had not seen where they stand`, 30000, async () => {
			const answers = await Promise.all(waiting.map(seen));
			waiting = waiting.filter((_, i) => !answers[i]);
			return waiting.length === 0;
		});
	}
	for (const scout of scouts) await dev(`kill?colonist=${scout}`);
	if (missed > spots.length * kMostMissedShare) throw new Error(`nobody could stand at ${missed} of ${spots.length} places of the stretch to explore: this is not the ground it was picked for`);
	await until('the seen ground was not taken in', 60000, async () => {
		const record = await getJson(`${base}/api/state?what=visibility`);
		return record.shapesWaiting + record.piecesWaiting + record.sweepsWaiting === 0;
	});
	const { seenSquareMeters } = await getJson(`${base}/api/state?what=visibility`);
	log(`explored: ${spots.length} spots, ${missed} missed, ${Math.round(seenSquareMeters)} m2 seen`);
	return { spots: spots.length, missed, seenSquareMeters };
}

// --- layer 3 ---

const kTownBuildings = 60;
// A colonist takes up only work he has seen, near where he is. So the foundations to build stand where four of the
// town's cells of 15 m meet, in the open between its buildings, those by its middle first, where its colonists are.
const kCellMeters = 15;
const kSiteMeters = 3;
const kMostSites = 24;
const kWoodPerSite = 40;
const kLeastSites = 8;
const kLeastWorking = 0.5;

// Where the cells' corners are, from the town's middle, the nearest first
export function siteOffsets() {
	const steps = [-3.5, -2.5, -1.5, -0.5, 0.5, 1.5, 2.5, 3.5].map((cells) => cells * kCellMeters);
	return steps.flatMap((east) => steps.map((south) => [east, south])).sort((a, b) => Math.hypot(...a) - Math.hypot(...b) || a[0] - b[0] || a[1] - b[1]);
}

export async function atWork(port) {
	const { colonists } = await getJson(`http://127.0.0.1:${port}/api/state?what=work-rows`);
	return { working: colonists.filter((colonist) => colonist.on === 'work').length, of: colonists.length };
}

// Builds the town of the town view, and gives its colonists foundations to build in it, with the wood beside each
export async function settleTown(port, { x, y }, log) {
	const dev = (query) => getJson(`http://127.0.0.1:${port}/api/dev/${query}`);
	await dev('time?speed=1');
	const town = await dev(`test-base?at=${x},${y}&buildings=${kTownBuildings}`);
	let sites = 0;
	for (const [east, south] of siteOffsets()) {
		if (sites === kMostSites) break;
		const half = kSiteMeters / 2;
		const corners = [[-half, -half], [half, -half], [half, half], [-half, half]].map(([right, down]) => `${x + east + right},${y + south + down}`);
		try {
			await dev(`foundation?pts=${corners.join(';')}&material=Wood&built=0`);
			sites++;
			await dev(`give?material=Wood&n=${kWoodPerSite}&where=loose&at=${x + east + kSiteMeters},${y + south}`);
		} catch (error) {
			if (!error.refused) throw error;
		}
	}
	if (sites < kLeastSites) throw new Error(`only ${sites} foundations to build found room in the town`);
	await until('most of the town was still without work', 60000, async () => {
		const { working, of } = await atWork(port);
		return working >= of * kLeastWorking;
	});
	const start = await atWork(port);
	log(`town: ${town.buildings} buildings, ${sites} sites, ${start.working} of ${start.of} colonists at work`);
	return { buildings: town.buildings, sites, atStart: start };
}
