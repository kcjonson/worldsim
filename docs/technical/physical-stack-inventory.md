# Physical Stack Inventory

**Status:** implemented 2026-06-26 (phases 0-5; PRs #224/#228/#230/#232/#233). Phase 6 (per-stack container UI) deferred — see dev-log `entries/2026-06-26-physical-stack-inventory.md`.
**Next:** [items that are their own thing](#items-that-are-their-own-thing), built 2026-12-22: goods move by one path, each such item has its own id, and the panels and the dev API show it.
**Supersedes:** the reverted "honor item stackSize in Inventory.addItem" chore (PR #219), which capped a *container's* total at the item stackSize and stalled construction. This does it as a structural model change instead.

## Goal

A **stack** is a first-class physical unit: one material, quantity in `[1, material.stackSize]`. The constraint is universal — hands, backpacks, shelves, storage containers, build sites, ground piles. There is never more than one stack's worth of a material in a single stack *anywhere*; more than that is more stacks, each taking a slot. What a colonist can carry of one material is the smaller of carry-weight and what fits in their hands/slots — weight or count, whichever comes first.

Produce and seed are counted by mass ([Plants and produce are stands](../design/game-philosophy.md#plants-and-produce-are-stands-not-individuals)). A mass-counted stack stores its mass in kg, held to 1 g, and for a mass-counted item `stackSize` is a mass cap in kg: the most one stack of it holds. Count-based items keep integer quantities.

## Why it's structural

Today `Inventory.items` is `unordered_map<defName, quantity>` — exactly one total per material — and a single per-container `maxStackSize` clamps that total. The item's own stackSize is parsed but unenforced. That model literally cannot represent "5 stacks of 40 wood in a storage container," and the naive enforcement (clamp the total at 40) breaks build sites, which hold a whole manifest in one oversized slot (`maxStackSize = 100000`). The map has to become slot-based.

## Stack sizes (per material, from the item def)

| Material | stackSize | mass (kg) | two-hand |
|---|---|---|---|
| Wood | 40 | 2.5 | yes |
| Berry | 200 | 0.15 | no |
| Stick | 100 | 0.5 | no |
| SmallStone | 10 | 1.5 | no |
| PlantFiber | 20 | 0.1 | no |
| AxePrimitive | 1 (tool) | 1.5 | no |

Parser/struct default is 1 (unstackable). Every haulable item must declare a stackSize; SmallStone/PlantFiber are current values, open to tuning.

## Model

### Container = slots
A container holds N slots; each slot is one stack; multiple slots may hold the same material. Capacity is a **slot count**, not a type count. The per-container `maxStackSize` field is removed — the item's stackSize is the only per-stack cap.

| Container | slots | notes |
|---|---|---|
| Colonist backpack | 10 | weight (`carryCapacityKg`) usually binds first |
| Shelf | 20 | accepts Tool, and Waste where the player ticks it |
| StorageBox | 50 | accepts RawMaterial; up to 50 stacks (e.g. 2000 wood) |
| Build-site delivery | sized from manifest | `sum_i ceil(required_i / stackSize_i)` + headroom; retires the `100000` hack |

### Carry (hands)
A two-hand armful is one stack of `min(weight-fit, stackSize)`. For wood, weight binds (~14 at 35 kg / 2.5 kg). A one-hand material in the backpack is one stack per slot (≤ stackSize); total carried is the sum across its slots, weight-bounded.

### Ground piles
A loose pile (`ResourceStack` entity) is one stack ≤ stackSize. A colonist getting rid of something puts it in storage within reach first; what's left drops. A drop tops up same-material piles within 1 m to stackSize, then spawns the rest as pile entities, each ≤ stackSize, on spots clear of every nearby pile and packaged crate by both footprints plus a gap (see `bulk-materials-carry-and-felling.md` §6). (Does not trigger for wood today — fell remainders are ≤ 16 — but the model requires it.)

## Data model changes

### `Inventory.items`: map → slot list
Becomes an ordered slot collection (`std::vector<ItemStack>`), each entry one stack. Reimplement, keeping every public contract:
- `addItem(goods)` — top up existing non-full stacks of the item to stackSize, then open new slots until capacity; give back what didn't fit.
- `getQuantity(defName)` / `hasQuantity` — sum across all stacks of the type.
- `removeItem(defName, qty)` — drain across stacks, erase emptied slots; give what was taken as `Goods`.
- `canAdd` / `addableCount` — sum stack headroom + free-slot capacity.
- `hasSpace` / `getSlotCount` — slot-based (used slots vs `maxCapacity`-as-slots).
- `maxCapacity` is the slot count; remove `maxStackSize`.
- `getAllItems()` for display aggregates per type (show "Wood x46", not two rows).

### `StructureBlueprint.delivered/required`
Stay as totals. **Superseded:** a later refactor made `delivered[]` the authoritative tracker (`StructureBlueprint::recordDelivery`); build sites carry no Inventory and `reconcileDelivered` is gone. `materialsComplete()` unchanged.

### Build-site delivery inventory
**Superseded:** build sites no longer carry a delivery Inventory. `applyPut` records straight onto `delivered[]` via `recordDelivery` (capped at the requirement; the surplus stays in the colonist's hands); `slotsForManifest`/`createForBuildSite` were deleted.

### Ground-pile drop
`GameScene` drop-resource callback splits a `> stackSize` quantity into multiple `ResourceStack` entities on the ground nearby.

## Blast radius (from code research)

**Must change:**
- `Inventory.h` — the eight methods that touch `items`.
- `StorageGoalSystem.cpp:51` — `items.size()` as used-slots → the new used-slots accessor (this one silently mis-counts otherwise).
- `CraftingAdapter.cpp:37` — iterates raw `.items` → iterate the new structure.
- `InventoryMass.h` `cargoUnitsThatFit` — the `maxStackSize` clamp → item stackSize (weight is the real bound anyway).
- `DrawingSystem.cpp` ×3 + `DevCommandHandler` — build-site delivery sizing.
- `GameScene` drop-resource callback — pile split.
- Tests: `Inventory.test.cpp`, `ActionSystem.test.cpp` (armful/storage-overflow), `ConstructionSystem.test.cpp`, `AIDecisionSystem.test.cpp`, `InventoryMass.test.cpp` (raw `.items["Stone"]` write).

**Safe** (route through `getQuantity` / `availableQuantity` / `addItem` / `removeItem` / `addableCount`, so they hold once those aggregate across stacks): HarvestActions, HaulActions, CraftActions, NeedActions, AIDecisionSystem, UI display via `getAllItems`. The two-hand hand-mirror machinery in `InventoryMass.h` is independent of `items` and stays untouched.

## Implementation phases

0. Inventory slot model + accessor reimplementation, behavior-preserving for single-stack cases; full unit coverage (spill-on-add, drain-across, aggregate-read, slot accounting).
1. Container capacity as slots (colonist/storage container); remove `maxStackSize`; update `StorageGoalSystem`, `CraftingAdapter`, `cargoUnitsThatFit`.
2. Build-site delivery sized from manifest; verify a large foundation completes (the regression the chore caused).
3. Ground-pile cap + multi-pile drop split.
4. Hand armful stackSize clamp (no-op for wood; correctness for light/future materials).
5. Per-material stackSize values into the asset XML (Berry 200, Stick 100, the rest).
6. UI display aggregation; migrate tests.

## Acceptance

- No stack of any material exceeds its stackSize anywhere — hands, pack, shelf, storage container, ground.
- A storage container holds multiple stacks (50-slot storage container → up to 50 wood stacks); a colonist's wood armful is `min(weight, 40)` (~14 today).
- A 200-wood foundation accumulates wood across delivery slots and **completes** — no AwaitingMaterials stall.
- Felling a yield > one stack drops multiple piles, each ≤ stackSize.
- Deposit spills wood across stacks; haul / craft / build read totals correctly through `getQuantity`.
- engine-tests green; the full carry → fell → pile → haul → store → craft loop runs end to end.

## Deferred / open

- Pile placement rule for overflow drops (free ground nearby; pile *merging* stays deferred).
- Per-container category acceptance + slot reservation (out of scope).
- Per-stack display inside containers (today the panel shows "N slots"); display-only, later.
- Final stackSize tuning for SmallStone / PlantFiber and any new materials.

## Items that are their own thing

**Status:** built 2026-12-22, in the three [steps](#build-steps) below. Ticket: WOR-1585 "Items that are their own thing: one coat keeps its material and owner wherever it goes".

An item in a hand, belt, pack, or container is a name and a count (`ItemStack` in `libs/sim/ecs/components/Inventory.h`). A garment needs its own material and owner, and a tool its own owner ([clothing](../design/game-systems/colonists/clothing/garments.md#a-garment-is-a-thing), [ownership](../design/game-systems/colonists/ownership.md)). This section covers where that data lives and how it moves with the item. Who may use an owned thing, wearing, and choosing cloth belong to the tickets that follow.

### Which items

An item whose definition says `<stackSize>1</stackSize>` is a **unique item**. It never shares a stack, so there's nothing to gain by counting it, and no new flag is needed. A definition with no `<item>` block isn't one (furniture is already an entity).

Shipped definitions that qualify today are AxePrimitive, Carcass, and every garment. A Carcass gains nothing yet, but one rule with no exceptions is simpler than a list of categories, and freshness can use it later.

The validator refuses a tool whose `stackSize` isn't 1, since it couldn't have an owner, and a construction material whose `stackSize` is 1, since a site records deliveries as totals. The garment loader (`loadGarment`) refuses a garment that isn't an item of the Clothing category, stacking to 1 and held in one hand.

### What it is

Each unique item is an entity that only holds data. It has a `UniqueItem` component (`defName`, `material`, later wear and quality), and when somebody owns it an `Owner`. It never has a `Location` or an `Appearance`, so drawing, sight, selection, and collision never meet it.

What moves is its id. The place that has the item holds the id:

- an `ItemStack` gains `uniqueItem`, which covers hands, belt, pack, what is worn, storage containers, and a station's store
- a pile's `ResourceStack` gains `uniqueItem`; the pile is still spawned and removed as it is now, and is only the place
- goods on their way (below) hold it, including a drop waiting for the end of the tick

Reasons:

- Beds and storage containers are entities, so one `Owner` component serves all three.
- An outfit that asks for one particular coat can keep its id. Ids carry a generation, so a coat that no longer exists reads as gone and never as another coat.
- Claims can already name an entity (`ClaimTarget::entity`).
- A path that forgets the id leaves something a check can find. A forgotten value would turn into a blank, unowned coat, and nothing would notice.
- The pile keeps its life cycle, so nothing has to gain or lose a `Location` while a system is walking those pools.

The main alternative is to carry the data in the stack: material, owner, and a serial number inside `ItemStack`. Nothing would need creating or destroying, and tests without a `World` would stay as they are. But every path below changes just the same, ownership is stored two ways, finding one exact item means a search, and a copy or a loss is silent.

An entity that is the coat and also lies on the ground was the other option. It would add and remove `Location` and `Appearance` on every pickup and drop, which has to wait for the end of the tick, and it would need a second way to lie on the ground beside piles.

### Moving goods: one path

A move used to be two steps, a count removed here and a count added there, and several places wrote the new copy before clearing the old one. That's harmless for a count and wrong for an id. Every move now takes, then puts, then settles what didn't fit.

`Goods` is what is taken and put: a definition name, a quantity, and one id per unit when the item is unique. Units of a unique definition without their ids, or ids on a counted one, are an assert in Debug. It can be moved but not copied, and can be split. Taking from an inventory returns `Goods`, and adding takes `Goods` and gives back what didn't fit. Destroying `Goods` that still hold any unit is logged as an error in every build and is an assert in Debug, so a path that loses goods shows up before there are ids to lose; goods that can't land, because no drop callback is set, are spent with a warning. Only `makeGoods` and the functions that lift units out of a slot, a pile, or a site's deliveries can fill `Goods`.

There are three ways to get or get rid of goods that aren't a move:

- `makeGoods(world, defName, quantity, material)` is the only place items come into being: craft outputs, harvests, a thing picked up from the placed world, a kill's yield, a torn-down structure's salvage, a new colonist's clothes, a behavior's spawn into the hands, and the dev give verb, which asks what fits (`giveRoom`) and makes no more. It creates the entities.
- `spend(world, goods)` is the only place they end by being used: craft inputs, food, and what a building site takes, which it keeps as totals. Goods with nowhere to go end there too: no drop callback, or drops still queued as the scene exits. It destroys the entities.
- A destroy observer ends what a destroyed holder still has, so nothing is left behind. The crate a killed colonist carried is the exception: it is furniture of its own, so it is set down by where they stood (`setDownPackage`), with its placement still to do.

Two things look like items and aren't. While someone carries a crate both hands show the furniture's name (`liftPackaged`, `setDownPackage`, `applyInstall`), and the dev give verb writes a building site's deliveries straight onto its totals. Neither passes `makeGoods`. The validator refuses furniture that has an `<item>` with a `stackSize` of 1, so a crate's name never stands for a unique item.

Creating and destroying these entities inside `ActionSystem::update` is safe. Its loop walks the pools of Location, Task, Action, NeedsComponent, Memory, and Inventory, and a unique item is in none of them. `applySpawn` already creates entities there.

### Every path

`Inventory` functions are in `Inventory.h` and `InventoryMass.h`. Files are under `libs/sim/ecs` unless they start with `apps`.

| Path | Where | With unique items |
|---|---|---|
| Hands, belt, pack | `addItem`, `removeItem`, `pickUp`, `putDown`, `stowToBackpack`, `stowToBelt`, `removeFromHands`, `removeShared`, `takeItem`, `addArmful`, `stowHeldOneHandItemsToFreeHands`, `giveItemToColonist` | take and give `Goods` |
| Storage container to colonist | `systems/action/HarvestActions.cpp` `takeFromSource`, withdraw branch | what doesn't fit goes back as the same goods |
| Pile to colonist | same, loose pile branch | the id leaves the pile as its quantity reaches 0, before the pile is removed |
| Placed world to colonist | same, pool and single-shot branches; `WorldSource.cpp` `takeWorldSource` | the item is made as it's picked up; a placed thing has no data before that |
| A tool fetched for a cut | same file, `seat`, with `seatOneHandItem` (`InventoryMass.h`) | moved to a hand, the belt, or the pack whatever it weighs; a shared one becomes the taker's, unless they own one of its type already |
| Kill yield | `systems/action/HuntActions.cpp` `applyKill` | made there, then dropped |
| Colonist to storage container, station, or site | `systems/action/HaulActions.cpp` `applyPut` | moved, and what the target has no room for stays where it is; a site only takes counted materials |
| Hands cleared for a load, a crate, or sleep | same file, `stowHeldToolsForArmful`, `clearHandsForTwoHandedPickup`, `clearHandItem`, `setDownForSleep` | moved |
| Craft | `systems/action/CraftActions.cpp` `applyCraft` | inputs spent, outputs made; furniture still comes out as a crate, and a tool goes to storage or the ground, not to the crafter |
| Eating and spawning into hands | `systems/action/NeedActions.cpp` `applyConsume`, `applySpawn` | spent, made |
| Making room to eat | `FoodServices.cpp` `makeRoomToEat` | shared goods are put away, and what somebody owns moves to the belt or a hand |
| Put away nearby or drop | `StoreOrDrop.cpp` `storeOrDrop` | takes `Goods` |
| Interrupted, abandoned, or unwanted carries | `systems/AIDecisionSystem.cpp` `handleChainInterruption`, `setDownAbandonedCargo`, `putDownUnwantedArmful`; `systems/action/ChainRunner.cpp` `keepLeftTool`, `dropTaken`, `dropOnGround` (also called by `systems/LowMoodEpisodes.cpp`) | moved |
| Landing on the ground | `DropResourceCallback.h`; `apps/world-sim/scenes/game/GameScene.cpp` `PendingSpawn`, `drainDeferredEdits`; `apps/world-sim/scenes/game/world/placement/PlacementSystem.cpp` `dropPiles`; `WorldSource.cpp` `makeLoosePile` | the queue holds `Goods`; a unique item always opens its own pile |
| Piles moved off a site completed at once | `systems/ConstructionSystem.cpp` `movePilesOffSites` | the id is lifted out before the pile goes, and dropped again with it |
| Carryable things cleared off a building site | same file, `removeStaticsFromSites` | made there, then dropped |
| Materials returned by a site | same file, `dropDelivered`, `dumpDeliveredToGround` | counted only |
| Salvage of a torn-down structure | `apps/world-sim/scenes/game/GameScene.cpp` `structureDeconstructed` | made there, then dropped; counted only |
| Leaving the game with drops still queued | same file, `onExit` | spent |
| Crates | `systems/action/HaulActions.cpp` `liftPackaged`, `applyInstall`; `SetDown.cpp`; `PlacementSystem::spawnCrate` | unchanged: a crate is the furniture's own entity, so its owner stays on it |
| Worn | `Wearing.h` `putOn`, `takeOff`, `dressIn` | what clashes comes off as goods, for the caller to put somewhere |
| Clothes put on, taken off, and put away | `systems/action/DressActions.cpp` `applyWear`, `applyUndress`; `systems/action/HaulActions.cpp` `applyPut` | moved by id, still its owner's; where it goes is `WhereItGoes.h` |
| Packs and armour laid by to sleep | `systems/action/DressActions.cpp` `layGearBy`, `settleLaidByPacks` | each a pile of its own, still its owner's; what is in the pack goes with it (`LaidByPack`) |
| Claims and demand | `systems/ChainClaims.cpp`, `WorkServices.cpp`, `GoalTaskRegistry.cpp` | counts of shared goods; an item fetched by its id is claimed by its id |
| Finding things | `systems/ChainOptions.cpp` `listStorageContainers`, `collectWorkItems`; `systems/ColonyStock.cpp`; `libs/sim/queries/QueryEvaluator.cpp` `readClaims`, `storageContainerOf` | shared goods by name; an owned item is a row of its own, for its owner only |
| Colonist or container gone | `World::destroyEntity`, reached by the dev kill verb through `destroyWorldEntity` | the destroy observer ends what it held, and shares what a colonist owned |
| Leaving the colony | `ColonyMembership.cpp` `leaveColony` | they keep what they carry, and what they leave behind is shared |
| Dev verbs | `apps/world-sim/scenes/game/dev/DevCommandHandler.cpp` give and spawn | give makes goods and gains `madeOf=`, as putting on a new garment with `wear` does; spawn is unchanged, since what it places becomes an item when picked up |
| Lists on screen | `SelectionAdapter`, `CraftingAdapter`, `ResourcesAdapter`, `ColonistDetailsModel`, `StorageConfigDialogModel` under `apps/world-sim/scenes/game/ui` | totals stay; `getAllItems` gives each unique item its own row |

Nothing in the game removes a colonist yet; only the dev kill verb does, and what they carry is lost with them, as it is today. When death is built it has to drop what they carry before the entity goes.

### Owner and material

`Owner` holds one colonist's id, and whether the player gave it to them, and sits on the unique item, the bed, or the storage container. No component means shared. It's changed only by adding and removing the component, which the destroy observer does when a colonist goes, so `World::revisionOf<Owner>` tells the storage list when to rebuild. A pile isn't owned; what lies in it is, and `ownerOf(world, entity)` reads through a pile to its item.

`material` is the definition name of the item it was cut from, such as Reed Cloth, or empty for something like an axe that's made of several.

There is no pointer from an item back to its place. That would be a second record to keep in step, and only a screen listing what somebody owns needs the answer. It can look through the holders.

### Worn

What a colonist has on is `Inventory::worn`: one stack a garment, innermost first, no two clashing. It isn't carried, so no count, slot, mass, or free hand includes it. It is a place like the others to `forEachPlacedStack`, the faults, and the destroy observer (`ItemPlace::Worn`).

`Wearing.h` has the only two ways on and off. `wouldComeOff` says which garments one clashes with, before anything moves. `putOn` dresses a colonist and nobody else, keeps what a garment goes on for with it while it is on (`UniqueItem::putOnFor`, an `outfits::PutOnFor`), keeps to the clothing slots with `assets::putOn`, makes the garment the wearer's, and gives back what came off. `takeOff` gives back the one garment, still theirs. Neither decides where it goes next: for a colonist changing clothes `whereItGoes` does ([Changing clothes](./queries-and-chains.md#changing-clothes)).

A pack lying beside its sleeping owner has what was in it on its own item entity, as a `LaidByPack`. Its owner takes things out of it as out of a storage container (`listOwnPack`), and nobody else sees into it, but for whoever the player gives a tool in it to, who can come and take it. Any other thing in it that is given to somebody else, or a tool not yet fetched, goes down beside it once its owner is up (`AIDecisionSystem::setDownWhatIsNotHisToKeep`). Nothing is stored in it, and the colony's stock leaves it out. `forEachPlacedStack`, the faults, and the destroy observer cover it, as the pack of the item that holds it. `ActionSystem::settleLaidByPacks` empties it each tick its owner wears the pack again, or it is theirs no longer ([Gear laid by to sleep](./queries-and-chains.md#gear-laid-by-to-sleep)).

A garment stores no colour. `assets::garmentColors(registry, garment, material)` works them out from the two definitions wherever a look is made: main is the material's colour, and the others are shades of it or fixed ([Garments](../public/data/garments.md#what-it-is-made-of)). With no material, or one that is gone from the definitions, main is a magenta no cloth has, and the log says so once for each garment and material. A `WornLooks` names each garment and its material. Neither changes once a garment is made, so what draws a colonist compares the ids it has with the ids worn (`wearsExactly`), and reads names only when they differ.

A garment that lands on a colonist is made of what the wardrobe drew for it. A crafted one is made of the cloth its craft settled on ([Recipes with a choice of material](./crafting-provisioning-architecture.md#6-recipes-with-a-choice-of-material)).

On the ground a garment is a pile of one, drawn as its front view with nobody in it, in the colours of what it is made of ([Garments drawn on slots](rendering/garment-slots.md), section 8). Colonists change clothes when told to, and only the dev verb `dress` tells them yet; packs and armour come off to sleep by themselves. Once a garment is in a pack it is an item like any other: a shared one can be set on the ground to make room to eat, or carried in to storage, and one that is somebody's is neither stored nor set down to make room.

Clothes given to somebody else stay on whoever wears them. They are the new owner's at once, but nobody takes a shirt off because it was given away, and nobody is sent for it. Once it comes off into a pack it is set down, like anything else they hold that isn't theirs. Nothing in the game gives away what somebody wears yet; the dev owner verb does. A colonist who leaves the colony keeps what they have on them, clothes included, but a crate in their arms is shared, since they set it down as they go; and when a colonist dies the clothes they wear end with them.

### Beds

A bed is anything placed with the `sleepable` capability, a Sleeping Spot included, and `Owner` sits on its entity. `setOwner` keeps a colonist to one bed: given another, they let go of the first. It also writes the bed into its owner's memory, seen or not, as setting an owned bed up in a new place does, since a colonist only goes to a bed they know of. A bed in its crate keeps its owner and still counts as theirs. A bed that is destroyed takes its `Owner` with it. It has to be a `parts` asset for its owner to count: only those are in the `PlacedItemIndex`, where whose a placed thing is gets looked up.

`Communal` is a tag on the bed, set only by the player: anyone sleeps in it and nobody comes to own it. `setCommunal` takes the bed from its owner, and `setOwner` ends communal, whether it gives the bed to somebody or shares it.

`ownBedSleptIn` is where a colonist comes to own one: as the sleep starts, not on the walk there, if the bed is shared and not communal and they have none. Who may sleep where is the query's to say ([The human behaviors](./queries-and-chains.md#the-human-behaviors)). A bed given away on the way to it, or while they lay their gear by beside it, is left to its new owner, and they look for another place; with no other bed that's the ground beside it, never the bed itself ([Ground beside a bed](./queries-and-chains.md#ground-beside-a-bed)). One given away under a sleeper is the new owner's at once, and the sleeper sleeps on until they wake, and has the lie-in too when they're sleeping in.

### Asking by count, and asking for one

By name means shared goods, whoever asks, the owner included. `libs/sim/ecs/Ownership.h` is the one place that decides: `mayTake(world, colonist, item)` says whether a colonist may use or move a thing, with `kInvalidEntity` for the colony, and `sharedQuantity` and `removeShared` count and take by name through it. The Storage panel's rows, colony stock, demand, a station's inputs, what is carried toward a goal, food, and the player's counts all leave out what somebody owns. A take by name takes the last matching shared slot first, so which of two shared axes goes is always the same. `getQuantity` counts everything in an inventory, for room, for a storage container's minimums and maximums, and for the counts in its dialog.

An owner knows where their own things are, also after somebody moved them: going for one, they remember the place it is in now. A tool's place, on the ground or in a storage container, goes into its owner's memory as they come to own it, seen or not (`rememberOwnTool`), since the fetch for a cut looks only where they remember. A shared thing is only fetched from a place they have seen.

To ask for one exact item, a caller gives its id, and gets that item or nothing. `targetOfItem` (`ChainClaims.h`) turns an id into the target a chain fetches: the pile it lies in, the storage container or station it's in, or the colonist's own hands, belt, or pack. It gives nothing for an item that isn't the asking colonist's or shared, for one another colonist is carrying, or for one that is worn. The chain then runs as any other fetch, with `ChainTarget::uniqueItem` saying which one, and the task claims `Use` on the item, so two colonists can't go for the same coat. That is the only claim on it: every count and take by name (a pile, a storage container's shelf, a station's inputs) leaves out an item claimed by its id, so nobody is sent for a thing they'd have to leave. An item given to somebody else on the way is found so when the walk ends, and nothing is taken. Dressing fetches a garment this way, and a hauler moves what somebody owns this way, asking as its owner ([Hauling what somebody owns](./queries-and-chains.md#hauling-what-somebody-owns)).

A query lists each owned item as a candidate of its own, apart from the shared ones beside it, and passes over somebody else's. A colonist's own thing is weighed with the rest: `<weigh fact="owned_by_self" by="20"/>` makes it worth a walk 20 points longer and no more. Work and low mood behaviors draw shared goods only. The fetch of a tool for a cut is the exception: one who owns a tool of the type goes for that alone, and a shared one is no candidate ([A cut whose tool he goes for](./queries-and-chains.md#a-cut-whose-tool-he-goes-for)).

A thing given to somebody else while a colonist holds it in a hand, on the belt, or in the pack is the new owner's at once, but the holder sets it down only when awake and between actions, never asleep or in the middle of a swing. Until then nobody is sent to them for it, but for a tool the player gave: its new owner comes and takes it ([A cut whose tool he goes for](./queries-and-chains.md#a-cut-whose-tool-he-goes-for)). If it was cargo, the haul it was part of shrinks by it, or ends when nothing else is left to deliver. With a second shared tool of the kind on them, the one they lifted for the haul is its cargo (`Task::liftedTools`) and the other their equipment, wherever each is carried. Things on a building's site, or on a part of a floor to be taken up, are carried off it as work, and keep their owner.

### Mass, slots, and cost

- Mass comes from the definition. If material changes it later, `carriedCargoMassKg` reads it from the item.
- One unique item takes one slot. Two never merge, in a container or on the ground, because the stack cap is already 1.
- A two-hand unique item shows the same id in both hands and is one item. Tools still don't count toward cargo.
- Nothing draws a random number, and items are made in tick order, so runs repeat. A colonist's looks are seeded by entity id (`GameScene`), so making garments between two colonists' spawns would change the second one: `GameScene::spawnColonists` spawns every arrival before it dresses any.
- There is no work per colonist per tick. An `ItemStack` grows by 8 bytes, and an item's data is read only when something asks for it.

### What must always hold

1. Every unique item is in exactly one place: one slot (both hands count once for a two-hand item), one pile, or goods on their way.
2. A slot or pile of a unique definition has quantity 1 and a live id whose `defName` matches.
3. A counted slot or pile has no id.

`uniqueItemFaults(world, onTheirWay)` checks all three and returns what's wrong; `onTheirWay` is the ids in goods between two places, such as queued drops. The tests below call it after each step, and the dev state view lists its answer, so a regression pass can read it from a running game. It doesn't run every tick.

### Tests

- One coat with a material and an owner goes hand, belt, pack, container, ground, and back, by the real actions, and is the same id with the same data.
- Two coats with different materials never merge, in a pack, a container, or on one spot.
- It survives each awkward path: a withdraw or a put that doesn't fit, an interrupted haul, making room to eat, setting down for sleep, and a pile carried off a building site.
- Crafting makes one, using it as an input ends it, and destroying its container ends it.
- An old id reads as gone after its item is spent.

The existing inventory, haul, craft, and storage suites cover the counted paths and must pass unchanged in meaning. Some test definitions leave `stackSize` at its default of 1 and would turn materials into unique items; those get a real stack size.

### Build steps

Each step leaves the game working.

1. **Goods** (built). Add `Goods`, `makeGoods`, and `spend` in `libs/sim/ecs/Goods.h` and `.cpp`, and move every path in the table to them, still only counting. No behavior changes, but two losses that nothing in the game was known to reach can no longer happen: a hand holding more than one of a one-hand item lost the rest when one was stowed in the pack, and what a withdraw couldn't carry was lost if its container had no room to take it back. Touches `Inventory.h`, `InventoryMass.h`, `StoreOrDrop`, `FoodServices`, `DropResourceCallback.h`, the five action files (`Harvest`, `Haul`, `Craft`, `Need`, `Hunt`), `ActionSystem.h`, `ChainRunner.cpp`, `AIDecisionSystem.cpp`, `ConstructionSystem.cpp`, `GameScene.cpp`, `PlacementSystem.cpp`, `DevCommandHandler.cpp`, and the tests that fill an inventory.
2. **Unique items** (built). Add `UniqueItem` and `Owner`, the id in `ItemStack` and `ResourceStack`, creation and ending, the destroy observer (`followDestroyedHoldersAndOwners`), `uniqueItemFaults`, the validator rules, and the tests above. The functions that read or change an owner, end items, or look for faults are in `libs/sim/ecs/UniqueItems.h`. Touches `Goods`, `Inventory.h`, `InventoryMass.h`, `ResourceStack.h`, `WorldSource.cpp`, `HarvestActions.cpp`, `ConstructionSystem.cpp`, `PlacementSystem.cpp`, `GameScene.cpp`, `libs/assets/assets/AssetValidator.cpp`, `ConfigValidator.cpp`, and test definitions.
3. **Seeing them** (built). Rows of their own in the colonist's details and the selection panel, `madeOf=` on the give verb, an `owner` verb, the `what=items` state view with each item's definition, material, owner, and place and the faults, the `stackSize` line in the public modding reference, and a scenario. Touches `SelectionAdapter`, `ColonistDetailsModel`, `DevCommandHandler.cpp`, and `docs`.

### Not settled

- `dropPiles` keeps piles apart, but with no clear ground left it can put two on one spot, and `LoosePileIndex::find` looks a pile up by item and place. Two shared coats there are interchangeable, and an exact take looks for its own id (`LoosePileIndex::holding`).
