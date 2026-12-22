// Which Quick Start planet a SHA's build can open. The shared planet is n=4096; a build whose
// kMaxGridSubdivision is lower refuses it (PlanetIO checks n on load) and sits on the loading scene,
// so the batch bakes that SHA its own planet at the cap with Quick Start's seed, once, and keeps it.

import fs from 'node:fs';
import path from 'node:path';

export const kSharedPlanetSubdivision = 4096;
export const kQuickStartSeed = 424242;

// kMaxGridSubdivision from the source of PlanetParams.h (or a grep of it), or null
export function maxGridSubdivisionIn(text) {
	const match = /kMaxGridSubdivision\s*=\s*(\d+)/.exec(text);
	return match ? Number(match[1]) : null;
}

// { shared: true } when the SHA opens the shared planet, else { n } to bake at
export function planetChoice(maxGridSubdivision) {
	if (maxGridSubdivision >= kSharedPlanetSubdivision) return { shared: true };
	return { shared: false, n: maxGridSubdivision };
}

// Where a SHA's own bake is kept: perf-results/nightly/planets/quickstart-n<n>-<sha>.wsplanet
export const bakedPlanetPath = (planetsDir, sha, n) => path.join(planetsDir, `quickstart-n${n}-${sha}.wsplanet`);

export const bakeArgs = (n, out) => ['--n', String(n), '--seed', String(kQuickStartSeed), '--save-planet', out];

// PlanetIO saves to <path>.tmp and renames it, so a bake stopped partway leaves either name
export function removeBake(partial) {
	for (const name of [partial, `${partial}.tmp`]) fs.rmSync(name, { force: true });
}

// Puts `planet` at `staged` as a hard link (no copy per SHA), replacing whatever name was there.
// Only names are removed and made, never a file's bytes written, so the planet a staged name shared
// (the shared n=4096 one, behind a junction) never changes. File IDs on NTFS pass 2^53, so they're
// compared as bigints.
export function stagePlanet(planet, staged) {
	fs.mkdirSync(path.dirname(staged), { recursive: true });
	if (fs.existsSync(staged)) {
		const [from, to] = [fs.statSync(planet, { bigint: true }), fs.statSync(staged, { bigint: true })];
		if (from.ino === to.ino && from.dev === to.dev) return;
		fs.rmSync(staged);
	}
	try {
		fs.linkSync(planet, staged);
	} catch {
		fs.copyFileSync(planet, staged);
	}
}
