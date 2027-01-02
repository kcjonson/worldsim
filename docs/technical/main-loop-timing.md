# Main loop timing

Status: Reference, checked against the code on 2026-11-11
Created: 2026-11-11

What runs in one world-sim frame and in one update of the game, in what order, how often each periodic job runs and on which clock, which update a write becomes visible to its reader, and where the main thread waits. Use it before changing a rate, a priority, or the place a job runs.

The outer loop is salal's `app::App` (`libs/app/application/App.cpp` in the salal checkout pinned by the root CMakeLists.txt, fetched into `build/_deps/salal-src`). The game's part is `GameScene` (`apps/world-sim/scenes/game/GameScene.cpp`) and the ECS systems in `libs/sim/ecs/systems/`. File and function names are given rather than line numbers. Costs are quoted only where code or a doc records a measurement; nothing here has one per system.

Navigation is one persistent mesh, never rebuilt: each nav update gathers what movers want meshed and isn't as patches under per-tick count budgets, `endTick` hands them to the patch worker, and the next nav update, or the first nav query before it, joins the job. Route searches run on a route worker, one slice of fixed work a tick, alongside the rest of the frame; the patch job waits for the slice before it writes. Every mover anchors the chunks round it, each by its own range. [Nav mesh at variable resolution](./nav-mesh-variable-resolution.md) has the design.

## Updates and frames

The game moves in updates of a fixed length: each is 0.05 s of play (`ticks::kSeconds`, `libs/sim/ticks/Tick.h`), 20 to a second of play. `GameTicks::frame` (`apps/world-sim/scenes/game/world/GameTicks.h`) runs as many as the frame's real seconds times the player's speed have made due, and keeps the rest of a whole one for the next frame: one in every third frame at 1x and 60 frames a second, 200 a second at 10x, none at game pause. The speed decides only how many run; nothing inside an update knows it. So the same orders, each given before the same update, come to the same game at any speed and frame rate.

A frame's updates may take 12 ms of the main thread (`kMostUpdateMilliseconds`, `GameScene.cpp`). Once they have, the whole updates still due are dropped and the game slows down instead of the picture; a frame with any due runs at least one. `/api/state?what=time` has the speed reached over the last second (`timesNormalReached`).

What is drawn lies between updates. `PictureTime` (`libs/world-view/world/rendering/PictureTime.h`) keeps the picture 50 ms of real time behind the play that is due, so there are two records of each mover to draw between; at another speed that is another length of play, reached over 0.2 s, and the picture never goes back. What isn't a mover (a pile, a door, a wall) is drawn as the last update left it.

Below, "every update" is once in each of these and "every frame" once in each picture.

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
| 6 | Fixed ticks at `fixedStep` (1/60 s), at most 8 a frame. `GameScene` has no `fixedUpdate` (`GameTicks` counts its own updates), so in worldsim these only move the accumulator | `App::runFixedTicks` | every frame, no effect |
| 7 | The top scene's `update(FrameContext{dt})`, then its ui's update, then debug layers. Skipped while the App is paused | `App::updateScenes` | every frame unless the App is paused |
| 7a | The drawing tool's or placement tool's preview follows the pointer when the pointer is over the world | `GameScene::update` | every frame a tool is active |
| 7b | Move-marker fade, held camera keys, a parked dev `camera` command, camera move, scroll zoom | `GameScene::update` | every frame |
| 7c | Camera update | `WorldCamera::update` | every frame |
| 7d | The ground round the camera (`WorldGround::update`): take the chunks whose job finished, and move the camera's View hold over what the window can show and what a pan reaches next. A chunk that can't show is passed over and asked about again. Movers' holds move with them through `setPosition` (`ecs::ChunkHolds`), not here; a chunk loads on its first hold of any kind and unloads on its last, its job cancelled if it hasn't started. A View hold's job is queued as a view job, any other as a hold job (see the chunk jobs row under threads). The camera's chunks are drawn, never meshed | `world::globe::GroundKeeper`, `ChunkLoader` | every frame |
| 7f | Placement update (`AsyncChunkProcessor::update`), from the ground keeper's changes since the last frame (`GroundKeeper::subscribe`), in order: a chunk that unloaded has its placement cancelled and its placement data dropped, and a chunk whose ground came ready has a job queued, unless what the loading scene placed on it still stands; then finished placement jobs are integrated (`PlacementExecutor::storeChunkResult`) and their chunks marked placed | `GameScene::processNewChunks`, `AsyncChunkProcessor` | every frame; work only for chunks that changed |
| 7g | The updates that are due, one after another, each in the order `GameTicks` has it for the scene and for a game with no window alike: herds for the chunks placed since the last one (none for now, as no creature has a `<herd>` row); the control, release, and walk orders held in a pause (`HeldOrders::give`); the order recorder's look at what the player has done (with `--record-orders`); `ecs::World::update(ticks::kSeconds)`, which is every system's `update` in priority order (below), the deferred-edit drains among them, and 7h; the landing's ground let go of, the first time; built floors that touch made one (`DrawingSystem::mergeTouchingFloors`); the recorder's second look; a walk order whose way was lost sent on (`MoveOrder::follow`); and the mover record of 7i | `GameTicks::frame` (`apps/world-sim/scenes/game/world/GameTicks.h`), `World::update` (`libs/sim/ecs/World.h`) | every update; in a frame with none only the order recorder looks |
| 7h | Every system's `endTick`, in the same order: `NavigationSystem`'s hands the patches it gathered this tick to the patch worker, which waits for this tick's route slice before it writes; no other system has one | `World::update` | every update; nav work only when something was gathered |
| 7i | Where each update left every mover (place, heading, speed, side, pose, and load) is recorded at its end, then the frame's records are made of every entity: movers as the record shows them at `PictureTime`'s moment, a packaged thing one of them is shown carrying in his arms alone, the rest as the world has them. A frame with no update records them again with no time added, for what the player has moved by hand. The layouts nothing asked for last frame go first (`AssetRegistry::releaseUnaskedLayouts`), and each installed parts item asks for its own, computed on this thread the first time | `DrawnMovers::record`, `DynamicEntityRenderSystem::collect`, from `GameScene::recordMovers` (which `GameTicks` calls, and the scene itself in a frame with no update) and `GameScene::collectEntities` | the record every update, the rest every frame |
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
| 9f | GPU hold (perf captures only); metrics: tile ms, entity ms, `m_lastUpdateMs`, counts, the ECS timings of each system, summed over the frame's updates, GPU times | `GameScene::render` | every frame |
| 10 | Dev server, post-render: publish the frame's metrics, take parked screenshots, answer parked `/api/state` views and `/api/ui/tree` and `/api/ui/lint` | `App::devServerPostRender`, `DevServer::servePostRender` | every frame; work only when something is parked |
| 11 | Present: buffer swap, which waits for the display while vsync is on (on by default, `Platform.h`; the `video.vsync` setting overrides it) | `App::present` | every frame |
| 12 | A resume asked for inside the frame takes effect; debug layers added in the frame join | `App::finishFrame` | every frame |
| 13 | Pace to the 120 Hz cap: sleep to 2 ms before the deadline, then yield-spin; sleep 10 ms while minimized | `App::pace` | every frame |

### ECS systems in execution order

`World::update` sorts the systems by `priority()` alone (on the first update after a registration) and, with `ECS_ENABLE_SYSTEM_TIMING` (on by default), times each `update`. `NavigationSystem` is registered after `RoomDetectionSystem` and still runs ninth. Systems of one priority run in the order `GameSimulation::registerSystems` registers them: `PostureSystem` and `ThoughtSourceSystem` are both 360, and posture goes first.

| Order | Priority | System | What it does each update |
|---|---|---|---|
| 1 | 10 | `TimeSystem` | Advances the game clock by 3 game seconds (`deltaTime * kClockRate`); no system runs at game pause |
| 2 | 11 | `ThoughtSystem` | Ends every held thought whose timed mood effect has run out on the game clock; nothing else unless a source creates or ends one |
| 3 | 12 | `MoodSystem` | Each colonist's target mood from needs and held thoughts, its mood cause, and its mood eased toward the target by the game time since it last ran; a colonist without a mood (spawning gives one through `MoodSystem::startMood`) starts at the target |
| 4 | 43 | `FarAnimalSystem` | Which wild animals are out of every colonist's reach, and whose turn it is: those are updated twice a second of play, the systems below skipping them between ([Far Simulation](./far-simulation.md), 3.1). |
| 5 | 44 | `DoorSystem` | Each built door open or closed ([Doors](./doors.md)), on where bodies stood at the end of the update before: one `SpaceGrid` query a body, and the next door on the list of each mover walking a route, which is made when the route lands. |
| 6 | 45 | `VisionSystem` | Every update: rebuilds the wall occluders if stale, then the third of the observers whose turn it is look, which writes their memory. Sight shapes that only a door's opening or shutting asks for are rebuilt 6 an update, in the updates between as well. A mover's sighting is stamped with `simulationSeconds`, so a world with vision needs a `TimeSystem` (development builds abort without one) |
| 7 | 46 | `PlayerVisibilitySystem` | Every colonist's sight shape from vision's last pass into the seen record: an outdoor colonist's open leg follows him and ends on a turn, a jump, going indoors, or his removal; each new visibility polygon is queued with his walk since the last, and one where he rests; then up to `kSeenRingsPerTick` queued shapes are tested, stopping at the first that adds ground, and one waiting piece is registered, or else one sweep polygon is built (player-visibility.md 3.3) |
| 8 | 50 | `NeedsDecaySystem` | Decays every need by game minutes |
| 9 | 50, shared with `NeedsDecaySystem` | `CropSystem` | When a game day has ended, each planting passes it by the day's mean at its own place; or ends one planting that has nothing left, or what one patch of ground has under a floor whose building has started ([Crops](./crops.md#growing)) |
| 10 | 51 | `NavigationSystem` | Joins the patch job `endTick` launched last update (waiting for it if it is still running, unless a query already joined it) and publishes it; hands every patch report since the last route slice to the route queue, admits (finished answers become takeable, new requests join), drops answers untaken for `kUntakenAnswerTicks`, decides whether limits that are not urgent are held, and starts this tick's slice on the route worker; marks stale the routes whose movers strayed more than `kOffRouteMm` (2 m) off their leg; steps movers standing in a placed obstacle forward along their route or out to clear ground; then gathers the next patches: a mesh limit for each mover that is new, has walked `NavFeed::kRetakeStepMeters` (4 m), or changed range, walls and doors when the construction version moved, water re-derived for changed terrain, removed placed obstacles (up to `NavFeedBudget::removals`, 256), urgent limits whole outside every budget, then the rest first in, first out (`NavFeedBudget`: 2 limits and 64 placed obstacles), each limit's placed obstacles and its chunks' water ahead of or with its ground |
| 11 | 55 | `StorageGoalSystem` | Every 20th update: storage goals |
| 12 | 56 | `CraftingGoalSystem` | Every 20th update: crafting goals; the update after a craft ends, that station's alone |
| 13 | 57 | `BuildGoalSystem` | Place goals for packaged items |
| 14 | 58 | `ConstructionSystem` | Every 10th update: blueprint lifecycle and its goals |
| 15 | 59 | `RoomDetectionSystem` | Rebuilds rooms when the construction version moved |
| 16 | 60 | `AIDecisionSystem` | Route upkeep for every colonist, then a decision for each colonist whose trigger fires (see Triggers) |
| 17 | 100 | `MovementSystem` | Steers along routes at the mover's speed times the speed scale of the ground under him (`groundSpeedScale`: a built floor's modifier from `ConstructionWorld::floorSpeedModifierAt`, else the terrain's from the ground's own answers: wading inside the waterline, the drawn surface's elsewhere); sets Arrived at the last waypoint; walks somebody pushed off the stand point he uses an item from back to it, his work going on |
| 18 | 200 | `PhysicsSystem` | Integrates velocity over the update's seconds |
| 19 | 250 | `CollisionSystem` | Pushes agents apart, two relaxation passes |
| 20 | 260 | `WallCollisionSystem` | Pushes agents out of built walls |
| 21 | 270 | `PlacedObstacleCollisionSystem` | Pushes agents out of placed obstacles' colliders, rect or polygon |
| 22 | 350 | `ActionSystem` | Arrival within 0.4 m, then starts, advances, and completes actions; queues removals and drops |
| 23 | 360, shared with `PostureSystem` | `ThoughtSourceSystem` | Turns what happened into thoughts by the thought types' `<source>` elements: the actions started and finished and the discoveries heard since its last update, then each colonist's need levels against the last look (a thought only for a level that changed), then the idle rolls that are due |
| 24 | 800 | `DeferredEditsSystem` (`apps/world-sim/scenes/game/world/`) | Drains deferred entity removals (`destroyWorldEntity`), then deferred spawns (packaged furniture, loose piles through `PlacementSystem::dropPiles`); work only when queued |

The drains run inside the tick, after `ActionSystem` (the last system that queues), and the render collect follows the tick (7i), so the picture shows a removal or a drop in the same frame. They run there rather than after `World::update` because a drop's ground probe is a nav query: after the last `update`, `endTick` has launched the next patch job and the probe would wait for it.

Inside `AIDecisionSystem::update`, in order: move `decisionClock` on by the update; read the ladder's decision rungs (`PriorityConfig::decisionRungs`); invalidate the per-update caches (remaining need, storage container rooms, the stations' craft readings, the builder stands), take `ActionSystem`'s loose pile index, and mark the claim index unbuilt; let go of the jobs held for colonists who are gone; drop the chain refusals that have run out; forget the query evaluator's records of goals that are gone; true up every suspended record and set down cargo whose claims ended; bring every mover's route verdicts up to date (`keepRouteVerdicts`); read `simulationSeconds` if low-mood episodes roll. Then, per colonist: off-mesh recovery (on meshed ground but off the nav mesh's walkable faces: snap to the nearest pathable point and clear the task); take the answer to a route ticket that is out (`takeRouteAnswer`; a ticket whose task stopped Moving is cancelled); ask for a route for a Moving task with no route and none out (a chain leg, or a colonist the snap held, once it lets go or the generation moves); ask again, walking on meanwhile, when `Memory::beliefVersion` or `NavigationSystem::generation()` differs from the walked route's stamp; ask again for a route parked in `AwaitingMesh` when the nav generation moved; skip a player-controlled colonist (its timer is reset each update); the `shouldReEvaluate` gate; build the claim index if nobody has read it yet this update; bring his own route verdicts up to date again, for an answer taken above; build the decision trace; decide whether to switch; switch. After the loop, development builds check the claim index, only if it was built by then.

## Periodic work

Clocks: **U** updates of the game, 20 to a second of play; **F** frames; **R** real seconds (the frame delta); **W** wall time on a worker thread. Game pause is `TimeSystem` at `Paused` (Space, the pause menu, the dev `time` verb). App pause is the dev server's `pause` control, which stops scene updates altogether.

At game pause `GameTicks` has no update due, so it doesn't call `World::update`: no system runs and nothing counted in updates advances. The camera, plant placing, the mover record, the render collect, selection, and the panels go on. Herds, the held orders, `mergeTouchingFloors`, the landing hold's release, and the walk order's follow-up wait for time to run.

| Work | Where | Rate | Constant (value) | Clock | At game pause |
|---|---|---|---|---|---|
| Updates of the game | `GameTicks::frame` | the frame's seconds times `timesNormal(speed)` {0, 1, 3, 10}, over 0.05 | `ticks::kSeconds` 0.05, at most 12 ms of them a frame | R | none is due |
| Game clock | `TimeSystem::update` | every update | `kClockRate` 60 game seconds a second of play (`TimeSystem.h`) | U | stops |
| Idle thought rolls | `ThoughtSourceSystem::update` | one roll per idle source per colonist when its time comes, however long the jump since the last; taken only when no thought arrived on the colonist within the interval | the source's `everyMinutes` (assets/config/thoughts) | U | stops |
| Thought expiry | `ThoughtSystem::update` | every update; ends each held thought whose timed mood effect has run out, in expiry order, stamped at its expiry time, so a jump ends several in the order they ran out | per thought, `MoodEffect::durationGameHours`, restarted by a repeat (`Thoughts.h`) | U | stops |
| Mood easing | `MoodSystem::update` | every update; mood moves toward its target by the game time since the colonist's last update, never past it | `pointsPerGameHour` 5 (`assets/world/creatures/Human/mood.xml`) | U | stops |
| Doors | `DoorSystem::update` | every update; a door closes `holdOpenSeconds` after it was last needed and once everybody awake has looked since ([doors.md](./doors.md)) | `holdOpenSeconds` 1.0, `openAheadMeters` 0.5 (`constraints.xml`) | U | stops |
| Vision | `VisionSystem::update` | every update, a third of the observers in each: each looks every 3rd update, at once when he comes or wakes and then in the turn with the fewest. Sight shapes only a door asks for: 6 every update until none wait, past his next turn if need be | `vision::kSightPassUpdates` 3 (`SeenRules.h`), `kDoorLooksPerUpdate` 6 (`VisionSystem.h`) | U | stops |
| Needs decay | `NeedsDecaySystem::update` | every update | per-need `decayRate`, 0.01 to 0.12 % per game minute (each need's `<drains>`, table below) | U | stops |
| Crops | `CropSystem::update` | once a game day for each planting, a skip's days one after another; a planting with nothing left ends, one an update, and what stands under a new floor, one patch of ground an update, before any more days pass | `kPlantingDaysPerUpdate` 500 (`CropSystem.h`) | U | stops |
| Nav join and gather | `NavigationSystem::update` | every update; gathers only the mesh limits movers have taken and what isn't meshed, under per-tick counts (never a time budget), so a backlog drains over several updates; a mover's urgent limit goes in outside every budget; nothing is ever taken out but what leaves the world | `NavFeedBudget`: grounds 2, obstacles 64, removals 256 (`NavFeed.h`) | U | stops |
| Nav patch job | launched by `NavigationSystem::endTick`, joined by the next `update` or query | every update something was gathered; one job on the patch worker: it waits for the tick's route slice, applies the patches in order (labels kept per patch), then the door edits, then one width refresh | none; the budgets above are set for about 2 ms | W | none is launched; one in flight finishes |
| Route slice | started by `NavigationSystem::update` on the route worker, after the join and the admit | every update some route search is running; up to `kRouteWorkPerSlice`, 18000 expansions' worth of work (the wall gate's reads and lookups, and following corridors and comparing them, cost fractions of an expansion, by the rates over `kWorkPerExpansion` in `PathQuery.h`), shared by every running search, at most `kRouteQuantum` 2000 a turn (`RouteQueue.h`); a search has no limit of its own and carries on next slice | the counts come from 8 ms of route worker a tick at an estimated 0.45 us an expansion, not yet measured, the wall gate's asks and the work of following and comparing corridors counted in expansions' terms by what each does | W | none is started |
| Route request | `NavigationSystem::requestRoute`, on the main thread: copies the belief, locates both ends, compares labels; returns a ticket | per AI route request (route upkeep, a decision) | answered at once with no search when an end is off the mesh (`AwaitingMesh` when it lies in a limit on its way in) or no goal shares the start's label; otherwise queued | edge, per request | none is made |
| Hold on limits | `NavigationSystem::update`, before the gather | while some search is inside its window: the window opens the first update the search is still running after a slice it had a turn in, and lasts its whole life once | `RouteQueue::kMostHeldTicks`, 4 s in updates (80); only limits that are not urgent wait; a mover's first limit, urgent limits, the landing, removals, walls, doors and water never | U | stops |
| Untaken answers | `NavigationSystem::update` | every update | `kUntakenAnswerTicks`, 10 s in updates (200): an answer not taken that long after it became takeable is dropped with its request | U | stops |
| Storage goals | `StorageGoalSystem::update` | every 20th update | `kPassUpdates`, 1 s in updates (`StorageGoalSystem.h`) | U | stops |
| Crafting goals | `CraftingGoalSystem::update` | every 20th update, the same one as storage; one station's the update after a craft there ends (`craftEnded`) | `kPassUpdates`, 1 s in updates (`CraftingGoalSystem.h`) | U | stops |
| Place goals | `BuildGoalSystem::update` | every update, so a spot given or taken back is in the goals before the AI decides | none | U | stops |
| Construction | `ConstructionSystem::update` | every 10th update | `kPassUpdates`, 0.5 s in updates (`ConstructionSystem.h`) | U | stops |
| Room detection | `RoomDetectionSystem::update` | polls every update, works when `ConstructionWorld::version()` moved | none | U | stops |
| AI decision | `AIDecisionSystem::shouldReEvaluate` | per colonist, on an event (see Triggers); else every 0.5 s of play while he walks to what he chose or waits, every 1 s while he strolls or idles, and not at all while he acts | `kReEvalInterval`, 0.5 s in updates, `kLookUpdates`, 1 s in updates (`AIDecisionSystem.h`) | U | stops: nobody decides |
| AI route upkeep | `AIDecisionSystem::update`, before the gate | every update per colonist; takes the answer of a ticket out; asks for a route only on a version change, an awaited-ground epoch move under `AwaitingMesh` (at most once per `kReEvalInterval`), a chain leg with no route, or the snap letting go | none | U | stops |
| Finding a way / Re-routing label | `ColonistDetailsModel::countRouteWait` | while the route asked for last is out; standing he shows "Finding a way", walking his old route "Re-routing" | `kNoticeableWaitSeconds`, 1/6 s | F | runs |
| Route verdicts | `AIDecisionSystem::keepRouteVerdicts` | every update per mover, before anyone decides, and once more for each who decides: two compares, and a pass over his verdicts (at most 256) for creatures that moved | `kVerdictMinTicks`, 5 s in updates (100) | U | stops |
| Claim index rebuild | `AIDecisionSystem::ensureClaimIndex` | at the first read after each AI update begins, a decider's or, when nobody decides, the chain runner's; none in an update nobody reads it | none | U | stops |
| Movement | `MovementSystem::update` | every update | arrival 0.1 m, speed 2 m/s (`Movement.h`) times the ground's speed scale (a built floor's `speedModifier`, else the terrain's: 0.50 wading to 1.05 on Rock) | U | stops |
| Physics | `PhysicsSystem::update` | every update | none | U | stops |
| Agent collision | `CollisionSystem::update` | every update, two passes | `kMaxAgentRadius` 0.5 m | U (a positional push an update, no dt) | stops |
| Wall and placed-obstacle collision | `WallCollisionSystem`, `PlacedObstacleCollisionSystem` | every update | none | U | stops |
| Actions | `ActionSystem::update` | every update | `kActionReachMeters` 0.4 m (`ActionSystem.cpp`) | U | stop |
| Removal and spawn drains | `DeferredEditsSystem::update` at 800 | every update, work when queued | none | U | stops |
| Mover record | `DrawnMovers::record` | every update, after the ECS; once in a frame with none | the last 12 records of each mover | U | replaces the newest record; one moved more than 0.25 m by hand loses his older ones |
| Render data collect | `DynamicEntityRenderSystem::collect` | every frame, at the moment `PictureTime` shows | the picture 50 ms behind, eased over 0.2 s (`PictureTime.h`) | F | runs; the picture stands where it was drawn, and goes on from there |
| Chunk generation | `world::globe::ChunkLoader` queues a job | per chunk entering the camera's ground or a holder's range | the camera's: what the window can show, and what a pan reaches in 2 s (`ChunkLoader.h`); a mover's: takes within the larger of 128 m and R, keeps within the larger of 256 m and 2R | W | runs |
| Placement | `AsyncChunkProcessor::update` queues a job | per generated chunk not yet placed | none | W | runs |
| Entity bake | `ViewBakes::update` queues a job | per placed chunk entering the view, or placed again in it; a bake that throws is tried again 30 then 60 frames later, given up after the third | none | W | runs |
| Ground pictures | `GroundPictures` queues a job | per chunk of the view whose ground, and its neighbours', is made, and again when any of that is made again | none | W | runs |
| Entity bake upload | `BakedChunkRenderer::processPendingUploads` | every frame | `kUploadBudgetBytesPerFrame` 2 MiB | F | runs |
| Template levels, item views, and wall level views | `LevelBuilder` (one each) | when the view wants a level or view it lacks; uploads capped at `kUploadVertexBudget` (131072 vertices, `RenderBudgets.h`) a frame, one budget across the three | none | W | runs |
| Worked ground | `LevelBuilder` (one, made with the first patch) | when a patch changes, one build a patch at a time; uploads capped on their own, at `kTilledChunkVertices` (32768 vertices, `TilledGroundMesh.h`) a frame or one larger mesh | none | W | runs |
| Crops | `CropRenderer::follow` | every frame; lists a patch of stands again when its ground changes or a day moves a stand to another stage | four blocks a frame, of at most 1,024 stands each (`kBlocksAFrame`, `kSlotsASide`, `CropRenderer.cpp`); one mesh uploaded a frame once a crop is first sown | F | runs; nothing grows, so nothing new is listed but what was left |
| Colonist list, time, top bar, minimap, info panel, open dialogs | `GameUI::update` | every frame | none | F | runs |
| Resources panel | `ResourcesModel::refresh` | every 0.5 s | `kRefreshInterval` 0.5 (`ResourcesModel.h`) | R | runs |
| Global task list | `GlobalTaskListModel::refresh` | every 0.2 s | `kRefreshInterval` 0.2 (`GlobalTaskListModel.h`) | R | runs |
| Selected colonist's task list | `TaskListView::update` | when the colonist's `DecisionTrace::evaluatedAt` moved; the current action's line, with its progress, every frame | none | edge, on a decision; F for the action's line | runs |
| ECS timings | `World::update` | every update, summed over the frame's; `/api/metrics` carries the last frame's only | `ECS_ENABLE_SYSTEM_TIMING` 1 | F | stops |
| Metrics | `App::beginFrame`, `GameScene::render`, published at step 10 | every frame; frame time averaged over the last 60 frames | none | F | runs |
| Metrics stream | `/stream/metrics` | 10 a second per connection, checked every 10 ms | `kStreamInterval` 100 ms, `kStreamPoll` 10 ms (salal `DevServerHost.cpp`) | W | runs |
| Log stream | `/stream/logs` | sends what was logged since the last send, 10 times a second, from a 1000-entry ring | same | W | runs |

## Triggers

### When a colonist decides

`AIDecisionSystem::shouldReEvaluate` is called once per colonist per AI update, after route upkeep, and not for a player-controlled colonist. While it returns false the colonist's `updatesSinceEvaluation` grows by one (by 10 in a far animal's turn); every path that evaluates starts it again (`Task::restartDecisionTimer`), and so does `ActionSystem` when it clears a task. Another system asks for a decision at the AI's next update through `requestDecision(Task&)` (`AIDecisionSystem.h`), which notes what for (`Task::decisionAskedFor`), condition 1: `ActionSystem` after a landed cut, after a pickup by a colonist already carrying goods from earlier legs of the gathering, and after a gathering's first pickup when it leaves him short of what is wanted with room for more. A colonist awaiting a route stands with his movement off and his task Moving, so no condition fires for him every update: a route answer adds no decision, and a "no known way" answer sets `CantFindWayTo`, which is condition 5. [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides) gives the player-facing version.

None of it holds for a colonist carrying one owned thing to a storage container he has no way to, or no room to stand at, unless an action runs: the haul finds it another storage container or ends, and he decides after that.

Conditions, in order:

| # | Condition | Kind | Every update while |
|---|---|---|---|
| 1 | a decision asked for (`requestDecision`) | edge | never: the decision resets the timer |
| 2 | a need critical now that wasn't at the last decision (`Task::criticalNeedsAtDecision`, one bit per need), unless the task serves a need that is itself critical; then the same for one urgent now (`Task::urgentNeedsAtDecision`), unless the task serves an urgent one | edge | never: the decision records both masks, so a need that stays critical or urgent waits for the interval. A need that recovers leaves them at once, and asks again when it next turns, whether or not he decided in between |
| 3 | no active task; at the interval only, when a start was refused or he holds with no option (`Task::decideAtInterval`) | level | the colonist has no task, normally one update: the decision gives it one |
| 4 | task Arrived with no action running, unless an episode waits there for somebody to see its next burst; or with an action he has not decided in yet (`Action::decidedDuring`) | level; edge for the action | he stands Arrived and no action begins. The action's first decision is what puts an order under way. An action's end is no trigger of its own: he decides then when it ended the chain (3), when the chain's next step acts (4), and when it lifted goods (1); when the next step is a walk he sets off, and the interval runs |
| 4a | while he acts or strolls: something newly takes his work from him (`workLosses`: he left the colony, his work was switched off, its goal or root goal is gone, he was bumped, his order, episode, or clothes step no longer stands, his item has nowhere to stand, his placement was withdrawn) | edge | never: the decision may refuse to stop him, so each loss asks once (`Task::lossesAtDecision`) until it has passed and come again |
| 4b | while he acts or strolls: the player forbade or allowed him a row (`WorkPriorities`), compared only when the table was written | edge | never |
| 4c | while he strolls, while he acts on the idle rung, and while he waits at a finished wall (`Action::waiting`): 1 s of play since he last decided (`Task::updatesSinceDecision`, `kLookUpdates`). In a low-mood episode, whose ends are asked in his decisions, 0.5 s | timer | never |
| 4d | while he acts, interruptably: a need is at a better level than when he last decided, or has passed its own seek level (`Task::needLevelsAtDecision`; a level the work table moved is not looked at) | edge | never: the decision records the levels |
| 4e | while he acts, interruptably: 0.5 s of play since he last decided, while a need is urgent or critical that what he is at doesn't serve. Nothing tells him that food has regrown, that another has let go of it, or that a search may go on | timer | never |
| 4f | while he acts, interruptably, on a rung below `committed_work` (an ordinary need, a haul): a goal came to be workable since he last decided (`GoalTaskRegistry::openings`, `Task::openingsSeen`), 1 s after that decision at the soonest | edge, held to one a second | never |
| 5 | `NavState::CantFindWayTo` and not `Task::routeFailureDecided` | edge | never: the decision that follows sets `routeFailureDecided` when the task it leaves is still a failed route, so a pick that fails again waits for the interval |
| 6 | `updatesSinceEvaluation >= kReEvalInterval` | timer | never |
| 7 | what the task works on, takes from, or brings to has nowhere to stand (`servesNowhereToStand`) | level | never: the decision drops the task |

A wander (an idle row's chain walking to a place its query drew) that is Moving with its movement target active strolls: 4a to 4c hold for it in place of the timer, 6. One with movement off (awaiting its route or ground still to be meshed) waits for the timer. A wild animal has none of 4a to 4f: it decides as its action starts, and at its end by the same rule as a colonist (4).

So a colonist decides every update with no task (one update; the no-option hold and a refused start wait for the timer), and for the length of an action only when something wakes him. The checks of 4a, 4b, and 4d to 4f run every update and are lookups. What stops work without a decision is the runner's: a blueprint that is gone, finished, or being taken down, and a builder's spot that is no longer his, end the action in the update it happens. Everything else runs on the 0.5 s timer: walking to work, an urgent need with nothing reachable to serve it, a route that keeps failing, the no-option hold.

These change what he would choose, and wait until his action ends:

- better work on his own rung, and any other work while he is at a craft, a build, or other committed work;
- while he is at an ordinary need or a haul: work freed by another's claim, a thing newly remembered, a way newly open, and a storage container whose stock fell below its minimum, none of which opens a goal;
- the job he dresses for losing its mark;
- a clothes step whose garment can't be had any more;
- an order that can no longer be done;
- goods nobody wants any more.

What a decision can change while an action runs: only an interruption. `isSameTask` normally keeps the task; a non-interruptable action (its entry's `interruptable="false"`, as eating, drinking, relieving, and the carrying actions are) refuses any challenger, a lower rung is refused, and a higher rung, or a same-rung winner that beat the hysteresis margin, switches. Craft, Build, Deconstruct, and Harvest are interruptable; a cut yields only to a rung above both its own and `own_unfinished_work`, and never to the need it is made for; a running Craft, and the work of an order once under way, rank on `own_unfinished_work` at this gate, so no other work order takes him off it and an urgent need does, and an urgent need waits for a sleeper to wake. A human who left the colony, and a task whose target a higher rung took (`Task::bumpedBy`), switch whatever the action. A switch leaves the action incomplete.

The decision's readers: the `DecisionTrace` component, read by the frame's `TaskListView` (after the ECS), which rebuilds the selected colonist's panel whenever `evaluatedAt` moved, and between decisions rewrites only the current action's line; the claim index, read later in the update by other deciders and by the chain runner in `ActionSystem` at 350, which builds it when nobody decided (a take sizing its goods' claims, `doStepDone`; a `go` target taken mid-walk, `goTargetTaken`; the queries the runner asks); the task and movement target, read the same update by Movement and `ActionSystem`. The dev `colonists` view reads the task, not the trace. The only UI that reads the claim index is the work table, through `ObtainableTools`.

### Other triggers

| Place | Kind | Fires | Can it fire every update indefinitely? |
|---|---|---|---|
| AI replan on discovery | edge on version | valid route, Moving, no ticket out, and the belief version or nav generation differs from the route's stamp | no: one request, and the route it answers with is stamped with both; the nav generation moves once per joined job in which ground arrived, water was re-derived, walls changed, a door was added or removed, or a placed obstacle landed over meshed ground |
| AI deferred-route retry | edge on awaited-ground epoch | Moving, `AwaitingMesh`, `awaitedGroundEpoch()` differs from `routeAskedGroundEpoch` and `kReEvalInterval` has passed since `routeAskedAt` | no: at most once per `kReEvalInterval` |
| AI route answer | level | Moving with a ticket out | yes while the ticket is out, by design: a lookup an update; a ticket nav no longer holds (`routeTicketLive`) is asked again, an answer for a goal the task has left is dropped and asked again |
| AI chain-leg route | level | Moving, no valid route, no ticket out, and movement active or awaiting a route | no: a request returns a ticket at once |
| Route ticket answered | edge, per slice | a search found its goal or ran out of ground in a slice, and no patch before the next admit changed what it read | no: the answer is takeable once, from the update after its slice; a restart sends it back to search |
| Off-mesh recovery | level | on meshed ground and off the nav mesh's walkable faces | only if a collision push keeps moving the colonist off the mesh; the snap clears the wall band to stop the wall-trap loop |
| Vision | update count | each observer's turn, one in every 3 updates | runs every update forever, but not at game pause |
| Goal polls | update count | counter reaches 20 or 10 | the same |
| Room detection | edge on version | construction version moved | no |
| Nav gather | level, per queue | something should be meshed that isn't, or the reverse | yes while a backlog drains, by design, at most its budgets an update; nothing once the meshes match |
| Stale route marks | edge, per join | a newly meshed placed obstacle crosses a route's rest; a mover more than 2 m off its leg | no: a marked route is asked for again once |
| Chunk load | level | a chunk in the camera's 5x5 or within an anchor's load range (the larger of 128 m and R) isn't loaded | no: the load is recorded at once |
| Chunk unload | level | outside the camera's radius 4, outside every anchor's keep range (the larger of 256 m and 2R), and not generating; it does nothing to the mesh | checked every frame by design |
| Placement launch | edge | the chunk manager reports a chunk's ground ready, or rebuilt | no: only chunks that changed are looked at |
| Placement store | edge | a future is ready | no |
| Drains | level on queue | removals or spawns queued | no |

## Hand-offs across systems and updates

| What | Writer | Reader | Seen |
|---|---|---|---|
| Need decay | `NeedsDecaySystem` at 50 | AI at 60 | the same update, so a need crossing critical is decided in the one it crosses in |
| Held thoughts and their ended events | `ThoughtSystem` at 11; `ThoughtSourceSystem` at 360 and any other source's `create` or `end` during the update | mood readers later in the update (`heldMoodTotal`, `forEachHeldThought`, the ended observers) | the same update: a timed effect that ran out is ended before any later system reads the held set; a thought created later in the update is held from that call on |
| Mood (value, target, cause, contributions) | `MoodSystem` at 12, from the held thoughts as of 12 and the needs as `NeedsDecaySystem` left them last update | the UI after the frame's updates | the same frame; a thought created or a need changed after 12 reaches mood next update, and a thought ended after 12 still counts until then |
| Vision memory | Vision at 45, each observer every 3rd update | AI at 60 | the same update when it is the observer's turn, else up to 2 updates old. After a door opens or shuts, by the sight from before it until the observer's turn: up to 9 updates for 50 of them. `ActionSystem`'s forgets at 350 next update |
| Nav mesh | the patches gathered in update N, applied by the job launched at its `endTick` after its route slice | AI at 60, every later query | update N+1: its nav update at 51 joins the job, waiting for it if it is still running; a query before that (an earlier system, a dev route, the build tool) joins it instead and waits the same way, for the slice as well when a search is running. No query reads the mesh while it is patched |
| Nav generation | the join of a job in which ground arrived, water was re-derived, walls changed, or a door was added or removed; placed obstacles never move it | AI replan and deferred retry | the same update (nav before AI) |
| Connectivity epoch | the label upkeep inside each patch, and a door added | the AI's verdict memo (`SourceReachMemo`) | the update the job is joined in |
| Goals | goal systems at 55 to 58 as they poll | AI at 60 | the same update; deposits and completions at 350 reach a goal at its system's next poll (10 or 20 updates), a craft's end its own station's at the next update, a finished structure what waited on it (a foundation's walls, a wall's openings) and a site's last material its Build goal at the next update; `GoalTaskRegistry::remainingNeed` reads destinations live |
| Claim index | AI, built at the first read after its update begins, a decider's or the chain runner's, appended by each acceptance, retired on switch and recovery | later deciders in the update; the chain runner in `ActionSystem` at 350 | always the same update; `ActionSystem` files the claims it changes, but work put down for a sleep that ends early is back in it at the next build |
| Per-update AI caches (remaining need, storage container rooms, the stations' craft readings, the builder stands) | AI | AI | invalidated at the update's start, and per storage container when a colonist puts goods in it inside the update |
| Task and movement target | AI at 60 | Movement 100, Physics 200, `ActionSystem` 350 | the same update: a target at the colonist's own position is Arrived at once and its action starts in it too |
| Arrival | Movement (0.1 m from the last waypoint); `ActionSystem` (0.4 m from the target, after the collision pushes) | AI condition 4, `ActionSystem` | `ActionSystem` the same update; AI the next |
| Route requests | AI at 60 (`NavigationSystem::requestRoute`, a ticket) | the route queue, at the next nav update's admit | searched from update N+1's slice; a short search's answer is takeable at update N+2's admit and taken by the AI at 60 in it, so an order is walked on 0.1 to 0.2 s of play after it; a long one takes as many slices as its work needs. Answered at once (an end off the mesh, or no goal sharing the start's label) is takeable the same update |
| Route answers | `AIDecisionSystem::takeRouteAnswer`: Routed attaches the route (Traveling), `AwaitingMesh` parks the task in `AwaitingMesh` with the awaited-ground epoch stamped at the ask, `NoKnownWay` sets `CantFindWayTo` (or waits while the snap holds him, or asks again when only the point he asked from was blocked) | Movement; the info panel (`GameUI::update`, after the ECS in the same `GameScene::update`); the AI | Movement the same update, the panel the same frame; the AI's decision on `CantFindWayTo` the same update or the next |
| Placed-obstacle removals | `ecs::takeWorldSource` in `ActionSystem` removes the entity from the placement index at once and logs the removal (`PlacementExecutor::readRemovals`) | the nav gather | the next nav update gathers it and its `endTick` launches it; queries see it the update after |
| Removals and spawns | `ActionSystem` callbacks (350); the structure callbacks wired on `ActionSystem` and `ConstructionSystem` (58), the salvage drop among them; `enqueueResourceDrop`, wired on `ActionSystem`, `ConstructionSystem`, and `AIDecisionSystem` (60) | `DeferredEditsSystem` at 800 | the same update, before the render collect; the AI sees a drop next update, a colonist's memory only after a vision pass. Not everything is deferred: the dev `kill` route calls `ecs::destroyWorldEntity` directly at step 3 |
| Packaged target | the player's Place click on a crate, with the world's input before the frame's updates (a crafted crate is set down at the drain with none) | `BuildGoalSystem` | the next update |
| Regrowth clock | `takeWorldSource` stamps `simulationSeconds` at 350 | AI, which reads it once at its update's start | next update |
| Chunk generation | a chunk job worker makes the ground | `GroundKeeper` takes the finished job's chunk into what it holds; only then can placement queue it | the frame the poll sees it, before the ECS |
| Placement results | chunk job worker | `AsyncChunkProcessor::update` before the ECS, after it cancels the unloaded chunks' placements; Vision, Nav, Construction, and the rect collider read the index the same frame | the poll's frame |
| Dev routes | step 3 | the ECS | the next update that is due |
| Dev state views | step 10 | the HTTP client | after this frame's render |

## Clocks and units

| Clock | Source | At game pause | At 3x and 10x, in real time | At App pause |
|---|---|---|---|---|
| Frame delta | `App::beginFrame`, clamped to 0.25 s, first frame 0; `frame.dt` to `GameScene::update` and `GameTicks::frame`, which makes updates of it | runs; no update comes of it | unchanged | `update` isn't called |
| Planet clock (day and time from `readClock`, the sun at a place from `sunAt`) | `TimeSystem::update`, 3 game seconds an update | stops | 3x, 10x | stops |
| `simulationSeconds` | the same game seconds, summed (`TimeSystem::simulationSeconds`) | stops | 3x, 10x | stops |
| Play | `deltaTime` of an update: what walking, doors, decisions, and sight are measured in. Actions and needs take `deltaTime * kClockRate` game seconds | stops | 3x, 10x | stops |
| `walkingSeconds()` | `simulationSeconds / kClockRate`, the walking clock a forest ring's arrival is read against | stops | 3x, 10x | stops |
| UI model timers, move-marker fade, camera | raw dt | run; the marker of a walk still held doesn't fade | unchanged | stop |
| Updates counted | Vision 3, storage and crafting 20, construction 10, route slices, the hold window 80, untaken answers 200, collision pushes | stop | 3x, 10x | stop |
| The picture | `PictureTime`, 50 ms of real time behind the play that is due | stands where it was drawn, and goes on from there | 3x, 10x | stops |
| Worker wall time | chunk generation, placement, the view's bakes, nav patch jobs, route slices, template levels | run | unchanged | run; a job in flight finishes |

A simulation second is a game second, and a game minute passes in one second of play, which is a real second at 1x (`kClockRate` 60). Walking is the one exception the game makes to honest time: a colonist walks 2 m in a second of play on ground of modifier 1, two metres in a game minute ([Game clock](../design/features/game-clock.md)). The day and the time are the planet's: `TimeSystem` reads them through the orbit library's `readClock` from the planet time since landing, which is `simulationSeconds`, so a day is the planet's solar day and the hours run past 24 on a longer one.

Frame rate is at most 120 (the cap), and with vsync on (the default) 60 on a 60 Hz display. A frame longer than 0.25 s counts as 0.25 s.

Neither the frame rate nor the game speed changes anything that happens in the game, only how soon it comes. What the machine still changes is what its worker threads land late: the ground, the plants, and the nav patches a colonist walks into.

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

| | Updates | Play | On the day clock | Metres walked | Thirst lost |
|---|---|---|---|---|---|
| one update | 1 | 0.05 s | 3 s | 0.1 | 0.006 % |
| a sight pass | 3 | 0.15 s | 9 s | 0.3 | 0.018 % |
| the AI interval, a construction poll | 10 | 0.5 s | 30 s | 1 | 0.06 % |
| a storage or crafting poll | 20 | 1 s | 1 min | 2 | 0.12 % |

They are the same at every speed. At 3x they come three times as often in real time, and at 10x ten times.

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
| Asset load | 1 thread for the load (`AssetRegistry::beginLoadAsync`), and in it a `foundation::TaskPool` for `prewarmTreeVariants` | `AssetRegistry` | the definitions and every tree variant's mesh, unmarked and with each mark its def draws | loading only |
| Silhouette prewarm | 1 `std::jthread`, building one silhouette at a time: more threads slow the game in Debug through what they share with it (the debug heap's one lock, which the unions take on every allocation), and the level builds and nav jobs keep the cores; started by the game scene's first frame (`GameScene::requestSilhouettes`, `AssetRegistry::prewarmSilhouettes`) only when a silhouette is missing, and left running if a builder for the same registry generation still is; owned by `AssetRegistry` (`SilhouettePrewarm`) | `AssetRegistry` | the missing selection silhouettes: each template placed in the loaded world first, then every selectable procedural template, the mature class before the older and then the younger ones (each tree variant, each variant of a palm, pine or procedural bush); reads the definitions, view config and template meshes through the registry and files each in its silhouette cache as it lands, skipping one a click built meanwhile | never for the work: the scene asks and goes on, and a click builds any silhouette not landed yet itself. A stop (a token checked between templates) and join waits for at most the build in progress, one template (up to a few seconds for a tree in Debug), on the main thread when the game scene exits (to the menu) and at quit (`shutdownResources`, before the registry's static teardown), and on whatever thread calls a clear, a reload, `overrideGeneratorParams` or a definitions load |
| World saver | 1 `std::jthread`, started by the first landing on a generated planet (`WorldSaver::save`) and kept until exit; none in a `--no-settings` launch | `main` (`WorldSaver`, reached through `GameContext`) | writes each world landed on to the worlds folder, one at a time (1.4 GB at the largest), then deletes the oldest past 10; runs during the loading scene and on into play | at exit only, after the window has closed: the rest of the running write and every one queued |

During a pan, the chunk job workers, the two nav workers (patch and route), and the level builder's pool can all be runnable at once, more threads than cores; the chunk work itself is capped at its workers, however many chunks are queued.

## Hazards

Ranked by how likely a rate or order change breaks something.

1. An update is a constant length, so what is counted in updates and what is timed by `deltaTime` run on one clock, play; a length given in seconds and kept as a count goes through `ticks::updatesFor`, so that it stays true if the length of an update ever changes. The one score term that reads a clock, how long a pile has waited (`PriorityConfig::calculateWaitingBonus`), is in game hours of `TimeSystem::simulationSeconds`. Nothing in the simulation may read real time, the frame, or the player's speed: a recorded game would then play back differently.
2. A colonist at work doesn't look for anything better until his action ends, so whatever could take him off it has to wake him: a new reason to stop that no condition above reports is noticed only then. Strolling or idle he looks once a second of play. What takes his work from him is checked every update and stops him in the one it happens in. At 10x looks come ten times as often in real time as at 1x, as everything does, so what deciding costs grows with speed as well as colonists.
3. The order inside an update. NeedsDecay 50 before AI 60 (a critical crossing is seen in the update it happens in); Nav 51 before AI (a landed mesh and its generation are seen before the AI plans); Doors 44 before Vision 45 (sight reads doors as they now stand); Vision 45 before AI (fresh memory when vision ran); Vision 45 before PlayerVisibility 46 (the seen record reads the sight shapes vision just built); goal systems 55 to 58 before AI; AI before Movement 100 (a new target is walked to at once); the collision systems 250 to 270 before `ActionSystem` 350 (arrival is judged after the push apart, so two colonists bound for one point can both arrive); `ActionSystem` 350 before `ThoughtSourceSystem` 360 (the actions heard and the needs an action changed become thoughts at once). `World::update` sorts by priority alone; a new system's priority must not fall between one of these writers and its reader.
4. The claim index is built by its first reader after each AI update begins, so it is as fresh in an update where nobody decides as in any other ([Task Claims](./task-claims.md)). What runs before the AI, `MarkSystem` say, reads the last update's. The development check runs only in updates where a decider built it.
5. Periodic work lands in the same updates. Vision looks for every observer in one update, and spreads only the sight shapes a door asks for. Storage and crafting share updates, and construction coincides with them every 20th (all three counters start at 0); vision runs in updates 1 mod 3, so it meets them every 60th. AI timers reset in the update a colonist decides, so a landing party, and colonists that decide on one event, re-decide together every 0.5 s of play. At 10x a frame holds three or four updates, whatever falls in them. Read frame-time spikes with `ecsSystems` in `/api/metrics` rather than the average.
6. Nav costs land on the main thread outside the workers. The gather (diffing, building the rings) runs in the nav update, and the join waits for the workers when a job outlasts the time to the next update, which at 10x follows at once; an earlier query (Vision at 45, a dev route at step 3) does that waiting instead. A mesh change (a wall, a felled placed obstacle, a mesh limit) reaches queries one update after the one that gathered it, later when a budget holds it back, so routes plan on the old mesh until then. Route searches run on the route worker; on the main thread a request costs a belief copy, two locates and a label compare, and a decision's reach checks are label compares (`connected`).
7. Delays of an update and more that change outcomes. A completed action leaves the colonist idle for the rest of its update. Movement sets Arrived in one update and the AI sees it in the next. A drop reaches memory only after a vision pass; the dev `kill` route skips the drain, so code that assumes every removal is deferred is wrong. A crafted package waits up to 10 updates for its place goal. A route answer comes two updates after its request at the soonest, and the colonist stands meanwhile unless he is replanning a route he walks. The Finding a way / Re-routing label waits 3 AI updates, 0.15 s of play.
8. The collision systems push positions by the update, with no dt, so the length of an update sets how hard a crowd pushes against how fast it walks (0.1 m a stride at 2 m/s). `MovementSystem` caps a step at the waypoint, but `ActionSystem`'s 0.4 m arrival is checked after the push.
9. An update that waits for the next one costs more real time at 1x (50 ms) than a frame did, and the picture another 50 ms: a walk ordered at 1x is seen to start 0.1 to 0.2 s after the click.

## What cannot be observed

What exists: `/api/metrics` with frame time over 60 frames, the main loop's section times, draw counts, and `ecsSystems` (per-system milliseconds of the last frame's updates together, with `CollectEntities`, step 7i, after them); the `/api/state` views, `cost` (each system's time since a reset, step 7i's after them, and each colonist's share) and `decisions` (by cause, and those that changed anything) among them ([Getting the numbers](./simulation-threading.md#getting-the-numbers)); `[AI]` INFO per task switch; `[Action]` INFO per action start and completion; `[Nav]` DEBUG per route answer dropped untaken; chunk load DEBUG with its latency. `NavigationSystem::navQueryStats` counts patches and the ground, water and wall patches among them, and `NavigationSystem::routeStats` counts requests, answers, restarts, drops, slices with their work and time, and ticks held, but no view exposes either.

Nothing counts or times:

- how many colonists sit in each state he decides in every update;
- decision-trace builds and `TaskListView` rebuilds;
- claim index rebuilds, their size and time, updates with no decider and updates nobody read it in (`claimIndexBuilds` counts the builds);
- path requests by outcome (routed, waiting, blocked) and A* time;
- nav gather time per update and the main thread's wait at the join, outside the debug log;
- vision passes and observers per pass, separated from the updates it skips;
- goal polls and the goals they create or retire;
- chunk generation and placement tasks in flight;
- removals and spawns drained per update;
- the entity upload backlog, sub-region re-bakes, and template levels pending (the `uprights` view has `levelRequestsPending`);
- dev route and state-view time on the main thread.

## Not verified

- Whether menu-scene thread pools (the globe view, the decorative planet, planet generation) and the asset load thread outlive their scenes.
- Whether the replan on a nav generation move can recur every update for one mover; nothing found makes it, and nothing rules it out.

## Related documents

- [Colonist AI Behavior](../design/game-systems/colonists/ai-behavior.md#when-a-colonist-decides): when a colonist decides, for players and designers
- [Task Claims](./task-claims.md): the claim index and its freshness rule
- [Task Generation Architecture](./task-generation-architecture.md): goal systems and their polls
- [Nav mesh at variable resolution](./nav-mesh-variable-resolution.md): the patched mesh, its budgets, anchors, and routes by ticket
- [Pathfinding Architecture](./pathfinding-architecture.md): the path query
- [Vision Architecture](./vision-architecture.md): the vision pass
- [Observability](./observability/INDEX.md): the dev server, metrics, and logs
- [sim-cli](./sim-cli.md): a headless host for the same tick
