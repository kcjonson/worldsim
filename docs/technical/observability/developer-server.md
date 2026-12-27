# Developer Server

Created: 2025-10-12
Last Updated: 2026-12-11
Status: Active

The dev server no longer lives in this repo. It is salal's `app::DevServer` (salal `libs/app/DevServer`), and salal's `docs/app-api.md` ("Dev server") is its design and reference. The design this doc used to hold (a game thread writing lock-free ring buffers, an HTTP thread reading them at 10 to 20 Hz, per-stream rates, profiler and renderer streams, a JSON config, a console toggle) was never what shipped and is gone; read salal for how the server works. [Observability](./INDEX.md) has the short version: requests park until the main thread serves them at fixed points in the frame, and the two streams (metrics and logs) send every 100 ms.

What follows is what worldsim adds.

## What world-sim registers

The game scene registers everything in `GameScene::onEnter` and holds the registrations for as long as it runs, so its routes, controls, and views exist only while the game scene is up. Most come from `DevCommandHandler::registerWith` (`apps/world-sim/scenes/game/dev/`).

| Kind | Names | Served |
|------|-------|--------|
| Routes (`/api/dev/<verb>`) | `freebuild`, `construction`, `give`, `spawn`, `colonist`, `need`, `time`, `teleport`, `select`, `kill`, `complete`, `work-priority` (sets a cell of the player's work table), `work` (sets the work done on a wall to a share of its total, so a wall under work can be looked at at any height: a blueprint stands that far built, a built wall is ordered torn down with that share left, and with `down=1` a blueprint is ordered taken down again from that share, `down` being 0, 1, or left out and anything else a 400; [testing README](../../testing/README.md#write-verbs--get-apidevverbparams)), `foundation`, `foundation-modify`, `walls`, `opening` (a door or window on a wall, with `thickness=<preset>` its own thickness, the config's default when left out; an unknown preset or one thicker than the wall is a 400), `door` (sets a door to `ordinary`, `always-open`, or `locked-closed`), `test-base` (a scripted base, the same on every call: built foundations with walled rooms and a door each, then colonists who wander through them, for the `town` perf view; every cell is checked first and one refusal, from the ground or from a foundation already standing there, is a 400 that lists the cells and builds nothing; it takes a fresh launch for each use; [testing README](../../testing/README.md#write-verbs--get-apidevverbparams)), `ground` (what the nav mesh holds at each point, including `buildable` and `buildableNow`), `craft`, `tunable`, `flora`, `storage`, `visibility`, `reveal`, `wall-view` (`view=short` or `view=full` shows walls short or at full height, as the gameplay bar's wall view button does; any other `view` is a 400), `view-config` (reads `view.xml`, then `construction/rendering.xml`, then the pattern blocks of `construction/materials.xml` again and runs each, whole or not at all), `episode` (starts a named low-mood behavior as a colonist's episode whatever its requirements and his cooldown, for testing; a 400 when none is loaded; [testing README](../../testing/README.md#write-verbs--get-apidevverbparams)) | before input, at the start of the next frame |
| Controls (`/api/control?action=`) | `camera`, `gpuhold`, `unmadeground` | before input, at the start of the next frame |
| State views (`/api/state?what=`) | `work-priorities` (the player's work table: what is set in each column, and what every row comes to), `work-rows` (the colony's side of that table: each row's open work, hours done, who may do it, who is idle, and why it isn't moving, with what each colonist is on; [testing README](../../testing/README.md#readback--get-apistatewhatx)), `colonists` (each colonist's episode and his affinity for each low-mood behavior among the rest), `construction` (foundation corners, each foundation's `floorBearingDegrees`, and openings, each with its `thicknessPreset` and `thicknessMeters`, included), `doors` (every door's place and setting, and whether it is open), `drawing` (the drawing tools' state, the door and window tools' `openingThickness` included, [testing README](../../testing/README.md#the-drawing-view)), `stations`, `storage`, `time` (the planet clock, the sun at the centre of the view, and `light.alpha`, the night shade's opacity as the last frame drew it), `landing`, `summary`, `visibility`, `tunables`, `gpuhold`, `uprights`, `rooms` (every closed room with its area, its fill, and the enclosed shade's alpha over it last frame, [testing README](../../testing/README.md#readback--get-apistatewhatx)), `walls` (the wall look and lift as the last frame drew them, so a read in the frame a press or `wall-view` lands in still names the old view and the next frame's names the new; the detail level the camera picks and the views resident at each level, how many graphs are waiting for theirs, `stepsBehind`, how many graphs draw the view of an earlier height step while a later one is built off the frame, a whole wall's height in steps, per graph its segments, chunks, regions, the level it drew at, its resident views, and each segment's height in steps, the chunks drawn last frame, and `viewBuilds`, `levelBuilds`, and `viewKeys`, which hold still while nothing changes), `floors` (the step's lift, and per floor group its foundations, chunks, the level it drew at, its joints, face edges, and seams at that level, and its resident views, with `viewBuilds` and `levelBuilds`, which hold still while nothing changes, and `groupings`, which holds still while no built foundation changes) | after render |

The ui tree and lint come from the top scene's ui and need no registration; `what=scene` is answered by the server itself.

Every world-sim `/api/dev/<verb>` answers 400 `{"error":"..."}` when it did not do what it was asked (`thought` and `mark` say in an ok answer that nothing came of it), and for a parameter it does not take, a missing required one, or a value of the wrong kind or out of its range. A verb declares its parameters where it is registered (`DevCommandHandler::registerWith`, with the kinds of `dev/DevParams.h`), and reading one it does not declare asserts. The [testing README](../../testing/README.md#write-verbs--get-apidevverbparams) has each verb.

A route runs on the main thread before the scene's update, so its changes are in that frame's update; a view runs after render, so it reads the state that frame drew. [Main Loop Timing](../main-loop-timing.md) has both points in the frame.

To tune the look of walls, floors, openings, or items while a game runs:

1. Edit the source under `assets/config` (`rendering/view.xml`, `construction/rendering.xml`, or a `<pattern>` block of `construction/materials.xml`).
2. `cmake --build build --config RelWithDebInfo --target world-sim` restages it beside the executable, compiling nothing.
3. `curl "http://127.0.0.1:<PORT>/api/dev/view-config"` runs it, or answers 400 naming each problem with the running look kept.

## Related Documentation

- [Observability](./INDEX.md): endpoints, streams, build configuration
- [Developer Client](./developer-client.md): the browser client and its Dev Tools tab
- [UI Inspection](./ui-inspection.md): ui tree, lint, screenshots, input
- [Logging System](../logging-system.md): what reaches the log stream
