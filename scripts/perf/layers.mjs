// The three kinds of ground a player pans over, as lines for the capture's pan (pan.mjs), and what each needs first:
//   1, new        nobody has been there: every chunk is made as the view comes to it. Player visibility is off.
//   2, explored   seen earlier and out of everybody's sight: the shading over it is drawn, and its chunks, given back
//                 when the colonists left, are made again
//   3, the colony in sight and simulated: a town with its colonists at work
// Both games answer the same verbs, so both get their ground the same way.

import { kPanSeconds, kPanZooms, panGame, settleGround } from './pan.mjs';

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

// --- seen ground ---

// A colonist sees 30 m. A game makes a chunk nobody has seen any of only when somebody does, and the pan's count takes
// it for ground that is missing. So something must have been seen of every chunk that comes on the screen, which spots
// this far apart along a view's edges see to: a chunk is about 500 m across.
const kEdgeStepMeters = 150;
const kScouts = 24;
// Where a tree or a rock stands on the spot, a step aside will do
const kAside = [[0, 0], [4, 0], [-4, 0], [0, 4], [0, -4], [8, 8], [-8, 8], [8, -8], [-8, -8]];

// How many metres wide and high a view is at a zoom
async function viewAt(base, zoom) {
	const camera = await getJson(`${base}/api/state?what=camera`);
	const perMeter = (camera.pixelsPerMeter * zoom) / camera.zoom;
	return { width: camera.window.width / perMeter, height: camera.window.height / perMeter };
}

// Spots from west to east and one past it, on each of the rows, in columns so that scouts move little at a time
function rowsOfSpots(west, east, rows, step) {
	const spots = [];
	for (let x = west; x < east + step; x += step) for (const y of rows) spots.push({ x, y });
	return spots;
}

// Has each spot seen by colonists put down there, and takes them away again: the landing's crew never leaves home, and
// what the scouts saw stays seen. Answers how many spots nobody could stand near.
async function sendScouts(base, spots) {
	const dev = (query) => getJson(`${base}/api/dev/${query}`);
	const putDown = async (spot, query) => {
		for (const [east, south] of kAside) {
			const place = { x: spot.x + east, y: spot.y + south };
			try {
				return { place, answer: await dev(query(`${place.x},${place.y}`)) };
			} catch (error) {
				if (!error.refused) throw error;
			}
		}
		return null;
	};
	const landed = await putDown(spots[0], (place) => `colonist?at=${place}&n=${Math.min(kScouts, spots.length)}&name=Scout`);
	if (landed === null) throw new Error(`nobody can stand at ${spots[0].x}, ${spots[0].y}`);
	const scouts = landed.answer.entities;
	let missed = 0;
	for (let first = 0; first < spots.length; first += scouts.length) {
		const stood = await Promise.all(spots.slice(first, first + scouts.length).map((spot, i) => putDown(spot, (place) => `teleport?colonist=${scouts[i]}&to=${place}`)));
		let waiting = stood.filter((one) => one !== null).map((one) => one.place);
		missed += stood.length - waiting.length;
		await until('the scouts had not seen where they stand', 30000, async () => {
			const answers = await Promise.all(waiting.map(({ x, y }) => dev(`visibility?x=${x}&y=${y}`)));
			waiting = waiting.filter((_, i) => !answers[i].seen);
			return waiting.length === 0;
		});
	}
	for (const scout of scouts) await dev(`kill?colonist=${scout}`);
	await until('the seen ground was not taken in', 60000, async () => {
		const record = await getJson(`${base}/api/state?what=visibility`);
		return record.shapesWaiting + record.piecesWaiting + record.sweepsWaiting === 0;
	});
	return missed;
}

// --- layer 2 ---

// Rows this far apart leave no gap in a band about 220 m wide: all that a view shows at zoom 1 and closer, half of one at
// zoom 0.5, and a quarter at the farthest zoom, where the rest is black.
const kBandStepMeters = 40;
const kBandRows = [-2, -1, 0, 1, 2];
const kMostMissedShare = 0.03;

// The spots for a pan from x to the stretch's west end, given the farthest view: the band, and the edges of the two
// views that show more than it
export function scoutSpots({ x, y }, { width, height }) {
	const west = x - kExploredMeters - width / 2;
	const east = x + width / 2;
	return [
		...rowsOfSpots(west, east, kBandRows.map((row) => y + row * kBandStepMeters), kBandStepMeters),
		...rowsOfSpots(west, east, [-1 / 2, -1 / 4, 1 / 4, 1 / 2].map((share) => y + share * height), kEdgeStepMeters),
	];
}

export async function explore(port, at, log) {
	const base = `http://127.0.0.1:${port}`;
	const spots = scoutSpots(at, await viewAt(base, Math.min(...kExploredZooms)));
	const missed = await sendScouts(base, spots);
	if (missed > spots.length * kMostMissedShare) throw new Error(`nobody could stand at ${missed} of ${spots.length} places of the stretch to explore: this is not the ground it was picked for`);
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
const kMostSites = 48;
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
	const base = `http://127.0.0.1:${port}`;
	const dev = (query) => getJson(`${base}/api/dev/${query}`);
	await dev('time?speed=1');
	// The landing's own seen ground ends short of the widest view's corners
	const zoom = Math.min(...kColonyZooms);
	const { width, height } = await viewAt(base, zoom);
	const reach = kColonySwingMeters + width / 2;
	await sendScouts(base, rowsOfSpots(x - reach, x + reach, [y - height / 2, y, y + height / 2], kEdgeStepMeters));
	for (const end of [x - kColonySwingMeters, x + kColonySwingMeters]) await settleGround(panGame(getJson, base), { x: end, y, zoom });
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
