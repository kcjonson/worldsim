#!/usr/bin/env node
/*
 * Resolve every #include under libs/ and print a per-library include matrix.
 *
 * Each #include is resolved against the including file's directory (quoted
 * includes only) and then every library's include root, which approximates
 * the build's lookup with every library's root visible to every file. An
 * engine file sees only the engine's roots, as the engine's own builds do, and
 * a theme file only those and its own, since theme links nothing else; so a
 * header the engine generates (sitka/theme/Tokens.h, theme/Tokens.h) counts as
 * external. The roots are the library directories under libs/, plus libs/
 * itself for planet-view, which exports it; they are hardcoded here and match
 * CMake as of 2026-12-11. The engine's six libraries are not in this repo: they
 * come through FetchContent from three repos, salal (foundation, app), cedar
 * (core, renderer) and sitka (input, ui), so their roots, and their rows, are
 * read from those checkouts, --salal, --cedar and --sitka, which default to the
 * ones FetchContent populates at build/_deps/<repo>-src.
 * A directory under libs/ that LIBS does not list stops the script with exit 2,
 * so a new library cannot be silently ignored. The first hit decides which
 * library the include lands in; an include that resolves nowhere is counted as
 * external.
 *
 * Output, in order: an all-files matrix, a production-only matrix (test and
 * bench files excluded, see isTestFile), ambiguous resolutions, and includes
 * that cross the documented layering.
 * Cells are counts of #include lines; self-includes sit on the diagonal.
 *
 * The allowed edges follow the per-library "Depends on" lists in
 * docs/technical/monorepo-structure.md; planet-view's row is inferred, since
 * that doc predates it. Violations are reported, not enforced: the exit code
 * is 0 either way.
 *
 * Usage: node tools/resolve-includes.mjs [--root ROOT] [--salal DIR] [--cedar DIR] [--sitka DIR]
 */
import { readdirSync, readFileSync, statSync } from "node:fs";
import { basename, dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const LIBS = [
	"core",
	"foundation",
	"test-support",
	"geometry",
	"renderer",
	"input",
	"ui",
	"theme",
	"worldgen",
	"planet-view",
	"app",
	"world",
	"assets",
	"sim",
	"world-view",
];
const REPOS = ["salal", "cedar", "sitka"];
// The engine's libraries: the name each goes by here, the repo it comes from, and its directory under that checkout's libs/.
const ENGINE_LIBS = new Map([
	["core", { repo: "cedar", dir: "core" }],
	["renderer", { repo: "cedar", dir: "renderer" }],
	["input", { repo: "sitka", dir: "input" }],
	["ui", { repo: "sitka", dir: "ui" }],
	["foundation", { repo: "salal", dir: "foundation" }],
	["app", { repo: "salal", dir: "app" }],
]);
const LIBS_ORDER = [...LIBS, "external"];
const SOURCE_EXTS = [".h", ".hpp", ".cpp", ".cc", ".inl"];
const INC = /^\s*#\s*include\s*([<"])([^>"]+)[>"]/;

// What each library may include. world and sim are the simulation side: neither may include renderer or ui.
// Any test or bench file may also include test-support, which is what test executables link and nothing else does.
const ALLOWED = {
	core: new Set(["core", "external"]),
	foundation: new Set(["foundation", "external"]),
	"test-support": new Set(["test-support", "foundation", "core", "external"]),
	geometry: new Set(["geometry", "foundation", "core", "external"]),
	renderer: new Set(["renderer", "core", "external"]),
	input: new Set(["input", "external"]),
	ui: new Set(["ui", "input", "renderer", "core", "external"]),
	theme: new Set(["theme", "app", "ui", "input", "renderer", "core", "foundation", "external"]),
	worldgen: new Set(["worldgen", "foundation", "core", "external"]),
	"planet-view": new Set(["planet-view", "worldgen", "renderer", "foundation", "core", "external"]),
	app: new Set(["app", "ui", "input", "renderer", "foundation", "core", "external"]),
	world: new Set(["world", "worldgen", "geometry", "foundation", "core", "external"]),
	assets: new Set(["assets", "world", "worldgen", "geometry", "renderer", "foundation", "core", "external"]),
	sim: new Set(["sim", "assets", "world", "worldgen", "geometry", "foundation", "core", "external"]),
	"world-view": new Set(["world-view", "sim", "assets", "world", "worldgen", "geometry", "renderer", "foundation", "core", "external"]),
};

const USAGE = "usage: node tools/resolve-includes.mjs [-h] [--root ROOT] [--salal DIR] [--cedar DIR] [--sitka DIR]";

function defaultRoot() {
	return dirname(dirname(fileURLToPath(import.meta.url)));
}

function defaultCheckout(root, repo) {
	return join(root, "build", "_deps", `${repo}-src`);
}

// Where each library's sources live: its repo's checkout for the engine's six, libs/ for the rest.
function libDirs(root, checkouts) {
	return new Map(
		LIBS.map((lib) => {
			const engine = ENGINE_LIBS.get(lib);
			return [lib, engine ? join(checkouts[engine.repo], "libs", engine.dir) : join(root, "libs", lib)];
		})
	);
}

function includeRoots(dirs, root) {
	return [...LIBS.map((lib) => dirs.get(lib)), join(root, "libs")]; // planet-view exports libs/ so "planet-view/X.h" works
}

function isFile(p) {
	try {
		return statSync(p, { throwIfNoEntry: false })?.isFile() ?? false;
	} catch {
		return false;
	}
}

function isDir(p) {
	try {
		return statSync(p, { throwIfNoEntry: false })?.isDirectory() ?? false;
	} catch {
		return false;
	}
}

function slashes(p) {
	return p.replaceAll("\\", "/");
}

function byName(a, b) {
	return a < b ? -1 : a > b ? 1 : 0;
}

function isUnder(dir, p) {
	const rel = relative(dir, p);
	return rel !== "" && !rel.startsWith("..") && !rel.includes(":");
}

function libOf(dirs, p) {
	for (const [lib, dir] of dirs) {
		if (isUnder(dir, p)) return lib;
	}
	return "external";
}

// Paths in the report: prefixed with the repo's name for the engine's libraries (wherever that checkout is), repo-relative otherwise.
function displayPath(root, checkouts, p) {
	for (const repo of REPOS) {
		if (isUnder(checkouts[repo], p)) return `${repo}/` + slashes(relative(checkouts[repo], p));
	}
	return slashes(relative(root, p));
}

// Test and bench sources (*.test.cpp, *.test.h, *.bench.cpp) plus world's two test-support headers.
function isTestFile(p) {
	const name = basename(p);
	return name.includes(".test.") || name.includes(".bench.") || name.endsWith("TestWorld.h") || name.endsWith("TestSupport.h");
}

function resolveInclude(roots, srcFile, form, target) {
	const cands = [];
	if (form === '"') {
		const p = resolve(dirname(srcFile), target);
		if (isFile(p)) cands.push(p);
	}
	for (const incRoot of roots) {
		const p = resolve(incRoot, target);
		if (isFile(p) && !cands.includes(p)) cands.push(p);
	}
	return cands;
}

// Files of a directory first, by name, then each subdirectory in turn, so the order is the same on every filesystem.
function* walk(dir) {
	let entries;
	try {
		entries = readdirSync(dir, { withFileTypes: true });
	} catch {
		return;
	}
	entries.sort((a, b) => byName(a.name, b.name));
	const dirs = [];
	for (const e of entries) {
		if (e.isDirectory()) dirs.push(e.name);
		else yield join(dir, e.name);
	}
	for (const d of dirs) yield* walk(join(dir, d));
}

// A libs/ directory this script does not know would otherwise be silently left out of every matrix,
// and a copy of an engine library under libs/ would be silently passed over in favour of the engine's.
function checkLibs(root) {
	const known = new Set(LIBS.filter((lib) => !ENGINE_LIBS.has(lib)));
	const dirs = readdirSync(join(root, "libs"), { withFileTypes: true })
		.filter((e) => e.isDirectory())
		.map((e) => e.name)
		.sort(byName);
	const unknown = dirs.filter((d) => !known.has(d) && !ENGINE_LIBS.has(d));
	if (unknown.length) {
		console.error(`resolve-includes.mjs: error: unknown directories under libs/: ${unknown.join(", ")}`);
		console.error("add each to LIBS, includeRoots and ALLOWED, then re-run");
		process.exit(2);
	}
	const stale = dirs.filter((d) => ENGINE_LIBS.has(d));
	if (stale.length) {
		console.error(`resolve-includes.mjs: error: libs/${stale.join(", libs/")} would be ignored: those libraries are read from the engine's checkouts (--salal, --cedar, --sitka)`);
		process.exit(2);
	}
}

function checkCheckouts(checkouts) {
	for (const repo of REPOS) {
		const missing = [...ENGINE_LIBS.values()].filter((lib) => lib.repo === repo && !isDir(join(checkouts[repo], "libs", lib.dir))).map((lib) => lib.dir);
		if (missing.length) {
			console.error(`resolve-includes.mjs: error: no ${repo} checkout at ${checkouts[repo]} (missing libs/${missing.join(", libs/")})`);
			console.error(`configure the build so FetchContent populates build/_deps/${repo}-src, or pass --${repo} DIR pointing at a ${repo} checkout`);
			process.exit(2);
		}
	}
}

function collectRows(root, checkouts) {
	const dirs = libDirs(root, checkouts);
	const roots = includeRoots(dirs, root);
	const engineRoots = [...ENGINE_LIBS.keys()].map((lib) => dirs.get(lib));
	const themeRoots = [...engineRoots, dirs.get("theme")];
	const rows = [];
	for (const lib of LIBS) {
		for (const full of walk(dirs.get(lib))) {
			if (!SOURCE_EXTS.some((ext) => full.endsWith(ext))) continue;
			const rel = displayPath(root, checkouts, full);
			const srclib = libOf(dirs, full);
			const test = isTestFile(full);
			let lines;
			try {
				lines = readFileSync(full, "utf8").split(/\r\n|\r|\n/);
			} catch (e) {
				console.error("ERR", full, e.message);
				continue;
			}
			for (let i = 0; i < lines.length; i++) {
				const m = INC.exec(lines[i]);
				if (!m) continue;
				const [, form, target] = m;
				const libRoots = ENGINE_LIBS.has(lib) ? engineRoots : lib === "theme" ? themeRoots : roots;
				const cands = resolveInclude(libRoots, full, form, target);
				let dst = "external";
				let resolved = "";
				let ambiguous = false;
				if (cands.length) {
					dst = libOf(dirs, cands[0]);
					resolved = displayPath(root, checkouts, cands[0]);
					ambiguous = new Set(cands.map((c) => libOf(dirs, c))).size > 1;
				}
				rows.push({ srclib, rel, line: i + 1, form, target, dst, resolved, ambiguous, test });
			}
		}
	}
	return rows;
}

function tally(map, key) {
	map.set(key, (map.get(key) ?? 0) + 1);
}

function tallyCell(matrix, src, dst) {
	let row = matrix.get(src);
	if (!row) matrix.set(src, (row = new Map()));
	tally(row, dst);
}

const COL = Math.max(...LIBS_ORDER.map((c) => c.length)) + 1;

function printMatrix(out, m, title) {
	out.push("", `=== ${title} ===`);
	out.push("src\\dst".padEnd(16) + LIBS_ORDER.map((c) => c.padStart(COL)).join(""));
	for (const s of LIBS) {
		const row = m.get(s);
		if (!row) continue;
		out.push(s.padEnd(16) + LIBS_ORDER.map((c) => String(row.get(c) ?? 0).padStart(COL)).join(""));
	}
}

function spelled(r) {
	return `#include ${r.form}${r.target}${r.form === "<" ? ">" : '"'}`;
}

function byFileLine(a, b) {
	return byName(a.rel, b.rel) || a.line - b.line;
}

function fail(msg) {
	console.error(USAGE);
	console.error(`resolve-includes.mjs: error: ${msg}`);
	process.exit(2);
}

function parseArgs(argv) {
	let root = defaultRoot();
	const given = {};
	for (let i = 0; i < argv.length; i++) {
		const a = argv[i];
		if (a === "-h" || a === "--help") {
			console.log(USAGE);
			console.log("\nResolve every #include under libs/ and print a per-library include matrix.");
			console.log("\n  --root ROOT   repo root containing libs/ (default: the repo this script lives in)");
			console.log("  --salal DIR   salal checkout holding libs/foundation and libs/app (default: ROOT/build/_deps/salal-src)");
			console.log("  --cedar DIR   cedar checkout holding libs/core and libs/renderer (default: ROOT/build/_deps/cedar-src)");
			console.log("  --sitka DIR   sitka checkout holding libs/input and libs/ui (default: ROOT/build/_deps/sitka-src)");
			process.exit(0);
		} else if (a === "--root") {
			if (i + 1 >= argv.length) fail("argument --root: expected one argument");
			root = argv[++i];
		} else if (a.startsWith("--root=")) {
			root = a.slice("--root=".length);
		} else if (REPOS.some((repo) => a === `--${repo}`)) {
			if (i + 1 >= argv.length) fail(`argument ${a}: expected one argument`);
			given[a.slice(2)] = argv[++i];
		} else if (REPOS.some((repo) => a.startsWith(`--${repo}=`))) {
			const split = a.indexOf("=");
			given[a.slice(2, split)] = a.slice(split + 1);
		} else {
			fail(`unrecognized arguments: ${a}`);
		}
	}
	root = resolve(root);
	const checkouts = Object.fromEntries(REPOS.map((repo) => [repo, resolve(given[repo] ?? defaultCheckout(root, repo))]));
	return { root, checkouts };
}

function main() {
	const { root, checkouts } = parseArgs(process.argv.slice(2));
	if (!isDir(join(root, "libs"))) fail(`no libs/ directory under ${root}`);
	checkLibs(root);
	checkCheckouts(checkouts);

	const rows = collectRows(root, checkouts);
	const out = [];

	const all = new Map();
	const production = new Map();
	for (const r of rows) {
		tallyCell(all, r.srclib, r.dst);
		if (!r.test) tallyCell(production, r.srclib, r.dst);
	}
	printMatrix(out, all, "INCLUDE MATRIX, all files (counts of #include lines; self-includes on the diagonal)");
	printMatrix(out, production, "INCLUDE MATRIX, production (test and bench files excluded)");

	const ambiguities = rows.filter((r) => r.ambiguous).sort(byFileLine);
	out.push("", "=== AMBIGUOUS resolutions (header name exists in >1 lib) ===");
	for (const r of ambiguities) out.push(`  ${r.rel}:${r.line}  ${spelled(r)}  -> picked ${r.dst} (${r.resolved})`);
	if (!ambiguities.length) out.push("  none");

	out.push("", "=== VIOLATIONS (includes that cross the documented layering; reported, not enforced) ===");
	for (const [s, allowed] of Object.entries(ALLOWED)) {
		const v = rows.filter((r) => r.srclib === s && !allowed.has(r.dst) && !(r.test && r.dst === "test-support")).sort(byFileLine);
		out.push("", `-- ${s}: ${v.length} violating include(s)`);
		for (const r of v) out.push(`  ${r.rel}:${r.line}  ${spelled(r)}  -> ${r.resolved} [${r.dst}]`);
	}

	process.stdout.write(out.join("\n") + "\n");
}

main();
