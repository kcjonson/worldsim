# Doors: technical design

**Status:** approved with its design, [Doors](../design/game-systems/world/doors.md), 2026-12-27. Built, timed (section 7.1), and played.
**Created:** 2026-12-26

How a door's state and setting are stored, what reads each, and how a door opens in a busy base without a nav patch, a rebuilt wall view, or every colonist looking again.

## 1. What a door was before this design

Checked against `main` on 2026-12-26, commit d46b5706, before any of it was built.

| Part | Then |
|---|---|
| Record | `construction::Opening` (`libs/sim/construction/ConstructionWorld.h`) holds the wall, the place along it, type, material, thickness preset, and blueprint or built. No open, closed, or lock |
| Sight | Passes through every built door, always. `materials.xml` gives Door `transparentToSight` true, and `structureOutline` (`libs/sim/vision/globe/StructureOutline.cpp`) cuts the wall's sight outline at every built opening of such a type. The opening's own two faces are kept in `outline.openings` whatever the flag, which is how a colonist comes to know the door |
| Player visibility | The same shape colonists see by (`VisionSystem::sightShape`), so the player sees through doors too |
| Nav | A built door's stretch of wall is a blocked face tagged with the opening's id. A search crosses it when the mover knows that opening (`traversable`, `libs/geometry/nav/PathSearch.h`); a search on the truth always does. Component labels read every wall as open |
| Collision | `WallCollisionSystem` lets a body through any built door's span |
| Reach | `NavigationSystem::wallBlocksReach` lets an arm through every opening with `transparentToSight` |
| Way out | `WallSides.cpp` joins the ground on both sides of a built door |
| Rooms | `RoomDetection.cpp` doesn't read openings: a wall with a door in it encloses |
| Drawing | The leaf is always drawn in its notch, and the notch is part of the graph's `shapeHash` |

All of these work themselves out again when `ConstructionWorld::version()` moves. **So a door opening or closing must never move `version()`.** One that did would compare every structure in nav's feed, rebuild every footprint in player visibility, resolve every wall graph for drawing, and rebuild the sight of every colonist in the world.

## 2. Where it's stored

**The setting** is a field on `Opening`: `DoorSetting { Ordinary, AlwaysOpen, LockedClosed }`, `Ordinary` by default. It is kept through a wall split and a foundation merge as `type` is, and belongs in a save when there is one. Its setter moves a counter of its own, `doorSettingVersion()`.

**The state** is worked out by the sim and is never saved. A new `DoorSystem` holds it by opening id, for built pathable openings only, with the tick each door was last needed and a revision that moves when that door opens or closes. It also keeps which doors changed last (`changedSince`), so sight goes through those alone, and through every door only when one comes or goes. A door just built or loaded starts closed, or open when it's always open or a body is in it. `stateVersion()` moves when any door opens, closes, comes, or goes.

What the player is shown is not that state but the one a player colonist last saw ([Player visibility 3.6](./player-visibility.md#36-things)): drawing and the cover read `PlayerVisibilitySystem::showsDoorOpen`.

The definition's flag keeps its name and changes its meaning: `transparentToSight` says whether sight passes **when the opening is closed**. Door becomes false. Window stays true, since it never opens, and a glass door later is a door with true.

| Reader | Reads |
|---|---|
| Sight, later light and smell | the state |
| Drawing, the cover | the state as the player last saw it |
| Nav, stand points, reach, way out | the setting |
| Wall collision | both, as `DoorSystem` has taken them up. To a person, locked and closed: solid. To an animal, anything not always open: solid. Anything else: clear |
| Rooms | neither |

Nav never reads the state. An ordinary door is a way through whether or not it's open just now, so people coming and going never touch the mesh or a route.

## 3. Opening and closing

`DoorSystem` runs before `VisionSystem` (priority 45), on where bodies stood at the end of the tick before.

A door is needed while either holds:

- a person's disc meets the doorway's footprint, or an animal's does while the door is already open: an animal opens no door by touching it, and no door closes on one
- a mover's route crosses it, the crossing is ahead of them, and they are within `openAheadMeters` of its near face, or their body's radius and one update's walk if that is longer, so that nobody fast has an edge in a shut door

A locked door counts the first only, and only while it's still open: a body in the doorway when the lock is put on holds it open until they are out, and once shut, nobody who touches it opens it. An animal's route is listed as anybody's is, so that a change of setting can find who is on the way, but opens nothing. An always-open one is always needed.

To an animal's body every door that isn't always open is wall, even one standing open for a person. When a door stops being always open, or is finished with an animal in it, it stays clear to animals until none is left in the doorway, so that nothing standing there is pushed out.

A door opens in the tick it's first needed. It closes once it hasn't been needed for `holdOpenSeconds`, in seconds of play, in which people walk, and not on the clock that runs the days, **and** everybody awake has looked since it was last needed, so a door is seen open by the look that ends the walk. Each observer looks every 3 updates (0.15 s of play), well inside the hold. Both numbers go in the construction config, starting at 0.5 m and 1.0 s.

A route that lands is given the list of doors it crosses, each with its leg. A mover then checks the distance to the next door on their list, once a tick, and never searches for doors. Built doorways stand in a `SpaceGrid` that changes only when a door is built or taken out, and each body asks it once a tick, so a person pushed into a doorway opens it too. Nothing here depends on the camera.

Under [Simulation threading](./simulation-threading.md) the counts are its 50 ms ticks, the changes are made in Commit, and a door's change is published at once, as that design has it for walls and doors.

## 4. Sight

**The leaf is a body of its own.** The wall's outline is cut at every built door and never changes when a door does. A closed door whose definition isn't transparent adds one opaque body to `SightBodies`: the opening's footprint, from jamb to jamb by the wall's own corners, so that no line slips between leaf and wall. The ends the two share are inside the solid and no look reads them, so a shut door costs a look its two faces and nothing more. It is opaque whatever its size, as the pieces that join two walls are. Opening the door takes the body out. That is four edges in or out of the grid, with no outline worked out and no other body touched. A wall that is built or taken down leaves the doors of walls it doesn't touch as they are. The faces a colonist knows a door by stay where they are, so a closed door is still learned by its own face being seen, and never by its wall.

**Only those who see it look again.** `VisionSystem` now rebuilds every observer when `wallSight.generation()` moves. A leaf doesn't move it. Instead each build records the doors that its polygon meets, taken before forest thins it, with each one's revision. On a pass, an observer is due if any of those revisions has moved. That covers every case: a door opening was a face they could see, and a door closing was a gap they could see into. A door out of their sight can't change what they see.

**Many at once are spread.** Looks that only a door asks for are taken 6 an update, nearest to the door first. A big crowd's go on past the next pass: those an earlier pass asked for come before any newer ones, so a door that never rests leaves nobody waiting. Each observer looks in his own turn, every third update, and the next pass is his own. A door shuts only once everybody awake has looked since it was last needed and has taken in what he saw; one who wakes or comes looks at once, so he neither keeps it open nor is counted before he has. Any other reason to rebuild is served at once, as now.

**The sweep of a walk.** Player visibility fills in what was seen between two looks by building sight at points along the walk, some ticks after the look (`SeenArea::queueSweep`). By then the door they walked through may have closed, and a point in the doorway would be inside the leaf. So a sweep carries the ids of the doors he saw open at his looks, and builds with those leaves left out. A door that was open for only part of the walk counts as open for all of it, which can add ground a few ticks early and never takes any away.

`SeenGround` only grows, so a closing door costs it nothing.

## 5. Nav, collision, and reach

A lock is a rule for the search, not a change to the mesh. The nav system keeps a sorted, shared, unchanging list of locked opening ids (`nav::ClosedDoors`), made again when `doorSettingVersion()` or `version()` moves or a thing starts or stops holding a door open (section 5.1), between two slices of the route worker and never in a pause, and every search is handed the list as it stood when it was asked for. `traversable` refuses a face whose opening is on it, for the truth and for a belief alike. A wall the mover hasn't seen stays open to them, so they can still set off for a wall they don't know of and learn of it there. Nothing in nav reads whether a door is open or closed.

- When the list changes, every search under way and every answer not yet taken is dropped, and whoever asked finds the ticket dead and asks again from where they stand. A search can't be put right by starting it again: its goals were picked by the old list, and its start is old too.
- Locking stops whoever has the door still ahead on their route, by the list from section 3. They stand until they have another route, since walking on would take them into the doorway. Everybody else's route stays current. It moves `generation()`, as taking a door out does.
- Unlocking moves `connectivityEpoch()`, as adding a door does, so a "no way" they remember is dropped by the rule already in place ([AI behavior](../design/game-systems/colonists/ai-behavior.md)).
- Animals open no doors: an animal's search is handed a second list, of every door not set to always open, and an animal's route never opens one. What this section says of a locked door holds for an animal and any door on its list, but for stand points and reach, which are a person's.
- Component labels stay as they are. They read every wall as open and promise nothing.
- Whoever has any part of their body in a doorway as it is locked goes on through it or back, as they choose: until they are out of it, their own searches are handed the list without that door. The same goes for somebody shoved into a locked doorway. No other search may enter, though the door still stands open. Once they are out it is locked to them too.
- Nobody stands about in a locked doorway. A person who has any part of their body in one and isn't walking a route is walked straight out of it by `MovementSystem`, at their own pace, to the nearer side, or to the other when they fit only there (`NavigationSystem::stepOutOfLockedDoorway`). Their task isn't touched, so work on the door goes on from beside it. It covers somebody the player controls, and one shoved in while another still holds the door open. One boxed in on both sides holds it open until there is room or he is given a way out, and so does an animal until it walks on.
- Collision treats a locked door as wall only once its leaf is shut, so nobody is squeezed out of a doorway.
- Stand points treat a locked door as solid wall, so work on it is done from beside it, on either side.
- `reachSpans` takes the pathable openings that aren't locked, and of the others the transparent ones. A door's `transparentToSight` is not read for it.
- The locked or unlocked doorway goes out with the boxes of the landed patches (`takeLandedPatchBoxes`), so what stands by it is looked at again.
- `WallSides` doesn't join the ground across a locked door.

### 5.1 Doorways kept clear

What lies in a built door's doorway is carried off by the code that clears building sites, `RegionClearing` ([Region marks](./colony-orders.md#region-marks-clearing-through-marks)). Until it's gone the door's setting is taken as always open, whatever it is, by `DoorSystem` and, through `heldByThings`, by `nav::ClosedDoors`, so sight, bodies, routes, reach, stand points, and animals all follow from section 5's rules. A thing holds a door while the ground it is drawn on, which `PlacementSystem::groundCoveredBy` gives, overlaps the doorway. Each update compares every pile and crate with what it was and looks up only those that came, moved, changed in size, or were lifted or set down against the doorways, and all of them when a doorway changes (`DoorSystem::lookAtThings`). `WallSides` goes by the setting alone: a wall is not finished round somebody because a pile holds a locked door open for now. Ground drops and crates set down keep off doorways as they do off sites (`ecs::builtDoorways`), wherever there is other ground.

## 6. Drawing

[Walls with height, section 7.10](./rendering/walls-with-height.md#710-open-doors) is how an open door is drawn: clear from the ground to its head, with a jamb each side and the wall standing over the head in the full-height view. A door is drawn in the state the player last saw it in (`PlayerVisibilitySystem::showsDoorOpen`).

A flag in the graph's `shapeHash` would rebuild the whole graph's view on the main thread each time anybody used a door, so the state is in no hash or key:

- each view is built with every door shut, and holds beside that what is drawn of each doorway while its door is open
- a frame draws a shut door's ranges of triangles or its open ones, in the depth strips they stand in, by the state shown
- where walls are drawn as lines, a door's band is left out while it is open, and in the full-height view the wall's face under its head is too

The leaf alone can't be the part that is drawn or skipped. The outline, the highlight, and the cap turn in along a clear doorway's jambs, and at a shut door they run past it or step in only as far as its leaf. A leaf laid over a clear doorway would leave the jambs' lines showing at its ends, and a shut door would not look as it should. So the wall just round the door changes with it.

A locked door's mark is an overlay, in no wall view: `LockMarks` draws a padlock over the world each frame, so locking a door moves no key and no version. It marks a built door set to stay locked wherever its leaf is drawn shut: the doorway's ground is in the seen record, and the door wasn't open when last seen. Below zoom 10 no door has one. Seeing part of a wall enters all its pieces, so a door nobody has looked at can carry a mark, as it does its leaf; that gives nothing away, the lock being the player's own order. A door last seen open and locked out of sight gets its mark when somebody next sees it shut. The mark stands on the leaf's top with short walls and on the leaf's face at full height, or on top of the wall over the door where the wall runs so far up the screen that the face is narrower than the mark. It is 10 ui px at every zoom that has it.

A door's panel has its setting as three choices of one click each, on a blueprint too, and once it's built a Door row that reads Open or Closed. The row and the mark read `showsDoorOpen`, never `DoorSystem`.

Shadows, when they come, read the same state: a closed door casts as wall, and an open one lets light through by the window rule with its sill at 0.

## 7. What it costs

A look costs a few tenths of a millisecond by houses, by how many walls are in range.

| Event | Work |
|---|---|
| A door opens or closes, nobody in sight of it | one body in or out of a grid |
| The same, seen by `n` observers | the above and `n` looks, 6 an update |
| 50 observers all in sight of one door | 50 looks, which is why section 4 spreads them, over 9 updates |
| The player changes a setting | the locked list, and new routes for those walking through that door |
| A door at rest | nothing |

Neither state nor setting costs a nav patch, a room detection, or a wall view.

### 7.1 How it's measured

On an idle machine, 2026-12-27: with 50 colonists in the street in sight of a door that opens or shuts each tick, the worst frame is 1.06 ms, under the limit of 2. The tick in which a wall is finished takes 1.93 ms, against 1.63 on `main` before it. That was with 2 looks a frame, and a frame was an update.

**By count**, in unit tests, so that a slow machine can't fail them: over a colonist walking through a door and it closing behind them, `ConstructionWorld::version()` and the count of nav patches don't move, `viewBuilds` doesn't move, and `polygonBuildCount()` rises only for observers who see the door.

**By time**, in the benches, on `main` and the branch, on a machine that `machine-load.mjs` calls idle or mostly idle:

- `BM_SightTickDoor`, beside `BM_SightTickWallBuilt`: a house's front door opened or shut each iteration, with 0, 1, 10, and 50 colonists in the street in sight of it, timing the whole pass and its slowest update. The first should be too small to matter, and the last should stay under 2 ms in any one tick
- `BM_PlayerVisibilityRooms`, whose colonists already walk from room to room through doors, with `DoorSystem` running. Closed doors shorten what most looks see, so its mean should not rise

**In the game**, `node scripts/perf.mjs capture --view town`, 60 buildings with a door each and colonists walking in and out, against `main`, by the rules in the [testing README](../testing/README.md#performance). It needs a fresh launch each time. The nightly batch leaves `town` out unless it's named, so the sight and drawing tasks name it.

## 8. Proof

**Unit tests**, merged into the suites that already cover each path:

- `DoorSystem`: opens for a route through it and not for one past it; stays open for a body in it, two passing, or a stray; closes after its hold; always open; locked with someone in it; a setting changed while paused
- `VisionSystem`: a target behind a closed door isn't seen, and is once it opens; an observer in the doorway sees both rooms; a closed door is learned from its own face and not from its wall; an observer with no sight of the door doesn't rebuild
- `WallSight`: no line passes between leaf and jamb, for each wall thickness and angle, and at every place in `WORLD_TEST_PLACE`
- `PlayerVisibilitySystem`: a walk through a door that closes behind the walker leaves no gap in the seen ground
- `NavigationSystem`: no way through a locked door, and one again when it's unlocked; a route under way asks again when its door is locked; a start in a locked doorway gets out; a stand point beside a locked door; reach through an ordinary closed door, and not through a locked one
- `WallCollisionSystem`, `WallSides`, and the wall view: a locked door is solid, is no way out, and its state rebuilds no view
- `ConstructionWorld`: the setting survives a split and a merge (the merge in `FloorMerge`)
- `LockedDoors`, `LockMarks`, and the opening's panel (`SelectionAdapter`): which doors are marked, where, and from what zoom, and what the panel shows

**Scenarios.** [`60-doors.md`](../testing/scenarios/60-doors.md), played: watch a room go dark behind a closing door, walk a colonist through at 1x and 10x, pass two in a doorway, keep one open, lock one with a colonist walking toward it or standing in it, unlock, take a locked door down. The steps that counted on seeing through a shut door changed with it: 14 (31 to 33 and 38, light through the door), 04 (25 to 40), 26, 31 (the door and doorway steps), and 42 (the opening's panel).

**Dev routes.** A `/api/dev` verb sets a door, and a `/api/state` view lists each door's id, place, setting, and state, so that a scenario needn't judge by eye. A recorded game (`--record-orders`) writes a door's setting as an order, `door`, and the construction checksum takes it in.

## 9. Order of work

Small tasks, each leaving the game whole. 1 to 6 are built. Of 7, the scenario and docs are written; the scenario run and the `town` capture are still to come.

1. The setting on `Opening`, its counter, kept through splits and merges, with the dev verb and state view.
2. `DoorSystem`: the state, and the doors a route crosses. Nothing reads it yet but the state view.
3. Open doors drawn, with the leaf as its own range.
4. Sight: the leaf as a body, the local rebuild, the spread, the sweep, `transparentToSight` and reach. The reported fault, seeing through shut doors, is fixed here, and `Keep open` works through the dev verb.
5. Locks in nav, collision, stand points, reach, and way out.
6. The panel's control and the lock's mark.
7. The scenario, the `town` capture, and the docs moved from planned to built.

2 needs 1, and 3 needs 2. 4 needs 3, so that by the time a shut door stops sight, the player can see which doors are open. 5 needs 2, and can run beside 3 and 4. 6 needs 3 and 5, and 7 needs 4 and 6.
