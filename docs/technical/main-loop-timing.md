# Main loop timing

Status: Reference, checked against the code on 2026-11-11
Created: 2026-11-11

What runs in one world-sim frame, in what order, how often each periodic job runs and on which clock, which frame a write becomes visible to its reader, and where the main thread waits. Use it before changing a rate, a priority, or the place a job runs.

The outer loop is salal's `app::App` (`libs/app/application/App.cpp` in the salal checkout pinned by the root CMakeLists.txt, fetched into `build/_deps/salal-src`). The game's part is `GameScene` (`apps/world-sim/scenes/game/GameScene.cpp`) and the ECS systems in `libs/sim/ecs/systems/`. File and function names are given rather than line numbers. Costs are quoted only where code or a doc records a measurement; nothing here has one per system.

Navigation is one persistent mesh, never rebuilt: each nav update gathers what movers want meshed and isn't as patches under per-tick count budgets, `endTick` hands them to the patch worker, and the next nav update, or the first nav query before it, joins the job. Route searches run on a route worker, one slice of fixed work a tick, alongside the rest of the frame; the patch job waits for the slice before it writes. Every mover anchors the chunks round it, each by its own range. [Nav mesh at variable resolution](./nav-mesh-variable-resolution.md) has the design.

## One frame

`main` (`apps/world-sim/Main.cpp`) creates the App with `frameCapHz = 120`, metrics on, and the dev server on port 8081 wherever it is compiled in (Debug and RelWithDebInfo), then calls `App::run`, which loops `tick()` (one frame, `App::runFrame`) and `pace()`.

| # | Step | Where | Runs |
|---|---|---|---|
| 1 | Frame delta: time since the last frame start, clamped to `[0, maxFrameDelta]` (0.25 s, `FrameConfig` in `AppConfig.h`); the first frame's delta is 0. The previous frame's metrics close here, so its time includes its pacing | `App::beginFrame` | every frame |
| 2 | Platform events into the input queue; resize | `App::pollEvents` | every frame |
| 3 | Dev server, pre-frame: every parked control (`exit`, `pause`, `resume`, `step`, `vsync`, `scene`, `reload`, `capture`, and the game's `camera`, `gpuhold` and `unmadeground`) and every `/api/dev/<verb>` route runs here on the main thread, then injected input is taken unless the App is paused. An `exit` ends the frame here | `App::devServerPreFrame`, `DevServer::servePreFrame` | every frame; work only when something is parked |
| 3a | The frame's input state taken from the accumulator | `App::readFrameInput` | every frame |
| 4 | Input routed: each event goes to the debug layers first; one they don't take goes, unless the App is paused, to the top scene's ui, then to `GameScene::handleEvent` | `App::dispatchEvents` | every frame |
| 5 | Scene switches applied (not while paused) | `App::applySceneChanges` | every frame |
| 6 | Fixed ticks at `fixedStep` (1/60 s), at most 8 a frame. `GameScene` has no `fixedUpdate`, so in worldsim these only move the accumulator | `App::runFixedTicks` | every frame, no effect |
| 7 | The top scene's `update(FrameContext{dt})`, then its ui's update, then debug layers. Skipped while the App is paused | `App::updateScenes` | every frame unless the App is paused |
| 7a | The drawing tool's or placement tool's preview follows the pointer when the pointer is over the world | `GameScene::update` | every frame a tool is active |
| 7b | Move-marker fade, held camera keys, a parked dev `camera` command, camera move, scroll zoom | `GameScene::update` | every frame |
| 7c | Camera update | `WorldCamera::update` | every frame |
| 7d | The ground round the camera (`WorldGround::update`): take the chunks whose job finished, and move the camera's View hold over what the window can show and what a pan reaches next. A chunk that can't show is passed over and asked about again. Movers' holds move with them through `setPosition` (`ecs::ChunkHolds`), not here; a chunk loads on its first hold of any kind and unloads on its last, its job cancelled if it hasn't started. A View hold's job is queued as a view job, any other as a hold job (see the chunk jobs row under threads). The camera's chunks are drawn, never meshed | `world::globe::GroundKeeper`, `ChunkLoader` | every frame |
| 7f | Placement update (`AsyncChunkProcessor::update`), from the ground keeper's changes since the last frame (`GroundKeeper::subscribe`), in order: a chunk that unloaded has its placement cancelled and its placement data dropped, and a chunk whose ground came ready has a job queued; then finished placement jobs are integrated (`PlacementExecutor::storeChunkResult`) and their chunks marked placed | `GameScene::processNewChunks`, `AsyncChunkProcessor` | every frame; work only for chunks that changed |
| 7g | One update of the game, in the order `GameTicks` has it for the scene and for a game with no window alike: herds for the chunks placed since the last one (none for now, as no creature has a `<herd>` row); the control, release, and walk orders held in a pause (`HeldOrders::give`); the order recorder's look at what the player has done (with `--record-orders`); `ecs::World::update(dt)`, which is every system's `update` in priority order (below), the deferred-edit drains among them, and 7h; the landing's ground let go of, the first time; built floors that touch made one (`DrawingSystem::mergeTouchingFloors`); the recorder's second look; a walk order whose way was lost sent on (`MoveOrder::follow`); and the mover record of 7i | `GameTicks::frame` (`apps/world-sim/scenes/game/world/GameTicks.h`), `World::update` (`libs/sim/ecs/World.h`) | every frame but at game pause, when only the recorder looks |
| 7h | Every system's `endTick`, in the same order: `NavigationSystem`'s hands the patches it gathered this tick to the patch worker, which waits for this tick's route slice before it writes; no other system has one | `World::update` | every frame but at game pause; nav work only when something was gathered |
| 7i | Where the update left every mover (place, heading, speed, side, pose, and load) is recorded, then the frame's records are made of every entity: movers as the record shows them, a packaged thing one of them is shown carrying in his arms alone, the rest as the world has them. A game paused adds no time to the record, so clips and eased turns stand still. The layouts nothing asked for last frame go first (`AssetRegistry::releaseUnaskedLayouts`), and each installed parts item asks for its own, computed on this thread the first time | `DrawnMovers::record`, `DynamicEntityRenderSystem::collect`, from `GameScene::recordMovers` (which `GameTicks` calls, and the scene itself at game pause) and `GameScene::collectEntities` | every frame |
| 7j | A selected thing that is gone clears the selection, and a crate installed or packed up is selected as what it is now (`liveSelection`); the selected room goes to the room overlay | `GameScene::update` | every frame |
| 7k | `GameUI::update` (see the periodic table) | `GameUI::update` | every frame |
| 7l | Drawing status to the config strip; `m_lastUpdateMs` covers 7c to here | `GameScene::update` | every frame |
| 8 | UI layout, cursor | `SceneStack::layoutUi`, `App::showCursor` | every frame, paused or not |
| 9 | Render: `Primitives::beginFrame`, clear, the scene stack, debug layers, `endFrame` | `App::render`, `GameScene::render` | every frame, paused or not |
| 9a | The ground, a chunk at a time from its picture (`ChunkPicture`). Pictures that changed are uploaded first, those of neighbours in one frame | `WorldGround::draw`, `GlobeGroundRenderer` | every frame |
| 9b | Committed construction, flush | `DrawingSystem::renderCommitted` | every frame |
| 9c | Entities, over the placed chunks in view that the ground pass drew (`WorldGround::drawn`) only: from the chunk changes (`worldview::ViewBakes`), a bake job queued for each placed chunk the View hold has once it is in view, or placed again, and what a chunk's drawing holds (baked meshes, groundcover lists, depth-sort statics) dropped when it leaves the trail; finished bakes uploaded under `kUploadBudgetBytesPerFrame` (2 MiB, `BakedChunkRenderer.h`), a synchronous re-bake on the main thread of each 64 m sub-region a short static was removed from or marked since its bake (`PlacementExecutor::staticEdits`, which a mark on a short static moves too; a felled or marked tree is not baked and re-bakes nothing), groundcover (at every zoom its lists first lose the tufts the removal log names, `PlacementExecutor::readRemovals`, each list that lost any swept once), then the depth-sorted upright stream, which tells the `LevelBuilder`s which template levels and item views it wants. On this thread in the stream walk: a parts item view at the reference level, built and uploaded the first frame its (def, turn) is wanted; on the renderer's first frame, every view that frame draws, built on a task pool while the frame waits (`prepareFirstViews`); the selected parts item's silhouette, unioned from its lifted footprints in about a millisecond the first time the outline asks for it (`AssetRegistry::itemSilhouette`, no view built), and its strip layout, computed the first time it is asked for. A click on the input path asks for the same two for every parts item within the selection radius (the hit test and `frontAnchorAt`), and builds each (def, turn)'s strip regions (`assets::stripRegions`) to rank overlapping items. The same click reads the silhouette (`AssetRegistry::getSilhouette`) of every other entity within the selection radius: a selectable procedural template's is built in the background from the game scene's first frame (`prewarmSilhouettes`), and one not landed yet is built here, and any other is built on this thread the first time, under 20 ms | `EntityRenderer::render` | every frame |
| 9d | Drawing preview, then the terrain-polygon, room, nav, and vision overlays (each draws nothing unless toggled) | `GameScene::render` | every frame |
| 9e | Selection indicator, move marker, placement ghost, flush | `GameScene::render` | every frame |
| 9f | GPU hold (perf captures only); metrics: tile ms, entity ms, `m_lastUpdateMs`, counts, this frame's ECS per-system timings, GPU times | `GameScene::render` | every frame |
| 10 | Dev server, post-render: publish the frame's metrics, take parked screenshots, answer parked `/api/state` views and `/api/ui/tree` and `/api/ui/lint` | `App::devServerPostRender`, `DevServer::servePostRender` | every frame; work only when something is parked |
| 11 | Present: buffer swap, which waits for the display while vsync is on (on by default, `Platform.h`; the `video.vsync` setting overrides it) | `App::present` | every frame |
| 12 | A resume asked for inside the frame takes effect; debug layers added in the frame join | `App::finishFrame` | every frame |
| 13 | Pace to the 120 Hz cap: sleep to 2 ms before the deadline, then yield-spin; sleep 10 ms while minimized | `App::pace` | every frame |

### ECS systems in execution order

`World::update` sorts the systems by `priority()` alone (on the first update after a registration) and, with `ECS_ENABLE_SYSTEM_TIMING` (on by default), times each `update`. `NavigationSystem` is registered after `RoomDetectionSystem` and still runs eighth. Systems of one priority run in the order `GameSimulation::registerSystems` registers them: `PostureSystem` and `ThoughtSourceSystem` are both 360, and posture goes first.

| Order | Priority | System | What it does each frame |
|---|---|---|---|
| 1 | 10 | `TimeSystem` | Advances the game clock by `dt * speed * kClockRate` game seconds; no system runs at game pause |
| 2 | 11 | `ThoughtSystem` | Ends every held thought whose timed mood effect has run out on the game clock; nothing else unless a source creates or ends one |
| 3 | 12 | `MoodSystem` | Each colonist's target mood from needs and held thoughts, its mood cause, and its mood eased toward the target by the game time since it last ran; a colonist without a mood (spawning gives one through `MoodSystem::startMood`) starts at the target |
| 4 | 44 | `DoorSystem` | Each built door open or closed ([Doors](./doors.md)), on where bodies stood at the end of the frame before: one `SpaceGrid` query a body, and the next door on the list of each mover walking a route, which is made when the route lands. |
| 5 | 45 | `VisionSystem` | Every 5th frame: rebuilds the wall occluders if stale, then every observer's sight pass writes memory. Sight shapes that only a door's opening or shutting asks for are rebuilt 2 a frame, in the frames between as well. A mover's sighting is stamped with `simulationSeconds`, so a world with vision needs a `TimeSystem` (development builds abort without one) |
| 6 | 46 | `PlayerVisibilitySystem` | Every colonist's sight shape from vision's last pass into the seen record: an outdoor colonist's open leg follows him and ends on a turn, a jump, going indoors, or his removal; each new visibility polygon is queued with his walk since the last, and one where he rests; then up to `kSeenRingsPerTick` queued shapes are tested, stopping at the first that adds ground, and one waiting piece is registered, or else one sweep polygon is built (player-visibility.md 3.3) |
| 7 | 50 | `NeedsDecaySystem` | Decays every need by game minutes |
| 8 | 51 | `NavigationSystem` | Joins the patch job `endTick` launched last frame (waiting for it if it is still running, unless a query already joined it) and publishes it; hands every patch report since the last route slice to the route queue, admits (finished answers become takeable, new requests join), drops answers untaken for `kUntakenAnswerTicks`, decides whether limits that are not urgent are held, and starts this tick's slice on the route worker; marks stale the routes whose movers strayed more than `kOffRouteMm` (2 m) off their leg; steps movers standing in a placed obstacle forward along their route or out to clear ground; then gathers the next patches: a mesh limit for each mover that is new, has walked `NavFeed::kRetakeStepMeters` (4 m), or changed range, walls and doors when the construction version moved, water re-derived for changed terrain, removed placed obstacles (up to `NavFeedBudget::removals`, 128), urgent limits whole outside every budget, then the rest first in, first out (`NavFeedBudget`: 1 limit and 32 placed obstacles), each limit's placed obstacles and its chunks' water ahead of or with its ground |
| 9 | 55 | `StorageGoalSystem` | Every 60th frame: storage goals |
| 10 | 56 | `CraftingGoalSystem` | Every 60th frame: crafting goals; the frame after a craft ends, that station's alone |
| 11 | 57 | `BuildGoalSystem` | Place goals for packaged items |
| 12 | 58 | `ConstructionSystem` | Every 30th frame: blueprint lifecycle and its goals |
| 13 | 59 | `RoomDetectionSystem` | Rebuilds rooms when the construction version moved |
| 14 | 60 | `AIDecisionSystem` | Route upkeep for every colonist, then a decision for each colonist whose trigger fires (see Triggers) |
| 15 | 100 | `MovementSystem` | Steers along routes at the mover's speed times the speed scale of the ground under him (`groundSpeedScale`: a built floor's modifier from `ConstructionWorld::floorSpeedModifierAt`, else the terrain's from the ground's own answers: wading inside the waterline, the drawn surface's elsewhere); sets Arrived at the last waypoint |
| 16 | 200 | `PhysicsSystem` | Integrates velocity by game-scaled dt |
| 17 | 250 | `CollisionSystem` | Pushes agents apart, two relaxation passes |
| 18 | 260 | `WallCollisionSystem` | Pushes agents out of built walls |
| 19 | 270 | `PlacedObstacleCollisionSystem` | Pushes agents out of placed obstacles' colliders, rect or polygon |
| 20 | 350 | `ActionSystem` | Arrival within 0.4 m, then starts, advances, and completes actions; queues removals and drops |
| 21 | 360, shared with `PostureSystem` | `ThoughtSourceSystem` | Turns what happened into thoughts by the thought types' `<source>` elements: the actions started and finished and the discoveries heard since its last update, then each colonist's need levels against the last look (a thought only for a level that changed), then the idle rolls that are due |
| 22 | 800 | `DeferredEditsSystem` (`apps/world-sim/scenes/game/world/`) | Drains deferred entity removals (`destroyWorldEntity`), then deferred spawns (packaged furniture, loose piles through `PlacementSystem::dropPiles`); work only when queued |

The drains run inside the tick, after `ActionSystem` (the last system that queues), and the render collect follows the tick (7i), so the render data shows a removal or a drop the same frame. They run there rather than after `World::update` because a drop's ground probe is a nav query: after the last `update`, `endTick` has launched the next patch job and the probe would wait for it.

Inside `AIDecisionSystem::update`, in order: add raw `deltaTime` to `m_elapsedTime`; read the ladder's decision rungs (`PriorityConfig::decisionRungs`); invalidate the per-update caches (remaining need, storage container rooms, the stations' craft readings, the builder stands), take `ActionSystem`'s loose pile index, and mark the claim index unbuilt; let go of the jobs held for colonists who are gone; drop the chain refusals that have run out; forget the query evaluator's records of goals that are gone; true up every suspended record and set down cargo whose claims ended; bring every mover's route verdicts up to date (`keepRouteVerdicts`); read `simulationSeconds` if low-mood episodes roll. Then, per colonist: off-mesh recovery (on meshed ground but off the nav mesh's walkable faces: snap to the nearest pathable point and clear the task); take the answer to a route ticket that is out (`takeRouteAnswer`; a ticket whose task stopped Moving is cancelled); ask for a route for a Moving task with no route and none out (a chain leg, or a colonist the snap held, once it lets go or the generation moves); ask again, walking on meanwhile, when `Memory::beliefVersion` or `NavigationSystem::generation()` differs from the walked route's stamp; ask again for a route parked in `AwaitingMesh` when the nav generation moved; count the ticks a route has been out (`Task::routeWaitTicks`); skip a player-controlled colonist (its timer is reset each frame); the `shouldReEvaluate` gate; build the claim index if nobody has read it yet this update; bring his own route verdicts up to date again, for an answer taken above; build the decision trace; decide whether to switch; switch. After the loop, development builds check the claim index, only if it was built by then.

## Periodic work

Clocks: **F** frame count; **R** real seconds (the frame delta, unscaled); **G** game seconds (`dt * gameTimeScale()`, zero at game pause); **W** wall time on a worker thread. Game pause is `TimeSystem` at `Paused` (Space, the pause menu, the dev `time` verb). App pause is the dev server's `pause` control, which stops scene updates altogether.

At game pause `GameTicks` doesn't call `World::update`, so no system runs and nothing counted in updates advances. The camera, plant placing, the mover record, the render collect, selection, and the panels go on. Herds, the held orders, `mergeTouchingFloors`, the landing hold's release, and the walk order's follow-up wait for time to run.

| Work | Where | Rate | Constant (value) | Clock | At game pause |
|---|---|---|---|---|---|
| Game clock | `TimeSystem::update` | every frame | `kSpeedMultipliers` {0, 1, 3, 10}, `kClockRate` 60 game seconds per real second at 1x (`TimeSystem.h`) | G | stops |
| Idle thought rolls | `ThoughtSourceSystem::update` | one roll per idle source per colonist when its time comes, however long the jump since the last; taken only when no thought arrived on the colonist within the interval | the source's `everyMinutes` (assets/config/thoughts) | G | stops |
| Thought expiry | `ThoughtSystem::update` | every frame; ends each held thought whose timed mood effect has run out, in expiry order, stamped at its expiry time, so a jump ends several in the order they ran out | per thought, `MoodEffect::durationGameHours`, restarted by a repeat (`Thoughts.h`) | G | stops |
| Mood easing | `MoodSystem::update` | every frame; mood moves toward its target by the game time since the colonist's last update, never past it | `pointsPerGameHour` 5 (`assets/world/creatures/Human/mood.xml`) | G | stops |
| Doors | `DoorSystem::update` | every frame; a door closes `holdOpenSeconds` after it was last needed and once a vision pass since is over, which takes everybody who was to see it open having looked ([doors.md](./doors.md)) | `holdOpenSeconds` 1.0, `openAheadMeters` 0.5 (`constraints.xml`) | G, over `kClockRate`: seconds at the speed people walk by | stops |
| Vision | `VisionSystem::update` | every 5th frame, every observer in that frame; the counter starts at 5, so frames 1, 6, 11, ... Sight shapes only a door asks for: 2 every frame until none wait, past the next pass if need be | `m_updateInterval` 5, `kDoorLooksPerFrame` 2 (`VisionSystem.h`) | F | stops |
| Needs decay | `NeedsDecaySystem::update` | every frame | per-need `decayRate`, 0.01 to 0.12 % per game minute (each need's `<drains>`, table below) | G | stops |
| Nav join and gather | `NavigationSystem::update` | every frame; gathers only the mesh limits movers have taken and what isn't meshed, under per-tick counts (never a time budget), so a backlog drains over several frames; a mover's urgent limit goes in outside every budget; nothing is ever taken out but what leaves the world | `NavFeedBudget`: grounds 1, obstacles 32, removals 128 (`NavFeed.h`) | F | stops |
| Nav patch job | launched by `NavigationSystem::endTick`, joined by the next `update` or query | every frame something was gathered; one job on the patch worker: it waits for the tick's route slice, applies the patches in order (labels kept per patch), then the door edits, then one width refresh | none; the budgets above are set for about 2 ms | W | none is launched; one in flight finishes |
| Route slice | started by `NavigationSystem::update` on the route worker, after the join and the admit | every frame some route search is running; up to `kRouteWorkPerSlice`, 18000 expansions' worth of work (the wall gate's reads and lookups, and following corridors and comparing them, cost fractions of an expansion, by the rates over `kWorkPerExpansion` in `PathQuery.h`), shared by every running search, at most `kRouteQuantum` 2000 a turn (`RouteQueue.h`); a search has no limit of its own and carries on next slice | the counts come from 8 ms of route worker a tick at an estimated 0.45 us an expansion, not yet measured, the wall gate's asks and the work of following and comparing corridors counted in expansions' terms by what each does | W | none is started |
| Route request | `NavigationSystem::requestRoute`, on the main thread: copies the belief, locates both ends, compares labels; returns a ticket | per AI route request (route upkeep, a decision) | answered at once with no search when an end is off the mesh (`AwaitingMesh` when it lies in a limit on its way in) or no goal shares the start's label; otherwise queued | edge, per request | none is made |
| Hold on limits | `NavigationSystem::update`, before the gather | while some search is inside its window: the window opens the first update the search is still running after a slice it had a turn in, and lasts its whole life once | `RouteQueue::kMostHeldTicks` 240 updates; only limits that are not urgent wait; a mover's first limit, urgent limits, the landing, removals, walls, doors and water never | F | stops |
| Untaken answers | `NavigationSystem::update` | every frame | `kUntakenAnswerTicks` 600: an answer not taken that long after it became takeable is dropped with its request | F | stops |
| Storage goals | `StorageGoalSystem::update` | every 60th frame | `updateFrameInterval` 60 (`StorageGoalSystem.h`) | F | stops |
| Crafting goals | `CraftingGoalSystem::update` | every 60th frame, the same frame as storage; one station's the frame after a craft there ends (`craftEnded`) | `updateFrameInterval` 60 (`CraftingGoalSystem.h`) | F | stops |
| Place goals | `BuildGoalSystem::update` | every frame, so a spot given or taken back is in the goals before the AI decides | none | F | stops |
| Construction | `ConstructionSystem::update` | every 30th frame | `kUpdateFrameInterval` 30 (`ConstructionSystem.h`) | F | stops |
| Room detection | `RoomDetectionSystem::update` | polls every frame, works when `ConstructionWorld::version()` moved | none | F | stops |
| AI decision | `AIDecisionSystem::shouldReEvaluate` | per colonist, on an event (see Triggers); while he acts or strolls every 0.5 s of play, else every 0.5 s of real time | `kLookPlaySeconds` 0.5, `kReEvalInterval` 0.5 (`AIDecisionSystem.h`) | G for the look, over `kClockRate`; R for the interval | stops: nobody decides |
| AI route upkeep | `AIDecisionSystem::update`, before the gate | every frame per colonist; takes the answer of a ticket out; asks for a route only on a version change, an awaited-ground epoch move under `AwaitingMesh` (at most once per `kReEvalInterval`), a chain leg with no route, or the snap letting go | none | F | stops |
| Finding a way / Re-routing label | `Task::routeWaitTicks` | counts up once per AI update while a route is out; standing he shows "Finding a way", walking his old route "Re-routing", from 10 updates on | `Task::kFindingWayTicks`, 1/6 s in updates (10) | F | stops |
| Route verdicts | `AIDecisionSystem::keepRouteVerdicts` | every frame per mover, before anyone decides, and once more for each who decides: two compares, and a pass over his verdicts (at most 256) for creatures that moved | `kVerdictMinTicks`, 5 s in updates (300) | F | stops |
| Claim index rebuild | `AIDecisionSystem::ensureClaimIndex` | at the first read after each AI update begins, a decider's or, when nobody decides, the chain runner's; none in a frame nobody reads it | none | F | stops |
| Movement | `MovementSystem::update` | every frame | arrival 0.1 m, speed 2 m/s (`Movement.h`) times the ground's speed scale (a built floor's `speedModifier`, else the terrain's: 0.50 wading to 1.05 on Rock) | G | stops |
| Physics | `PhysicsSystem::update` | every frame | none | G | stops |
| Agent collision | `CollisionSystem::update` | every frame, two passes | `kMaxAgentRadius` 0.5 m | F (a positional push per frame, no dt) | stops |
| Wall and placed-obstacle collision | `WallCollisionSystem`, `PlacedObstacleCollisionSystem` | every frame | none | F | stops |
| Actions | `ActionSystem::update` | every frame | `kActionReachMeters` 0.4 m (`ActionSystem.cpp`) | G for progress, F for the arrival check | stop |
| Removal and spawn drains | `DeferredEditsSystem::update` at 800 | every frame, work when queued | none | F | stops |
| Mover record | `DrawnMovers::record` | every frame, after the ECS update | the last 12 records of each mover | G | replaces the newest record; one moved more than 0.25 m by hand loses his older ones |
| Render data collect | `DynamicEntityRenderSystem::collect` | every frame, after the mover record | none | F; clips and eased turns G | runs; clips and turns stand still |
| Chunk generation | `world::globe::ChunkLoader` queues a job | per chunk entering the camera's ground or a holder's range | the camera's: what the window can show, and what a pan reaches in 2 s (`ChunkLoader.h`); a mover's: takes within the larger of 128 m and R, keeps within the larger of 256 m and 2R | W | runs |
| Placement | `AsyncChunkProcessor::update` queues a job | per generated chunk not yet placed | none | W | runs |
| Entity bake | `ViewBakes::update` queues a job | per placed chunk entering the view, or placed again in it; a bake that throws is tried again 30 then 60 frames later, given up after the third | none | W | runs |
| Ground pictures | `GroundPictures` queues a job | per chunk of the view whose ground, and its neighbours', is made, and again when any of that is made again | none | W | runs |
| Entity bake upload | `BakedChunkRenderer::processPendingUploads` | every frame | `kUploadBudgetBytesPerFrame` 2 MiB | F | runs |
| Template levels, item views, and wall level views | `LevelBuilder` (one each) | when the view wants a level or view it lacks; uploads capped at `kUploadVertexBudget` (131072 vertices, `RenderBudgets.h`) a frame, one budget across the three | none | W | runs |
| Colonist list, time, top bar, minimap, info panel, open dialogs | `GameUI::update` | every frame | none | F | runs |
| Resources panel | `ResourcesModel::refresh` | every 0.5 s | `kRefreshInterval` 0.5 (`ResourcesModel.h`) | R | runs |
| Global task list | `GlobalTaskListModel::refresh` | every 0.2 s | `kRefreshInterval` 0.2 (`GlobalTaskListModel.h`) | R | runs |
| Selected colonist's task list | `TaskListView::update` | when the colonist's `DecisionTrace::lastEvaluationTime` moved; the current action's line, with its progress, every frame | none | edge, on a decision; F for the action's line | runs |
| ECS timings | `World::update` | every frame; `/api/metrics` carries the last frame's only | `ECS_ENABLE_SYSTEM_TIMING` 1 | F | stops |
| Metrics | `App::beginFrame`, `GameScene::render`, published at step 10 | every frame; frame time averaged over the last 60 frames | none | F | runs |
| Metrics stream | `/stream/metrics` | 10 a second per connection, checked every 10 ms | `kStreamInterval` 100 ms, `kStreamPoll` 10 ms (salal `DevServerHost.cpp`) | W | runs |
| Log stream | `/stream/logs` | sends what was logged since the last send, 10 times a second, from a 1000-entry ring | same | W | runs |

## Triggers

### When a colonist decides

`AIDecisionSystem::shouldReEvaluate` is called once per colonist per AI update, after route upkeep, and not for a player-controlled colonist. While it returns false the colonist's `timeSinceEvaluation` grows by raw `deltaTime`; every path that evaluates resets it, and `ActionSystem` resets it when it clears a task. Another system asks for a decision at the AI's next update through `requestDecision(Task&)` (`AIDecisionSystem.h`), which sets it to the float maximum, condition 1: `ActionSystem` after a landed cut, after a pickup by a colonist already carrying goods from earlier legs of the gathering, and after a gathering's first pickup when it leaves him short of what is wanted with room for more. A colonist awaiting a route stands with his movement off and his task Moving, so no condition fires for him every frame: a route answer adds no decision, and a "no known way" answer sets `CantFindWayTo`, which is condition 5. [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides) gives the player-facing version.

None of it holds for a colonist carrying one owned thing to a storage container he has no way to, or no room to stand at, unless an action runs: the haul finds it another storage container or ends, and he decides after that.

Conditions, in order:

| # | Condition | Kind | Every frame while |
|---|---|---|---|
| 1 | a decision asked for (`requestDecision`) | edge | never: the decision resets the timer |
| 2 | a need critical now that wasn't at the last decision (`Task::criticalNeedsAtDecision`, one bit per need), unless the task serves a need that is itself critical; then the same for one urgent now (`Task::urgentNeedsAtDecision`), unless the task serves an urgent one | edge | never: the decision records both masks, so a need that stays critical or urgent waits for the interval. A need that recovers leaves them at once, and asks again when it next turns, whether or not he decided in between |
| 3 | no active task; at the interval only, when a start was refused or he holds with no option (`Task::decideAtInterval`) | level | the colonist has no task, normally one frame: the decision gives it one |
| 4 | task Arrived with no action running, unless an episode waits there for somebody to see its next burst; or with an action he has not decided in yet (`Action::decidedDuring`) | level; edge for the action | he stands Arrived and no action begins. The action's first decision is what puts an order under way. An action's end is no trigger of its own: he decides then when it ended the chain (3), when the chain's next step acts (4), and when it lifted goods (1); when the next step is a walk he sets off, and the interval runs |
| 4a | while he acts or strolls: something newly takes his work from him (`workLosses`: he left the colony, his work was switched off, its goal or root goal is gone, he was bumped, his order, episode, or clothes step no longer stands, his item has nowhere to stand, his placement was withdrawn) | edge | never: the decision may refuse to stop him, so each loss asks once (`Task::lossesAtDecision`) until it has passed and come again |
| 4b | while he acts or strolls: the player forbade or allowed him a row (`WorkPriorities`), compared only when the table was written | edge | never |
| 4c | while he acts or strolls: 0.5 s of play since he last decided (`Task::playSinceDecision`, `kLookPlaySeconds`) | timer | never; at 10x every few frames |
| 5 | `NavState::CantFindWayTo` and not `Task::routeFailureDecided` | edge | never: the decision that follows sets `routeFailureDecided` when the task it leaves is still a failed route, so a pick that fails again waits for the interval |
| 6 | `timeSinceEvaluation >= kReEvalInterval` | timer | never |
| 7 | what the task works on, takes from, or brings to has nowhere to stand (`servesNowhereToStand`) | level | never: the decision drops the task |

A wander (an idle row's chain walking to a place its query drew) that is Moving with its movement target active strolls: 4a to 4c hold for it in place of the timer, 6. One with movement off (awaiting its route or ground still to be meshed) waits for the timer. A wild animal has none of 4a to 4c: it decides as its action starts, and at its end by the same rule as a colonist (4).

So a colonist decides every frame with no task (one frame; the no-option hold and a refused start wait for the timer), and every 0.5 s of play for the length of an action or a stroll. The checks of 4a and 4b run every frame and are lookups. What stops work without a decision is the runner's: a blueprint that is gone, finished, or being taken down, and a builder's spot that is no longer his, end the action in the frame it happens. Everything else runs on the 0.5 s timer: walking to work, a critical need with nothing reachable to serve it, a route that keeps failing, the no-option hold.

These end or change what he acts at too, and wait for the look, up to 0.5 s of play:

- an episode's end hours, its end conditions, and that it did not begin in time;
- the job he dresses for losing its mark;
- a clothes step whose garment can't be had any more;
- an order that can no longer be done;
- goods nobody wants any more;
- a builder waiting at a finished wall;
- an ordinary need crossing its seek level.

What a decision can change while an action runs: only an interruption. `isSameTask` normally keeps the task; a non-interruptable action (its entry's `interruptable="false"`, as eating, drinking, relieving, and the carrying actions are) refuses any challenger, a lower rung is refused, and a higher rung, or a same-rung winner that beat the hysteresis margin, switches. Craft, Build, Deconstruct, and Harvest are interruptable; a cut yields only to a rung above both its own and `own_unfinished_work`, and never to the need it is made for; a running Craft, and the work of an order once under way, rank on `own_unfinished_work` at this gate, so no other work order takes him off it and an urgent need does, and an urgent need waits for a sleeper to wake. A human who left the colony, and a task whose target a higher rung took (`Task::bumpedBy`), switch whatever the action. A switch leaves the action incomplete.

The decision's readers: the `DecisionTrace` component, read the same frame by `TaskListView` (after the ECS), which rebuilds the selected colonist's panel whenever `lastEvaluationTime` moved, so it rebuilds twice a second of play while that colonist acts, and between decisions rewrites only the current action's line; the claim index, read later in the update by other deciders and by the chain runner in `ActionSystem` at 350, which builds it when nobody decided (a take sizing its goods' claims, `doStepDone`; a `go` target taken mid-walk, `goTargetTaken`; the queries the runner asks); the task and movement target, read the same frame by Movement and `ActionSystem`. The dev `colonists` view reads the task, not the trace. The only UI that reads the claim index is the work table, through `ObtainableTools`.

### Other triggers

| Place | Kind | Fires | Can it fire every frame indefinitely? |
|---|---|---|---|
| AI replan on discovery | edge on version | valid route, Moving, no ticket out, and the belief version or nav generation differs from the route's stamp | no: one request, and the route it answers with is stamped with both; the nav generation moves once per joined job in which ground arrived, water was re-derived, walls changed, a door was added or removed, or a placed obstacle landed over meshed ground |
| AI deferred-route retry | edge on awaited-ground epoch | Moving, `AwaitingMesh`, `awaitedGroundEpoch()` differs from `routeAskedGroundEpoch` and `kReEvalInterval` has passed since `routeAskedAt` | no: at most once per `kReEvalInterval` |
| AI route answer | level | Moving with a ticket out | yes while the ticket is out, by design: a lookup a frame; a ticket nav no longer holds (`routeTicketLive`) is asked again, an answer for a goal the task has left is dropped and asked again |
| AI chain-leg route | level | Moving, no valid route, no ticket out, and movement active or awaiting a route | no: a request returns a ticket at once |
| Route ticket answered | edge, per slice | a search found its goal or ran out of ground in a slice, and no patch before the next admit changed what it read | no: the answer is takeable once, from the update after its slice; a restart sends it back to search |
| Off-mesh recovery | level | on meshed ground and off the nav mesh's walkable faces | only if a collision push keeps moving the colonist off the mesh; the snap clears the wall band to stop the wall-trap loop |
| Vision | frame count | counter reaches 5 | runs every 5th update forever, but not at game pause |
| Goal polls | frame count | counter reaches 60 or 30 | the same |
| Room detection | edge on version | construction version moved | no |
| Nav gather | level, per queue | something should be meshed that isn't, or the reverse | yes while a backlog drains, by design, at most its budgets a frame; nothing once the meshes match |
| Stale route marks | edge, per join | a newly meshed placed obstacle crosses a route's rest; a mover more than 2 m off its leg | no: a marked route is asked for again once |
| Chunk load | level | a chunk in the camera's 5x5 or within an anchor's load range (the larger of 128 m and R) isn't loaded | no: the load is recorded at once |
| Chunk unload | level | outside the camera's radius 4, outside every anchor's keep range (the larger of 256 m and 2R), and not generating; it does nothing to the mesh | checked every frame by design |
| Placement launch | edge | the chunk manager reports a chunk's ground ready, or rebuilt | no: only chunks that changed are looked at |
| Placement store | edge | a future is ready | no |
| Drains | level on queue | removals or spawns queued | no |

## Hand-offs across systems and frames

| What | Writer | Reader | Seen |
|---|---|---|---|
| Need decay | `NeedsDecaySystem` at 50 | AI at 60 | the same frame, so a need crossing critical is decided on the frame it crosses |
| Held thoughts and their ended events | `ThoughtSystem` at 11; `ThoughtSourceSystem` at 360 and any other source's `create` or `end` during the frame | mood readers later in the frame (`heldMoodTotal`, `forEachHeldThought`, the ended observers) | the same frame: a timed effect that ran out is ended before any later system reads the held set; a thought created later in the frame is held from that call on |
| Mood (value, target, cause, contributions) | `MoodSystem` at 12, from the held thoughts as of 12 and the needs as `NeedsDecaySystem` left them last frame | the UI after the tick | the same frame; a thought created or a need changed after 12 reaches mood next frame, and a thought ended after 12 still counts until next frame |
| Vision memory | Vision at 45, every 5th frame | AI at 60 | the same frame on vision frames, else up to 4 frames old. After a door opens or shuts, by the sight from before it until the observer's turn: up to 25 frames for 50 of them. `ActionSystem`'s forgets at 350 next frame |
| Nav mesh | the patches gathered in frame N's nav update, applied by the job launched at frame N's `endTick` after frame N's route slice | AI at 60, every later query | frame N+1: its nav update at 51 joins the job, waiting for it if it is still running; a query before that (an earlier system, a dev route, the build tool) joins it instead and waits the same way, for the slice as well when a search is running. No query reads the mesh while it is patched |
| Nav generation | the join of a job in which ground arrived, water was re-derived, walls changed, or a door was added or removed; placed obstacles never move it | AI replan and deferred retry | the same frame (nav before AI) |
| Connectivity epoch | the label upkeep inside each patch, and a door added | the AI's verdict memo (`SourceReachMemo`) | the frame the job is joined |
| Goals | goal systems at 55 to 58 on their poll frames | AI at 60 | the same frame on poll frames; deposits and completions at 350 reach a goal at its system's next poll (30 or 60 frames), a craft's end its own station's at the next frame, a finished structure what waited on it (a foundation's walls, a wall's openings) and a site's last material its Build goal at the next frame; `GoalTaskRegistry::remainingNeed` reads destinations live |
| Claim index | AI, built at the first read after its update begins, a decider's or the chain runner's, appended by each acceptance, retired on switch and recovery | later deciders in the update; the chain runner in `ActionSystem` at 350 | always the same frame; `ActionSystem` files the claims it changes, but work put down for a sleep that ends early is back in it at the next build |
| Per-update AI caches (remaining need, storage container rooms, the stations' craft readings, the builder stands) | AI | AI | invalidated at the update's start, and per storage container when a colonist puts goods in it inside the update |
| Task and movement target | AI at 60 | Movement 100, Physics 200, `ActionSystem` 350 | the same frame: a target at the colonist's own position is Arrived at once and its action starts the same frame |
| Arrival | Movement (0.1 m from the last waypoint); `ActionSystem` (0.4 m from the target, after the collision pushes) | AI condition 4, `ActionSystem` | `ActionSystem` the same frame; AI the next frame |
| Route requests | AI at 60 (`NavigationSystem::requestRoute`, a ticket) | the route queue, at the next nav update's admit | searched from frame N+1's slice; a short search's answer is takeable at frame N+2's nav update and taken by the AI at 60 that frame; a long one takes as many slices as its work needs. Answered at once (an end off the mesh, or no goal sharing the start's label) is takeable the same frame |
| Route answers | `AIDecisionSystem::takeRouteAnswer`: Routed attaches the route (Traveling), `AwaitingMesh` parks the task in `AwaitingMesh` with the awaited-ground epoch stamped at the ask, `NoKnownWay` sets `CantFindWayTo` (or waits while the snap holds him) | Movement; the info panel (`GameUI::update`, after the ECS in the same `GameScene::update`); the AI | Movement and the panel the same frame; the AI's decision on `CantFindWayTo` the same frame or its next update |
| Placed-obstacle removals | `ecs::takeWorldSource` in `ActionSystem` removes the entity from the placement index at once and logs the removal (`PlacementExecutor::readRemovals`) | the nav gather | the next frame's nav update gathers it and its `endTick` launches it; queries see it the frame after |
| Removals and spawns | `ActionSystem` callbacks (350); the structure callbacks wired on `ActionSystem` and `ConstructionSystem` (58), the salvage drop among them; `enqueueResourceDrop`, wired on `ActionSystem`, `ConstructionSystem`, and `AIDecisionSystem` (60) | `DeferredEditsSystem` at 800 | the same frame, before the render collect; the AI sees a drop next frame, a colonist's memory only after a vision pass. Not everything is deferred: the dev `kill` route calls `ecs::destroyWorldEntity` directly at step 3 |
| Packaged target | the player's Place click on a crate, with the world's input before the ECS update (a crafted crate is set down at the drain with none) | `BuildGoalSystem` | the same frame |
| Regrowth clock | `takeWorldSource` stamps `simulationSeconds` at 350 | AI, which reads it once at its update's start | next frame |
| Chunk generation | a chunk job worker makes the ground | `GroundKeeper` takes the finished job's chunk into what it holds; only then can placement queue it | the frame the poll sees it, before the ECS |
| Placement results | chunk job worker | `AsyncChunkProcessor::update` before the ECS, after it cancels the unloaded chunks' placements; Vision, Nav, Construction, and the rect collider read the index the same frame | the poll's frame |
| Dev routes | step 3 | the ECS | the same frame's update; at game pause, the first one after it |
| Dev state views | step 10 | the HTTP client | after this frame's render |

## Clocks and units

| Clock | Source | At game pause | At 3x and 10x | At App pause |
|---|---|---|---|---|
| Frame delta | `App::beginFrame`, clamped to 0.25 s, first frame 0; `frame.dt` to `GameScene::update` and on through `GameTicks::frame` to `World::update` unchanged | runs; `World::update` isn't called | unchanged | `update` isn't called |
| Planet clock (day and time from `readClock`, the sun at a place from `sunAt`) | `TimeSystem::update`, `gameSeconds = dt * speed * kClockRate` | stops | 3x, 10x | stops |
| `simulationSeconds` | the same game seconds, summed (`TimeSystem::simulationSeconds`) | stops | 3x, 10x | stops |
| `gameTimeScale()` | `speed * kClockRate`; Actions, Needs, and everything else on game time multiply `dt` by it | 0 | 180, 600 | n/a |
| `speedScale()` | the player's speed alone; Movement, Physics, the walk animation, and vision's and player visibility's walk per pass multiply `dt` by it, so walking keeps its on-screen pace | 0 | 3, 10 | n/a |
| `walkingSeconds()` | `simulationSeconds / kClockRate`, the walking clock a forest ring's arrival is read against | stops | 3x, 10x | stops |
| AI `m_elapsedTime`, `timeSinceEvaluation` | raw dt | stops | unchanged | stops |
| UI model timers, move-marker fade, camera | raw dt | run; the marker of a walk still held doesn't fade | unchanged | stop |
| Frame counters | Vision 5, storage and crafting 60, construction 30, the Finding a way / Re-routing label 10 AI updates, route slices, the hold window 240 and untaken answers 600 nav updates | stop | unchanged | stop |
| Collision pushes | per frame | stop | unchanged | stop |
| Worker wall time | chunk generation, placement, the view's bakes, nav patch jobs, route slices, template levels | run | unchanged | run; a job in flight finishes |

A simulation second is a game second, and at 1x a game minute passes in one real second (`kClockRate` 60). Walking is the one exception the game makes to honest time: a colonist walks 2 m in a real second at 1x on ground of modifier 1, two metres in a game minute ([Game clock](../design/features/game-clock.md)). The day and the time are the planet's: `TimeSystem` reads them through the orbit library's `readClock` from the planet time since landing, which is `simulationSeconds`, so a day is the planet's solar day and the hours run past 24 on a longer one.

Frame rate is at most 120 (the cap), and with vsync on (the default) 60 on a 60 Hz display. A frame longer than 0.25 s advances everything as if it were 0.25 s.

What changes with frame rate: vision, the goal polls, construction, the Rerouting hold, collision pushes per second, and every per-frame AI state (decisions per second double from 60 to 120 fps). What changes with game speed: every R and F rate, measured in game time; G rates are fixed in game time.

A colonist's needs are constructed from the need levels (`NeedsComponent(const NeedLevels&)`): the decay rates and the thresholds are on each need's `<need>` entry in the behaviors the human includes (`assets/config/behaviors/`), and Temperature, set by a provider nothing answers, does not decay. Rates are % per game minute; a need is sought below its seek threshold and critical below its critical one. A need with a `<satisfiedBy>` row is met by its chain, and nothing else acts on a need; and the AI's `critical_need` rung reads each need's own critical threshold (`Need::isCritical`).

| Need | Decay | Seek | Critical |
|---|---|---|---|
| Hunger | 0.08 | 50 | 10 |
| Thirst | 0.12 | 50 | 10 |
| Energy | 0.073 | 30 | 10 |
| Bladder | 0.03 | 30 | 10 |
| Digestion | 0.02 | 30 | 10 |
| Hygiene | 0.015 | 40 | 15 |
| Recreation | 0.01 | 30 | 10 |
| Temperature | 0 | 40 | 15 |

Worked examples, at the default walking speed (2 m/s) on ground of modifier 1 (Dirt) and the fastest decay (thirst, 0.12 % per game minute):

| AI interval, 0.5 s real | 1x | 3x | 10x |
|---|---|---|---|
| game seconds | 30 | 90 | 300 |
| on the day clock | 30 s | 90 s | 5 min |
| metres walked | 1 | 3 | 10 |
| thirst lost | 0.06 % | 0.18 % | 0.6 % |

| Vision, every 5 frames | 60 fps | 120 fps |
|---|---|---|
| real interval | 83 ms, 12 passes a second | 42 ms, 24 a second |
| game seconds at 1x / 3x / 10x | 5 / 15 / 50 | 2.5 / 7.5 / 25 |
| metres walked between passes at 10x | 1.7 | 0.83 |

| Goal poll | real at 60 fps | real at 120 fps | game seconds at 1x / 3x / 10x, 60 fps | at 120 fps |
|---|---|---|---|---|
| storage, crafting (60 frames) | 1.0 s | 0.5 s | 60 / 180 / 600 | 30 / 90 / 300 |
| construction (30 frames) | 0.5 s | 0.25 s | 30 / 90 / 300 | 15 / 45 / 150 |

## Threads

| Thread or pool | Count | Owner | Does | When the main thread waits for it |
|---|---|---|---|---|
| Main | 1 | process | platform, input, dev-server jobs, scene update, ECS, UI, GL, present, pacing | n/a |
| Dev server listener | 1 | salal `DevServerHost` | cpp-httplib accept loop | never; joined at shutdown |
| Dev server handlers | cpp-httplib's default pool, `max(8, hardware_concurrency - 1)` | cpp-httplib | parse a request, park it for the main thread, wait for the answer (503 after `requestTimeout`, 10 s); the SSE streams | never; they wait for the main thread |
| Nav patch worker | 1 persistent thread | `NavigationSystem` | waits for the tick's route slice, applies the tick's patches (labels kept per patch), the door edits, then one width refresh | at the next nav update's join, or at the first nav query before it, when the job is still running; `finishPendingBuilds` waits for everything (tests, headless hosts) |
| Nav route worker | 1 persistent thread | `NavigationSystem` (`nav::RouteQueue`) | one route slice a tick: up to `kRouteWorkPerSlice` units of work over the running searches, reading the mesh const | through the patch job, which waits for the slice; with no job that tick, the next nav update waits for it |
| Chunk jobs | `ChunkJobs::defaultWorkerCount()`: hardware threads less two, at least one; `world::ChunkJobs`, the ground keeper's, shared by generation, placement, and the view's bakes | `GroundKeeper`, `GroundPictures`, `AsyncChunkProcessor`, `ViewBakes` | one queue: a chunk's ground, its picture, its placement, or the CPU mesh bake of a placed chunk in view. Ordered by how long a job has waited, a view job (the camera's chunks) starting `kViewHeadStart` (1 s) ahead of a hold job (an anchor's); a queued job that's cancelled never runs | not per frame; the processor's destructor waits for its running jobs |
| Template level builder | 1 `std::jthread` with its own `foundation::TaskPool` (`hardware_concurrency - 1`, at least 1); one builder, owned by `EntityRenderer`'s `InstancedEntityRenderer` | renderer | mesh levels for the zoom | not per frame |
| Ground tile bake | a `TaskPool` while baking | `GroundTileBank` | ground tiles | loading only |
| Asset load | 1 thread for the load (`AssetRegistry::beginLoadAsync`), and in it a `foundation::TaskPool` for `prewarmTreeVariants` | `AssetRegistry` | the definitions and every tree variant's mesh | loading only |
| Silhouette prewarm | 1 `std::jthread`, building one silhouette at a time: more threads slow the game in Debug through what they share with it (the debug heap's one lock, which the unions take on every allocation), and the level builds and nav jobs keep the cores; started by the game scene's first frame (`GameScene::requestSilhouettes`, `AssetRegistry::prewarmSilhouettes`) only when a silhouette is missing, and left running if a builder for the same registry generation still is; owned by `AssetRegistry` (`SilhouettePrewarm`) | `AssetRegistry` | the missing selection silhouettes: each template placed in the loaded world first, then every selectable procedural template, the mature class before the older and then the younger ones (each tree variant, each variant of a palm, pine or procedural bush); reads the definitions, view config and template meshes through the registry and files each in its silhouette cache as it lands, skipping one a click built meanwhile | never for the work: the scene asks and goes on, and a click builds any silhouette not landed yet itself. A stop (a token checked between templates) and join waits for at most the build in progress, one template (up to a few seconds for a tree in Debug), on the main thread when the game scene exits (to the menu) and at quit (`shutdownResources`, before the registry's static teardown), and on whatever thread calls a clear, a reload, `overrideGeneratorParams` or a definitions load |
| World saver | 1 `std::jthread`, started by the first landing on a generated planet (`WorldSaver::save`) and kept until exit; none in a `--no-settings` launch | `main` (`WorldSaver`, reached through `GameContext`) | writes each world landed on to the worlds folder, one at a time (1.4 GB at the largest), then deletes the oldest past 10; runs during the loading scene and on into play | at exit only, after the window has closed: the rest of the running write and every one queued |

During a pan, the chunk job workers, the two nav workers (patch and route), and the level builder's pool can all be runnable at once, more threads than cores; the chunk work itself is capped at its workers, however many chunks are queued.

## Hazards

Ranked by how likely a rate or order change breaks something.

1. All the AI's clocks but one run on real time. `m_elapsedTime` and `timeSinceEvaluation` advance by raw `deltaTime`, and only the look of a colonist who acts or strolls (`playSinceDecision`) counts play. The one score term that reads a clock, how long a pile has waited (`PriorityConfig::calculateWaitingBonus`), is in game hours of `TimeSystem::simulationSeconds`. Vision, the goal polls, construction, and the collision pushes are counted in updates, not game time. At 10x the 0.5 s interval of a walk is 5 game minutes and 10 m of walking. Decide which clock a rate belongs on before changing it.
2. A colonist who acts or strolls looks for better work every 0.5 s of play, so better work, or an ordinary need, waits up to that long. What takes his work from him is checked every frame and stops him in the frame it happens, however lately he looked. At 10x looks come ten times as often as at 1x, so what deciding costs grows with speed as well as colonists.
3. Same-frame order inside the ECS. NeedsDecay 50 before AI 60 (a critical crossing is seen the frame it happens); Nav 51 before AI (a landed mesh and its generation are seen before the AI plans); Doors 44 before Vision 45 (sight reads doors as they stand this frame); Vision 45 before AI (fresh memory on vision frames); Vision 45 before PlayerVisibility 46 (the seen record reads the sight shapes vision just built); goal systems 55 to 58 before AI; AI before Movement 100 (a new target moves the same frame); the collision systems 250 to 270 before `ActionSystem` 350 (arrival is judged after the push apart, so two colonists bound for one point can both arrive); `ActionSystem` 350 before `ThoughtSourceSystem` 360 (the actions heard and the needs an action changed become thoughts the same frame). `World::update` sorts by priority alone; a new system's priority must not fall between one of these writers and its reader.
4. The claim index is built by its first reader after each AI update begins, so it is as fresh in a frame where nobody decides as in any other ([Task Claims](./task-claims.md)). What runs before the AI, `MarkSystem` say, reads the last frame's. The development check runs only on frames where a decider built it.
5. Periodic work lands on the same frames. Vision looks for every observer in one frame, and spreads only the sight shapes a door asks for. Storage and crafting share frames, and construction coincides with them every 60th frame (all three counters start at 0); vision fires on frames 1 mod 5, so it never shares a frame with them. AI timers reset on the frame a colonist decides, so a landing party, and colonists that decide on one event, re-decide on the same frame every 0.5 s. Read frame-time spikes with `ecsSystems` in `/api/metrics` rather than the average.
6. Nav costs land on the main thread outside the workers. The gather (diffing, building the rings) runs in the nav update, and the join waits for the workers when a job outlasts the rest of the frame; a query from earlier in the frame (Vision at 45, a dev route at step 3) does that waiting instead. A mesh change (a wall, a felled placed obstacle, a mesh limit) reaches queries one frame after the update that gathered it, later when a budget holds it back, so routes plan on the old mesh for those frames. Route searches run on the route worker; on the main thread a request costs a belief copy, two locates and a label compare, and a decision's reach checks are label compares (`connected`).
7. One-frame and longer delays that change outcomes. A completed action leaves the colonist idle for the rest of its frame. Movement sets Arrived one frame and the AI sees it the next. A drop reaches memory only after a vision pass; the dev `kill` route skips the drain, so code that assumes every removal is deferred is wrong. A crafted package waits up to 30 frames for its place goal. A route answer comes two frames after its request at the soonest, and the colonist stands meanwhile unless he is replanning a route he walks. The Finding a way / Re-routing label waits 10 AI updates, 0.17 s at 60 fps and 0.08 s at 120.
8. Frame-rate dependence of physical behaviour. The collision systems push positions per frame with no dt, so separation is twice as fast in real time at 120 fps and ten times weaker relative to walking at 10x. `MovementSystem` caps fast-forward steps so a waypoint isn't skipped, but `ActionSystem`'s 0.4 m arrival is checked after the push from a step that can be 0.33 m (10x at 60 fps).

## What cannot be observed

What exists: `/api/metrics` with frame time over 60 frames, the main loop's section times, draw counts, and `ecsSystems` (per-system milliseconds of the last frame only, with `CollectEntities`, step 7i, after them); the `/api/state` views, `cost` (each system's time since a reset, step 7i's after them, and each colonist's share) and `decisions` (by cause, and those that changed anything) among them ([Getting the numbers](./simulation-threading.md#getting-the-numbers)); `[AI]` INFO per task switch; `[Action]` INFO per action start and completion; `[Nav]` DEBUG per route answer dropped untaken; chunk load DEBUG with its latency. `NavigationSystem::navQueryStats` counts patches and the ground, water and wall patches among them, and `NavigationSystem::routeStats` counts requests, answers, restarts, drops, slices with their work and time, and ticks held, but no view exposes either.

Nothing counts or times:

- how many colonists sit in each every-frame state;
- decision-trace builds and `TaskListView` rebuilds;
- claim index rebuilds, their size and time, frames with no decider and frames nobody read it (`claimIndexBuilds` counts the builds);
- path requests by outcome (routed, waiting, blocked) and A* time;
- nav gather time per frame and the main thread's wait at the join, outside the debug log;
- vision passes and observers per pass, separated from the frames it skips;
- goal polls and the goals they create or retire;
- chunk generation and placement tasks in flight;
- removals and spawns drained per frame;
- the entity upload backlog, sub-region re-bakes, and template levels pending (the `uprights` view has `levelRequestsPending`);
- dev route and state-view time on the main thread.

## Not verified

- Whether menu-scene thread pools (the globe view, the decorative planet, planet generation) and the asset load thread outlive their scenes.
- Whether the replan on a nav generation move can recur every frame for one mover; nothing found makes it, and nothing rules it out.

## Related documents

- [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides): when a colonist decides, for players and designers
- [Task Claims](./task-claims.md): the claim index and its freshness rule
- [Task Generation Architecture](./task-generation-architecture.md): goal systems and their polls
- [Nav mesh at variable resolution](./nav-mesh-variable-resolution.md): the patched mesh, its budgets, anchors, and routes by ticket
- [Pathfinding Architecture](./pathfinding-architecture.md): the path query
- [Vision Architecture](./vision-architecture.md): the vision pass
- [Observability](./observability/INDEX.md): the dev server, metrics, and logs
- [sim-cli](./sim-cli.md): a headless host for the same tick
