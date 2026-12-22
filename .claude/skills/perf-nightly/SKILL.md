---
name: perf-nightly
description: Run the nightly perf batch for world-sim - wait for an idle machine, time main's tip against the last tested SHA, and on a major regression isolate the PR and open a draft revert. Use when the scheduled 02:00 task fires, or when asked to run the nightly perf batch or perf-nightly.
---

# perf-nightly

Runs the batch specced in `docs/testing/nightly-perf-batch.md`. Read that spec once before the first step; this file is the procedure.

Nobody is watching. Don't ask questions; make the call the spec implies, and write down what you did in the report.

## Rules that hold all night

- **The script decides, you don't.** Verdicts come from `perf.mjs compare`. Never read raw timings out of a capture file and form your own view of whether something regressed.
- **Never merge, revert, or push to `main`.** The outcome of a regression is a draft PR.
- **Never time anything outside `perf.mjs measure` and `perf.mjs bench`.** They hold the idle gate; a capture or benchmark you run by hand doesn't.
- **Stop at 07:00.** `measure` stops itself, a build in progress included. If you are about to start a step after 07:00, write the report instead.
- `idle-wait`, `measure` and `bench` run for a long time. Start them with the Bash tool's `run_in_background: true`, redirect stdout to a file in the night's folder, and wait for the completion notice. Don't poll, don't sleep.
- No AI attribution in any PR, comment, or commit.

## 0. Get on the current tooling

Everything runs from the batch's own worktree, `C:\Users\kevin\Code\worldsim\.claude\worktrees\perf-nightly`. It is permanent; never remove it.

```bash
cd C:/Users/kevin/Code/worldsim/.claude/worktrees/perf-nightly
git fetch origin
git checkout --detach origin/main
```

If the worktree is missing, run `node scripts/perf.mjs setup` from any checkout of the repo, then come back here. `measure` moves this worktree's HEAD while it builds and puts it back on `origin/main` when it finishes; if a command ever fails with a missing script, repeat the checkout above.

## 1. What needs a run

```bash
node scripts/perf.mjs range
```

It answers `base` (the last tested SHA), `tip`, every merge between them with its PR, `Perf:` line and whether it is perf-relevant, and the open regressions. If `range` fails (it couldn't read a PR, so it can't tell where the ground boundaries are), put its message in the report, leave `lastTested` alone, and stop.

Two lists decide the night:

- `relevant`: merges that could move frame time. Not empty means the frame captures run (`measure`).
- `benchTargets`: the libraries whose microbenchmarks a merge reached (`world`, `assets`, `worldgen`, `sim`). Not empty means those run (`bench`). They time chunk and planet generation (`world`, `assets`, `worldgen`) and the sim's decision, vision and navigation work (`sim`) directly, with no game. `sim` leaves out the sight-forest benches by design (about ten minutes a pass): don't report them missing. `compare` names a benchmark that skipped itself under `skipped`, and one that failed under `errors` with its side (`base` or `tip`): step 5 says which get a bug. `benchRewritten` names a target left out because a merge changed its `.bench.cpp`, so base and tip time different work: say so in the report.

**Planet changes.** Before measuring a leg (a base and a tip), read `kMaxGridSubdivision` at both (`git grep kMaxGridSubdivision <sha>`, as in nightly-perf-batch.md, R4). If they differ, the two open different planets and no verdict on the leg can be acted on: don't measure it, don't isolate, open no revert and no bug. Report that `lastTested` needs moving past the planet change, leave it where it is, and stop. A `Perf:` line on the planet change itself, like #766's "stands on different ground", falls under this rule; it is not a boundary B.

**Ground boundaries.** A merge whose `perfLine` says the views "stand on different ground" is a boundary: no comparison spans it. So is a merge that reverts a boundary merge (its title or body names that PR), even with no `Perf:` line. Look through `merges` for one before going on. With a boundary B:

1. The night's tip is `B^1`, not `range`'s `tip`. Take `relevant` and `benchTargets` from the `merges` before B only: each entry has its own `relevant`, `bench`, and `benchRewritten`.
2. `B^1` holds the places that match that ground, so run its `scripts/perf.mjs`: `git checkout --detach B^1` in the batch worktree, again before each `measure`, `bench`, and `compare` (`measure` and `bench` leave the worktree on `origin/main`). Steps 2 to 5 then run as written, with `B^1` as the tip.
3. Once that leg is settled (any verdict that would set the tip tested), `node scripts/perf.mjs state --set-tested B`, never `B^1`. A leg that isn't settled leaves `lastTested` alone, as usual.
4. `git checkout --detach origin/main` and start step 1 again, which now ranges from B to the real tip. Do it the same night if there is time before 07:00, else the next night does.

With no relevant merge and no benchmark target before B (B first in the range included), set B tested at once and start step 1 again. Several boundaries are taken one at a time, oldest first.

Then:

- Both empty: `node scripts/perf.mjs state --set-tested <tip>`, write a one-line report (step 6), done. Don't wait for idle, don't build.
- Otherwise go on with whichever of the two the range calls for. The whole range is tested at once on the tip.

## 2. Wait for the machine

```bash
node scripts/perf.mjs idle-wait --until 06:00
```

In the background. It checks every 5 minutes and exits 0 on two idle checks in a row, or 3 at 06:00. On 3: write the report with what was busy (its `checks` list names the processes) and stop. `lastTested` stays where it was, so tomorrow's range includes today's.

## 3. Measure and get the verdict

```bash
node scripts/perf.mjs measure --refs <base>,<tip>
node scripts/perf.mjs bench --refs <base>,<tip> --targets <benchTargets>
node scripts/perf.mjs compare --night <night> --base <base> --tip <tip> --bench <benchTargets>
```

Run `measure` only when `relevant` is not empty and `bench` only when `benchTargets` is not empty, one after the other, never together. With no `measure`, give `compare` `--views none`; with no `bench`, leave `--bench` off.

`measure` (background) builds both SHAs, then captures river, river-cover (the river with the player visibility cover drawn), coast and desert, two runs each, interleaved, redoing a void capture once after the machine is idle again. `bench` (background) does the same with each target's benchmark executable. Each one's JSON names the night folder (`night`), what it took (`taken`), any build that failed, and whether it stopped early.

`compare` answers an overall `verdict`, one per view (`views`) and one per benchmark target (`benchmarks`), and writes the tables to a markdown file it names. It expects two runs a side of every view and every target it was given, and one short of that is `inconclusive`. After a `measure` or `bench` narrowed with `--views`, `--targets` or `--runs`, give `compare` the matching `--views`, `--bench` and `--runs`.

`bench` and `compare` exit 1 when a benchmark errored. With JSON on stdout the results are complete: go on to `compare` and act on its verdict. Exit 1 with no JSON is a crash and exit 2 a refusal: report it and leave `lastTested` alone.

| Verdict | Meaning | Do |
|---|---|---|
| `clean` | nothing past noise, or only improvements | set tested, report |
| `regressed` | past noise, under the major threshold | set tested, list the cells in the report, nothing else |
| `unjudged` | nothing could be decided, by design: `river-cover` when base and tip differ in having the player visibility cover (the base predates it), or a benchmark target that couldn't be judged only because of the base (its `reason`) | treat as clean; say in the report which had no verdict and why. Never isolate or revert it |
| `inconclusive` | a capture was loaded twice over, the night stopped or failed short of its captures (the view's `incomplete` says which are missing), or no benchmark of a target could be judged and the tip is at fault (its `reason`) | report it; leave `lastTested` alone so the range is retried |
| `major` | a major regression | step 4 |

`measure` and `bench` list a take that couldn't run with an `error`. A take whose error is "the gameloading scene failed: ..." quotes the game's own reason; on every capture of one SHA it usually means that SHA can't load its planet (a worldgen format change): report it, don't bake a planet by hand, and leave `lastTested` alone. A SHA whose `kMaxGridSubdivision` is below the shared planet's n gets its own bake from `measure` and `bench` themselves, under `perf-results/nightly/planets/` (nightly-perf-batch.md, R4); its first night spends the bake, and later nights reuse it. "Not ready after 180 s", "the take was still running" and "stalled" are timeouts: the game was closed and the night went on.

A build failure of the tip is not a perf result: report it and leave `lastTested` alone. A build failure of the base: use the newest earlier SHA from `git log --first-parent` that builds, and say so. Never step back past a ground boundary's merge. When the base is that merge itself (`gh pr view` on its PR shows the phrase), take the next later SHA in the leg that builds instead.

## 4. Isolate a major regression

Work from what the night already produced before building anything.

A major benchmark is isolated the same way as a major view, with `bench --targets <the target that failed>` in place of `measure --views`, `compare --views none --bench <target>`, and only the merges whose `bench` list holds that target as candidates. Its `moved` cells name the benchmarks, and the benchmark's name says what it times.

In every step below, `clean` is an answer about a merge only if what moved was judged there. If the benchmark you are chasing is under `errors` or `skipped`, or the verdict is `inconclusive` or `unjudged`, that merge has no answer: measure a neighbouring merge instead, or report how far the range was narrowed.

1. **Name a suspect.** `compare`'s `moved` cells say what got slower (`tileGpuMs`: the ground and water pass; `gpuMs` without it: entities, trees, UI; `entityMs`, `updateMs`, `sceneUpdateMs`: CPU side), and its `counts` say whether draw calls, triangles or upright draws moved with it. `range`'s `Perf:` lines and `perfFiles` say which PR touched that. A PR whose `Perf:` line predicted the cost is the first suspect.
2. **Test the suspect.** `measure --refs <suspect>^1,<suspect> --views <the views that failed>` then `compare` those two with the same `--views`. Major: that's the offender. Clean: go to 3.
3. **Bisect.** Over the range's relevant merges in first-parent order, halve: measure the middle merge against `base` on the failing views. Major means the offender is at or before it, clean means after. `measure` reuses captures already taken that night, so `base` is not re-captured.
4. **Check for a second one.** On a scratch branch that is never pushed, in the batch worktree: `git checkout -B perf/revert-check <tip> && git revert -m 1 --no-edit <offender>`. Measure `perf/revert-check` against `base` on the failing views. Clean: one offender. Still major: repeat from 1 on the remaining merges, adding each new offender's revert to the scratch branch. `measure` leaves the worktree detached on `origin/main`; finish with `git branch -D perf/revert-check`.
5. **Salal.** Only if the offender's `salalBump` is true: run salal's perf suite at the old and new tags (the `GIT_TAG` values in that merge's `CMakeLists.txt` diff) from `C:\Users\kevin\Code\salal`, per its own docs, to say whether the engine's numbers moved. If they did, file it in salal's board too. Never run salal's suite otherwise.

If a revert doesn't apply cleanly, here or in step 5, don't resolve conflicts: `git revert --abort`, report the offender and the conflict, and skip its PR.

If 07:00 arrives mid-isolation, report how far the range was narrowed. Leave `lastTested` alone; tomorrow continues.

## 5. File the outcome

For each offender:

1. Make the offender's own branch from the tested tip, holding only its revert: `git checkout -B perf/revert-<pr> <tip> && git revert -m 1 --no-edit <offender>`, push it, then `git checkout --detach origin/main`. Open a **draft** PR against `main`: title `Revert "<original title>" (perf regression)`, body with what regressed, `compare`'s tables for base against tip and for the offender alone, the date, and `Perf:` saying what the revert restores. A revert of a ground boundary is a boundary too: its `Perf:` line's first line must say the views "stand on different ground". With several offenders that is one branch and one PR each; the scratch branch from step 4 held them together only to measure.
2. Comment on the original PR with a link to the revert PR and the two or three worst cells.
3. File a bug on the board (Specboard) titled with the regression and the PR, `discovered_from` the original PR's item when you can find it by branch or key, linking the revert PR.
4. `node scripts/perf.mjs state --open-regression '{"pr":<pr>,"merge":"<sha>","revertPr":"<url>","bug":"<key>"}'`

For each benchmark that errored on the tip, whatever the verdict: search the board for an open bug that names it. If there is one, add a note with tonight's SHA; otherwise file a bug with the benchmark, its message and the SHA. One that errored only on the base has no timing across this range: say so in the report, no bug.

After a `major`, `node scripts/perf.mjs state --set-tested <tip>`: the tip is the new base either way, so tomorrow measures against it and doesn't report the same regression again.

Each night, check the open regressions `range` lists: if a revert PR was merged or closed, `state --close-regression <pr>`.

## 6. Report

Write `<night>/report.md` (for a no-run night, `perf-results/nightly/<date>/report.md` in the main checkout, which `measure` would have created):

- The range: base, tip, each merge with its PR and whether it was relevant and why.
- The verdict per view and per benchmark target, with `compare`'s markdown tables pasted in.
- Anything void, inconclusive, unjudged, skipped, or that failed to build, and each benchmark that errored, with its side and message.
- What was isolated and how (suspect or bisect, which merges were measured).
- Links to every PR, comment and bug filed.
- Open regressions still waiting on Kevin.

End the session with a three or four line summary of the report: verdict, offender and revert PR if any, and the report's path.
