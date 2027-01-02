# Testing

Manual and AI-automated scenario tests for worldsim, driven via the debug HTTP API. A human or
an agent can run these by issuing the curl commands listed in each scenario doc; no source changes
are needed.

See [TEMPLATE.md](./TEMPLATE.md) for the scenario format and [regressions.md](./regressions.md)
for the fixed-bug repro checklist.

---

## Strategy

We test for actual regressions. The art is prototype and changes all the time, so nothing is
protected pixel for pixel: no golden images, no screenshot diffs, in CI or locally. Decided
2026-10-30, the same strategy as salal's (`salal/docs/testing/README.md`).

| Layer | Where | When |
|---|---|---|
| Unit tests | `*.test.cpp` (one `<lib>-tests` per library: `sim-tests`, `world-tests`, `assets-tests` and so on) | CI on non-draft PRs, pushes to `main`, nightly, and by hand, less what already passed with the same inputs ([CI test selection](#ci-test-selection)) |
| Happy-path scenarios | [scenarios/](./scenarios/) and [regressions.md](./regressions.md) | before every commit that touches what they cover |
| Gameplay perf | `node scripts/perf.mjs capture`, with the game's GPU hold on so the card stays at P0 and nobody locks clocks; each sample records the P-state and what the rest of the machine was doing, a capture taken under load is marked void, and it records the depth-sorted upright stream's draws (`uprightDrawCalls`, `uprightTriangles`, from `what=uprights`) so trees read apart from everything else ([ground-textures.md](../technical/ground-textures.md#gpu-hold-wor-553)) | in a session for its own change, after a machine-load check; the full suite in the nightly batch on `main` ([Performance](#performance)) |

- **Scenarios are the happy-path scripts.** Before committing, the relevant ones are run as a
  manual regression pass by the cheapest subagent fleet that can (Haiku-class), one agent per
  scenario, driving the game through the dev API with judgement and fuzzy matching the way a
  human tester would, and reporting pass or fail with a screenshot of what failed. A feature that
  lands adds steps or a scenario. New scenarios are as short as they can be: a numbered list,
  one line a step, the action and what you should see.
- **Assertion counts never drop.** `node scripts/test-assertions.mjs [--base <ref>] [--json]`
  holds a per-test floor on the count (only the count is compared, never what a macro checks) of
  the `EXPECT_*`, `ASSERT_*` and `FAIL`-family macros of every test (keyed `Suite.Name`, so a test moved
  between files still matches; assertions outside a test body count per file as
  `<file>::helpers`) in every `*.test.cpp`, at the base ref (default: the merge-base with
  `origin/main`) and in the working tree. It prints one line per test with fewer assertions, or
  one that vanished, and exits 1 on any (2 when it cannot trust its parse). After the drops it
  prints `NEW` lines for keys only at head and `RISE` lines for keys whose count rose. Run it on
  every PR that ports tests; nothing in CI runs it
  ([behavior-data-migration.md](../development-log/plans/2026-12-14-behavior-data-migration.md#porting-tests)). Pass
  `--base` only to compare against a specific earlier commit: `origin/main` on a branch behind main
  reports main's own edits as drops. A legitimate rename, split, fold into a helper, or
  parameterized merge still exits 1; the PR lists each old key against its new keys with the counts
  from the `NEW` and `RISE` lines, for the reviewer to accept.
- **Performance is strict, and a worse number needs an idle machine.** Rendering performance
  dropping in gameplay is the regression this project has hit most. Even or faster is a result on
  any machine; worse is only a finding on an idle one. See [Performance](#performance).
- **GL tests run on the Linux CI job.** It installs Xvfb and Mesa llvmpipe and sets `WORLDSIM_REQUIRE_GL=1`, so `GlobeGroundRenderer`, `GroundTileBaker` and `AssetRenderer` fail there if no context comes up instead of skipping. Unset, they skip without one, as on the Windows job (GDI's GL 1.1) or a box with no GL.
- **Unit tests are bounded.** Before adding one, look for a test covering the same path, and
  merge duplicates when touching a suite.
- **The dev server's lint and tree are helpers, not tests.** While building or checking UI, call
  `/api/ui/lint` (expect `"count":0` before screenshotting) and read element bounds from
  `/api/ui/tree` rather than judging coordinates by eye. On demand only. The headless scene lint at a
  list of window and interface sizes (`SceneLayout.test.cpp`, through salal's `app::lintAt`) is a unit
  test and runs under ctest in CI, where it gates.

---

## CI test selection

The Tests workflow (`.github/workflows/tests.yml`) builds everything on both jobs, then runs only
the ctest entries that haven't already passed with exactly the same inputs: test-result caching,
per test exe. `scripts/ci/test-select.mjs` does it, from what CMake reports after configure, so a
new library or test needs no edit to the script or the workflow.

A test's key is a hash of:

- the git tree of the source dir of every in-repo target in its exe's dependency closure, from
  CMake's file API, custom targets included (the base shader, shader staging, the font atlases'
  `tools/font-atlas` and `tools/generate_sdf_atlas`), and the tree of the dir of any source a
  target lists from outside its own dir. A submodule counts by its commit;
- every keyed top-level entry, claimed ones included, when the closure has a target defined in the
  root `CMakeLists.txt`, since such a target's inputs can be anywhere. Only the
  `asset-cli-validate-*` entries have one (`asset-cli-assets`, the copy of `assets/` beside the exe),
  so they rerun on any change there. Give any other target a test depends on its own folder, as
  `font-atlas` has;
- any in-repo include dir those targets compile with that isn't inside one of their own dirs, whole.
  No library has one: each one's include root is its own dir, which adds nothing, and one that
  exported `libs/` would rerun its tests on any change there;
- every `CMakeLists.txt` in a dir above one of those targets' dirs (a target's own is in its tree);
- its command line and the properties that change what runs (`ENVIRONMENT`, `WORKING_DIRECTORY`;
  not `TIMEOUT`, `PROCESSORS` or `LABELS`);
- the data dirs it declares;
- a global part, in every key: every top-level file and dir except `docs/`, `.claude/`,
  `perf-results/`, `*.md`, `.vscode/`, `.clang-format`, `.clang-tidy`, `.gitignore`, `LICENSE`,
  `scripts/` and `.github/`, and except the dirs targets and any test's data dirs account for
  (`libs/`, `apps/`, `tools/`, `assets/`, `fonts/`); `tests.yml`, `.github/actions/` and
  `scripts/ci/` added back; every CMake file configure reads that isn't a `CMakeLists.txt`
  (`cmake/test-data.cmake`, a helper anywhere, ignored dirs included); and every `CMakeLists.txt`
  with no target at or below its dir. So the root `CMakeLists.txt` (salal's tag), `cmake/`,
  `vcpkg.json` and any new top-level file rerun everything;
- the OS, the compiler and its version, and the build type.

A pass is a marker file named for the test and its key, kept in the Actions cache per job
(`test-markers-linux-`, `test-markers-windows-`). A run restores the newest set on its branch,
else main's, skips each test whose marker is there and was recorded in the last 48 hours, and
saves a new set when it changed: one marker for each test that passed in this run or was skipped
on a valid one, nothing else, so a failed, cancelled, or missing test never has one. A test
planned to run with no result fails the job and saves nothing. A run where nothing passed saves an
empty set too, so the passes it restored don't outlive it. A carried marker keeps the time it was
recorded, so a branch whose own set shadows main's reruns each test at least every 48 hours and
picks up a failure the nightly run found. On main the nightly run re-records every pass, which
keeps main's set fresh. On a pull request the checkout is the merge commit, so keys describe the
merged tree.

**Declaring data dirs.** A test that reads repo files at run time names their dirs next to its
`worldsim_add_test`, in the same `CMakeLists.txt`, relative to the repo root:

```cmake
worldsim_add_test(theme-tests theme-tests)
worldsim_test_data(theme-tests fonts)
```

- Not needed for files inside the dir of a target in the exe's closure, such as your own
  library's fixtures or shaders. That dir's tree is already in the key.
- Needed for everything else, including files the test reaches through a copy staged next to an
  exe or into the build dir: declare the source dir the copy comes from.
- The dir has to be tracked source; an untracked or gitignored one fails the plan.
- A new reader of a top-level dir that another test already declares (`assets`, `fonts`) has to
  declare it too: once declared, that dir is out of the global part, so nothing else reruns the
  test when it changes.
- A script that a custom command runs is invisible to CMake's file API. Keep it in a target's dir
  or in a top-level dir the global part keys, not under `scripts/` or `docs/`.

`cmake/test-data.cmake` stores the dirs as the test's `REQUIRED_FILES`, which ctest's JSON reports
and the script reads back; ctest also reports the test Not Run if one is missing. Today
the `asset-cli-validate-*` entries and each `assets-tests-<n>` and `world-view-tests-<n>` shard declare `assets`,
each `sim-tests-<n>` shard `assets/config`, `theme-tests` `fonts`, and `world-sim-tests` `assets` and `fonts`.

**Forcing a full run.** Run the workflow by hand (Actions, Tests, Run workflow) with "Ignore
recorded passes and run every test" ticked. The nightly run at 09:00 UTC does the same and records
the passes, which catches what a key can't see: a new runner image, Mesa, the system GL.

**Places on the planet.** The suites that build a world run at the place `WORLD_TEST_PLACE` names, 0 to 6
(`libs/world/world/coordinates/WorldPointTestSupport.h`), and at 0 when it is unset, as every run above is. The Linux
nightly run takes one of the other six as well, a different one each night, and writes which in the job's summary.
To see its failure here, set `WORLD_TEST_PLACE` to that number and run the suite.

**Reading it.** Each job's summary has a table: every test, run or skipped, its key, and why. A
skipped test names the commit, run, and time where it passed with that key; a test that runs names
the inputs that changed since its last recorded pass, or says the recorded pass expired. The
`test-results` artifacts carry `test-select/plan.json` with every key's inputs. Locally, against a
build dir that had `query` run before its configure, with every planned test built (exclude the
rest):

```bash
node scripts/ci/test-select.mjs query --build-dir build   # then configure and build
node scripts/ci/test-select.mjs plan --build-dir build --config Debug \
  --exclude "(benchmarks|worldgen-tests-heavy)" --explain [--rev <rev>]
```

`--config` is needed on the Ninja Multi-Config `windows` preset. Keys hash the tree of `HEAD` (or
`--rev`), never uncommitted edits. `--explain` prints each test's inputs and key; `--rev` keys
another commit's tree with this build's graph.

---

## Performance

The dev machine runs several agent sessions at once, each building, baking planets, or running a
game, so its CPU and GPU are often maxed by something else. A timing taken then measures the other
sessions as much as the change. Decided 2026-11-10, after sessions lost days to captures taken
under load and to re-runs chasing regressions that were never there. The GPU hold keeps the card
at P0; it does nothing about another process taking the card or the cores.

### Capture conditions

Every capture, a session's and the nightly batch's, runs world-sim with `--no-settings`: the player's
`settings.json` is neither read nor saved, so the window opens at its default size, 80% of the primary
monitor's work area (3072x1728 on this machine), with the interface at 100% and vsync on until the capture
turns it off. Nothing the capture changes, the vsync it sets included, reaches the player's settings.
`scripts/perf.mjs` passes the flag where it launches the game; a session launching its own passes it too.

### Timing your own work in a session

Allowed when the change calls for it, with three conditions.

1. **Scoped.** Time what the change could move: the view and the zooms it touches, against `main`.
   The full three-view suite is the nightly batch's job.
2. **Checked.** `node scripts/machine-load.mjs` before the capture and again after, with the game
   closed. It reads CPU, GPU load, and other sessions' build, test, and game processes, and
   answers `idle`, `mostly-idle`, or `busy`. GPU load is nvidia-smi's utilization, except while the
   graphics clock is at most a quarter of its maximum (the card at its idle clock), where it is
   scaled by clock over maximum: a card there reports 25 to 45% utilization of almost no capacity.
   At any higher clock the raw utilization stands. On `busy` don't time anything.
3. **Budgeted.** Every capture launches the game on Kevin's desktop and holds the machine while it
   runs. Decide the launches before the first one and stop when the question is answered.

With world-sim in the game scene on your port, started with `--no-settings`, once on `main` and once on the branch:

```
node scripts/perf.mjs capture --port <PORT> --view river --zooms 3,1.5 --no-scroll --out <file>.json
node scripts/perf.mjs compare --base <main>.json --tip <branch>.json
```

`--view` is `river`, `coast` or `desert` (or `--x` and `--y` in meters from the landing). These time the world with the player
visibility cover off. `river-cover` is the river with the cover drawn, at zooms 3, 1.5 and 0.75 with no scroll.
`town` is 60 scripted walled buildings and their colonists, built by `/api/dev/test-base` about 110 m
from the landing, at zooms 0.25, 1, 3 and 8 with no scroll.
The places are in `scripts/perf/places.mjs`, for the n=4096 Quick Start planet: `coast` is the south shore of a lake 17 km north of the landing
(its zoom 3 scroll runs east onto land, its zoom 0.75 scroll north over the lake, which draws as one call of open water),
`desert` a grass and sand edge 130 km north, and `town` sits clear of the landing river and inside the ground the colonists
have meshed. Each place also has numbers for a build of the flat map, where the same ground lay elsewhere, picked to have as much
of each kind of ground in view, and the script asks the game's camera view which game it is. A build from
before that planet opens an n=2048 bake instead, a different world, so the same numbers there are
a different spot, and a night whose base predates the planet stops without measuring
([nightly-perf-batch.md](./nightly-perf-batch.md), R3).
A `town` capture needs a fresh launch each time, since the verb refuses to build a second time on the same ground.
The SHA captured must contain the verb.
`--pan` adds a pan at full speed over land at zooms 0.25, 0.5, 1 and 3, and counts how much of the screen showed ground
not made yet, frame by frame, and the ground really covered; the GPU hold is off for it, so its frames are the ones a player gets. The nightly batch leaves it out. The whole budget of
[world-coordinates.md](../technical/world-coordinates.md) 13.1, that pan included, is one command, which launches the game
itself (four times a run) and prints the table, marked "Not to be used" when a run was void or the machine read busy:

```
node scripts/perf.mjs budget --game build/apps/world-sim/RelWithDebInfo --bench build/libs/sim/RelWithDebInfo/sim-benchmarks.exe
```

It pans over three kinds of ground, 20 s a line (`scripts/perf/layers.mjs`):

1. New ground, which has to be made, with reveal on: straight west, the same as `--pan`, then one sharp turn at zoom 0.25
   (west, back east, south, stop).
2. Ground explored earlier that no colonist sees now, with reveal off, at zooms 0.25, 0.5, 1 and 3. Colonists spawned for it are teleported along
   8 km and removed again, so the shading is drawn and the ground they left has to be made again. At zoom 0.25 the pan
   turns back once. The explored strip fills the view at zooms 1 and 3, half of it at 0.5, and a quarter at 0.25.
3. The colony, with reveal off, at zooms 1, 3 and 8: to and fro over the `town` view's 60 buildings, whose colonists
   have foundations to build between them. The table says how many were at work before and after.

Only ground that should show counts as unmade: colonists have also stood along the edges of the wider views, so whatever
part of a chunk comes on the screen has seen ground in it. `--layer 1`, `2` or `3` runs one of them alone, in one launch a run and without `--bench`:

```
node scripts/perf.mjs budget --game build/apps/world-sim/RelWithDebInfo --layer 2 --runs 1
```

The nightly batch leaves `town` out unless a command names it: `measure --views town` and `compare --night --views town`.
`compare` answers `unjudged` for `town` captures that differ in buildings, walls, or doors, or when only one has any. Leave out `--zooms` and `--no-scroll` for every zoom and the two scroll scenarios.
`compare` answers `unjudged` for a pair of cover captures when only one build has the cover. The capture also watches the machine
while it runs: CPU and GPU use by everything that isn't the game, and other sessions' build, test
and game processes. Past a threshold it marks itself void, and `compare` then answers
`inconclusive` where a loaded capture can't settle it. Take the verdict from `compare`; don't read
timings out of the files by eye. With one capture a side it has no noise to measure against and
flags only a step the size of a major regression; two a side measures the noise.

Chunk and planet generation, and the sim's decision, vision and navigation work, have
microbenchmarks (`*.bench.cpp`, built as `world-benchmarks`, `assets-benchmarks`,
`worldgen-benchmarks` and `sim-benchmarks`), which time them directly and launch no game. What the whole
simulation costs a frame, by system and by colonist, is `world-sim-benchmarks`, which no batch runs
([Getting the numbers](../technical/simulation-threading.md#getting-the-numbers)). For a
change to that code, build the target in RelWithDebInfo on `main` and on the branch and run it
through the same watch:

```
node scripts/perf.mjs bench --exe build/libs/world/RelWithDebInfo/world-benchmarks.exe --out <file>.json
node scripts/perf.mjs compare --base <main>.json --tip <branch>.json
```

The same rules apply, with thresholds as shares of the base time: past the noise and 5% is
regressed, past 25% is major.

No benchmark number is stored anywhere. A sim benchmark is compared against `main` built and run in
the same session with `perf.mjs bench` and `compare`, and that comparison is what "within noise of
the baseline" means for a migration ticket. A session stages nothing by hand: the runner hands every
target the shared planet (`WORLDSIM_PLANET`), and the `assets` and `sim` benchmarks read `assets/`
from the checkout their exe was built in, which they find as every test does
([Where tests find the repo](#where-tests-find-the-repo)). `--exe` takes an exe from this checkout
or another worktree's, which reads its own checkout's `assets/`. It refuses an exe with no checkout
above it, an `assets` or `sim` exe that does not hold the marker's name (one built before benchmarks
found `assets/` that way, which would time a load of a folder that is not there), an exe in a
nightly snapshot folder whose snapshot is not staged, and a bare `--filter`; `compare` refuses two files that ran different filters or
repetitions. `sim-benchmarks` runs three times and takes each benchmark's median, since its
benchmarks are one cold iteration each. A benchmark that skips itself is named in the report and
not judged. One that fails (`SkipWithError`) is listed as errored, with its message and side, is
not judged, and makes `bench` and `compare` exit 1 once their results are written. A target with
no benchmark it can judge is `inconclusive` if the tip errored or skipped any, and `unjudged` if it
errored or skipped none.

`--filter <benchmark_filter>` on `bench --exe` times only the cases it names, and a leading `-` leaves
them out.

Reading the result:

| Result | Machine | What it means | What to do |
|---|---|---|---|
| Even with `main`, or faster | `idle` or `mostly-idle` | Good. Load only makes a change look slower | Record it, move on. No repeat to confirm |
| Worse | both checks `idle` | Real | Act on it |
| Worse | either check `mostly-idle` | The change, or the machine. Not a finding | One more run is fine once the check reads `idle`. Otherwise write "worse under load, unconfirmed" in the `Perf:` line and leave it to the nightly batch |

On a worse result that isn't confirmed, don't loop on re-runs, bisect, or start investigating, and
don't report it as a regression. The same goes for a timing seen in passing (the metrics overlay,
a slow launch, a test that took long).

**No new baselines with any activity on the machine.** A number is written into a doc or a perf
ledger for later comparison only when both checks read `idle`. Anything else is a same-run
comparison and stays in the PR. That includes a win: faster under load says "no regression", and
the PR says so with the verdict beside it. It isn't a measured speedup to quote in docs or on the
board.

Counts read the same on a busy machine and need no check: `drawCalls` and `triangleCount` from
`/api/metrics`, `/api/state?what=uprights`, entity and chunk counts. One launch per side, fixed
camera, read, exit. Often they answer the question without a timing.

Every PR that could move frame time, sim tick time, or chunk generation carries a `Perf:` line in
its body: what could move, which views or zooms would show it, and what was measured under which
verdict. A change that can't move anything says `Perf: none`. Nothing waits on perf to merge.

### The nightly batch

The backstop, and where an unconfirmed result gets settled. In the early morning, once the machine
measures as idle, an agent times `main`'s tip against the last SHA it tested, and on a major
regression finds the PR behind it and opens a draft revert. Agents run it and decide what it
covers, the cover's cost at the river included; Kevin never asks for a perf run. [nightly-perf-batch.md](./nightly-perf-batch.md) is the
spec, and the `/perf-nightly` skill runs it.

---

## Scenarios

| # | Name | File |
|---|------|------|
| 01 | Craft axe and Storage Box | [scenarios/01-craft-axe-and-box.md](./scenarios/01-craft-axe-and-box.md) |
| 02 | Stock a storage container with wood | [scenarios/02-stock-storage-container-with-wood.md](./scenarios/02-stock-storage-container-with-wood.md) |
| 03 | Build wood foundation | [scenarios/03-build-wood-foundation.md](./scenarios/03-build-wood-foundation.md) |
| 04 | Build walls | [scenarios/04-build-walls.md](./scenarios/04-build-walls.md) |
| 05 | ui-sandbox scene menu and gallery | [scenarios/05-ui-sandbox-menu-and-gallery.md](./scenarios/05-ui-sandbox-menu-and-gallery.md) |
| 06 | asset-manager browse | [scenarios/06-asset-manager-browse.md](./scenarios/06-asset-manager-browse.md) |
| 07 | Pause menu | [scenarios/07-pause-menu.md](./scenarios/07-pause-menu.md) |
| 08 | HUD text fits | [scenarios/08-hud-text-fits.md](./scenarios/08-hud-text-fits.md) |
| 09 | Ground tiles | [scenarios/09-ground-tiles.md](./scenarios/09-ground-tiles.md) |
| 10 | World creator coasts | [scenarios/10-world-creator-coasts.md](./scenarios/10-world-creator-coasts.md) |
| 11 | Trees by zoom | [scenarios/11-trees-by-zoom.md](./scenarios/11-trees-by-zoom.md) |
| 12 | Colonists eat | [scenarios/12-colonists-eat.md](./scenarios/12-colonists-eat.md) |
| 13 | Colonists walk round obstacles | [scenarios/13-colonists-walk-round-obstacles.md](./scenarios/13-colonists-walk-round-obstacles.md) |
| 14 | Player visibility | [scenarios/14-player-visibility.md](./scenarios/14-player-visibility.md) |
| 15 | Builder work spots | [scenarios/15-builder-work-spots.md](./scenarios/15-builder-work-spots.md) |
| 16 | Rooms inside rooms, and the builder of a closing wall ending outside | [scenarios/16-rooms-inside-rooms.md](./scenarios/16-rooms-inside-rooms.md) |
| 17 | Interface size | [scenarios/17-interface-size.md](./scenarios/17-interface-size.md) |
| 18 | Colonist thoughts | [scenarios/18-colonist-thoughts.md](./scenarios/18-colonist-thoughts.md) |
| 19 | Load errors on screen | [scenarios/19-load-errors-on-screen.md](./scenarios/19-load-errors-on-screen.md) |
| 20 | Drawing tools | [scenarios/20-drawing-tools.md](./scenarios/20-drawing-tools.md) |
| 21 | Colonists wash | [scenarios/21-colonists-wash.md](./scenarios/21-colonists-wash.md) |
| 22 | Colonists sleep | [scenarios/22-colonists-sleep.md](./scenarios/22-colonists-sleep.md) |
| 23 | Colonists relieve themselves | [scenarios/23-colonists-relieve-themselves.md](./scenarios/23-colonists-relieve-themselves.md) |
| 24 | Pull between storage containers | [scenarios/24-pull-between-storage-containers.md](./scenarios/24-pull-between-storage-containers.md) |
| 25 | Rotatable items | [scenarios/25-rotatable-items.md](./scenarios/25-rotatable-items.md) |
| 26 | Colonists build openings | [scenarios/26-colonists-build-openings.md](./scenarios/26-colonists-build-openings.md) |
| 27 | Landing sites | [scenarios/27-landing-sites.md](./scenarios/27-landing-sites.md) |
| 28 | Colonists enjoy nature | [scenarios/28-colonists-enjoy-nature.md](./scenarios/28-colonists-enjoy-nature.md) |
| 29 | Crafting dialog | [scenarios/29-crafting-dialog.md](./scenarios/29-crafting-dialog.md) |
| 30 | Cut a built foundation | [scenarios/30-cut-a-built-foundation.md](./scenarios/30-cut-a-built-foundation.md) |
| 31 | Wall look | [scenarios/31-wall-look.md](./scenarios/31-wall-look.md) |
| 32 | Low mood | [scenarios/32-low-mood.md](./scenarios/32-low-mood.md) |
| 33 | A Storage Box takes every category it holds | [scenarios/33-storage-box-takes-every-category.md](./scenarios/33-storage-box-takes-every-category.md) |
| 34 | Crafts put down for needs | [scenarios/34-crafts-put-down-for-needs.md](./scenarios/34-crafts-put-down-for-needs.md) |
| 35 | Day and night | [scenarios/35-day-and-night.md](./scenarios/35-day-and-night.md) |
| 36 | Colonist poses | [scenarios/36-colonist-poses.md](./scenarios/36-colonist-poses.md) |
| 37 | Colony orders | [scenarios/37-colony-orders.md](./scenarios/37-colony-orders.md) |
| 38 | Held places | [scenarios/38-held-places.md](./scenarios/38-held-places.md) |
| 39 | Colonist bodies | [scenarios/39-colonist-bodies.md](./scenarios/39-colonist-bodies.md) |
| 40 | Colonists sit | [scenarios/40-colonists-sit.md](./scenarios/40-colonists-sit.md) |
| 41 | Enclosed room shade | [scenarios/41-enclosed-room-shade.md](./scenarios/41-enclosed-room-shade.md) |
| 42 | Selected things that go | [scenarios/42-selected-things-that-go.md](./scenarios/42-selected-things-that-go.md) |
| 43 | Work priorities | [scenarios/43-work-priorities.md](./scenarios/43-work-priorities.md) |
| 44 | The work table | [scenarios/44-work-priorities-table.md](./scenarios/44-work-priorities-table.md) |
| 45 | Colonists weave cloth | [scenarios/45-colonists-weave-cloth.md](./scenarios/45-colonists-weave-cloth.md) |
| 46 | Items that are their own thing | [scenarios/46-items-that-are-their-own-thing.md](./scenarios/46-items-that-are-their-own-thing.md) |
| 47 | Owners | [scenarios/47-owners.md](./scenarios/47-owners.md) |
| 48 | Garments are things | [scenarios/48-garments-are-things.md](./scenarios/48-garments-are-things.md) |
| 49 | What a garment is made of | [scenarios/49-what-a-garment-is-made-of.md](./scenarios/49-what-a-garment-is-made-of.md) |
| 50 | The supply chain | [scenarios/50-supply-chain.md](./scenarios/50-supply-chain.md) |
| 51 | Colonists change clothes | [scenarios/51-colonists-change-clothes.md](./scenarios/51-colonists-change-clothes.md) |
| 52 | Inventory tab | [scenarios/52-inventory-tab.md](./scenarios/52-inventory-tab.md) |
| 53 | Equipped tab | [scenarios/53-equipped-tab.md](./scenarios/53-equipped-tab.md) |
| 54 | Conditions screen | [scenarios/54-conditions-screen.md](./scenarios/54-conditions-screen.md) |
| 55 | Colonists choose their clothes | [scenarios/55-colonists-choose-clothes.md](./scenarios/55-colonists-choose-clothes.md) |
| 56 | Sew a shirt from any cloth | [scenarios/56-sew-from-any-cloth.md](./scenarios/56-sew-from-any-cloth.md) |
| 57 | The poles | [scenarios/57-the-poles.md](./scenarios/57-the-poles.md) |
| 58 | Tell a colonist to wear it | [scenarios/58-tell-a-colonist-to-wear-it.md](./scenarios/58-tell-a-colonist-to-wear-it.md) |
| 59 | Outfits screen | [scenarios/59-outfits-screen.md](./scenarios/59-outfits-screen.md) |
| 60 | Doors | [scenarios/60-doors.md](./scenarios/60-doors.md) |
| 61 | Draw a field | [scenarios/61-draw-a-field.md](./scenarios/61-draw-a-field.md) |
| 62 | Clear a field | [scenarios/62-clear-a-field.md](./scenarios/62-clear-a-field.md) |
| 63 | Paint a field | [scenarios/63-paint-a-field.md](./scenarios/63-paint-a-field.md) |
| 64 | The look of tilled ground | [scenarios/64-the-look-of-tilled-ground.md](./scenarios/64-the-look-of-tilled-ground.md) |
| 65 | Till a field | [scenarios/65-till-a-field.md](./scenarios/65-till-a-field.md) |
| 66 | True pause | [scenarios/66-true-pause.md](./scenarios/66-true-pause.md) |
| 67 | Seed for a field | [scenarios/67-seed-for-a-field.md](./scenarios/67-seed-for-a-field.md) |
| 68 | Take placed items apart | [scenarios/68-take-apart.md](./scenarios/68-take-apart.md) |
| 69 | Dig a hole | [scenarios/69-dig-a-hole.md](./scenarios/69-dig-a-hole.md) |
| 70 | Plantings that grow | [scenarios/70-plantings-that-grow.md](./scenarios/70-plantings-that-grow.md) |
| 71 | Sow a field | [scenarios/71-sow-a-field.md](./scenarios/71-sow-a-field.md) |
| 72 | From wild seed to a second sowing | [scenarios/72-from-wild-seed-to-a-second-sowing.md](./scenarios/72-from-wild-seed-to-a-second-sowing.md) |

**Scenarios that look away from the colonists turn reveal on** (`/api/dev/reveal?on=1`), since ground no colonist has seen is black (player visibility); a launch starts with it off. Scenario 14 is the one that tests the cover itself.

**Run each scenario in isolation** from a fresh launch, or use `give` / `need` dev verbs to
set preconditions from a running instance. The fully-combined four-scenario flow now runs
reliably end-to-end with one colonist; see [Known-open caveats](#known-open-caveats) for
remaining cosmetic issues.

---

## Environment

### Build

Config: **RelWithDebInfo**. Debug is too slow for a ready game scene; RelWithDebInfo keeps the
dev HTTP API and reaches the game scene in ~5 s.

```powershell
$env:VCPKG_ROOT = 'C:\vcpkg'
cmake --build build --config RelWithDebInfo --target world-sim -j8
```

Unit tests (independent of the scenario suite):

```powershell
cmake --build build --config Debug --target sim-tests
build\libs\sim\Debug\sim-tests.exe
# every library's tests: ctest --test-dir build -C Debug -LE heavy -E benchmarks
```

world-sim's own test executable (the scene layout lint) builds to `apps/world-sim/tests/<config>/world-sim-tests.exe`.

### Where tests find the repo

A test or benchmark that reads repo files (`assets/`, `fonts/`, a library's shaders) asks
`test_support::repoRoot()` (`libs/test-support`, `<test-support/RepoRoot.h>`) and builds the path
from there. The root is found when the executable runs: the nearest folder above the executable
that holds `.worldsim-root`, the marker file at the top of the checkout. So a test executable runs
from any working directory, by hand or under ctest, and reads the checkout it was built in.

No test source takes a path from `__FILE__`, and no test target gets the checkout's path in a
compile definition. Local builds share one ccache across every worktree
([build-performance.md](../technical/build-performance.md)), and an object that carries a path is
wrong in every worktree but the one that compiled it. `__FILE__` is such a path: under ccache it is
relative to the build folder in a source file, and MSVC makes it absolute in a header found beside
the file that includes it, so a worktree handed that object reads another worktree's files.

Every ctest entry is added with `worldsim_add_test(<name> <command>...)` (`cmake/test-data.cmake`),
which runs it from the build root, where no app's assets, fonts or planet are staged.

### Temp folders

A test or benchmark that writes files makes a `test_support::TempFolder`
(`<test-support/TempFolder.h>`) and writes inside it. Each is a folder of its own under the
system's temp folder, named `worldsim-<purpose>-<process id>-<count>-<random>` and removed with
its contents when the object goes away. Runs of one test executable at the same time, from one
worktree or several, never share a folder. No test names a temp folder or file of its own, by test
name or any other way: a name two processes can both arrive at is one they delete under each
other.

### Pre-generated world

A worktree needs `planets/quickstart.wsplanet` (~1.3 GiB, gitignored). Junction it from the main
checkout; see the "Sharing the pre-generated world across worktrees" note in [../CLAUDE.md](../../CLAUDE.md).
A missing file fails the load at once, naming the path it expected on the loading scene.

### Launch

```
build\apps\world-sim\RelWithDebInfo\world-sim.exe --scene=game --http-port <PORT> --background --no-settings
```

**Every launch an agent makes passes `--background`**, whichever app the scenario names
(`world-sim`, `ui-sandbox`, `asset-manager`) and whatever other flags its launch line gives. Every
world-sim launch passes `--no-settings` too: the settings file (`%APPDATA%\kcjonson\world-sim\settings.json`)
is shared by every worktree's build and Kevin's own play, and a run that stops midway, a resize, or the
dev server's `vsync` control would otherwise leave its interface size, window size or vsync saved for
every later launch. With the flag the game also keeps no world landed on, so a run can't push out the
player's (the 10 newest, in `%LOCALAPPDATA%\kcjonson\world-sim\worlds`). ui-sandbox and asset-manager
have no settings file. Scenario 17 tests that the settings are saved, so it runs on the real file and
restores it. The
window opens behind every other window and unfocused, so a pass never lands on top of Kevin's work
or takes his keyboard. Nothing else changes: the window is on the taskbar and drawn every frame,
and screenshots, injected input and state read the same. Both flags come off only for a launch made
for Kevin to test something by hand, or one he asked for. Perf captures are the scripted exception;
`scripts/perf.mjs` launches in the foreground, since a covered window isn't presented the same way.

Use a **unique non-default port** (default 8081) to avoid collision with other worktrees or a
running game instance. Reaches the game scene in ~5 s; colonist "Bob" spawns in
TemperateDeciduousForest near a river, with no axe.

`--record-orders=<file>` (builds with the dev server) writes the player's orders to a file that `world-sim-replay` plays again, over whatever the file held
([Checking a game against itself](../technical/simulation-threading.md#checking-a-game-against-itself)).

### Confirm ready

Poll until it answers 200 with JSON; before the game scene registers its views it's a 404 (`{"error":"no state provider for 'colonists'"}`):

```
GET /api/state?what=colonists
```

### Shut down

```
GET /api/control?action=exit
```

This call blocks and returns `{"status":"ok","action":"exit","shutdown":"complete"}` only after the scenes have exited, GL is torn down and the port is free; no sleep needed after it.

---

## Dev API reference

All calls below are GET requests. Substitute `<PORT>` with the port you launched on. Commands
shown as `curl.exe` (Windows); drop `.exe` on Linux/macOS.

### Coordinates

Every place a verb takes (`at`, `to`, `target`, `pt`, `near`, and each item of a `pts` list) is a dev
coordinate: an offset in metres east and south, optionally followed by `@` and the anchor it is measured from
([World coordinates, 10](../technical/world-coordinates.md)). With no anchor the offset is from the landing, so
`at=12,8` is 12 m east and 8 m south of the landing. An anchor alone is that place itself. These offsets are metres on the plane that touches the planet at the landing, so far off they read slightly longer than the panel's true ground distance (18 m at 130 km).

| Anchor | Example | Place |
|--------|---------|-------|
| `landing` | `at=12,8@landing`, `at=landing` | The landing point, the default |
| `chunk:<band>,<number>` | `to=3,4@chunk:4603,3752` | The middle of that chunk: its band, counted north from the equator from 0 and south from -1, and its number in the band, counted east |
| `entity:<id>` | `to=0,5@entity:42`, `to=entity:42` | Where that entity stands now |
| `latlon:<latitude>,<longitude>` | `at=latlon:-41.3,174.8` | That latitude and longitude, north and east positive |

Offsets are doubles. A coordinate that does not parse, names a chunk the world has none of or an entity that does not exist
is a 400 naming why; a list with one bad item is refused whole. Flora's `rect=` takes
an anchor after its four numbers; `/api/dev/visibility`'s `x=&y=` stay in metres from the landing.

The views print a place as `x`, `y` (metres from the landing, as floats, which every script reads) and beside
them `point`: `{chunk:[band, number], fromChunkMiddle:[east, south], fromLanding:[east, south]}`, `fromChunkMiddle` to
the millimetre and `fromLanding` to the nanometre. `colonists`, `placement` (the ghost and each item), `stations`,
`storage`, `ground` (each point), and the camera's `center` carry it, and `spawn` (its centre), `colonist`,
and `teleport` answer the place they used.

### Write verbs — `GET /api/dev/<verb>?<params>`

Run on the game thread at the start of the next frame, paused or not; the request waits for the
verb to run and answers with its JSON result (`{"status":"ok","verb":...}` for most verbs). Only the
game scene registers them: elsewhere, or for a verb it doesn't have, the request is a 404 at once. Place things on
**valid land** away from water; on-water placements are refused. Nothing is built in a stream a
colonist can wade (a ford): `foundation`, `walls`, and `spawn` of a station or storage container
refuse it as they refuse water, and those three answer a refusal as 400 `{"error":"..."}`, creating
nothing. Trees, reeds, and loose items still spawn in a ford: putting one there builds nothing.

A verb that did not do what it was asked answers 400 `{"error":"..."}`, and so does one given a parameter it
does not take (`kill?id=`), without a required one, or with a value of the wrong kind or out of its range (`host=x`,
`built=maybe`, `n=0`), naming it. A count is at most 1000000 where its row gives no other limit. Two verbs answer ok
with nothing done and say so in the answer: `thought` with `created` false, and `mark` with `count` 0. Yes-or-no values are `1`/`on`/`true`/`yes` or `0`/`off`/`false`/`no`.
A plain `curl` prints a 400's body without failing, so read every reply.

| Verb | Key params | Notes |
|------|-----------|-------|
| `spawn` | `def=<asset>&at=x,y&n=1&scatter=0&turn=<degrees>` | Spawns `n` (1 to 500) of a world entity (tree, station, container, loose item, wild animal). No animals live in the world for now, so one is there only when this spawns it. `turn=` (parts defs only, such as `TestPartsBox`) is degrees clockwise with the front down the screen at 0; on another def, or not a number, it is a 400. A station or storage container, or a parts item, goes where the placement tool would take it, by every placement rule but the explored one (meshed ground no one has seen takes it): no overlap with a parts item's body, installed or pending, no wall in the way, no item taller than a wall inside a room, its footprint (its collision outline, else its centre) on clear ground (no water, ford, placed obstacle, or unmeshed ground), and no parts item's clearance entered; a refusal names the rule ("Overlaps an item", "Overlaps Field 2", "A wall is in the way", "Too tall for indoors", "Too close"). Items of one call keep off each other. Anything else goes on clear ground, a ford included. Refused ground is a 400. Everything spawned is an ECS entity, not a world-generation thing: `flora` (the verb and its measurements) does not list a spawned tree, and a spawned rock is never cleared from a building site, so `foundation` and `walls` refuse to build over it (a spawned tree or bush they refuse where nothing would cut it first; see their rows). A scattered spot is snapped off water and skipped if refused; when every spot is skipped the answer is a 400. A missing or unknown `def` is a 400 too. Answers `{"status":"ok","verb":"spawn","entities":[<id>,...]}`, the entity ids it created in the order spawned, which `kill` and `teleport` take. |
| `colonist` | `at=x,y&n=1&name=[&height=&legs=&shoulders=&hips=&girth=&muscle=&chest=&head=&skin=&hairColor=&hairStyle=&beard=&turn=]` | Spawns `n` colonists (1 to 500) at the given position and answers the new `entities`. Water or a placed obstacle is a 400; ground no mover has meshed takes him, and he meshes it. His body is rolled from his entity id (the ranges and palettes in `assets/world/creatures/Human/body.xml`); each body parameter given replaces what the roll gave, for all `n`: a number inside what its range can roll (`height` 1.52 to 1.92 m, `girth`, `muscle`, and `chest` 0 to 1), `skin` and `hairColor` as places in their palettes from 0, `hairStyle` as a style's name in `hair.xml` (another name is a 400 that lists them), and `beard` as `none`, `stubble`, or `full`. `turn` is the way he faces, in degrees: 0 toward the viewer, 90 his left side to the viewer, 180 his back. One outside its range is a 400 and nobody is spawned. `/api/state?what=colonists` reads each colonist's `body` back, with `skinHex` and `hairColorHex` the colours the places name, and `hairStyle` and `beard` by name. |
| `wear` | `colonist=<id>&outfit=<name>`, `colonist=<id>&item=<id>`, or `colonist=<id>&garment=<defName>[&madeOf=<defName>]` | With `outfit`, dresses a colonist in one of the Human def's outfits as the def writes it (`Settler`, `Underclothes`, `Coat`, `Jacket`, `Guard`, `Traveller`), in place of what he wore, which is gone: new garments made of what the outfit names, or else of the first material the wardrobe lists for each, not of what he landed in. A name that is no outfit is a 400 that lists them. With `item`, puts on that one garment, an id from `/api/state?what=items`, from whoever wears it or the pack or storage container it is in; it is his from then on, and what it clashes with goes in his pack. With `garment`, makes a new one of `madeOf` and puts it on, and what it clashes with goes in his pack too; without `madeOf` it is made of the first material the wardrobe lists for it. A 400 that moves nothing when his pack has no room for what comes off, the garment is anywhere else, or `madeOf` isn't in the garment's `materialGroup`. `/api/state?what=colonists` reads `worn` back: his garments innermost first, each with its `garment`, `id`, `material`, and `colors`. |
| `dress` | `colonist=<id>[&wear=<ids>][&for=<conditions>][&off=<ids>]` | Tells a colonist to go and change clothes between jobs, where `wear` does it at once: take off the garments of `off`, then put on those of `wear` in order, each an id from `/api/state?what=items`, split by commas. `for` gives the condition each of `wear` goes on for, by its place in the list; an empty place is none. A new `dress` replaces the steps not done yet. A garment that is none, somebody else's, or on another colonist is a 400 naming it, and the rest stands. `/api/state?what=colonists` reads `changing` back: the steps left, each with its `step`, `id`, and `for`. |
| `outfit` | `name=<name>[&slot=<slot>&types=<list>][&delete=1]` | Makes an outfit of that name if there is none, and ticks `types` in `slot` in place of what was ticked there: garment def names, branches of the slot's tree (`Coats`, or `All`), and `Nothing`, split by commas. `types=auto` unticks them all. `delete=1` deletes it. A slot or type there isn't is a 400 that lists them. |
| `condition` | `is=<definition>&outfits=<names>[&work=<row>][&from=<hour>&to=<hour>][&colonist=<id>]`, or `delete=<id>[&colonist=<id>]` | Adds a condition that triggers those outfits, for the colony or for one colonist. `is` is `always`, `activity` (needs `work`), `sleep`, or `time` (needs `from` and `to`). `delete` takes the id `/api/state?what=clothing` gives it. |
| `clothing` | `colonist=<id>[&outfit=<name>][&slot=<slot>&types=<list>][&wear=<id>]` | One colonist's own setup: assigns an outfit (`none` for none), sets a slot by hand (`types` as for `outfit`; `auto` for Auto), and tells them to wear one garment, whoever's it is. They change when they are next between jobs. |
| `stow` | `item=<id>&in=<id>` | Moves one garment, worn or in a pack or a storage container, into a colonist's pack or a storage container (`in`). A 400 that moves nothing when `in` has no room for it or doesn't hold clothing. |
| `give` | `material=<defName>&n=<qty>&where=site\|loose\|colonist\|storage[&at=x,y][&slot=pack\|hands\|belt][&madeOf=<defName>]` | Gives material to the colonist, a site, or storage; `loose` drops it on the ground at `at` as stack-capped piles, refused over 50 piles. A `material` that is not an item (an unknown name, furniture, a station) is a 400 for every `where`. `slot` is for `where=colonist` (pack by default). `madeOf` is the item a unique item (`stackSize` 1) was made of, which it keeps; a counted item, a `madeOf` that is no item, or one that is no material of a garment's `materialGroup` is a 400. A garment given without one is made of the first material the wardrobe lists for it. Answers `{"status":"ok","verb":"give","added":<count>,"asked":<n>}`, with `"shortfall":"<what was in the way>"` when it added fewer than asked (hands hold two one-hand items, or one armful of a two-hand material up to its weight). For `loose`, `added` is the count asked for, not one read back from the piles. A give that added nothing is a 400 naming why, e.g. `{"error":"give: added 0 of 10 Wood to the nearest colonist's hands: hands occupied by AxePrimitive"}`; so is one with no target, an unknown `where`, or a refused `at`. `where=storage` gives only what the nearest container's definition holds, the `storage` verb's rule in the same words: Wood for a `Shelf` is a 400, `{"error":"give: item 'Wood' is not something a Shelf holds"}`. |
| `owner` | `thing=<id>[&colonist=<id>\|&communal=1]` | Gives a unique item, a bed, or a storage container to a colonist, or with `communal=1` sets a bed communal; with neither it is shared again. `thing` is an item's id from `/api/state?what=items`, or the pile it lies in, or a bed's from `what=placement`. Nobody but its owner uses or moves an item, or sleeps in a bed; nobody stores in an owned storage container, and shared things in it are hauled out to a shared one that takes them. No state view has a container's owner: its panel shows it. `what=placement` gives a bed's `owner` and `communal`. A 400 for anything else, for a `colonist` that is none, and for `communal=1` on what is no bed or with a `colonist`. |
| `need` | `colonist=<id>&need=Hunger\|Thirst\|Energy\|...&value=0..100` | Sets a colonist's need to the given value (100 when left out); an unknown colonist or need, or a value outside 0 to 100, is a 400. `need` is one of the colonist's own needs, a mod's included, by its id (the `needs` of `/api/state?what=colonists` lists them), else its label, in any case. |
| `attribute` | `colonist=<id>&attribute=<name>&value=0..20` | Sets one of a colonist's attributes, named as conditions write it (`strength`, `kindness`, `social_need`, `work_ethic`, ...; the `attributes` of `/api/state?what=colonists` lists them). A colonist spawns with each attribute rolled evenly across its range in `assets/world/creatures/Human/attributes.xml` (most from 4 to 16), so this is how a personality-keyed feeling or line (`attribute(kindness) >= 14`) is reached for certain, and how a step pins an attribute a behavior's baseline follows. An unknown colonist or attribute, or a value that is not a number from 0 to 20, is a 400. |
| `thought` | `colonist=<id>&type=<thought type id>[&subject=<entity id>]` | Gives a colonist a thought the way a source would: the type (`assets/config/thoughts`, e.g. `slept_on_ground`, `talked_with_friend`) picks the feeling from his attributes, the mood effect, and the line. A colonist subject is named in the line (`{subject}`). Answers `{"status":"ok","verb":"thought","created":true,"thought":<id>,"feeling":"<name>","line":"<text>"\|null}`, or `"created":false` when none of the type's feelings applies to him. An unknown colonist, type, or subject is a 400. |
| `time` | `speed=0..3`, `set=HH:MM`, `skip=N[m\|h\|d]` | Controls game time; one that can't be read changes nothing, the others given with it included. `speed=0` is the game's pause: the simulation is not updated, so what a dev verb leaves to it (rooms, door state, meshes, sight, posture, mood, removals, dropped goods, goals) shows once time runs. `speed=3` accelerates. `set` moves the clock forward to the next HH:MM on the planet's clock (the hours may pass 23 on a day longer than 24 hours); a time past the end of the solar day, or any on a planet whose sun stands still, is a 400. `skip` advances planet time by minutes (no unit or `m`), hours (`h`) or solar days (`d`), a million 24 hour days at most. Nothing moves time back. |
| `teleport` | `colonist=<id>&to=x,y` | Teleports a colonist and drops his task, route, and action, so he decides afresh at the next update (one the player controls stays controlled, without his move order). A tool he was carrying to a storage container, station, or site, or a thing somebody owns that he was hauling, his own included, is set down where he lands, as when direct control or anything else ends such a delivery; food and other goods stay on him. Water or a placed obstacle is a 400 `{"error":"teleport: (x, y) is water or a placed obstacle"}` and he stays put, as is an id that names nothing. Ground no mover has meshed takes him, and he meshes it. |
| `select` | `colonist=<id>`, `at=x,y`, or `entity=<id>` | Selects for the UI, one of the three. `colonist=` takes a colony member. `at=` takes the colony member nearest the point, however far, and never a station or anything else; the answer's `colonist` says who. `entity=` selects what a click on that entity would, seen or not: a colonist, animal, station, piece of furniture, crate (one a colonist is carrying only while it has a spot to be installed at), pile, or loose thing, by the id `spawn`, `what=placement`, or `what=stations` gives (answer's `entity`). Foundations, walls, openings, removals, and rooms are clicked, not selected by id. None of the three, two of them, nobody to select, a human who is no colony member, or an entity with no panel is a 400. |
| `place` | `def=<asset>` | Starts placing the def as the Production menu does, the drawing tool off: its ghost follows the pointer at the turn last used for it this game (0 the first time). Then drive it with injected input: moves, `keydown,q` and `keydown,e`, a press and drag to turn a parts item, a left click or release to place, the ghost staying to place another, Escape or a right click to leave. `what=placement` reads the ghost back. Injected input can't hold Alt, so Alt's free turn is checked by hand. An unknown def, or one that is not a parts def, is a 400. |
| `package` | `def=<parts asset>&at=x,y&target=x,y&turn=<degrees>` | Makes a crate of a parts def standing at `at`, waiting to be installed at `target` turned `turn` (0 when left out), as a crate the player has placed or a moved item waits: a pending install target, in the placed item index and never in nav. The target is held to the placement rules but the explored one (body, walls, ground, clearance) and refused with the reason. Without `target` the crate waits for the player to place it (its panel offers Place), and a `turn` with no `target` is a 400. A crate spot off the mesh, a def that isn't parts, an `at` that is missing or not two numbers, or a `target` given that is not two numbers is a 400 naming the parameter. Answers the crate's `entity`. A colonist installs it in time, so stop game time (`time?speed=0`) to look at the target. |
| `view-config` | none | Reads the view config (`rendering/view.xml`), then the construction look (`construction/rendering.xml`), then the materials' pattern blocks (`construction/materials.xml`: floor and wall colours and the floorboard keys) again, each the copy the game loaded, staged beside the executable (building the app target after editing the source restages it), and runs each ([Rotatable placed items, 10](../technical/rendering/rotatable-placed-items.md#10-where-views-are-built-and-kept), [Walls with height, 3.6](../technical/rendering/walls-with-height.md)): placed items, their ghosts, crated items, wall views, and floor views follow, each drawing its old view until its rebuild is up. Answers `changed`, the keys of `view.xml` it changed (empty for a file the same as the running config), `revision`, `renderingChanged`, the keys of `rendering.xml` it changed as `<Section> tag`, `patternsChanged`, the pattern keys it changed as `<material> floor <key>` or `<material> wall <key>` (`"Wood floor palette"`), `renderingRevision`, which `rendering.xml` and the wall patterns move, and `floorPatternRevision`, which the floor patterns move. Each file is taken whole or not at all. A `view.xml` that can't be read, has a value out of its range, has an element or attribute `view.xml` doesn't have, or changes a key a running game takes only at an asset load (the outline widths, the depth strip keys, and `aspectTolerance`, `curveToleranceMeters`, and `overflowMeters`; restart the game to take one), or a `rendering.xml` or a pattern block with a value out of its range, malformed, missing, or given twice, or with an unknown element or attribute, is a 400 naming each problem and which file kept its running config or patterns, and saying what each other file changed if it was taken. |
| `wall-view` | `view=short\|full` | Shows built walls short or at full height, as the gameplay bar's wall view button does, and sets the button's label. Answers `"view"` with the name it set; `/api/state?what=walls` reads it back as `view` and `lift` from the next frame on (it reports what the last frame drew). Any other `view`, or none, is a 400 naming the two. The view is the game's own and is not saved: a fresh game and a `reload` start with short walls. |
| `kill` | `colonist=<id>` | Removes the entity with that id: a colonist, or anything `spawn` answered (the parameter is `colonist` either way). A panel open on it closes. Its toast names what went: a colonist's name ("Bob removed"), a placed item's label, also for one still in its crate ("Storage Box removed"), a resource pile's item label ("Stick removed"). An id that names nothing is a 400, and so is a foundation's, wall's, opening's, floor removal's, or room's: destroying its entity would leave its construction record standing. An item's from `what=items` is a 400 naming what holds it: kill that, and the item ends with it. Take a structure down as the game does, from its panel (Cancel or Demolish), or order a wall down with `work`. |
| `leave-colony` | `colonist=<id>` | Ends a colonist's colony membership through the path a chain's `<leave_colony/>` step runs. He stays in the world and meets his own needs, but is offered no colony work, leaves the colonist list and the selection, and his sight no longer reveals the world. `/api/state?what=colonists` still lists him, with `"member":false`. An id that is no colony member is a 400. |
| `mood` | `colonist=<id>&value=0..100` | Sets a colonist's mood to the value. It then eases toward its target as ever (a few points a game hour), so a value far from the target holds its band long enough to look at and no longer; to keep a mood low, lower the target with thoughts. His posture follows the band once mood is 2 points past the band's edge. A 400 for an entity with no mood. |
| `posture` | `colonist=<id>&posture=<name>\|mood` | Holds a colonist in that posture of his figure (`content`, `tired`, `upset`, `hurt`, `joyful`) whatever his mood, until `posture=mood` gives it back to his mood. `joyful` is otherwise seen for half a game hour after a `thought` that delights him. A 400 names the postures for one the figure lacks. |
| `episode` | `colonist=<id>&behavior=<full id>[&target=<id>]` | Starts that low-mood behavior (a behavior holding a `<lowMood>`, e.g. `human/vent`) as the colonist's episode whatever its requirements, his mood, his roll, and his cooldown, as his roll's pick would: his affinity for it rises, he is given its announcement, and he decides at once. A behavior with a `<target>` takes `target` when its target query finds that entity for him, else what its query draws; one without takes none. With no low-mood behavior loaded it is a 400, `{"error":"episode: no low-mood behavior is loaded"}`; so is a behavior he does not include, a colonist already in an episode, a sleeper for a behavior that would wake him (one that only gives thoughts, `human/hold_it_together`, leaves him asleep and is over as it is given), dead, or no colony member, a `target` given to a behavior with no `<target>`, and a target its query does not find for him. `what=colonists` reads the episode and his affinities back. |
| `order` | `colonist=<id>&order=<order id>&at=x,y` | Gives a colonist the player's order (an `<order>` entry, e.g. `relieve_here`) on the ground at `at`, or where he stands without it. He takes it at his next decision on the `player_order` rung, runs its chain to its end, and decides for himself again; the info panel, details dialog, task list, and colonist card read the order's label. A critical need comes first. An order that cannot be done or whose chain is refused is dropped (logged as `[AI] ... order ... ends`). A second order replaces the first; direct control drops it. An unknown order, one given on a thing, an id that is no colony member, and a colonist under direct control are a 400. |
| `work-priority` | `colonist=<id>\|everyone&row=<row id>&set=1..9\|on\|forbid\|inherit` | Sets a cell of the player's work table: a colonist's own, or everyone's, which sets each colonist's and what a newcomer starts with. The rows are those of `assets/config/work/tree.xml` (`fell_trees`, `hauling`, `supply_workbenches`, ...). 1 is wanted first and 9 last; `on` is 5, the middle, where a row nobody has set stands. Setting a row sets every row under it; `inherit` gives a row back to the one above it. An unknown colonist, row, or setting is a 400 and sets nothing. It sets only the row named, so a group whose rows it switched off one by one shows `~` until the next press in that column or Everyone's. `/api/state?what=work-priorities` reads it back |
| `complete` | `id=<entity>` | Builds a foundation, wall, door, or window blueprint at once. Anything else, one already built or ordered down included, is a 400. So is a foundation or wall with a spawned rock, tree, or bush standing where it would be built (the message names it, for `kill`). |
| `freebuild` | `on=1\|0` | Every blueprint is built as it stands, those there now and those placed after, until `on=0`. Turning it on with a spawned rock, tree, or bush standing where a blueprint would be built is a 400 that names it, and free build stays off. |
| `work` | `id=<wall entity>&done=0..1`, optional `down=0\|1` | Sets the work done on a wall to that share of its total, from 0 to under 1, so its look under work can be read at any height without a colonist ([Walls with height, 5.6](../technical/rendering/walls-with-height.md)). A blueprint takes it as its build so far (`complete` finishes one). A built wall takes it as a teardown with that share of its work left: it is ordered demolished as its info panel orders it, and its teardown is marked begun. With `down=1` a blueprint is ordered taken down again, standing at that share: it loses its wireframe and a colonist takes it down from there. An entity that is no wall, a share outside the range, or a wall no demolition order can be given on answers 400 `{"error":...}` and changes nothing. A colonist with the time running carries on from there. |
| `craft` | `recipe=<recipe>&n=1&at=x,y&madeOf=<item>` | Queues a recipe at the nearest installed station of the kind the recipe names, one with nowhere to stand included; a 400 when none is installed or the recipe is made at no station. `madeOf` orders it in one item of the group it takes any of; a 400 for anything else. |
| `storage` | `at=x,y&item=<defName\|*>&category=RawMaterial\|Food\|Tool\|Furniture\|Clothing\|Waste&priority=Low\|Medium\|High\|Critical&min=0&max=0`, or `at=x,y&item=<defName\|*>&category=...&takes=0\|1` | Sets a StorageRule on the nearest container: a rule already there for the same item (same `item` and category) is replaced by the one given, so repeating the call with new `min`/`max`/`priority` leaves one rule, and a rule for another item, or the category's, stays beside it. An item given its category's own priority and no min or max while the category is taken has no rule of its own and follows the category. A category's `min` and `max` are totals over everything under it, beside an item's own. An item's rule takes it if it wasn't taken; a category's (`item=*`) takes nothing more: on a category that isn't taken it only sets what its items start with, and moves the taken ones at the category's old priority to the new one. `takes` ticks (`1`) or unticks (`0`) the item instead, or with `item=*` the whole category, the items named in it included; it reads no `priority`, `min`, or `max` and answers with no `replaced`. An item ticked has the priority and numbers of its own it had before, or its category's priority and no numbers; an item or a category unticked keeps its own for then. `what=storage` lists an item unticked in a taken category under `refused`. To take Wood alone: `item=*&category=RawMaterial&takes=0`, then `item=Wood`. Answers `{"status":"ok","verb":"storage","replaced":<n>}`, where `n` counts the same-item rules it replaced. A named item's category comes from its definition (`category` is only for `item=*`, RawMaterial by default); an unknown item, or a `category` that isn't the item's, answers 400, and so does a `category` that is none of the six (the answer names them; case doesn't matter). So does a rule outside the categories the container's definition lists (Wood on a `Shelf`, which holds tools; AxePrimitive in a `StorageBox`, which holds raw materials, food, and clothing), as the storage dialog offers none. |
| `foundation` | `pts=x0,y0;x1,y1;...&material=Wood&built=0\|1` | `built=0` = blueprint the colonist builds. Needs at least 3 points; fewer answers 400 `{"error":"foundation: pts needs at least 3 'x,y' pairs (got 2)"}`. A material `materials.xml` does not have, any part of the footprint off the nav mesh, over water or in a ford, or a commit the validator rejects, or a footprint flush against the outer edge of a part being removed ("being removed"), answers 400 and creates nothing. So does a spawned thing on the footprint, or reaching over its edge, that the build would never take off it: a rock (anything with a collider and no harvest) always, and a tree or bush too with `built=1` or free build on, which skip the clearing that would cut it (the message names it and its id, for `kill`). With `built=0` a spawned tree or bush is marked and cut as in play. World generation's own trees and rocks are removed from under a `built=1` floor at the next update, and placed items may stand on a floor. |
| `foundation-modify` | `id=<foundationId>&pts=x0,y0;x1,y1;...&subtract=0\|1` | A finished Modify chain, both ends on the foundation's outline, through the tool's own validate + apply path; `subtract=1` cuts, and left out or 0 it adds. Answers `{status, verb, subtract, target, extension, removal, entity, area}`: an editable blueprint is reshaped in place (`extension` and `removal` 0), an addition to a built foundation returns the extension blueprint's id (it merges once built, e.g. with `freebuild?on=1`), and a cut on a built foundation returns the pending removal's id with `entity` its order and `area` the whole outline, which shrinks only when the order's floor work is done. A chain the tool would refuse is a 400 with the tool's reason (`{"error":"foundation-modify: finish the pending removal first (foundation #1)"}`), as are an `id` that is no foundation and fewer than two points. |
| `field` | `pts=x0,y0;x1,y1;...&rows=<degrees>` | A field, made as a player's is. `rows` is the row direction clockwise from east, from 0 to under 180, 0 when left out. Answers `{status, verb, id, entity}`, or a 400 with the reason: its shape, ground nobody has explored (`reveal?on=1` lifts that) or been near, water or a ford, or a field or foundation it overlaps |
| `field-crop` | `id=<field>&crop=<defName>` | Picks the field's crop, whether or not a colonist has seen the plant; without `crop` it has none. A plant nobody can grow is a 400. `what=construction` lists each field's `crop` |
| `field-remove` | `id=<field>` | Takes a field away. `kill` refuses a field's entity |
| `till` | `id=<field>&area=<square metres>` | A 400 until the field has been looked over, which takes time running, and nothing is left to clear on it. A BigRock made with `spawn` isn't counted as left to clear, only one the world placed. Works that much of the field's open ground at once, strip by strip, the last one stopped partway; an area over what is open works all of it. It takes no grass away. Answers `{status, verb, area, corners}`: the area worked, to within a few hundredths of a square metre of what was asked, and the corners of all the ground worked in the field's rows |
| `sow` | `id=<field>&area=<square metres>&degreeDays=<n>&daysSinceRipe=<n>` | Sows that much of the field's tilled ground at once with the field's crop, in the order `till` goes; an area over what is tilled sows all of it. Ground a colonist is still working on counts only once they have left the strip. It takes no seed. All sown in a field on one game day with one crop is one planting. With `degreeDays` or `daysSinceRipe` that whole planting is set as far on as that, the one left out being 0. Answers `{status, verb, area, planting}`: the area sown and the planting's id, or a 400 when the field has no crop, isn't clear (as for `till`), or has nothing tilled, or for `daysSinceRipe` of a crop not ripe at those `degreeDays` |
| `flora` | `rect=x0,y0,x1,y1` (metres from the landing, or from an anchor put after an `@`: `-50,-50,50,50@entity:42`; default the camera's view) | Reads, changes nothing. World generation's things only: a `spawn`ed tree is not counted. The trees in the rect (tall occluders whose def is in the `trees` placement group), as `{rect, middle, rectAreaM2, measuredAreaM2, trees, treesPer1000m2, canopyCover, woodPer1000m2, defs:[{def, count, per1000m2, woodPerTree, woodPer1000m2, ageClasses:[{name, count, per1000m2}]}], otherTallOccluders:[{def, count, per1000m2}]}`. `ageClasses` lists every age class of a def that has `<ageClasses>`, in its order, and is empty otherwise. The other tall occluders (reeds, big rocks) are listed apart and are in neither the totals nor the cover. `measuredAreaM2` is the part of the rect in loaded chunks, and densities and cover are over it. Cover is the union of each tree's own silhouette (its variant's, shadows left out), clipped to that part; wood is each def's yield midpoint. The game waits while the crowns are united, which for a wooded rect near the size limit takes many seconds; any other dev request that waits over 10 s meanwhile is answered 503 and dropped. A route, not a state view, because a view takes no parameters. The answer's `rect` is in the metres it was asked in, the default's in metres from the landing, and `middle` is the world point at its middle. Far from the landing a rect in metres from the landing is stretched on the ground, and past an eighth of the planet's radius (about 800 km on Earth) it is a 400, so give it an anchor there. A rect with a side over 500 m, or a side of zero or less is a 400. |
| `flora` | `age=<name>&near=x,y&def=<defName>` (`def` optional) | Reads, changes nothing. The nearest trees of that age class within 200 m of `near` (a 400 m square), nearest first, at most 20: `{age, near, def, searchHalfSizeM, trees:[{def, x, y, ageClass, variant, distance, point}]}`. `x` and `y` print at full float precision, so near the landing a listed position names the same tree when read back; far off use `point`, as `<fromChunkMiddle>@chunk:<band>,<number>`. `age` without `near`, or the reverse, is a 400. |
| `pixel` | `at=x,y`, or `x=&y=` | Reads, changes nothing. Where a place is in the window, or what place is under a pixel, as `{pixel:[x,y], inWindow, point}`: the window's logical pixels, the ones `/api/input` takes, and the place as a world point. True anywhere on the planet, where [the camera view](#the-camera-view)'s formulas hold only near the landing. It answers for the camera as it stands, so let a pan settle first. A pixel outside the window is a 400, and so is a place on the planet's far side from the camera |
| `walls` | `pts=...&material=Wood&thickness=Standard&host=<foundationId>&built=0\|1&close=1` | `built` **defaults to 1** — pass `built=0` for a blueprint. Needs at least 2 points (400 otherwise). `material` and `thickness` must be a wall preset of `materials.xml`. A `host` other than 0 must name a foundation with every segment's whole thickness on it ("wall off the foundation") and each segment long enough to be a wall ("wall too short"), as the wall tool holds it; `host=0` stands free, which the tool never draws. A spawned rock in a segment's way refuses the chain, and so does a spawned tree or bush unless something will cut it first: only a host foundation whose own building hasn't started does, so not with `built=1` (the default), free build on, a built host, or `host=0`. A placed item or its clearance in the way refuses it too, as it refuses the wall tool ("an item or its clearance is in the way"). A chain any point of which is off the nav mesh, over water, or in a ford answers 400, hosted or freestanding (`host=0`); a placed obstacle under it does not, since the host foundation clears it. A span that ends on, or passes through, a wall or vertex where it would leave a door or window without its clearance is skipped, and the ok answer says how many spans were made (`committed`, in segments) and how many were skipped for that (`skippedOnOpening`), and for reaching a part being removed or ending on the middle of a wall marked for demolition (`skippedOnRemoval`); when every span is skipped or rejected it answers 400. |
| `test-base` | `at=x,y&buildings=12&colonists=<n>` | Scripted buildings for walls and for the `town` perf view, the same on every call: building `i` stands on the cell of rank `i` in a centre-outward order over a lattice of 15 m cells whose middle cell is at `at`, and its room size, its turn, and whether it is square to the screen come from `i` alone, so a call for `n` buildings starts with the buildings of any smaller count. Each building is a built foundation (a 1 m margin round its room) with a closed room of built Standard Wood walls and one built door in its south wall; even ranks are square to the screen, odd ranks turn through 17, 31, 52, 63 and 74 degrees. All-or-error: every cell is checked with the foundation tool's ground gate (water, a ford, and ground no mover has meshed refuse; trees and rocks do not) before anything is built, and if any refuses the answer is a 400 listing each as `[rank r at (x, y): reason]` with nothing built. The same check refuses a cell over a standing foundation or too close to one (the foundation validator's reason is listed). A building that then fails to get its completed foundation, four walls, or door stops the build with a 400 naming it and saying it is partly built (a second call on ground that already holds these buildings ends this way, so a perf capture needs a fresh launch). Things standing inside each foundation are removed on the next update, as for any completed foundation. `colonists` (default a quarter of the buildings, at least 1, and never more than one per building built; a whole number, as is `buildings`, which is 1 to 200) spawns that many colonists on the outside doorsteps of the buildings in rank order, skipping a doorstep that is not valid ground, and sends each in through its door; the answer's `colonists` is how many were spawned, and they wander on from there, so two captures do not hold identical frames. Answers `{buildings, colonists, foundations:[ids], walls:[segment ids], doors:[opening ids], turnDegrees:[...]}`, the lists matching `what=construction`. |
| `ground` | `pts=x0,y0;x1,y1;...` | Reads, changes nothing. Per point: `onMesh`; `valid` (clear to stand on); `buildable`, where a foundation or a wall may go once a tree or rock on it is cleared (water, a ford, and unmeshed ground are false); `buildableNow`, where a station or storage container may go as the ground stands (a placed obstacle is false too, so over a tree `buildable` is true and `buildableNow` false); and the chunk terrain there (`chunk`, `surface`, `inWater`, `toWaterM`). `surface` is the land surface drawn there (`Grass`, `Sand`, `Mud`, ..., never `Water`), the one whose speed modifier a mover there walks at when no built floor is under him and `inWater` is false; where `inWater` is true he wades. No `pts`, or a point that is not finite, is a 400. |
| `opening` | `seg=<id>\|pt=x,y&type=Door\|Window&t=0.5&thickness=<preset>&built=1` | Adds a door or window to a wall segment. `pt` snaps the way the opening tool does. `thickness` is one of the door and window thickness presets of `materials.xml` (Thin, Regular, Thick), the file's `defaultThickness` (Regular) when left out. A placement the tool's validator refuses (a thickness over the wall's, "thicker than the wall"; too near a corner or end; a wall too short; an overlap with another opening), an unknown type, thickness ("unknown thickness '<name>'"), or segment, a wall marked for demolition, or no wall near `pt` answers 400 `{"error":...}` with the reason and creates nothing. |
| `door` | `id=<opening id>&set=ordinary\|always-open\|locked-closed` | Sets a door, built or not, as its panel does: open and close, keep open, lock closed ([Doors](../technical/doors.md)). The id is the opening's, from `what=doors`. An unknown id, a window's, or any other `set` is a 400 and sets nothing. |
| `cost` | `movers=1\|0&reset=1` | Times each colonist and animal apart, or stops (that costs something itself); `reset` starts the `cost` and `decisions` views again. Both read back at `/api/state` |
| `reveal` | `on=1\|0` | Player visibility off (`1`) or back on (`0`): with it on the cover is not drawn, and `scripts/perf` captures run with it on. The seen record keeps growing either way; `/api/state?what=visibility` reads the flag as `revealed`. |

### Readback — `GET /api/state?what=<x>`

Synchronous JSON, read after the frame renders. The game scene registers these views (`landingSites` is the world creator's); any other `what` is a 404. `what` defaults to `summary`. `what=scene` is every app's: `{"scenes":[{"name":"game","state":{"scene":"game","chunks":N}}]}`, top first.

| `what=` | Returns |
|---------|---------|
| `summary` | `{colonists, foundations, chunks, heldChunks}`, `colonists` counting colony members and `heldChunks` the loaded chunks a thing holds (as `chunks`' `totals.held`) |
| `chunks` | `{chunks:[{chunk, biome, placed, drawn, entities, holds{mover, building, furniture, crate, site, field, landing, view}, ground, placement{cells, entities, defNames, records, total}, drawing{textureGpu, bakedGpu, bakedPending, groundcover, depthStatics}, cpu, gpu}], totals{chunks, placed, drawn, ground, placement, defNames, drawingCpu, cpu, gpu, unloadedRecords, held{chunks, cpu}, heldByKind{mover:{chunks, cpu}, ...}}, processPrivateBytes, processHeapBytes}`: every chunk whose ground is made, its holds by kind (world-coordinates.md section 9), and what it holds in bytes. `totals.held` is the chunks a thing holds (a hold of any kind but `view`, the camera's) and their `cpu` bytes, each chunk once however many kinds hold it; `heldByKind` counts a chunk, and its bytes, once under every kind that holds it, `view` included, so a chunk with a building and a colonist on it is one in `held` and one each under `building` and `mover`, and the kinds don't add up to `held`. It walks every placed entity and takes the heap's lock, so read it when you need it and don't poll it. `chunk` is its `chunk:` anchor, and `ground` the bytes of its ground. `cpu` is what it holds in the process, `gpu` what drawing put on the GPU; `unloadedRecords` is what placement keeps for chunks no longer loaded (removals, marks, regrowth), which outlives the unloading. `processHeapBytes` is what the process heap has handed out, so in RelWithDebInfo and Release a delta of it matches a delta of `totals.cpu` (Debug's container proxies aren't counted); `processPrivateBytes` also holds what the GL driver commits for the GPU's buffers, about 2.5 times `gpu`. Both are null off Windows. |
| `colonists` | `{navGeneration, colonists:[{id, name, member, x, y, isNight, traits[], needs{}, mood{value, target, band, cause: {need} or {thought} or null}, episode, affinities:[{behavior, affinity, baseline, tendency, recentPicks}], lastRoll:[{behavior, weight}], attributes{strength, agility, ...}, posture, postureForced, thoughts{recorded, merged, held:[{id, type, feeling, mood, left, count}], recent:[{id, type, feeling, line, arrivedAt}]}, action, lastPlaces{slept, ate, worked}, idlesAbout{at, drawn}, needsWithNoSource[], task{reason, standPoint, workTarget, chain, step}, movement{active, target, velocity, groundSpeedScale}, route{valid, waypoints, current, builtNavVersion, points, next, sightStop}, nav{taskState, state, routeTicket, awaitingSnap, snapHolds}, inventory{}, hands{}, belt{}, cargoKg, carryCapacityKg}]}`, every human, `member` false for one who left the colony. `isNight` is night by the sun where he stands, which his `is_night` condition reads; his `hour` condition reads the planet clock (the `time` view). `lastPlaces` is where he last slept, ate, and worked, each `[x, y]` or null, and `idlesAbout` the place he idles about, null before he has had one: `at`, and `drawn` which of the three it is, null when he had none and it is where he fell idle. `needsWithNoSource` lists by id the needs among those he goes looking for (hunger and thirst) that are urgent with no source known, whatever he is doing, and is empty while the player controls him. `task` is there while the colonist has one: `reason` is what the task panel shows for his work (a need's chain reads there by its behavior), `standPoint` where the task sends him (a stand point beside or in its target, or the target itself) and `workTarget` what it works on there (each `[x, y]`, or null with no place), and `chain` (a chain's id, `human/wash_at_water`) and `step` (its step, counted from 0, in the outermost chain) are there while it runs a chain. `needs` is every need of the colonist's list, 0 to 100, by its id (`hunger`, a mod's need included), and `cause.need` a need's id. `episode` is the low-mood episode he is in, `{behavior, target, actBegun, bursts, receivers}` with `target` `{entity}`, `{at:[x, y]}` for a place, or null, `actBegun` whether its act has started, `bursts` `{landed, count}` for a behavior in bursts (the bursts landed and its `<bursts count>`) or null, and `receivers` `[{colonist, heard}]`, each colonist a burst's thought was given to with how many he received; null with none. `affinities` lists each low-mood behavior his creature includes, by full id, with his whole affinity for it and his baseline (what his attributes and traits give); empty when none is loaded. `lastRoll` is what his last roll that reached the pick weighed each low-mood behavior taking part, `[{behavior, weight}]` (a weight above 0, its base times its ramp, rows, and affinity), empty before such a roll. `attributes` is every attribute, 0 to 20, by the name conditions use (`social_need`). `thoughts` is there once the colonist has had one: `recorded` is the record's size and `merged` how many of its entries pruning merged; `held` is every thought whose mood effect is running, `mood` its amount (times `count` for a stack), `left` the game hours to go or `"while"` for one that lasts while its condition holds; `recent` is the last five recorded, newest first, `line` the rendered quip or null. `navGeneration` is there while the navigation system is wired, the nav mesh generation a route current with it was built against (`route.builtNavVersion`); reading it joins a nav job in flight, so the view waits for it. `movement` is there for a colonist with a movement target: the target (null while it has no place, as for one never sent anywhere), whether it is active, his velocity, and, while the movement system is registered, `groundSpeedScale`, the speed scale of the ground under him that his walk is multiplied by: a built floor's modifier where he stands on one, else the wading modifier inside the waterline and the drawn surface's elsewhere ([Biome ground covers](../design/features/game-view/biome-ground-covers.md#movement-speed-modifiers); the `ground` verb names the surface at a point). `route` is his route: `waypoints` its count and `points` the waypoints, `current` the index he steers for and `next` that waypoint, and `sightStop` where his stride toward it stops for sight (`next` when sight does not hold him); `next` and `sightStop` are absent once the route is done. `nav` is his task's `taskState` (`Pending`, `Moving`, `Arrived`) and nav `state`, the route request out (`routeTicket`, 0 for none), and whether he waits on a snap and whether the snap holds him. |
| `cost` | `{colonists, animals, timesMovers, systems:[{name, updates, microsecondsEach, longestMicroseconds, endTickMicrosecondsEach, colonists{visits, microsecondsEach}, animals{...}}], sight{passes, looksEach, stoodStillEach, unchangedEach, microsecondsEach, countingMicrosecondsEach, parts{<part>}}}`: what each system took since the last reset, in microseconds an update. `colonists` and `animals` are there for a system that times them, while `cost?movers=1` is on. `sight`, what a pass of sight took by part and how many looked in it, is there once a pass was counted, and stays as it was after `movers=0` until a `reset=1` |
| `decisions` | `{colonists{total{made, changed, milliseconds}, causes{<cause>{...}}}, animals{...}}`: decisions since the last reset by what caused them, and those that changed what the mover does; `milliseconds` counts only while movers are timed |
| `checksum` | `{clock, random, routes, positions, memories, people, needs, tasks, inventories, goals, construction, fields, ground}`, a sum of each part of the simulation in hexadecimal |
| `thoughttypes` | `{types:[{name, label}]}`, every loaded thought type in load order; `name` is what the `thought` verb takes as `type`. The Dev Tools tab's thought list reads it. |
| `placement` | `{state, def, x, y, turnDegrees, valid, reason, items:[{id, def, x, y, turnDegrees}]}`: `state` is `none` or `placing`, and `def` to `reason` are the ghost's while placing (its position after the flush slide, left out after each pick until the pointer is over the world; `reason`, there only while it is refused, the label it shows: "Overlaps an item", "Overlaps Field 2", "A wall is in the way", "Too tall for indoors", "Not buildable ground", "Unexplored", or "Too close"). `items` is every placed parts item with its turn; one set up has its `useAreas` and, in them, where a colonist may be `standing`, rings of `[x,y]` from the landing. |
| `stations` | `[{id, x, y, turnDegrees, jobs:[{recipe, completed, quantity}], store{}}]`, installed stations only (a station in its crate is in `placement`) |
| `clothing` | `{outfits:[{id, name, slots}], conditions:[{id, is, work, from, to, outfits}], colonists:[{colonist, name, assigned, slots, told, conditions, activities, reason, wear:[{id, garment, for}], answers}]}`: the player's outfits and conditions, and for each colonist their own setup (`conditions` holds only what differs from the colony's), the rows of work they are at a real stretch of, why they last chose (`none` when they never had to), and what they have on and what for. `answers` has the slots something was asked for in, as they last chose: which ask was met (`metFor`), which wasn't (`notWorn`), and `why`. It is empty from when their setup changes until they choose again. |
| `items` | `{items:[{id, defName, material, colors, owner, putOnFor, places:[{place, holder, holderDefName, x, y}]}], faults:[]}`, every item that is its own thing (`stackSize` 1) by id: what it is made of (empty when of several things), a garment's colours, worked out from its definition and its material (empty for anything else), its owner's id or null when shared, and where it is, which is always one `place` (`left hand`, `right hand`, `both hands`, `belt`, `worn`, `pack`, `storage container`, `station`, `pile`, or `on its way` for a drop waiting for the end of the tick). `faults` names every item that is nowhere, in two places, or under another item's name, and every counted stack with an id; it is empty when all is well. |
| `storage` | `[{id, defName, x, y, turnDegrees, inventory{}, slots, maxSlots, rules:[{item, category, priority, min, max}], untakenCategories:[{item, category, priority, min, max}], refused:[item]}]`; `untakenCategories` holds the values kept for categories that are not taken, and for items unticked that had values of their own; an item's do nothing until it is ticked again |
| `work-priorities` | `{revision, rows:[{id, label, depth}], columns:[{colonist, name, set{}, rows{}}]}`: the player's work table, its rows in the order it shows them. A column's `set` holds the rows the player set in it and `rows` what every row comes to, each as 1 to 9 or `"forbid"`. The first column is `"everyone"`: what a newcomer starts with, and in `shared` what the colonists have, `"mixed"` where a row or one under it differs between two of them |
| `work-rows` | `{open, idle, reads{goals, storageContainers, roomChecks, piles}, rows:[{id, open, hoursDone, allowed, idle, stalled, openByHour[]}], colonists:[{colonist, name, idle, noWork, on, need, row, lastDone{}}]}`: the colony's side of that table, counted when asked. `open` is the pieces of work the colony knows of, whoever may do them, `hoursDone` colonist-hours over the last 24 game hours, and `openByHour` the open count at each of the last 120 game hours, oldest first. `stalled` is null while a row moves; once it has been open two game hours with nobody on it, `{why, missing}`: `nobody_allowed`, `missing` (each a `{tool}` or an `{item}` the colony hasn't got), `not_ready`, `no_room`, `unseen` (by anyone allowed it), `unreachable`, or `everyone_busy`. A colonist is `idle` when he is out of work, which his roster card doesn't tell: one whose card reads Wandering for want of work is idle, and a drafted one, whose card reads Idle, isn't; nor is one doing something for a need, or with a need he can't meet. `noWork` is why an idle one has none (`nothing_open`, `nothing_allowed_within_reach`), `under_control` for one the player has drafted and given no order, and null for everyone else. `on` is `work`, `need` (which one in `need`), `idle` (wandering and the like), `order`, `episode`, or `none`, and `lastDone` holds the game hours since he last did each row he has done. `reads` is what the count read |
| `construction` | `{foundations:[{id, material, state, entity, area, corners:[{x, y}], holes:[[{x, y}]], pendingRemoval, floorBearingDegrees, phase, demolishing, required{}, delivered{}, progress, workDone, workTotal, teardownBegun}], walls:[{id, material, state, entity, x0, y0, x1, y1, demolishing, required{}, delivered{}, progress, workDone, workTotal, teardownBegun}], openings:[{id, type, material, thicknessPreset, thicknessMeters, wall, fractionAlongWall, state, entity, x, y, phase, demolishing, required{}, delivered{}, progress, workDone, workTotal, teardownBegun}], removals:[{id, target, entity, area, wallsLeft, state, corners:[{x, y}], outline:[{x, y}], wallsOrderedDown:[id], openingsOrderedDown:[id], phase, demolishing, required{}, delivered{}, progress, workDone, workTotal, teardownBegun}], fields:[{id, name, entity, rowDegrees, plantings:[{id, crop, daySown, degreeDays, daysSinceRipe, stage, shareLeft, area}], corners:[{x, y}]}]}`. A field's `plantings` are what was sown in it and still stands: `daySown` is the game day, 1 for the landing's, `stage` the crop's own name for it or `Sown` before the first, its last stage only once all of it is ripe, `shareLeft` how much of its yield is left from 1 to 0, and `area` its square metres. One whose field was removed is in no list. `pendingRemoval` is the removal pending on a foundation, 0 for none. A removal's `state` is `waitingOnWalls` while `wallsLeft` walls on its foundation still reach over the part, then `removing`; its `workDone` counts down to 0 as the floor goes. `wallsOrderedDown` and `openingsOrderedDown` are the demolition orders the removal gave, the ones its Cancel withdraws. Every entry with a blueprint, a wall's and an opening's too, carries `teardownBegun`, true once work has come off it in taking it down (a teardown ordered in a paused game has not begun); a removal's Cancel is offered until its own reads true. `state` is `Blueprint` or `Built`. `corners` is the foundation's ring in metres from the landing, to three decimals, in ring order without repeating the first corner, so two foundations that share an edge share two corner coordinates exactly. An opening's `thicknessPreset` is the door and window thickness it was placed with and `thicknessMeters` that preset's thickness (0 for a name the config does not hold); its `wall` is the wall segment id it sits on, `fractionAlongWall` how far along that wall it is (0 at the wall's `x0,y0` end, 1 at `x1,y1`), and `x,y` that point in metres from the landing; they are left out when the wall or one of its ends is missing. `workDone` and `workTotal` are the work units done and needed, `progress` their ratio. `phase` and the material keys come with an `entity` that carries a blueprint, as on a foundation, and `phase` is `Clearing`, `AwaitingMaterials`, `UnderConstruction` or `Complete` |
| `doors` | `{settingVersion, doors:[{id, wall, entity, x, y, built, setting, state}]}`: every door, a blueprint's too, in the order they were placed. `id` is the opening's, as in `construction`, `x` and `y` the middle of the doorway, and `setting` one of `ordinary`, `always-open`, and `locked-closed` (the `door` verb sets it). `state` is `open` or `closed`, null for a blueprint; a setting made in a pause changes it once time runs. `settingVersion` counts the changes of setting. |
| `rooms` | `{drawnCount, rooms:[{id, name, area, holeCount, tessellated, fillArea, shadeAlpha, drawn}]}`: every closed room and the enclosed shade over it last frame ([Enclosed shade](../technical/building-construction-architecture.md#enclosed-shade)). `area` and `fillArea` are m2 less the rooms inside it, by detection and by the triangles drawn; `shadeAlpha` is null and `drawn` false for a room off the screen |
| `drawing` | what the drawing tools hold; see [the drawing view](#the-drawing-view) |
| `camera` | `{center{x, y}, zoom, pixelsPerMeter, window{width, height}, visible{minX, minY, maxX, maxY}}`; see [the camera view](#the-camera-view) |
| `landing` | `{landingLatDeg, landingLonDeg, feature, spawnXMeters, spawnYMeters, featureDistanceMeters, biome, waterClass, riverInTile}`: the landing's origin at full precision, its fresh water (`river`, `lake`, or `none`), the raw drop in meters from the origin, the drop's distance to the nearest water's edge (null for `none`), and the landing tile's biome, verified water class, and river flag ([landing-sites.md](../technical/landing-sites.md#9-dev-views)) |
| `landingSites` | The world creator's, not the game scene's, while it is open: `{surveying, resolving, markersShown, cameraMoving, sites:[{index, latDeg, lonDeg, kind, biome, onScreen, x, y}], selection}`. `x`, `y` are a marker's position in the window's logical px, the space `/api/input` takes, read at that moment and steady once `cameraMoving` is false, and null on the far side; `selection` is null until a site is selected ([landing-sites.md](../technical/landing-sites.md#9-dev-views)) |
| `time` | `{day, clock, secondsSinceMidnight, solarDaySeconds, yearSeconds, simulationSeconds, speed, timesNormalReached, paused, clockRate, view{x, y, latDeg, lonDeg, phase, sunElevationDeg, sunAzimuthDeg, daylightFraction, sunlightPhaseRadians, sunlightSwingFraction, hasSeasonalSwing, dailyMeanTemperatureC}}`: the planet clock (`day` from 1, the landing day; `clock` "HH:MM" on the one global time, past 23 on a long day; `solarDaySeconds` null on a planet whose sun stands still; `timesNormalReached` is how many times normal speed play really runs at, below the speed chosen when its updates don't fit in the frame) and the sun at the centre of the view, which the day dial shows. `phase` is `night`, `dawn`, `day`, `dusk`, `polarDay` or `polarNight`; `sunlightPhaseRadians` and `sunlightSwingFraction` are where the place is in its yearly cycle of sunlight and how far it swings (Planet orbit and rotation, section 9). `dailyMeanTemperatureC` is the mean air temperature there of the day round now ([Air temperature](../technical/air-temperature.md)). |
| `tunables` | every registered tunable and its value |
| `sightBodies` | `{colonists:[{id, name, eye{x, y}, leadMm, reachMm, path, rangesMm:[64], bodies:[{source, kind, serial, defName, diameterMm, centre{x, y}, corners, arrival}], shadowEdges:[{body, corner, litTurn}]}]}`: each colonist's sight bodies within his reach of his last build, the soft placed ones last (sight-softening.md 2.4). `source` is `placed` or `wall` (a wall body has `wallBody`, its index, in place of `serial` and `defName`), `kind` is `opaque` or `soft`, and a shadow edge's `body` indexes `bodies`. `path` is the last build's path, `open`, `leg`, or `polygon`, and `rangesMm` its forest shape's 64 side ranges in millimetres, side 0 first and counter-clockwise from +x; `convexityTakesMm` is, per side, how far the forest shape's support along that side's normal falls short of its range times cos(pi / 64) (sight-softening.md 10, limit 7), and `rangeChangeMm` and `greatestRangeChangeMm` the most one side's range moved between his last two builds and between any two consecutive builds he has made (limit 5) |
| `cover` | What the cover drew last frame (sight-softening.md 7, 10, and 12): `{drawn, tintAlpha, counts{colonists, featherPieces, softBodies, shadowEdges, softPieces, bandPieces, featherRebuilds, softRingsBuilt, softRingsDue, softBodiesBuilt, softOldestDueFrames, bandRebuilds, softPiecesBuilt, piecesBuilt, meshUploads, tintElements, unseenElements, buildMicroseconds, seenMicroseconds, uploadMicroseconds, brightMicroseconds, composeMicroseconds}, seen{cellsDrawn, cellsVisited, cellsRebuilt, cellsWaiting, cellEdgesRead, epochCellsLast, epochEdgesLast, changedBoxes, pendingShapes, clusters, clustersCut, cutShapes, cutShapeSides, cutRecordEdges, cutKept, pendingPieces}, colonists:[{id, brightSides, rimSides, notRim:[{side, from{x, y}, to{x, y}}], featherPieces, rimMovedMm, rimMovedOnScreen, softPieces, bandPieces, soft:[{serial, diameterMm, widthAsSeenMm, distanceMm, footMask, footOnScreen, shadowLengthMm, pieces, ring, home}], edges:[{body, diameterMm, buildCorner, followedCorner, litTurn, apex{x, y}, ease, cornerDistanceMm, wideningMm, litDegrees, finDegrees}]}]}`. `counts` is the frame's pieces drawn over the colonists in view (`*Pieces`), how many colonists' feathers and bands were built this frame (`*Rebuilds`), the colonists' rings of soft bodies built this frame and due, built or waiting (`softRingsBuilt`, `softRingsDue`), the soft bodies those rings built (`softBodiesBuilt`), how many frames the longest due ring has waited (`softOldestDueFrames`), the soft pieces built against the frame's budget of 8,000 (`softPiecesBuilt`), and all the pieces built and meshes uploaded; a frame with every colonist standing still builds and uploads nothing. `buildMicroseconds` is the CPU time building every colonist's feather and drawn shadows and uploading them (`uploadMicroseconds` of it, and `brightMicroseconds` asking for the bright shapes); with vsync on a GL upload absorbs the wait for the frame, so read the times with `/api/control?action=vsync&value=0`. `seen` is the seen area's feather: its cells drawn, visited (those the seen ground near the view reaches), rebuilt, and left waiting past the budget of 16 this frame, the cells and record edges the last epoch rebuilt (`epochCellsLast`, `epochEdgesLast`), and the pending cuts made this frame (`clustersCut`, with the shapes, sides, and record edges they read and the pieces they kept). `footMask` is a soft body's value at its foot in the mask, and `footOnScreen` and `rimMovedOnScreen` are mask values times the tint's alpha, how much they darken what the player sees, which limits 1 to 3 bound; `pieces` is the triangles a soft body took, `ring` the ring that built it, and `home` false where a body in a neighbouring ring's overlap is listed twice; `rimMovedMm` is the most a side of his eased rim moved since the last frame (limit 8). `notRim` lists the sides of his bright shape that draw no feather, shadow sides and body faces, in metres (sight-softening.md 7.2). Each colonist's soft bodies and shadow edges are as drawn from where he stands that frame (limits 1 to 3 and 8) |
| `sightTunables` | `{tunables:[{name, value, least, most, start}]}`, the sight tunables (sight-softening.md 9); `/api/dev/sight?name=<tunable>&value=<whole number>` sets one through vision's clamping setter, `sight?reset=1` all, and answers the same |
| `visibility` | `{revealed, seenSquareMeters, ringsRegistered, openLegs, shapesWaiting, piecesWaiting, shapesDropped, shapesSkipped, sweepsBuilt, sweepsWaiting, sweepsDropped, epoch, greatestRangeChangeMm}`, the seen record (player-visibility.md 3.3), and the most one side's range moved between two consecutive builds of any colonist. It takes no parameters and ignores `x=&y=`; read a point with the dev verb `/api/dev/visibility?x=&y=`, which answers the same totals and `{x, y, seen, visible}` for that point. `openLegs` is one a colonist off the polygon path, standing or walking, and stays while he lives; the record is drained when `shapesWaiting`, `piecesWaiting`, and `sweepsWaiting` read 0 |
| `gpuhold` | `{enabled, target, passes, holdGpuMs, sceneGpuMs, frameMs}`, the GPU hold's state; the GPU times are a few frames old |
| `uprights` | `{uprightDrawCalls, uprightTriangles, uprightOverlapSplits, itemDrawCalls, residentViews, residentViewBytes, viewBuilds, viewLevels, ...}`, last frame's draws in the depth-sorted upright stream (tall statics and actors); `itemDrawCalls` is the share that were parts items' strips (ranged draws of their views), and `residentViews` and `residentViewBytes` the item views on the GPU, `viewBuilds` how many item views have been built since the game started (the placement ghost's included), and `viewLevels` the parts items of defs with detail levels by the level (`pxPerMeter`) their views drew at. `/api/metrics` already counts them in `drawCalls` and `triangleCount`; this splits them out |
| `walls` | `{view, lift, level, levels:[{pixelsPerMeter, viewsResident}], pending, stepsBehind, fullHeightSteps, graphs:[{segments, chunks, strips, regions, level, viewsResident, heightSteps:[]}], stripsDrawn, chunksDrawn, viewBuilds, levelBuilds, viewKeys}`: the wall look (`short` or `full`) and its lift; `level`, the detail level the camera's zoom picks, in px a metre (24 at the default zoom), and per level the views on the GPU; `pending`, the graphs the last frame drew at another level while theirs at `level` was built; each wall graph's view, the level it last drew at, and how many of its levels are on the GPU; the chunks drawn last frame; `viewBuilds` and `levelBuilds`, the 24 level's views and the other levels' built since the game started; and how many view keys were computed. Walls nothing changes hold the last three still at any zoom, with `pending` 0. `fullHeightSteps` is a whole wall's height in steps (50) and a graph's `heightSteps` how many of them each of its walls stands at: 0 for a blueprint with no work done, the full count for a built wall, and between them for a wall being built or torn down, each step of which builds that graph's view again, off the frame: `stepsBehind` is how many graphs draw the view of an earlier step while the new one is built, 0 a moment after the work rests. A graph's `strips` is how many depth strips its footprint is cut into, `stripsDrawn` how many strips the last frame drew, and `chunksDrawn` how many chunks it drew a strip of ([Walls with height, 10.3](../technical/rendering/walls-with-height.md)) |
| `floors` | `{lift, groups:[{foundations, chunks, level, joints, faceEdges, seams, viewsResident}], viewBuilds, levelBuilds, groupings}`: the step's lift on the screen in metres (0.0525 at the defaults); per floor group (built foundations that share a stretch of edge) its foundations, its chunks, the detail level it last drew at, the joints, the edges with a step face, and the seams of the view at that level, and how many of its levels are on the GPU; `viewBuilds`, the reference level's views built since the game started, which holds still while no foundation, config, or pattern changes; `levelBuilds`, the other levels' views built; and `groupings`, the times the built foundations were grouped, which holds still while walls, openings, and blueprints change ([Walls with height, 17.10](../technical/rendering/walls-with-height.md)) |

### The drawing view

`what=drawing` answers what the drawing tools hold, so a check reads it instead of the screen. It is built when asked for and costs nothing between requests. The game scene answers it; any other scene answers 404. Every number is printed to three decimals, lengths and areas are in meters and square meters, points are `{x, y}` in meters east and south of the landing's origin, and the enum names are the engine's own. Under the dev server's `control?action=pause` the view still answers, but injected input waits, so it shows the state before the pause.

- `lengthIncrementMeters`: what Round lengths rounds to at the camera's zoom, from the rounding bands: 0.1 m from 48 px per metre (zoom 6 and closer), 0.5 m from 16 (zoom 2 to 4, the default zoom 3 among them), 1 m from 6 (zoom 0.75 to 1.5), 5 m below.
- `tool`: `none`, `rectangle`, `paint`, `freeform`, `modify`, `wall` or `opening`. The tool the Build menu's Foundation entry opens is `settings.foundationMode`, and the Zones menu's Field entry `settings.fieldMode`. With `none` the view holds nothing of the last tool: `snap`, `pointer` and the per-tool keys are null or absent, and `status` is `active` false and the material.
- `followingPointer`: false while the tool is paused (the pointer is outside the window, or the window is unfocused) and before its first move. Then `snap` and `pointer` are null and `verdict.proposed` is false, and the placed `points` stay.
- `pointer`: the pointer's world position as the tool last saw it, before any snap, or null when the tool is not following the pointer. A move over a HUD panel (the top bar, the zoom buttons, the strip, the key guide) leaves `pointer` and `snap` at their last values, and a click there is taken by the ui.
- `points`: the placed points. In the Rectangle tool, its first corner.
- `rectangle` (Rectangle tool only): `pressPending` (a press awaits its release), `firstCorner` or null, `corners` (the pending rectangle's four, empty when the two corners make none) and `sizeLabel`.
- `paint` (Paint tool only): `held` (the button is down), and the `points` and `holes` of what is painted so far. The tool has no `snap`.
- `modify` (Modify only): `target` foundation id and `subtract`, true when the next commit cuts (Ctrl held, or the strip's toggle on Subtract). `snap.closesShape` is true while the next click commits: the snapped point on the target's outline after the first point.
- `wall`: `hostFoundation`, the foundation the chain is on, 0 until the first point is placed; a pointer over a foundation does not set it.
  - Before the first point, `verdict.proposed` is true with the pointer on a foundation and false off every one (a click there places nothing), and `status.valid` is true with the hint `Click a foundation to start` either way.
  - A refusal for the ground outranks both: over ground that cannot be built on, `verdict.valid` is false, `proposed` is true and `reason` says why.
  - Past the first point, a segment to the pointer that the end of the chain would not build (it crosses or runs along another wall, or meets a placed item) reads `verdict.valid` false with that reason, and a click there places nothing.
- `opening`: `type`, and `snap` or null when no wall is in range. The snap is `wall` (the segment id), `fractionAlongWall` (how far along that wall the opening sits: 0 at the wall's first vertex, 1 at its second) and `point`, which is on the wall's line.
- `snap`: the snapped point, `kind`, `guides`, the length step, and `closesShape` (the next click closes the shape; in the Rectangle tool, commits it). Null while paused, and for the opening tool, whose snap is under `opening`.
  - `kind` is a `SnapKind`: `None`, `Angle`, `Vertex`, `Edge`, `Origin`, `WallEndpoint`, `WallSegment`, `GuideLine` or `GuideCrossing`. In the Rectangle tool it is a `RectangleSnapKind`: `None` (the pointer as it is), `Vertex`, `Edge` or `Rounded` (the second corner, its sides from the first corner rounded to `lengthIncrementMeters`). A close the rescue makes, with the pointer near the first point but not on it, has `kind` `None` and `closesShape` true.
  - Each guide has `source` (`DrawnShape`, `NearbyStructure` or `NorthAndSouth`), `relation` (`Parallel`, `Perpendicular` or `AngleStep`), `from` (the node it runs from) and `distanceFromNodeMeters`.
  - `lengthSnap` is `None`, `Rounded`, `RoundedAlongGuide` or `CommonLength`; `lengthMeters` is the length the step set, and 0 when it set nothing. `segmentLengthMeters` is the distance from the last placed point to the snapped point whatever set it, or null with no placed point, so at a guide crossing `lengthMeters` can be 0 while the segment is 4.000. `matchedEdgeCount` and `commonLengthsMeters` are the common-length matches.
- `verdict`: what the next click would get, read from the same check the strip and the preview read, for every tool the opening tool included: `valid`, `proposed` (false when the click would place nothing), and `reason` when refused. While paused, `verdict.valid` is true and, for the opening tool only, `status.valid` false.
  - With the pointer still where the last click placed a point or an opening (it has moved less than half a screen pixel, the camera's motion included), `proposed` is false, `valid` true, `reason` empty, and `status` shows the ordinary hint (`Right-click / Enter to finish` on a wall chain, `Click a wall to place` on an opening), so a read straight after a click shows no "points too close", "wall too short" or "openings overlap", and a second click there places nothing and toasts nothing. Move the pointer off the point to read those refusals.
- `settings`: the Drawing Settings as they are now, there with or without a tool; see [the settings keys](#the-settings-keys). The views exist only while a game is running (`what=drawing` and `what=camera` answer 404 in the Settings scene and the menus), and `settings` shows the values the Settings scene set once one is. They start at the defaults ([the settings keys](#the-settings-keys)) under `--no-settings`, and at the saved values without it.
- `keyGuide`: `{shown, collapsed}`, there with or without a tool. `shown` is true while a tool is active and `settings.showKeyGuide` is on, which is the panel's own rule; `collapsed` is true while it is folded to its chip (the `?` or H key, or the chip, toggles it), and stays what it was while the panel is hidden. A folded guide is still `shown`.
- `dialogOpen`: true while a modal dialog is open over the game (the pause menu; the colonist details dialog is not modal), false otherwise, tool or not. While it is true the world's hotkeys and the key guide's toggle do not act.
- `status`: the strip's readouts: `active`, `material`, `pointCount`, `areaSquareMeters`, `valid`, `message`, `hint`, plus `use` for a rectangle, paint, or freeform tool (`foundation` or `field`, what it draws) and `rowDegrees` once a field has a shape (which way its rows run, degrees from east toward south, 0 up to 180), `thicknessPreset`, `segmentLengthMeters`, `totalLengthMeters`, `wallCost`, `wallWork` for a wall, `subtractToggle` (the strip's toggle on Subtract) and `areaDeltaSquareMeters` for Modify, `openingType`, `openingWidthMeters`, `openingThickness` (the picked thickness preset), and `openingThicknessesRefused` (the presets thicker than the wall under the pointer, which the strip fades; empty off a wall) for an opening. Each group is there only while its tool is active.
  - `hint` is the line the strip shows under its readouts, from the same function the strip calls. It is the refusal or an instruction, by tool:
    - Field, in Rectangle or Freeform: `Ready`, the refusal, or what the shape would clear (`Clears 3 trees, 2 rocks`), never an instruction. The lines below are a foundation's.
    - Paint: `Drag to paint` (nothing painted), then as a field's other tools.
    - Rectangle: `Click or drag from a corner` (no corner yet), `Click the opposite corner` (one corner placed).
    - Freeform once a point is placed: `Keep placing points` (one or two points), `Click origin to close` (three or more, valid), `Click the edge to finish` (the pointer back on the edge of the foundation the first point is on, where a click finishes the shape).
    - Modify: `Start on the foundation's edge` (no point), `Ctrl to subtract` (the first point placed, adding), `Click the edge to finish` (a point off the edge, or the first point placed while cutting), and while a cut the click would commit takes wall blueprints, what it cancels in their place (`Cancels 2 wall blueprints, 1 door`). Its `areaSquareMeters` is the target's own area until the click would commit, then the outline the commit would leave, with `areaDeltaSquareMeters` the change.
    - Freeform with no point, and no tool: `Ready`.
    - Wall: `Click a foundation to start` (no point placed), `Right-click / Enter to finish` (one or more).
    - Opening: `Click a wall to place` (valid), `no wall in range` (the pointer is not near a wall), `Hover a wall` (paused, nothing proposed), or the validator's refusal.
  - How the keys relate:
    - `message` carries the refusal, and is empty when `valid` is true.
    - `hint` is the strip's line: the refusal or an instruction.
    - `hint` equals `message` when `valid` is false and `message` is not empty, whatever the tool and however many points are placed (a refusal beats `Keep placing points`).
    - `valid` is false with an empty `message` only for the opening tool while paused, where `hint` is `Hover a wall`; everywhere else a false `valid` carries a `message`, and `hint` is that message.
    - `verdict.reason` is the same text as `status.message` for every tool.
    - The view reports text only; the strip's colour for the line is not in it.
  - A scenario that checks a refusal asserts `status.valid` false and `status.message`.

A Freeform shape with two points placed and the pointer on a third, after the Freeform preset turned the helpers off:

```json
{"tool":"freeform","lengthIncrementMeters":0.100,"followingPointer":true,
 "pointer":{"x":26.248,"y":-2.304},
 "points":[{"x":16.875,"y":-8.625},{"x":26.275,"y":-8.625}],
 "snap":{"point":{"x":26.250,"y":-2.325},"kind":"None","guides":[],"lengthSnap":"Rounded",
         "lengthMeters":6.300,"segmentLengthMeters":6.300,"matchedEdgeCount":0,"commonLengthsMeters":[],"closesShape":false},
 "verdict":{"valid":true,"proposed":true,"reason":""},
 "status":{"active":true,"material":"Wood","pointCount":2,"areaSquareMeters":0.000,"valid":true,"message":"","hint":"Keep placing points","use":"foundation"},
 "settings":{"angleSteps":false,"guidesFromShape":false,"alignToExistingBuildings":false,"guidesFromNorthAndSouth":false,"guideCrossings":false,
             "commonLengths":false,"guideDistances":false,"angleReadout":false,"roundLengths":true,"showKeyGuide":true,
             "foundationMode":"Freeform","fieldMode":"Freeform","brushShape":"Circle","brushWidthMeters":4.000},
 "keyGuide":{"shown":true,"collapsed":false},"dialogOpen":false}
```

With the pointer over the creek the same shape answers `"verdict":{"valid":false,"proposed":true,"reason":"not on buildable ground"}`.

#### The settings keys

The defaults are `<DrawingSettingsDefaults>` in `assets/config/construction/snapping.xml`; the label is the row in the Settings scene.

| Key | Default | Settings label |
|-----|---------|----------------|
| `angleSteps` | true | Angle steps |
| `guidesFromShape` | true | Guides from the shape |
| `alignToExistingBuildings` | true | Align to existing buildings |
| `guidesFromNorthAndSouth` | true | Guides from north and south |
| `guideCrossings` | true | Crossings |
| `commonLengths` | true | Common lengths |
| `guideDistances` | true | Guide distances |
| `angleReadout` | true | Angle readout |
| `roundLengths` | true | Round lengths |
| `showKeyGuide` | true | Show key guide while drawing |
| `foundationMode` | Rectangle | No row: the presets and the config strip's tool picker set it |
| `fieldMode` | Rectangle | No row: as `foundationMode`, while a field is drawn |
| `brushShape` | Circle | No row: the strip sets it, in Paint |
| `brushWidthMeters` | 4 | No row: the strip sets it, and `[` and `]`, in Paint |

Every key but the last four is true or false. `foundationMode` is the mode Build > Foundation opens, `Rectangle` or `Freeform`; `fieldMode` the one Zones > Field opens, `Rectangle`, `Paint`, or `Freeform`; `brushShape` is `Circle` or `Square`. The settings file holds each under `drawing.<key>`.

### The camera view

`what=camera` answers where the world camera looks, so a check can turn a world point into the pixel `/api/input` takes, and a pixel back into a world point. The game scene answers it. Numbers are printed to three decimals.

- `center`: the camera's current position, `{x, y}` in metres from the landing.
  - `point`: the same place as a world point (see Coordinates above).
  - `/api/control?action=camera&x=&y=` sets it outright at the next update: `x` and `y` are metres from the landing, or from `anchor=` (any anchor of Coordinates above, such as `anchor=entity:42`); `anchor=` alone centres on it.
  - While a pan is in progress (a pan key held, or `panx` / `pany` set), `center` eases toward its target, so read the view again until `center` stops changing before converting. A `panx` / `pany` pan keeps going until it is set back to 0, so `center` never settles until then.
  - The view answers while the app is paused, but a pending control has not applied.
- `zoom`: the zoom factor (3.000 is the 100 percent view). `pixelsPerMeter`: the screen scale at that zoom, in logical pixels per meter.
- `window`: `{width, height}`, the window's logical pixels, the ones `/api/input` takes, in whole numbers. It does not change with the Interface size.
- `visible`: `{minX, minY, maxX, maxY}`, the box in metres from the landing that holds what the window shows. Near the landing that is the window's own rectangle; far off the ground stands turned from the landing's, and the box is larger; on the planet's far half all four are null. `/api/dev/pixel` answers there.

A screenshot is in framebuffer pixels (twice the logical size on a HiDPI display), and `/api/ui/tree` is in ui px (times `layoutScale` from `what=uiscale` for logical pixels); neither is `window`'s unit without that conversion.

North is up. Y runs down the screen and south on the ground: a larger world y is lower in the window, so pixel y grows with world y and there is no flip. Two formulas do it within a few kilometres of the Quick Start landing; farther off, or with a landing by a pole, ask `/api/dev/pixel`, which is right everywhere. The formulas, with `c` the `center`, `s` the `pixelsPerMeter` and `w`, `h` the `window`:

```
pixelX = w / 2 + (worldX - c.x) * s        worldX = c.x + (pixelX - w / 2) / s
pixelY = h / 2 + (worldY - c.y) * s        worldY = c.y + (pixelY - h / 2) / s
```

A pixel is in the window when it is within `0..w` and `0..h`, but a tool's click is taken by the ui first where a panel covers it (the dock, the strip, the key guide), so aim at open ground. A point a tool places lands on its snap: with the Freeform tool and `roundLengths` on, a click at the pixel for (14.5, 22.0) read back as (14.499, 22.000), so allow the 0.1 m rounding.

### Driving a drawing tool

For a scenario author. Everything goes through `/api/input`, the way a player's hands do.

1. Open the Build menu (`build_dropdown`) and pick Foundation, Wall, Door or Window. Its entries are `build_menu_foundation`, `build_menu_wall`, `build_menu_door` and `build_menu_window`, in `/api/ui/tree` while the menu is open, with their `screenBounds` in ui px (times `layoutScale` for `/api/input`). The bar's other menus name theirs the same way: `orders_menu_<kind>` (`orders_menu_chop`) and `orders_menu_cancel` under `orders_dropdown`, `production_menu_<defName>` (`production_menu_CraftingArea`) under `production_dropdown`.
2. For Foundation, the strip's cards pick the tool: `config_strip_tool_Rectangle` or `config_strip_tool_Freeform`.
3. The action buttons on a selected thing's panel have ids that say what they do, whatever their label reads: `entity_action_modify`, `entity_action_demolish_foundation`, `entity_action_demolish_building` once the foundation hosts walls, `entity_action_demolish_segment` (a wall), `entity_action_demolish_opening` and `entity_action_cancel_removal`; on an item `entity_action_open_crafting`, `entity_action_configure`, `entity_action_place`, `entity_action_move`, `entity_action_take_apart` (Deconstruct, or Remove on one made of nothing) and `entity_action_cancel_take_apart`; and `entity_action_mark` for a tree's, rock's or animal's order (Chop, then Cancel chop). The tree keeps buttons that are off screen, reading `visible` false: a closed panel's under a hidden `entity_panel`, and the last thing's under a hidden `entity_info_slots` once a colonist is selected. Check a button's `visible` before clicking it.
   - Modify is offered on a blueprint and on a built foundation, but not on one being demolished, on a pending extension, or on a foundation with a removal pending (its panel reads "Removal: 20.0 m² (waiting on walls)" or "(removing floor)" instead). A click on the part being removed selects the removal, whose panel has "Cancel" until its floor is being taken up; after Cancel nothing is selected. It starts Modify on that foundation, in Freeform, with its Add and Subtract toggle in the strip (`config_strip_modify_Add` and `config_strip_modify_Subtract`, clicked like the tool cards). Injected input holds no Ctrl, so a cut is driven with the toggle.
   - A cut on a built foundation places a removal order and leaves the outline whole until its floor work is done. Before the click the strip's hint lists what it takes ("Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint"). While it is pending, a wall's first point or segment on the part reads "being removed", an item or a moved item on it "Being removed", a new foundation touching the part's outer edge "being removed", and another Modify of that foundation "finish the pending removal first". A cut over an installed item or a pending install target reads "an item is installed there". A wall ending on the middle of a wall marked for demolition reads "the wall is being demolished".
   - A blueprint no build work has gone into reads "Cancel", which takes it out at once with what was delivered dropped at the site; anything else reads a demolish button, which starts the demolition. The wall and opening panels' only button is "Cancel", or "Demolish segment" on a wall and "Demolish" on a door or window.
   - A foundation that hosts walls offers "Demolish building" instead of "Demolish foundation" (on a blueprint with no work done, either reads "Cancel" and keeps its id).
4. The menus' and Settings' controls have ids in `/api/ui/tree`: `btn_enter_expedition` on the splash; `menu_quick_start` and `menu_settings` on the main menu; `top_bar_menu` and, in the pause menu, `pause_menu_settings`, `pause_menu_resume` and `pause_menu_main_menu`; in Settings `settings_back`, one `drawing_<name>_toggle` per switch (`drawing_align_existing_toggle`, `drawing_key_guide_toggle`), and the three Drawing Settings presets, `drawing_preset_basic`, `drawing_preset_freeform` and `drawing_preset_helpers`. Settings opens from the pause menu as a full screen with the game paused beneath it and not drawn: the clock stops when the pause menu opens, stays stopped through Settings and Back, and on Resume restarts at the speed it had, or stays paused if the player had paused before opening the menu (`top_bar_menu`, then `pause_menu_settings`; `settings_back` and then `pause_menu_resume` return to the game, which never ended). It also opens from the main menu (`menu_settings`). A launch with `--no-settings` starts the Drawing Settings at their defaults and keeps what Settings changes for the process only; without it they start from the saved ones. A click on a Settings switch at the row's left switches it. A click or a menu pick can take a frame to show in a state view, so a read sent right after it can still show the state from before; read again after a moment.
5. Place points with `ev=click,x,y`, the pixel from the camera formulas above. A point that is buildable at the Quick Start landing is (30, 10); the Rectangle from (30, 10) to (34, 13) places there, while (0, 0) is water.
6. Read `what=construction` to see what was committed. The drawing view does not say that a shape was committed; it shows the tool's state, not the shapes it built. Each foundation carries `pendingRemoval` (0 for none), each wall, opening, and removal with a blueprint `demolishing`, and `removals` lists each pending removal: its `target`, the part's `area` and `corners`, the `outline` it leaves, `wallsLeft` (walls on the foundation still reaching over the part), `state` ("waitingOnWalls", then "removing"), the orders it gave (`wallsOrderedDown`, `openingsOrderedDown`), and its work, whose `workDone` counts down to 0 as the floor goes and whose `teardownBegun` reads true once it has started. The foundation's `area` drops by the part only when the removal leaves the list.

Keys, from `ev=keydown,<key>`, as the key guide lists them. `escape` closes an open menu, dialog or dossier first (any overlay but a toast or a tooltip) and reaches the tool only when none is open. With no tool it closes the selected colonist's task list, then releases a controlled colonist, then clears the selection, then folds the Tasks panel and the Storage panel, one thing a press, and with none of those either opens the pause menu, so a stray extra `escape` leaves a dialog over the game that takes the next click:

| Key | Rectangle | Freeform and Modify | Wall | Door and Window |
|-----|-----------|---------------------|------|-----------------|
| `backspace` | drops the first corner | undoes the last point | undoes the last point | not listed |
| `escape` | drops the first corner; with none, leaves the tool | cancels the shape (Modify: the edit); with none, leaves the tool (Modify: back to the selected foundation) | with two or more points, ends the wall and keeps the tool; with one, clears the chain and keeps the tool; with none, leaves the tool | leaves the tool |
| `enter` | not listed | not listed | ends the wall | not listed |

The `?` key is a typed character: inject `char,63` (a `keydown` of `?` answers 400, since the key parser takes letters, digits, named keys and F1 to F12); `h` is `keydown,h`. A right-click is `click,x,y,right`, and a double-click is two `click` events in one request. Injected input holds no modifier keys (no Alt for the raw cursor, no Ctrl for walling a whole edge), cannot send a key's auto-repeat (a second `keydown` is a second press), and cannot send a loss of focus. A move and a click sent in one request (`ev=move,x,y&ev=click,x,y`) place at the click's own position, so no wait between them is needed. A move to a pixel outside the window (`ev=move,-5,-5`) pauses the tool as a real exit does: `followingPointer` reads false, `pointer` and `snap` are null and the placed `points` stay, until a move back over the world resumes it.

### Other endpoints

| Endpoint | Purpose |
|----------|---------|
| `GET /api/ui/screenshot` | Returns a PNG screenshot. |
| `GET /api/control?action=exit` | Shuts down the instance (blocking). |
| `GET /api/control?action=scene&scene=game` | Switches to the game. With no loaded world waiting it goes through the loading scene, which loads a Quick Start world. |
| `GET /api/control?action=reload` | Rebuilds the top scene. In the game it goes back through the loading scene and loads a Quick Start world, whatever the game started as (a New Game from the creator included). |
| `GET /api/control?action=camera&x=&y=&anchor=&zoom=&panx=&pany=` | Moves the camera (the game scene's control; applied at its next update, so not while the app is paused). `x` and `y` together, from the landing or from `anchor=`; `panx`/`pany` -1..1 hold until set to 0. A bad or missing parameter is a 400. |
| `GET /api/control?action=gpuhold&value=0\|1&target=0.8` | The game scene's GPU hold for perf captures: extra GPU work after the scene's timers, into its own offscreen target, sized each frame so scene plus hold GPU time sits near `target` (0.05 to 0.95) of the frame time, which keeps the card at P0. Off by default. Either parameter may be left out; it answers the hold's state, and a bad value is a 400. |
| `GET /api/control?action=unmadeground&op=start\|stop` | Records every frame of the game scene between the two: `stop` answers `{"frames":[[ms,share],...]}`, each frame's time and the share of the screen (0 to 1, read at 64 by 36 points) whose ground wasn't drawn. With the visibility cover on, ground under it counts too, so turn `reveal` on first. A `stop` with nothing running, or another `op`, is a 400. |
| `GET /api/input?ev=click,x,y` | Synthetic input (logical pixels). Event types: `move`/`down`/`up`/`click`/`scroll,x,y,delta`, `keydown,<key>`/`keyup,<key>`, `char,<codepoint>`. A modifier's `keydown` (`shift`, `ctrl`, `alt`, `super`) holds it until its `keyup`, and the keys, clicks, drags and scrolls between carry it. It goes the way real input does: keys reach the focused ui component, a scroll the ui doesn't take zooms the camera, and while paused it waits for resume. A malformed event is a 400. The injected pointer position holds (hover persists) until the real cursor moves over the window or a real mouse button or scroll event lands. Since salal v0.41.1 an injected move also sets the window's pointer-in-window flag, so hover-driven things (the placement ghost, the drawing tools' preview) follow it. A screenshot is in framebuffer pixels, which on a HiDPI display are twice the logical size (on Windows they're the same). `/api/ui/tree` and `/api/ui/lint` are in ui px, which the interface scale makes larger than a logical pixel: a tree position times `layoutScale` from `/api/state?what=uiscale` (`{factor, layoutScale, pixelScale}`, every scene, all three apps) is the logical position. A click that lands on nothing still answers 200. |

---

## Def names and recipes

**Stations:** `CraftingArea`, `Workbench`, and `Loom` (crafting), `StorageBox` and `Shelf` (container/storage).

**Flora (yield Wood on fell, require an axe):** `Flora_TreeOak` (~20-30 wood), `Flora_TreeMaple`,
`Flora_TreePine`. Sticks from `Flora_WoodyBush` (harvest, no tool). Fiber from `Flora_Reed`.

**Loose items:** `SmallStone` (picked up directly).

**Item defNames:** `Wood` (two-hand, stack 40, 2.5 kg), `Stick`, `PlantFiber`, `SmallStone`,
`Berry`, `AxePrimitive`, `ShovelPrimitive`, `ReedCloth`.

**Recipes:**

| Recipe defName | Inputs |
|---------------|--------|
| `Recipe_AxePrimitive` | 2 SmallStone + 1 Stick + 1 PlantFiber |
| `ShovelPrimitive` | 1 SmallStone + 2 Stick + 1 PlantFiber |
| `StorageBox` | 8 Stick + 3 PlantFiber |
| `Workbench` | 6 Wood + 4 Stick + 4 PlantFiber |
| `Shelf` | 10 Stick + 5 PlantFiber, at a `Workbench` |
| `StrawBed` | 4 Wood + 12 PlantFiber, at a `Workbench` |
| `Chair` | 2 Wood, at a `Workbench` |
| `Loom` | 4 Wood + 4 Stick + 6 PlantFiber, at a `Workbench` |
| `ReedCloth` | 4 PlantFiber, at a `Loom` |
| `SleepingSpot` | nothing; placed from the Production menu, not crafted |

---

## Hygiene for every scenario

- Place everything on **valid land**, a few meters from the river bank (on-water is refused).
- Use `time?speed=3` to accelerate. At speed 3 a harvest-to-craft cycle takes ~1-2 real minutes.
- Keep needs topped every ~2 minutes of sped-up time or hunger/thirst will interrupt work (once his
  pack has no room for more berries the give answers a 400, which is fine here):

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/give?material=Berry&n=10&where=colonist"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<id>&need=Hunger&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<id>&need=Thirst&value=95"
curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<id>&need=Energy&value=95"
```

---

## Known-open caveats

These are **open bugs**, not test failures. Do not flag them as regressions.

- **Combined flow: reliable as of 2026-06-29.** The phantom harvest-loop and queued-job stall
  are fixed (colonist task arbitration epic). Running all four scenarios back-to-back with one
  colonist now completes end-to-end.
- **A storage container below its minimum waits for a known tree.** Its stocking cut is open only while
  some colonist knows a tree that yields its item; the storage goal system checks that on every
  poll, so cutting resumes as soon as a colonist discovers another tree. While nobody knows one, the
  storage container waits; that is discovery gating, not a stall.
