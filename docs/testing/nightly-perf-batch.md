# Nightly perf batch

Status: built 2026-11-10 (`scripts/perf.mjs`, the `/perf-nightly` skill). See "What has run" for what has been exercised.

The full perf suite runs as one batch in the early morning, on `main`, once every session has finished and the machine is idle. An agent runs it. Nobody asks for it. A session may still time its own work during the day when the machine is quiet enough (R1), and the batch settles what a session couldn't.

## Why

The dev machine runs several agent sessions at once, each building, baking planets, or running a game. Its CPU and GPU are often maxed by something else, and a capture taken then measures the other sessions. Sessions have spent hours on captures like that, read the noise as a regression, and rerun to chase it. Days were lost that way. The GPU hold keeps the card at P0; it does nothing about another process taking the card or the cores.

Performance is still strict. A session can show its change is even or faster at any time; showing a regression, or setting a baseline, takes an idle machine, and the batch is the one run that always has one.

## Decisions

- The batch runs on `main`, after the day's PRs have merged. PRs don't wait for it. A regression is answered with a draft revert of the PR that caused it, not by holding work back before merge. Decided 2026-11-10 over an integration branch, which would hold PRs until morning, block sessions stacked on them, and merge to `main` unattended.
- Agents decide what needs a perf run, in a session and in the batch. Kevin never asks for one.
- A result that is even or faster stands on any machine. A worse one stands only from an idle machine. Decided 2026-11-10.
- The base is measured the same night as the tip. Numbers from different nights are never compared.
- The batch looks for major regressions. It does not set baselines or gate on hundredths of a millisecond.

## R1. Timing in a working session

A session may time its own work when the change calls for it. The rule is in the [testing README](./README.md#performance); in short:

- Scoped to what the change could move, not the full suite.
- `node scripts/machine-load.mjs` before and after, and no timing on `busy`.
- Even or faster is a good result on any machine, and the session moves on.
- Worse is the change or the machine. Unless both checks read `idle` it is not a finding: at most one more run once the machine is idle, otherwise "worse under load, unconfirmed" in the `Perf:` line, and the batch settles it.
- No new baselines from a run with any activity on the machine.

Every PR that could move frame time, sim tick time, or chunk generation carries a `Perf:` line: what could move, which views or zooms would show it, and what was measured under which verdict, or `Perf: none`. This is what the batch reads to decide relevance and where to look first. PRs merge on green CI; nothing waits for the batch.

## R2. Idle gate

The batch starts at 02:00 local and waits for the machine to be idle. Idle is measured, never assumed. It checks every 5 minutes with `scripts/machine-load.mjs`, the same check a session runs, and starts when two checks in a row answer `idle`:

- No build, test, or game process: `cl`, `link`, `ninja`, `cmake`, `ctest`, `clang*`, `ccache`, `world-sim`, `ui-sandbox`, `asset-manager`, `worldgen-cli`, any `*-tests`.
- CPU under 10%.
- GPU load under 10% (`nvidia-smi --query-gpu=utilization.gpu,clocks.current.graphics,clocks.max.graphics`, read-only): raw utilization, except while the graphics clock is at most a quarter of its maximum, where it is scaled by clock over maximum so a card idling at its lowest clock doesn't read busy. Without both clock fields it is raw.

The process list catches a session that is between commands; the CPU and GPU readings catch everything the list doesn't name. Thresholds are constants in the script, tuned from the first week's logs.

The gate holds for the whole batch, not only the start. `measure` rechecks the machine before every capture and waits again if it isn't idle. Every sample also records CPU and GPU use by processes other than the game (from `typeperf`: total CPU less the game's, and the 3D engine use of every other process, both told from the game by PID). `typeperf` now and then writes a header that leaves out a column its rows still carry, which slides every value onto its neighbour's name (the game's GPU use reads as another process's, and the total CPU as nothing), so a header that doesn't name the total and the game, or a row of another width, restarts it; after five starts the capture goes unread. The process list is polled about once a second through the capture, so a build that starts and ends inside one scenario is still seen. A capture is void when more than a fifth of its samples saw over 10% of either, when another session's build, test or game process ran during it, when a sample was off P0, or when a scenario has no load readings or no process list (load nobody read is unknown, not low). The batch waits for idle again and redoes that one capture, once. Void twice and that view is inconclusive for the night.

If the machine never goes idle by 06:00, or the batch is still running at 07:00, it stops. A build still running at 07:00 is killed with its whole process tree, and no build starts after it. The report says what was busy (the processes that failed the gate) and the untested range carries to the next night.

## R3. What needs a run

State lives in `perf-results/nightly/state.json`: the last `main` SHA the batch finished on (`lastTested`) and the regressions still open.

1. The range is the first-parent merges in `lastTested..origin/main`. `main` takes merge commits, so each one is a PR.
2. A merge is perf-relevant if its PR's `Perf:` line says so, or its diff touches `libs/world-view`, `libs/world`, `libs/sim`, `libs/assets`, `apps/world-sim`, shaders, Lua generators or asset definitions, or the salal `GIT_TAG`. A `Perf: none` on a diff that touches those paths is overruled by the paths.
3. A merge reaches a library's microbenchmarks (`world-benchmarks`, `assets-benchmarks`, `worldgen-benchmarks`, `sim-benchmarks`) when its diff touches one of these, or the salal `GIT_TAG`:
   - `world`: `libs/world`, and `libs/worldgen`, whose data its chunk sampling reads
   - `assets`: `libs/assets`, and `assets/`, the data its load benchmark reads
   - `worldgen`: `libs/worldgen`
   - `sim`: `libs/sim` and the libraries it links, `libs/geometry`, `libs/world` and `libs/assets`, and `libs/worldgen`, whose planet its landing benchmarks load, and `assets/`, the data its benchmarks read

   A target whose own `.bench.cpp` changed in the range is left out that night: base and tip would time different work.
4. No relevant merge and no benchmark target in the range: advance `lastTested`, write a one-line report, done. No build, no launch.

Everything relevant is already together on the tip, so the first run covers the whole day at once.

The exception is a ground boundary: a merge whose `Perf:` line says the views "stand on different ground". The view places are one set for both SHAs of a comparison, so no comparison spans such a merge. The night's tip is the boundary's first parent, run with that parent's `scripts/perf.mjs`, whose places match that ground. Once that leg is settled `lastTested` is set to the boundary merge itself, and the batch goes on from there to the real tip, the same night if there is time, else the next. What the boundary merge itself cost is never measured, so it has to be checked before it merges.

The phrase has to be on the `Perf:` line's first line, which is all `range` reads. `range` asks `gh` for every PR in the range, tries again after a short wait, and fails naming the PR if it still can't read it; the batch reports that, leaves `lastTested` alone, and stops. A revert of a boundary merge is a boundary too. A base that fails to build is replaced by the newest earlier SHA that builds, never stepping back past a boundary merge; when the base is that merge itself, by the next later SHA in the leg that builds.

A planet change is not a boundary of this kind. When a leg's base and tip have a different `kMaxGridSubdivision` (R4), its verdict can't be acted on: the batch doesn't measure it, isolates nothing, opens no revert and no bug, reports that `lastTested` needs moving past the planet change, leaves it where it is, and stops. That covers #766, whose `Perf:` line says its view "stands on different ground".

## R4. The run

A dedicated worktree, `perf-nightly`, with its own build directory. RelWithDebInfo, in the capture conditions of [README.md](./README.md#capture-conditions): `--no-settings`, so the window is the game's default size on this machine (3072x1728) and the interface 100%, whatever the player last saved.

Each build copy gets a hard link to the planet its SHA opens, restaged every time the copy is used. For a SHA that can open it, that is the main checkout's `planets/quickstart.wsplanet`, the planet the game is played on (n=4096 since the world coordinates migration). A planet baked today from `main` is a different world, with the landing river drawn dry, and timings from it compare with nothing, so the batch never bakes the shared planet and never builds the `quickstart-planet` target, whose bake would rewrite the shared file through a junction.

A SHA whose `kMaxGridSubdivision` (read from its own source with `git grep`) is below 4096 refuses the shared planet at load. For that SHA the batch builds its `worldgen-cli` in the batch worktree and bakes `--n <its cap> --seed 424242 --save-planet` to `perf-results/nightly/planets/quickstart-n<n>-<sha>.wsplanet` (written to a `.partial` name and renamed when done, with the log in the night folder as `bake-<sha>.log`), once; later nights reuse the file. Every SHA from before the migration's planet change has the 2048 cap and gets an n=2048 bake. That bake is the world those SHAs shipped with, so the views stand on different ground at the two ends of such a range (the river view is still the landing, but a different landing), and a comparison across it says how the two worlds cost, not that the code changed. The `sim` bench target, the one that reads a planet, gets the same planet in `WORLDSIM_PLANET`; the others are handed the shared one and never make a SHA bake. A SHA that still can't load its planet, after a worldgen format change, fails its captures and the report says so.

Each take launches the snapshot's game and waits for the game scene, reading `/api/state?what=scene` meanwhile. A load that fails (the loading or splash scene answering `failed: true`) fails the take at once with the scene's own errors; a launch not in the game scene after 180 s fails with the last scene and progress it saw; a take still running after 20 minutes fails; and inside a capture, a scenario not done a minute past its own sample spacing (and settle) fails as stalled. Each failure closes the game through its port's `exit` control, then by its PID if that doesn't take, and the night goes on to the next take.

- Build `lastTested` (base) and the tip. ccache makes the base cheap.
- Capture both the same night, interleaved base, tip, base, tip: two runs each at the river, coast, and desert views (`organic-terrain/terrain-polygons-architecture.md`, section 6), and at the river with the player visibility cover drawn. Sixteen captures.
- Each capture of the three views is today's suite: idle at zooms 20, 8, 3, 1.5, 0.75, 0.5, 0.25, then the two scroll scenarios, with the GPU hold on. They run with the cover off (`/api/dev/reveal?on=1`), so coast and desert, 14.6 km and 106 km from any colonist, time the world and not a black frame, and the river's numbers stay comparable with history.
- The cover capture is a fourth view, `river-cover`: the river's place with the cover on, at zooms 3, 1.5 and 0.75 and no scroll scenarios. It is a cell of its own, so the cover's cost reads by itself, against the same night's base. The river is where colonists are, so the cover has seen ground, sight shapes and black ground to draw. The zooms are the ones a daytime comparison read the cost at; the cover is two full-view fills through stencil masks, so its cost does not grow with zoom, and the other four add launches without adding anything the three don't show. The scroll scenarios are left out because they time chunk generation as the view moves into black ground, which the river's scroll scenarios already do, and the cover's cost is read at rest. Coast and desert have no cover capture: from there the cover would be all black fill, which is the river's black region with nothing else in it. A night with all four views is sixteen launches, four more than before, and the four new ones take three scenarios each where a full view takes nine (12 scenario takes on top of 108); `node scripts/perf.mjs measure --plan` prints the launches and scenario takes without running anything.

The frame capture sees chunk generation only as scroll spikes, so the libraries' microbenchmarks run beside it (`perf.mjs bench`) on nights when a merge reached them (R3): the same two SHAs, two runs each, interleaved, under the same idle gate and machine watch. They are CPU-only, launch no game, and other processes' GPU use doesn't void them. Their executables are copied to `perf-results/nightly/bench-builds/<sha>/<target>-benchmarks/`, and the SHA's staged assets sit beside them at `bench-builds/<sha>/assets/`. A benchmark run still going at the deadline is killed like a build, and counts as missing. A `<sha>/<target>/` folder is not read. `<sha>/assets/` is the staged assets, and is copied again when `<sha>/.worldsim-root` is missing. A night can run either measurement without the other.

`sim-benchmarks` (the decision, vision and navigation benches) is timed the same way as the other three, with two differences that are data on its target in `kBenchTargets`, not branches in the verdict. Its benchmarks are one cold iteration each, so the runner repeats it three times and takes each benchmark's median (the others run once, each averaging many iterations itself). Its landing benchmarks read the quick-start planet, which the runner hands every target through `WORLDSIM_PLANET` (the shared `planets/quickstart.wsplanet`; the batch worktree has none of its own). The `assets` and `sim` benchmarks read definitions from `assets/` under their root, the nearest folder above the exe that holds `.worldsim-root` ([Where tests find the repo](./README.md#where-tests-find-the-repo)). A snapshot's exes sit outside any checkout, so each SHA's snapshot is a root of its own: a copy of that SHA's `assets/` (planets left out) at `bench-builds/<sha>/assets`, beside the target folders, and the marker at `bench-builds/<sha>/.worldsim-root`, written once the copy is done. Each side reads its own SHA's assets, whatever the batch worktree has checked out. The snapshots sit inside the main checkout, which has a marker of its own, so an exe in a snapshot that lacks its marker (never staged, or a stage that stopped halfway) would find the main checkout and time its live `assets/`. An exe under `bench-builds/` is a snapshot's whichever command launches it, the batch or a session's `bench --exe`: the runner checks before every launch of one that the root above it is the snapshot's own, and fails the run otherwise, naming both folders. Any other exe a session hands `bench --exe` is not held to a root: it reads the `assets/` of the checkout it stands in, this one or another worktree's, so one checkout's script can time another worktree's build. `--exe` refuses two more things. One is an exe with no checkout above it. The other is an `assets` or `sim` exe that does not hold the marker's name as plain bytes: one built before benchmarks found `assets/` this way reads `..\assets` from its working directory, where nothing is staged, and would time a load of a folder that is not there. The name is an array with external linkage in `RepoRoot.cpp`, which a compiler emits whole whatever it does with the uses; MSVC Debug and RelWithDebInfo executables hold it once. If the refusal ever names an exe known to be built with the helper, the toolchain has not kept the array, and `findsRootByMarker` in `scripts/perf/bench.mjs` is the thing to fix, not the exe. And the nightly leaves out the sight-forest benches (`BM_SightForest*`), because one pass of them takes about ten minutes; a change to that code times them by hand with `perf.mjs bench --exe ... --filter`. What is left is the cost to know when tuning the batch: one sim pass (three repetitions) took about fifteen minutes on a loaded machine, and a night runs it four times (two runs on each of two SHAs), so budget about an hour for the sim target alone. A benchmark that skips itself is listed in the report as skipped and is not judged. One that fails (`SkipWithError`, such as a validation check) is listed by name as errored, with its message and which side it ran on, and is not judged either; `bench` and `compare` then exit 1. An error is not a timing regression, so it starts no revert. A target with nothing left to judge is inconclusive if the tip errored or skipped any of it, so the range is retried, and `unjudged` if the tip did neither: a fault only the base has would be there again every night, so it counts as clean in the night's overall verdict and `lastTested` moves past it. The batch keeps no stored baseline for any target: each night times the base SHA and the tip SHA side by side, so the base is the baseline, and a target needs no earlier recording to be judged. A benchmark that exists on only one side is left out of the comparison.

Each SHA is built once in the worktree and its exe directory copied to `perf-results/nightly/builds/<sha>/`, without the debug files. Captures launch from the copies, a fresh game for each one, so interleaving costs no rebuilds and a bisect step reuses a SHA already built. The capture is `scripts/perf/capture.mjs`, the same code a session runs as `node scripts/perf.mjs capture`.

## R5. Verdict

The script decides. The agent never reads raw timings and forms its own view.

- Noise per cell (view x scenario x metric) is the spread between the two runs of the same SHA that night. A void run supplies none: load inflates it, and a spread that wide would pass a slower tip as clean.
- A cell regressed when the tip is worse than the base by more than three times that noise, and by at least 0.02 ms. With no noise to measure against, only a step the size of a major one counts.
- A regression is major when a regressed cell is worse by more than 10% and more than 0.25 ms on `gpuMs`, `tileGpuMs`, or frame p50, or a scroll scenario gains 33 ms spikes. Starting values, constants in the script.
- A microbenchmark is one cell, on real time (the planet pipeline benchmark works on another thread). Benchmarks run from nanoseconds to seconds, so their thresholds are shares of the base: regressed past three times the noise and 5% (two builds of unchanged code differ by 2 to 3% from layout alone), major past 25%. A major benchmark is handled like a major view.
- Regressed but not major is listed in the report and nothing else happens.
- Load only ever makes a run slower, so a void tip can't confirm a regression and a void base can't confirm a clean result. Either way the view is `inconclusive`. A void tip that is even or faster is still clean.
- A view short of the captures the night asked for (a failed capture, the 07:00 stop) is `inconclusive` unless what was captured already shows a major regression, so a partial night never advances `lastTested`. Captures that share no scenario are refused, not compared.
- The cover cell needs a cover on both sides. Each capture records whether the build answered the reveal verb (`revealVerb`). When only one of base and tip did, the two draw different frames, and the cell's verdict is `unjudged`: the report says the base predates the cover (or the tip lost it), the cell neither blocks `lastTested` nor reaches the revert flow, and it counts as clean in the night's overall verdict. That is the first night after the cover merged, with a base from before it. From the next night both SHAs have the cover and the cell is judged like any other, with the same noise, void and major rules. A cover cell with no captures on a side is `inconclusive` as for any view.
- Draw calls, triangles, and upright counts are reported per cell as context, and a count that moved is the first clue to the cause.

## R6. Isolating a major regression

1. Read what's already there before building anything. Which cells and metrics moved points at a subsystem (`tileGpuMs` at the ground shader, upright draws at trees, `updateMs` at the sim), and the range's `Perf:` lines and diffs say which PR touched it. That names a suspect.
2. With a suspect: build the suspect merge and its first parent, capture only the views that failed, two runs each. If the step is there, it's the offender.
3. Without one, or if the suspect was clean: bisect the range's perf-relevant merges on first-parent, halving, failing views only.
4. With the offender found, build the tip with that merge reverted, on a scratch branch that is never pushed, and capture again. Clean: done. Still regressed: there is a second offender, repeat from step 1 on what's left, adding its revert to the scratch branch. Each offender's draft PR (R7) is its own branch from the tip with only its own revert.
5. Salal's perf suite runs only when the offending merge changed the salal `GIT_TAG`, at the old and new tags, to say whether the engine's numbers moved (file it in salal) or worldsim's use of it did. Never otherwise.

The idle gate and the 07:00 stop apply throughout. A night that runs out reports what it narrowed the range to and picks up there the next night.

## R7. Outcome

- Clean: `lastTested` advances to the tip.
- Major regression: for each offender, a draft PR reverting its merge (`git revert -m 1`), with the table of cells, base and tip numbers, and noise; a comment on the original PR linking it; a bug in Specboard filed from the original item. Kevin decides whether the revert merges. When the offender is a ground boundary, the revert moves the ground back, so its `Perf:` line carries the same phrase. `lastTested` advances to the tip either way, and the offender is recorded as open so later nights measure against it instead of reporting it again.
- Every night writes `perf-results/nightly/<date>/report.md` and the raw captures beside it: the range, what was relevant, the verdict per view, anything void or inconclusive, and open regressions. The agent ends its session with the report's summary.

The batch never merges or reverts on `main` itself.

## How it's built

An agent orchestrates and a script measures.

- `scripts/perf.mjs` (Node, ESM, no dependencies) has one subcommand per deterministic step: `idle-wait`, `range`, `measure`, `bench`, `compare`, `state`, and `setup`, plus `capture` and `bench --exe` for a session's own change. Its header lists the options. `scripts/perf/capture.mjs` is the capture, `scripts/perf/bench.mjs` the microbenchmark run, and `scripts/perf/compare.mjs` the verdict, with R5's thresholds as constants.
- `.claude/skills/perf-nightly/SKILL.md` is the procedure the agent follows: it calls the subcommands in order and does the parts that take judgement, which are reading the `Perf:` lines, picking a suspect, and writing the revert PR, the bug, and the report.
- A Claude scheduled task starts a local agent session at 02:00 that runs the skill.
- The build worktree is `.claude/worktrees/perf-nightly` in the main checkout. The tooling runs from it too, at `origin/main`: `measure` moves its HEAD to build a SHA and puts it back when it finishes.
- State and results live in the main checkout's `perf-results/nightly/`, which git ignores: `state.json`, `builds/<sha>/`, `bench-builds/<sha>/`, and one folder a night with its captures, build logs, comparison tables, and report.

`node scripts/perf.mjs setup` creates the worktree and the first `lastTested`.

## What has run

As of 2026-11-10:

- `compare` against the repo's earlier captures: the 2026-11-01 `main` pair against the 2026-11-02 ground-blending pair at the desert view answers `regressed` with no major cell, and names the one `tileGpuMs` cell the ground-textures ledger records. The unpinned 2026-10-31 `main` captures against the held 2026-11-01 ones answer `major`, which is the GPU downclocking WOR-553 found.
- `range` against `main`'s history: eight merges, six relevant by path, one salal bump, one `Perf: none` read from its PR.
- `idle-wait` and the gate inside `measure`, on a working day: a capture voided itself when another session's `cmake` started, and the batch then held for 25 minutes while the machine alternated between `idle` and `mostly-idle`, never reaching two idle checks in a row.
- `measure` and `compare` on two real SHAs at the river view, one run each, with the gate off: both built in the batch worktree, the game launched from the build copies, and `compare` answered `clean` with the tip's capture marked loaded. That run found two faults, both fixed: a base build older than the `uprights` view answered 404 and stopped the capture, and the batch baked its own planet (R4).
- `bench` and `compare --bench`, with the gate off: the assets benchmarks built at two real SHAs in the batch worktree and run twice each, and the world benchmarks run twice from one build, which agreed within about 3%. On `main`'s history `range` names `world` and `worldgen` and leaves `assets` out, because the tree-variety merge changed its benchmark.
- The cover cell (2026-11-13): `compare.test.mjs` covers the first-night rule (a cover on one side only is `unjudged`, either way round; no `revealVerb` counts as no cover; both sides with it are judged and a step is major) and that an unjudged cell never lifts a night above clean. `measure --plan` prints sixteen launches. Functionally, with the numbers ignored: two fresh launches of the game from a build of this branch each took a `river-cover` capture (`revealVerb` true, `reveal` false, `/api/state?what=visibility` read `revealed:false` during and after, zooms 3, 1.5 and 0.75, no scroll scenarios). `compare` judged that pair, and with `revealVerb` falsified on the base, as a build without the verb would record it, both `compare` and `compare --night` (on a throwaway folder) answered `unjudged` for the cell and `clean` overall. `measure` itself has not run end to end.
- New view places and launch handling (2026-12-21): `game.test.mjs` covers a failed load ending the wait with the scene's errors (the state as an object and as text), the launch timeout naming the last scene and progress, a game that exits or never answers, and `withTimeout`; `planet.test.mjs` the cap read from `git grep`, which SHAs get their own bake, and its path and arguments. Functionally, untimed, on `main` after the n=4096 planet: fresh launches with `capture` at the new coast drew the shore at every idle zoom and land on the zoom 3 scroll (one call of open water on the zoom 0.75 scroll, as the coast did before the planet change), the desert drew its grass and sand edge, and two fresh launches at the new town built all 60 buildings, 240 walls and 60 doors. The bake path and the failed-load path have not run inside `measure` itself.
- Not run with numbers that mean anything. Every capture and benchmark so far was taken with other sessions working.
- Not run: a scheduled night end to end, isolation (R6), and filing an outcome (R7). The thresholds in R2 and R5 are first values.

## Related

- [Testing strategy](./README.md#performance)
- [Ground textures: clock state and the GPU hold](../technical/ground-textures.md#gpu-hold-wor-553)
