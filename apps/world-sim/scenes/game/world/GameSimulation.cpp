#include "GameSimulation.h"

#include "DeferredEditsSystem.h"
#include "construction/DrawingSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/GroundSpeedModifiers.h>
#include <assets/MemoryConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/TerrainConfig.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/PointText.h>
#include <ecs/TakeApart.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Body.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Knowledge.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Room.h>
#include <ecs/components/Skills.h>
#include <ecs/components/SourceReachMemo.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>
#include <ecs/components/Transform.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/figure/WornRoll.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/BuildGoalSystem.h>
#include <ecs/systems/CollisionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/CraftingGoalSystem.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/FarAnimalSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/MoodSystem.h>
#include <ecs/systems/MovementSystem.h>
#include <ecs/systems/NeedsDecaySystem.h>
#include <ecs/systems/PhysicsSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlacedObstacleCollisionSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/PostureSystem.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/StorageGoalSystem.h>
#include <ecs/systems/StripSystem.h>
#include <ecs/systems/ThoughtSourceSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <ecs/systems/WallCollisionSystem.h>
#include <ecs/systems/WeatherSystem.h>
#include <ecs/systems/WorkHistorySystem.h>
#include <world/globe/GroundKeeper.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <numbers>
#include <optional>
#include <random>
#include <unordered_map>
#include <utility>
#include <variant>

namespace world_sim {

	namespace {

		/// Radius of the open clearing carved around each colonist's landing spot, in meters from the spot.
		/// The party ring plus the widest crown's reach (a veteran oak, 4.9 m across at scale 1.2),
		/// so no tree left standing hides a colonist under its crown at landing.
		constexpr float kLandingClearRadius = 4.5F;
		/// A party stands on a ring this far from the clearing center.
		constexpr float kPartyRingRadius = 1.5F;
		/// Members never land closer than this, center to center (agent radius 0.3 m).
		constexpr float kPartyMinSeparation = 0.8F;
		/// Every spawn point is walkable with this much clear ground around it: an agent's disc.
		constexpr float kSpawnClearance = 0.3F;

	} // namespace

	GameSimulation::GameSimulation(Args args)
		: rules(args.rules),
		  ground(args.ground),
		  placement(args.placement),
		  notices(std::move(args.notices)),
		  fieldStore(rules.fields),
		  evaluator(rules.entries, assets::AssetRegistry::Get(), rules.colonists.kinds, rules.rowConditions),
		  ecsWorld(args.sessionSeed) {
		LOG_INFO(Game, "Session seed: %llu", static_cast<unsigned long long>(args.sessionSeed));
		registerSystems(args);
		wireSystems();
	}

	GameSimulation::~GameSimulation() {
		pendingSpawns.discard(ecsWorld);
	}

	void GameSimulation::registerSystems(const Args& args) {
		// Register systems in priority order (lower = runs first)
		auto& assetRegistry = assets::AssetRegistry::Get();
		auto& recipeRegistry = assets::RecipeRegistry::Get();
		ecsWorld.registerSystem<ecs::TimeSystem>(ecs::TimeSystem::Args{
			.orbit = {args.planet, &args.planet->orbit},
			.clockStart = args.clockStart,
		}); // Priority 10 - runs first
		ecsWorld.registerSystem<ecs::ThoughtSystem>(*rules.colonists.thoughtTypes); // Priority 11 - ends mood effects
		ecsWorld.registerSystem<ecs::MoodSystem>(assets::MoodConfig::Get()); // Priority 12 - mood follows needs and thoughts
		ecsWorld.registerSystem<ecs::WeatherSystem>(args.planet); // Priority 13 - how warm the air is, when asked
		ecsWorld.registerSystem<ecs::FarAnimalSystem>(); // Priority 43 - which animals are far off, and whose turn it is
		ecsWorld.registerSystem<ecs::DoorSystem>(); // Priority 44 - doors open and close before sight
		ecsWorld.registerSystem<ecs::VisionSystem>(); // Priority 45
		ecsWorld.registerSystem<ecs::PlayerVisibilitySystem>(); // Priority 46
		ecsWorld.registerSystem<ecs::NeedsDecaySystem>(); // Priority 50
		ecsWorld.registerSystem<ecs::CropSystem>(); // Priority 50 - what is sown grows when a game day ends
		ecsWorld.registerSystem<ecs::MarkSystem>(); // Priority 54 - the player's marks, each a goal
		ecsWorld.registerSystem<ecs::StorageGoalSystem>(); // Priority 55 - goals before AI
		ecsWorld.registerSystem<ecs::CraftingGoalSystem>(); // Priority 56 - goals before AI
		ecsWorld.registerSystem<ecs::BuildGoalSystem>(); // Priority 57 - goals before AI
		ecsWorld.registerSystem<ecs::ConstructionSystem>(); // Priority 58 - foundation lifecycle goals
		ecsWorld.registerSystem<ecs::RoomDetectionSystem>(); // Priority 59 - derive rooms from built walls
		ecsWorld.registerSystem<ecs::StripSystem>(); // Priority 59 - the strips of each field that could be worked
		ecsWorld.registerSystem<ecs::NavigationSystem>(); // Priority 51 - cached navmesh + path queries
		ecsWorld.registerSystem<ecs::PlacedItemSystem>(); // Priority 52 - placed items and install targets, for placement
		// Priority 60
		ecsWorld.registerSystem<ecs::AIDecisionSystem>(assetRegistry, recipeRegistry);
		ecsWorld.registerSystem<ecs::MovementSystem>(); // Priority 100
		ecsWorld.registerSystem<ecs::PhysicsSystem>(); // Priority 200
		ecsWorld.registerSystem<ecs::CollisionSystem>(); // Priority 250 - positional separation after physics
		ecsWorld.registerSystem<ecs::WallCollisionSystem>(); // Priority 260 - wall safety-net after agent separation
		ecsWorld.registerSystem<ecs::PlacedObstacleCollisionSystem>(); // Priority 270 - placed-obstacle safety-net after wall collision
		ecsWorld.registerSystem<ecs::ActionSystem>(rules.actions); // Priority 350
		ecsWorld.registerSystem<ecs::PostureSystem>(assets::MoodConfig::Get()); // Priority 360 - the stance a mood gives
		ecsWorld.registerSystem<ecs::ThoughtSourceSystem>(*rules.colonists.thoughtTypes)
			.listenTo(ecsWorld.getSystem<ecs::ActionSystem>(), ecsWorld.getSystem<ecs::VisionSystem>()); // Priority 360
		ecsWorld.registerSystem<ecs::WorkHistorySystem>(); // Priority 370 - the work table's hours and open work
		ecsWorld.registerSystem<DeferredEditsSystem>([this] { drainDeferredEdits(); }); // Priority 800
	}

	void GameSimulation::wireSystems() {
		const assets::AssetRegistry& assetRegistry = assets::AssetRegistry::Get();

		// Wire up VisionSystem with placement data for entity queries
		auto& visionSystem = ecsWorld.getSystem<ecs::VisionSystem>();
		visionSystem.setPlacementData(&placement);
		visionSystem.setGround(&ground);

		// Wire up "Aha!" notification callback for recipe discoveries
		visionSystem.addDiscoveryObserver([this](const ecs::VisionSystem::Discovery& discovery) {
			if (discovery.kind != ecs::VisionSystem::DiscoveryKind::Recipe) {
				return;
			}
			notices.toast("Aha!", "Discovered: " + discovery.recipeLabel, sitka::ToastSeverity::Info);
			LOG_INFO(Game, "Recipe discovered: %s", discovery.recipeLabel.c_str());
		});

		// Wire NavigationSystem resources (same data VisionSystem consumes). The
		// ConstructionWorld pointer is wired after DrawingSystem is created, in connect(). The mesh follows the movers;
		// the camera has no say in it.
		// The world's holders hold their chunks here, whichever systems the world runs.
		ecsWorld.chunkHolds().attach(&ground);
		auto& navSystem = ecsWorld.getSystem<ecs::NavigationSystem>();
		navSystem.setGround(&ground);

		// Every mover walks at the terrain's pace where no built floor is; each surface's modifier is resolved here,
		// once, from the ground defs, and the wading pace comes from the terrain config.
		ecsWorld.getSystem<ecs::MovementSystem>().setGround(
			&ground, assets::groundSpeedModifiers(assetRegistry), assets::TerrainConfig::Get().wadingSpeedModifier()
		);
		navSystem.setPlacementData(&placement);

		// Tier-3 placed-obstacle safety net gathers placed colliders locally each frame.
		auto& placedObstacleCollisionSystem = ecsWorld.getSystem<ecs::PlacedObstacleCollisionSystem>();
		placedObstacleCollisionSystem.setPlacementData(&placement);
		placedObstacleCollisionSystem.setDetailSource(&navSystem);

		// Wire up AIDecisionSystem with the ground for toilet location queries
		auto& aiDecisionSystem = ecsWorld.getSystem<ecs::AIDecisionSystem>();
		aiDecisionSystem.setGround(&ground);

		// AI resolves a navmesh route for every move; with no route possible the colonist holds
		// (pre-mesh / off-area) or stops (believed wall), and an off-mesh colonist snaps to
		// valid ground. There is no straight-line beeline in the running game.
		aiDecisionSystem.setNavigationSystem(&navSystem);

		// Wire ConstructionSystem with placement data for footprint-clearing queries. The
		// ConstructionWorld pointer and completion callbacks are wired after DrawingSystem
		// (which owns the ConstructionWorld) is created, in connect().
		auto& constructionSystem = ecsWorld.getSystem<ecs::ConstructionSystem>();
		constructionSystem.setPlacementData(&placement, &ground);
		ecsWorld.getSystem<ecs::MarkSystem>().setPlacementData(&placement);

		// An item a colonist can no longer use, told once as it becomes blocked.
		ecsWorld.getSystem<ecs::PlacedItemSystem>().setBlockedCallback([this](ecs::EntityID entity, const std::string& defName) {
			LOG_INFO(Game, "Item %llu (%s) blocked: nowhere to stand", static_cast<unsigned long long>(entity), defName.c_str());
			notices.nowhereToStand(defName);
		});

		// Wire up ActionSystem for "item crafted" notifications
		auto& actionSystem = ecsWorld.getSystem<ecs::ActionSystem>();
		actionSystem.setItemCraftedCallback([this](const std::string& itemLabel, bool crated) {
			notices.toast("Crafted", crated ? itemLabel + " (crated, needs placing)" : itemLabel, sitka::ToastSeverity::Info);
			LOG_INFO(Game, "Item crafted notification: %s", itemLabel.c_str());
		});

		// Crafted furniture comes out in a crate set down by the station, with no target: it stays a crate until
		// the player places it. ENQUEUE only, since this fires from inside the ActionSystem view loop.
		actionSystem.setSpawnPackagedAtCallback([this](const std::string& defName, world::WorldPoint stationPos) {
			pendingSpawns.addCrate(defName, stationPos);
		});

		// Every loose drop (felling remainder, hand overflow, a stowed tool, a chain-interrupted
		// carry, a cancelled build site's staged materials, what a station has no more use for) lands as a ResourceStack pile, not
		// Packaged. The callbacks fire from inside their system's view loop, so they ENQUEUE; the
		// drain runs PlacementSystem::dropPiles (the single loose-drop path) in drainDeferredEdits.
		auto enqueueResourceDrop = [this](ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
			pendingSpawns.addDrop(std::move(goods), at, fallback);
		};
		actionSystem.setDropResourceCallback(enqueueResourceDrop);
		actionSystem.setLayGearByCallback([this](ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
			pendingSpawns.addDrop(std::move(goods), at, fallback, ecs::DropOrder::CloseFirst);
		});
		constructionSystem.setDropResourceCallback([this](ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
			dropOffStructure(std::move(goods), at, fallback);
		});
		aiDecisionSystem.setDropResourceCallback(enqueueResourceDrop);
		ecsWorld.getSystem<ecs::StripSystem>().setDropResourceCallback(enqueueResourceDrop);
		ecsWorld.getSystem<ecs::CraftingGoalSystem>().setDropResourceCallback(enqueueResourceDrop);
		aiDecisionSystem.setSetDownSpotCallback([this](world::WorldPoint at) { return placing->crateSetDownSpot(at); });
		actionSystem.setSetDownSpotCallback([this](world::WorldPoint at) { return placing->crateSetDownSpot(at); });
		actionSystem.setThingGround([this](ecs::EntityID thing) { return placing->groundCoveredBy(thing); });
		constructionSystem.setPackagedSetDownCallback([this](world::WorldPoint at) { return placing->crateSetDownSpot(at); });
		constructionSystem.setThingGround([this](ecs::EntityID thing) { return placing->groundCoveredBy(thing); });
		const auto regrowingUntil = [this](uint32_t defNameId, world::WorldPoint at, double now) {
			return ecs::worldSourceRegrowingUntil(placement, defNameId, at, now);
		};
		aiDecisionSystem.setSourceRegrowthCallback(regrowingUntil);
		aiDecisionSystem.setControlTakenCallback([this](ecs::EntityID colonist) { notices.controlTaken(colonist); });
		ecsWorld.getSystem<ecs::MoodSystem>().setBandDropCallback([this](ecs::EntityID colonist, const assets::MoodBand& band) {
			notices.colonist(colonist, band.name, band.toast);
		});
		// An episode's toast comes as its act begins, so one that never gets that far tells the player nothing; a band's
		// quiet hours are the band toast's own and hold none of these back.
		actionSystem.setEpisodeActCallback([this, &decisions = aiDecisionSystem](ecs::EntityID colonist) {
			if (const std::optional<ecs::AIDecisionSystem::EpisodeToast> toast = decisions.episodeToastOf(colonist)) {
				notices.colonist(colonist, toast->text, toast->level);
			}
		});

		// The chains of the behavior library: the decision offers them and the runner runs them, over one query
		// evaluator, which forgets a creature once it is destroyed.
		aiDecisionSystem.setChains(rules.entries, evaluator, rules.rowConditions);
		aiDecisionSystem.setClothesRules(*rules.colonists.vocabulary, rules.outfitWeights);
		ecsWorld.getSystem<ecs::NeedsDecaySystem>().setRates(rules.entries, rules.rowConditions);
		// A foundation clearing its ground marks each thing with the kind its harvestable names.
		ecsWorld.getSystem<ecs::MarkSystem>().setEntries(&rules.entries);
		ecsWorld.getSystem<ecs::WorkHistorySystem>().setEntries(&rules.entries);
		actionSystem.setChains({
			.library = &rules.entries,
			.chains = &rules.chains,
			.evaluator = &evaluator,
			.ground = &ground,
			.regrowth = regrowingUntil,
			.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
			.appendClaims = [&aiDecisionSystem](ecs::EntityID creature, const ecs::Task& task) { aiDecisionSystem.appendClaims(creature, task); },
		});
		ecs::followDestroyedHoldersAndOwners(ecsWorld, [this](world::WorldPoint at) { return placing->crateSetDownSpot(at); });
		ecs::setUpColonyOutfits(ecsWorld, rules.clothingConditions);
		ecsWorld.addDestroyObserver([evaluator = &evaluator](ecs::EntityID entity) { evaluator->forget(entity); });

		// Wire up ActionSystem to take a harvested or picked-up source from the world as the action
		// completes, reporting what it was just before: gone, standing, or regrowing.
		actionSystem.setTakeSourceCallback(
			[this](const std::string& defName, world::WorldPoint at, ecs::ActionSystem::SourceTake take, float regrowthSeconds) {
				const std::size_t queued = pendingRemovals.size();
				const auto		  state = ecs::takeWorldSource(placement, ecsWorld, pendingRemovals, defName, at, take, regrowthSeconds);
				if (pendingRemovals.size() > queued) {
					queueWhatItBecomes(pendingRemovals.back());
				}
				return state;
			}
		);
		ecsWorld.getSystem<ecs::MarkSystem>().registry().setUnmarkedCallback([this](const ecs::Mark& order) { removeSite(order); });

		// Wire up ActionSystem to remove a specific entity by id (a loose pile drained to
		// zero). The system already holds the exact entity, so there is no position scan to
		// alias between two same-material piles. Queue for the deferred drain like the others.
		actionSystem.setRemoveEntityByIdCallback([this](ecs::EntityID entity) { pendingRemovals.push_back(entity); });

		// Wire up ActionSystem to withdraw from harvestable resource pools. Returns how much
		// was actually taken plus whether the pool is now empty (so the tree gets removed).
		actionSystem.setDecrementResourceCallback(
			[this](const std::string& defName, world::WorldPoint at, uint32_t requested) -> ecs::ActionSystem::ResourceDraw {
				const uint32_t			removed = placement.decrementResourceCount(at, defName, requested);
				const bool				depleted = !placement.getResourceCount(at, defName).has_value();
				return {removed, depleted};
			}
		);
	}

	void GameSimulation::connect(DrawingSystem& drawingSystem, PlacementSystem& placementSystem) {
		drawing = &drawingSystem;
		placing = &placementSystem;

		auto& constructionSystem = ecsWorld.getSystem<ecs::ConstructionSystem>();
		constructionSystem.setConstructionWorld(&drawing->world());
		constructionSystem.setFields(&fieldStore);
		ecsWorld.getSystem<ecs::CropSystem>().setFields(&fieldStore, &worked);
		auto& stripSystem = ecsWorld.getSystem<ecs::StripSystem>();
		stripSystem.setFields(&fieldStore, &worked);
		stripSystem.setGroundTaken([&constructionSystem](ecs::EntityID field) { return constructionSystem.groundTaken(field); });
		stripSystem.setIsClear([&constructionSystem](ecs::EntityID field) { return constructionSystem.isClear(field); });
		stripSystem.setTakenNow([&constructionSystem](ecs::EntityID field, const world::PointRing& about) {
			return constructionSystem.takenNow(field, about);
		});
		stripSystem.setTurnUnder([&constructionSystem](const world::PointRing& about, const auto& isWorked) {
			constructionSystem.turnUnder(about, isWorked);
		});
		placing->setConstructionWorld(&drawing->world());
		areas.emplace(drawing->world(), fieldStore);
		placing->setDrawnAreas(&*areas);
		drawing->setFields(fieldStore, *areas);

		// NavigationSystem reads the same ConstructionWorld (walls/doors) to build
		// its navmesh input; wired here for the same reason ConstructionSystem is.
		ecsWorld.getSystem<ecs::NavigationSystem>().setConstructionWorld(&drawing->world());

		// The walls that block a colonist's sight, and with their openings, what he remembers once he has seen them.
		ecsWorld.getSystem<ecs::VisionSystem>().setConstructionWorld(&drawing->world());
		// Their footprints join what the player has seen.
		ecsWorld.getSystem<ecs::PlayerVisibilitySystem>().setConstructionWorld(&drawing->world());

		auto& doors = ecsWorld.getSystem<ecs::DoorSystem>();
		doors.setConstructionWorld(&drawing->world());
		doors.setThingGround([this](ecs::EntityID thing) { return placing->groundCoveredBy(thing); });

		// WallCollisionSystem reads the same store for its built-wall safety net.
		ecsWorld.getSystem<ecs::WallCollisionSystem>().setConstructionWorld(&drawing->world());

		// MovementSystem scales a mover's speed by the ground under him, which construction answers for built floors.
		ecsWorld.getSystem<ecs::MovementSystem>().setConstructionWorld(&drawing->world());

		auto& actionSys = ecsWorld.getSystem<ecs::ActionSystem>();

		// A wall does not complete over a colonist the player controls or with its builder shut in;
		// ActionSystem reads its band and sides here, and says when a controlled colonist holds one.
		actionSys.setConstructionWorld(&drawing->world());
		// A lone builder spot's stand point is judged against its floor, at selection as the build action does.
		ecsWorld.getSystem<ecs::AIDecisionSystem>().setConstructionWorld(&drawing->world());
		actionSys.setWallHeldCallback([this](ecs::EntityID /*blueprintEntity*/, ecs::EntityID colonist) {
			const auto* person = ecsWorld.getComponent<ecs::Colonist>(colonist);
			const std::string who = person != nullptr && !person->name.empty() ? person->name : "A colonist";
			notices.toast("Wall waiting", who + " is standing in it", sitka::ToastSeverity::Info);
		});

		actionSys.setStructureCompletedCallback([this](ecs::EntityID entity) { structureCompleted(entity); });
		constructionSystem.setStructureCompletedCallback([this](ecs::EntityID entity) { structureCompleted(entity); });

		actionSys.setStructureDeconstructedCallback([this](ecs::EntityID entity) { structureDeconstructed(entity); });
		constructionSystem.setStructureDeconstructedCallback([this](ecs::EntityID entity) { structureDeconstructed(entity); });

		// Room detection watches the same ConstructionWorld: when a closed loop of
		// built walls forms, it spawns a room entity and toasts the player. Identity
		// (id/name) persists across edits inside the system; here we only feed it the
		// topology handle and the room-formed seam (sim can't touch UI).
		auto& roomSystem = ecsWorld.getSystem<ecs::RoomDetectionSystem>();
		roomSystem.setConstructionWorld(&drawing->world());
		roomSystem.setRoomFormedCallback([this](ecs::EntityID room) {
			const auto* roomComp = ecsWorld.getComponent<ecs::Room>(room);
			notices.toast("Room formed", roomComp != nullptr ? roomComp->name : "New room", sitka::ToastSeverity::Info);
			LOG_INFO(
				Game, "Room formed: %s (entity %u)", roomComp != nullptr ? roomComp->name.c_str() : "?", static_cast<uint32_t>(room)
			);
		});
	}

	// Build complete: flip the structure to Built (bumps ConstructionWorld version,
	// so the render picks up the new style next frame) and toast the player. Walls
	// and foundations share this callback; the Structure kind selects which topology
	// mutator to call. The SAME callback is given to both ActionSystem (normal builds)
	// and ConstructionSystem (DEV free-build), so a free-built structure flips state
	// and renders identically to a normally-built one.
	void GameSimulation::structureCompleted(ecs::EntityID blueprintEntity) {
		const auto* structure = ecsWorld.getComponent<ecs::Structure>(blueprintEntity);
		if (structure == nullptr || structure->graphId == 0) {
			LOG_WARNING(Game, "Structure-completed: entity %u has no topology link", static_cast<uint32_t>(blueprintEntity));
			return;
		}
		if (structure->kind == ecs::StructureKind::Wall) {
			drawing->world().setSegmentState(structure->graphId, construction::FoundationState::Built);
			notices.toast("Construction complete", "Wall built", sitka::ToastSeverity::Info);
			LOG_INFO(
				Game,
				"Wall segment #%llu built (entity %u)",
				static_cast<unsigned long long>(structure->graphId),
				static_cast<uint32_t>(blueprintEntity)
			);
			return;
		}
		if (structure->kind == ecs::StructureKind::Opening) {
			drawing->world().setOpeningState(structure->graphId, construction::FoundationState::Built);
			notices.toast("Construction complete", "Opening built", sitka::ToastSeverity::Info);
			LOG_INFO(
				Game,
				"Opening #%llu built (entity %u)",
				static_cast<unsigned long long>(structure->graphId),
				static_cast<uint32_t>(blueprintEntity)
			);
			return;
		}
		drawing->world().setState(structure->graphId, construction::FoundationState::Built);
		LOG_INFO(
			Game,
			"Foundation #%llu built (entity %u)",
			static_cast<unsigned long long>(structure->graphId),
			static_cast<uint32_t>(blueprintEntity)
		);

		const auto* built = drawing->world().get(structure->graphId);
		const bool	extends = built != nullptr && built->mergeTarget != construction::kInvalidFoundation;
		notices.toast("Construction complete", extends ? "Foundation extended" : "Foundation built", sitka::ToastSeverity::Info);
	}

	// Deconstruct complete: drop the topology record now (the Structure kind selects
	// which mutator; a wall surfaces its openings' entities too) and DEFER the entity
	// destruction. This callback fires from inside ActionSystem::update's live view
	// iteration; destroying here would swap-and-pop the shared component pools and corrupt
	// that iteration, so entities go on the queue drainDeferredEdits empties (see
	// DeferredEditsSystem). This is the SINGLE removal path: a demolish button only marks a
	// structure with work in it, whose worked teardown lands here. A blueprint with none
	// (workDone <= 0) is removed through here as the button is pressed, outside the update
	// (ConstructionSystem::cancelBlueprint). Material return splits by path: a built teardown
	// salvages refundPercent% of its delivered[] HERE at completion (below); a no-work cancel
	// dumps 100% at order-time inside ConstructionSystem and clears delivered[] (so the salvage
	// below reads empty for it).
	void GameSimulation::structureDeconstructed(ecs::EntityID blueprintEntity) {
		const auto*		structure = ecsWorld.getComponent<ecs::Structure>(blueprintEntity);
		const world::WorldPoint dropPos = ecs::placeOf(ecsWorld, blueprintEntity);

		if (ecs::isOrderedApart(ecsWorld, blueprintEntity)) {
			putDownContentsOf(blueprintEntity);
		}

		// A removal order completes only with no wall over its part. Its salvage, the part's share, drops only
		// then, and the order is destroyed only then: refused, it stays and waits again.
		if (structure != nullptr && structure->kind == ecs::StructureKind::FloorRemoval) {
			const std::optional<DrawingSystem::Manifest> salvage =
				drawing->completeRemoval(structure->graphId);
			if (!salvage.has_value()) {
				return;
			}
			for (const auto& [defName, salvageQty] : *salvage) {
				dropOffStructure(ecs::makeSalvage(ecsWorld, defName, salvageQty), dropPos, dropPos);
			}
			notices.toast("Demolition complete", "Part of the foundation removed", sitka::ToastSeverity::Info);
			pendingRemovals.push_back(blueprintEntity);
			return;
		}

		// Salvage refundPercent% of a BUILT structure's delivered[] manifest as loose piles queued
		// HERE, at tear-down completion (the structure is gone), not at the demolish-order tick when it
		// was still standing. The entity is still alive (destruction is deferred to the queue), so
		// delivered[] and Location read fine. A no-work cancel already dumped 100% and cleared
		// delivered[] at order-time in ConstructionSystem, so this reads empty for it and drops
		// nothing -- no double-dump.
		if (const auto* blueprint = ecsWorld.getComponent<ecs::StructureBlueprint>(blueprintEntity);
			blueprint != nullptr && !blueprint->delivered.empty()) {
			const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
			for (const auto& [defName, salvageQty] : blueprint->salvage(refundPercent)) {
				dropOffStructure(ecs::makeSalvage(ecsWorld, defName, salvageQty), dropPos, dropPos);
			}
		}

		if (structure != nullptr && structure->graphId != 0) {
			auto& constructionWorld = drawing->world();
			switch (structure->kind) {
				case ecs::StructureKind::Opening:
					constructionWorld.removeOpening(structure->graphId);
					LOG_INFO(
						Game,
						"Opening #%llu deconstructed (entity %u)",
						static_cast<unsigned long long>(structure->graphId),
						static_cast<uint32_t>(blueprintEntity)
					);
					break;
				case ecs::StructureKind::Wall: {
					// removeSegment hands back the openings still on the wall (a
					// cancelled blueprint wall is removed with its opening records);
					// queue their mirror entities too.
					std::vector<ecs::EntityID> removedOpeningEntities;
					constructionWorld.removeSegment(structure->graphId, &removedOpeningEntities);
					for (const ecs::EntityID openingEntity : removedOpeningEntities) {
						pendingRemovals.push_back(openingEntity);
					}
					LOG_INFO(
						Game,
						"Wall segment #%llu deconstructed (entity %u)",
						static_cast<unsigned long long>(structure->graphId),
						static_cast<uint32_t>(blueprintEntity)
					);
					break;
				}
				case ecs::StructureKind::Foundation:
				case ecs::StructureKind::Room:
					constructionWorld.removeFoundation(structure->graphId);
					LOG_INFO(
						Game,
						"Foundation #%llu deconstructed (entity %u)",
						static_cast<unsigned long long>(structure->graphId),
						static_cast<uint32_t>(blueprintEntity)
					);
					break;
				case ecs::StructureKind::FloorRemoval:
					// Completed above, before any salvage.
					break;
			}
		}
		pendingRemovals.push_back(blueprintEntity);
	}

	world::WorldPoint GameSimulation::land(world::WorldPoint drop, std::span<const PartyMember> party) {
		// The drop can have trees or rocks right on top of it, which would strand a colonist, so where each member stands is
		// picked on walkable ground and cleared round.
		const std::size_t						crewSize = std::max<std::size_t>(party.size(), 1);
		const ecs::NavigationSystem::GroupSpawn landing =
			prepareLandingClearing(drop, crewSize, ecsWorld.getSystem<ecs::NavigationSystem>());
		// The landing area is seen before the crew exists (player-visibility rule 8), round the same drop and
		// from the same radius as nav's landing limit.
		ecsWorld.getSystem<ecs::PlayerVisibilitySystem>().revealLanding(drop, ecs::NavigationSystem::kLandingSightMeters);

		// An empty party (Quick Start, direct scene jumps) is the single default colonist.
		std::vector<Arrival> arrivals;
		for (std::size_t index = 0; index < crewSize; ++index) {
			arrivals.push_back({.point = landing.points[index], .name = party.empty() ? "Bob" : party[index].name});
		}
		const std::vector<ecs::EntityID> crew = spawnColonists(arrivals);
		for (std::size_t index = 0; index < party.size(); ++index) {
			// Replace the default starting skills with the member's rolled set.
			if (auto* skills = ecsWorld.getComponent<ecs::Skills>(crew[index])) {
				skills->clear();
				for (const auto& [skillName, level] : party[index].skills) {
					skills->setLevel(skillName, level);
				}
			}
		}

		// The crew saw the landing area as they came down (player-visibility rule 17): each knows what is within the nav
		// landing limit's radius of the drop, less what was cleared round them.
		for (const ecs::EntityID member : crew) {
			ecsWorld.getSystem<ecs::VisionSystem>().rememberArea(member, drop, ecs::NavigationSystem::kLandingSightMeters);
			if (const auto* memory = ecsWorld.getComponent<ecs::Memory>(member)) {
				LOG_DEBUG(
					Game,
					"Landing memory: entity %llu knows %zu thing(s) of cap %zu",
					static_cast<unsigned long long>(member),
					memory->worldEntityCount(),
					ecs::Memory::kMaxWorldEntities
				);
			}
		}
		LOG_INFO(Game, "Landed %zu colonist(s)", crewSize);
		return landing.center;
	}

	/// Turn the raw drop point into guaranteed-clear, on-mesh spawns for a crew of `crewSize`:
	///  1. pick the points on the ground nav mesh (the chunks' water rings, no entities):
	///     the clearing center is the nearest spot to the drop whose whole party ring stands on
	///     clear ground, so the ring never straddles a shore, and each member's point is clear
	///     ground of its own, kPartyMinSeparation from the others;
	///  2. clear the placed entities within kLandingClearRadius of every point, which the nav mesh
	///     takes out before groupSpawnPoints returns, so the crew drops onto open ground.
	ecs::NavigationSystem::GroupSpawn
	GameSimulation::prepareLandingClearing(world::WorldPoint rawSpawn, size_t crewSize, ecs::NavigationSystem& navSystem) {
		ecs::NavigationSystem::GroupSpawn landing = navSystem.groupSpawnPoints(
			rawSpawn,
			crewSize,
			kPartyRingRadius,
			kPartyMinSeparation,
			kSpawnClearance,
			[this](const ecs::NavigationSystem::GroupSpawn& spawn) {
				clearLandingArea(spawn.center, kLandingClearRadius);
				for (const world::WorldPoint& p : spawn.points) {
					if (world::distanceMeters(spawn.center, p) > kLandingClearRadius - kSpawnClearance) {
						clearLandingArea(p, kLandingClearRadius);
					}
				}
			}
		);
		if (landing.center != rawSpawn) {
			LOG_INFO(
				Game,
				"Landing: drop %s -> clearing center %s",
				ecs::pointText(rawSpawn).c_str(),
				ecs::pointText(landing.center).c_str()
			);
		}
		return landing;
	}

	/// Remove every placed entity (trees, rocks, ...) within `radius` of `center` so the spawn
	/// drops into an open clearing. Entities near the radius can straddle a chunk boundary, so we
	/// gather from every chunk the clearing circle overlaps, not just the spawn chunk. They leave
	/// the placement index, the one source the navmesh and the renderer read: the renderer bakes
	/// the sub-regions that lost a static again by itself.
	void GameSimulation::clearLandingArea(world::WorldPoint center, float radius) {
		// Copy out each in-radius entity first: removeEntity mutates the index, which would
		// invalidate the query's pointers mid-loop.
		struct Victim {
			world::ChunkCoordinate chunk;
			std::string			   defName;
			world::WorldPoint	   point;
		};
		std::vector<Victim> victims;
		for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(center, radius)) {
			victims.push_back({hit.chunk, hit.entity->defName, hit.point});
		}
		size_t								 removed = 0;
		std::vector<world::ChunkCoordinate> touched;
		for (const Victim& victim : victims) {
			if (placement.removeEntity(victim.chunk, victim.point, victim.defName)) {
				++removed;
			}
			if (std::find(touched.begin(), touched.end(), victim.chunk) == touched.end()) {
				touched.push_back(victim.chunk);
			}
		}
		const size_t touchedChunks = touched.size();

		LOG_INFO(
			Game,
			"Landing: cleared %zu ent(s) within %.1f m of %s across %zu chunk(s)",
			removed,
			radius,
			ecs::pointText(center).c_str(),
			touchedChunks
		);
	}

	std::vector<ecs::EntityID> GameSimulation::spawnColonists(std::span<const Arrival> arrivals) {
		return spawnDressed(ecsWorld, arrivals, [this](const Arrival& arrival, ecs::WornLooks& clothes) {
			return spawnColonist(arrival.point, arrival.name, clothes);
		});
	}

	/// A new colonist at the given position, undressed: what they start in is rolled into `clothes`.
	ecs::EntityID GameSimulation::spawnColonist(world::WorldPoint newPosition, const std::string& newName, ecs::WornLooks& clothes) {
		auto entity = ecsWorld.createEntity();
		const assets::CreatureEntry* human = rules.entries.findCreature(ecs::kHumanDefinition);

		ecs::setPosition(ecsWorld, entity, newPosition);
		// He lands facing the viewer: a heading down the screen.
		ecsWorld.addComponent<ecs::Rotation>(entity, ecs::Rotation{std::numbers::pi_v<float> / 2.0F});
		ecsWorld.addComponent<ecs::Velocity>(entity, ecs::Velocity{{0.0F, 0.0F}});
		ecs::MovementTarget movement{.active = false};
		if (human != nullptr && human->walkSpeed) {
			movement.speed = *human->walkSpeed;
		}
		ecsWorld.addComponent<ecs::MovementTarget>(entity, movement);
		ecsWorld.addComponent<ecs::Appearance>(entity, ecs::Appearance{std::string(ecs::kHumanDefinition), 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		ecsWorld.addComponent<ecs::Colonist>(entity, ecs::Colonist{newName});
		ecs::joinColony(ecsWorld, entity);
		ecsWorld.addComponent<ecs::NeedsComponent>(entity, ecs::NeedsComponent(rules.needLevels));
		ecsWorld.getSystem<ecs::MoodSystem>().startMood(entity);

		// Roll attributes, traits, the body, what he wears, and his hair from one generator seeded per entity, so
		// colonists vary deterministically. Each is rolled after the ones before it, so it changes none of them.
		std::mt19937		  colonistRng(static_cast<uint32_t>(entity));
		const ecs::Attributes attributes = ecs::rollAttributes(*rules.colonists.attributes, colonistRng);
		ecsWorld.addComponent<ecs::Attributes>(entity, attributes);
		ecsWorld.addComponent<ecs::Traits>(entity, ecs::rollTraits(*rules.colonists.traits, colonistRng));
		if (const assets::AssetDefinition* figure = assets::AssetRegistry::Get().getDefinition(std::string(ecs::kHumanDefinition));
			figure != nullptr && figure->figure != nullptr) {
			ecs::Body body = ecs::rollBody(*figure->figure, colonistRng);
			clothes = ecs::rollWorn(*figure->figure, assets::AssetRegistry::Get(), colonistRng);
			ecs::rollHair(*figure->figure, body, colonistRng);
			ecsWorld.addComponent<ecs::Body>(entity, body);
		}

		// Carry weight scales with Strength (an average colonist lands at the prior 35kg).
		auto inventory = ecs::Inventory::createForColonist();
		inventory.carryCapacityKg = ecs::Attributes::carryCapacityKg(attributes.strength);
		ecsWorld.addComponent<ecs::Inventory>(entity, std::move(inventory));
		ecsWorld.addComponent<ecs::Knowledge>(entity, ecs::Knowledge{});
		ecs::Memory& memory = ecsWorld.addComponent<ecs::Memory>(entity, ecs::Memory{.owner = entity});
		if (human != nullptr && human->sightRadius) {
			memory.sightRadius = *human->sightRadius;
		}
		ecsWorld.addComponent<ecs::Task>(entity, ecs::Task{});
		ecsWorld.addComponent<ecs::DecisionTrace>(entity, ecs::DecisionTrace{});
		ecsWorld.addComponent<ecs::SourceReachMemo>(entity, ecs::SourceReachMemo{});
		ecsWorld.addComponent<ecs::Action>(entity, ecs::Action{});
		ecsWorld.addComponent<ecs::AgentRadius>(entity, ecs::AgentRadius{});

		// Add skills with default starting values
		// Skills range 0-20 (see SkillLevels in Skills.h)
		ecs::Skills skills;
		skills.setLevel("Farming", 3.0F);	   // Novice farmer
		skills.setLevel("Crafting", 2.0F);	   // Novice crafter
		skills.setLevel("Construction", 1.0F); // Barely trained builder
		// Medicine: 0 (untrained) - omitted from map
		ecsWorld.addComponent<ecs::Skills>(entity, std::move(skills));

		LOG_INFO(
			Game,
			"Spawned colonist '%s' in %s",
			newName.c_str(),
			ecs::pointText(newPosition).c_str()
		);
		return entity;
	}

	PlacementSystem::Args
	GameSimulation::placementArgs(world::WorldCamera& camera, std::uint64_t worldSeed, PlacementSystem::Callbacks callbacks) {
		const auto read = [this](auto footprints) {
			return [this, footprints] { return drawing != nullptr ? footprints(drawing->world()) : std::vector<ecs::FootprintBounds>{}; };
		};
		return {
			.world = &ecsWorld,
			.camera = &camera,
			.placementExecutor = &placement,
			.navigation = &ecsWorld.getSystem<ecs::NavigationSystem>(),
			.worldSeed = worldSeed,
			.callbacks = std::move(callbacks),
			// What a ground drop keeps off, and what furniture is never set up on.
			.constructionSites = read([](const construction::ConstructionWorld& built) { return ecs::constructionSiteFootprints(built); }),
			.doorways = read([](const construction::ConstructionWorld& built) { return ecs::builtDoorways(built); }),
			.sitesBeingCleared = read([this](const construction::ConstructionWorld& built) { return ecs::sitesBeingCleared(ecsWorld, built); }),
			.partsBeingCleared = read([this](const construction::ConstructionWorld& built) { return ecs::partsBeingCleared(ecsWorld, built); }),
			.fields = [this] { return ecs::fieldFootprints(fieldStore); },
		};
	}

	bool GameSimulation::takeApart(ecs::EntityID item) {
		if (!ecs::orderApart(ecsWorld, item)) {
			return false;
		}
		if (!ecs::isMadeOfNothing(ecsWorld.getComponent<ecs::Appearance>(item)->defName)) {
			return true;
		}
		// At once rather than by pendingRemovals, which an update drains: in a pause its ground is free for the next order.
		putDownContentsOf(item);
		ecsWorld.getSystem<ecs::PlacedItemSystem>().items().takeOut(item);
		notices.destroying(item);
		ecs::destroyWorldEntity(ecsWorld, item);
		return true;
	}

	bool GameSimulation::cancelTakeApart(ecs::EntityID item) { return ecs::cancelApart(ecsWorld, item); }

	void GameSimulation::putDownContentsOf(ecs::EntityID item) {
		ecs::putDownContents(ecsWorld, item, [this](ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
			dropOffStructure(std::move(goods), at, fallback);
		});
	}

	/// Queue what comes off a structure, taken down or cancelled: it keeps off a part of a floor being taken up, where it
	/// would hold the floor under it.
	void GameSimulation::dropOffStructure(ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
		pendingSpawns.addDrop(std::move(goods), at, fallback, ecs::DropOrder::WideFirst, /*keepsOffParts=*/true);
	}

	void GameSimulation::queueWhatItBecomes(ecs::EntityID worked) {
		const auto* definition = assets::AssetRegistry::Get().getDefinition(ecsWorld.getComponent<ecs::Appearance>(worked)->defName);
		if (definition == nullptr || !definition->isSite()) {
			return;
		}
		const auto* rotation = ecsWorld.getComponent<ecs::Rotation>(worked);
		pendingSpawns.addThing(
			definition->capabilities.harvestable->becomes,
			ecsWorld.getComponent<ecs::Location>(worked)->point,
			rotation != nullptr ? assets::turnQuantaFromRadians(rotation->radians) : 0U
		);
	}

	void GameSimulation::removeSite(const ecs::Mark& order) {
		const auto*			 definition = assets::AssetRegistry::Get().getDefinitionById(order.defNameId);
		const ecs::PlaceKey* place = std::get_if<ecs::PlaceKey>(&order.target);
		if (definition == nullptr || !definition->isSite() || place == nullptr) {
			return;
		}
		const auto* site = ecsWorld.getSystem<ecs::MarkSystem>().spawnedHarvestables().find(*place);
		if (site == nullptr) {
			return;
		}
		const ecs::EntityID entity = site->entity;
		ecsWorld.getSystem<ecs::PlacedItemSystem>().items().takeOut(entity);
		notices.destroying(entity);
		ecs::destroyWorldEntity(ecsWorld, entity);
		for (auto [colonist, memory] : ecsWorld.view<ecs::Memory>()) {
			memory.forgetWorldEntity(order.position, order.defNameId);
		}
	}

	/// Destroy the queued entities, then land the queued drops. Systems and input handlers queue both
	/// rather than destroy or spawn mid-iteration, which would swap-and-pop or reallocate the component
	/// pools under a live view. DeferredEditsSystem calls this inside the tick, after NavigationSystem has
	/// joined its patch job and before endTick starts the next, so a drop's nav probes never wait for one.
	/// Removals go first: a pile drained this tick must be gone before a drop could top it up.
	void GameSimulation::drainDeferredEdits() {
		if (!pendingRemovals.empty()) {
			ecs::PlacedItemIndex& items = ecsWorld.getSystem<ecs::PlacedItemSystem>().items();
			for (ecs::EntityID entity : pendingRemovals) {
				items.takeOut(entity);
				notices.destroying(entity);
				ecs::destroyWorldEntity(ecsWorld, entity);
			}
			pendingRemovals.clear();
		}

		// Crafted furniture lands as a crate set down by the station; a loose drop routes through
		// PlacementSystem::dropPiles (merge, then stack-capped split). Each crate is surveyed after the one
		// before it is down, so a run of them sits side by side.
		pendingSpawns.land(
			[this](const std::string& crate, world::WorldPoint station) { placing->spawnCrate(crate, station); },
			[this](const std::string& thing, world::WorldPoint at, std::uint32_t turnQuanta) { placing->setUp(thing, at, turnQuanta); },
			[this](ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback, ecs::DropOrder order, bool keepsOffParts) {
				placing->dropPiles(std::move(goods), at, fallback, order, keepsOffParts);
			}
		);
	}

} // namespace world_sim
