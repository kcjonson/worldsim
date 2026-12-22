// Waiting on a world-sim the batch launched: until its game scene is ready, until a step of a take
// ends, or until it is clear neither will happen.

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export class TakeTimeoutError extends Error {}

// Settles as `promise` does, or rejects with a TakeTimeoutError after `ms`
export function withTimeout(promise, ms, message) {
	let timer;
	const timeout = new Promise((_, reject) => {
		timer = setTimeout(() => reject(new TakeTimeoutError(message)), ms);
	});
	return Promise.race([promise, timeout]).finally(() => clearTimeout(timer));
}

// The top scene of a /api/state?what=scene answer, its state parsed: { name, state } or null
export function topScene(answer) {
	const top = answer?.scenes?.[0];
	if (!top) return null;
	let { state } = top;
	if (typeof state === 'string') {
		try {
			state = JSON.parse(state);
		} catch {
			// a scene that exports plain text: no failure to read from it
		}
	}
	return { name: top.name, state };
}

// What a scene that gave up says, or null while it hasn't. The loading and splash scenes answer
// `failed: true` with their errors when the world or the assets won't load, and stay there.
export function sceneFailure(answer) {
	const top = topScene(answer);
	if (!top || top.state?.failed !== true) return null;
	const errors = Array.isArray(top.state.errors) && top.state.errors.length > 0 ? top.state.errors.join('; ') : 'no error given';
	return `the ${top.name} scene failed: ${errors}`;
}

// Waits until the game scene answers `ready` (its colonists view), reading the scene meanwhile.
// Throws with the scene's own error when it fails, when the game exits, or after `timeoutMs`
// with the last scene it saw. `readScene` and `ready` never throw: null and false are no answer.
export async function waitForGame({ readScene, ready, exited, timeoutMs, intervalMs = 500, now = Date.now, wait = sleep }) {
	const deadline = now() + timeoutMs;
	let last = null;
	for (;;) {
		if (await ready()) return;
		const answer = await readScene();
		if (answer) last = topScene(answer);
		const failure = answer && sceneFailure(answer);
		if (failure) throw new Error(failure);
		if (exited()) throw new Error('the game exited before its scene was ready');
		if (now() > deadline) {
			const seen = last ? `; the last scene was ${last.name}${typeof last.state?.progress === 'number' ? ` at ${Math.round(last.state.progress * 100)}%` : ''}` : '; its dev server never answered';
			throw new TakeTimeoutError(`the game scene was not ready after ${Math.round(timeoutMs / 1000)} s${seen}`);
		}
		await wait(intervalMs);
	}
}
