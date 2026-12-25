// Where the captures stand, in metres east and south of the Quick Start landing, for the two games there are while main is
// the flat map: the same ground lies at other numbers on each. A place on the round planet was picked to have as much
// water, sand, forest and grass in view as the flat map's, at every zoom. Once main is round, the flat places and gameOf go.

export const kPlaces = {
	river: { flat: [40, 40], round: [26, 4] },
	coast: { flat: [4500, -13900], round: [5380, -17225] },
	desert: { flat: [-14848, -104687], round: [-18336, -129287] },
	town: { flat: [100, -50], round: [-47, 99] },
	pan: { flat: [-4000, 0], round: [-4960, 0] },
};

// Which game answered a `what=camera` view: only the round planet's measures a place from its chunk's middle
export function gameOf(camera) {
	const point = camera?.center?.point;
	if (point?.fromChunkMiddle) return 'round';
	if (point?.inChunk) return 'flat';
	throw new Error("the game's camera view says neither fromChunkMiddle nor inChunk: a build from before the views gave a place's point");
}

export async function placeIn(port, name) {
	const response = await fetch(`http://127.0.0.1:${port}/api/state?what=camera`, { signal: AbortSignal.timeout(5000) });
	if (!response.ok) throw new Error(`what=camera answered ${response.status}`);
	const [x, y] = kPlaces[name][gameOf(await response.json())];
	return { x, y };
}
