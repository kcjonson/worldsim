#include "ConstructionSystem.h"

#include "ActionSystem.h"
#include "ColonySupply.h"
#include "DoorSystem.h"
#include "Doorway.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../GoalTaskRegistry.h"
#include "../GroundOffSites.h"
#include "../Ownership.h"
#include "../PointText.h"
#include "../StorageChanges.h"
#include "../ChunkHolding.h"
#include "../EntityPosition.h"
#include <construction/StructureFrame.h>
#include "../components/Location.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include "nav/NavInputBuilder.h"

#include <construction/BuilderSpots.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/globe/GroundKeeper.h>
#include <world/coordinates/CornerBox.h>
#include <world/coordinates/WorldGrid.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace ecs {

	namespace {
		// A site's box widened by `reach` on every side: its corners, in its own frame.
		world::PointRing siteCorners(const FootprintBounds& site, float reach) {
			const auto widening = static_cast<std::int64_t>(std::ceil(reach * static_cast<float>(geometry::kMillimetersPerMeter)));
			const auto low = site.lowest - geometry::Vec2i64{widening, widening};
			const auto high = site.highest + geometry::Vec2i64{widening, widening};
			return site.frame.ring({low, {high.x, low.y}, high, {low.x, high.y}});
		}
	} // namespace

	float siteScanReachMeters() { return nav::placedObstacleReachMeters(assets::AssetRegistry::Get()); }

	namespace {
		/// A foundation in this phase keeps its ground clear through marks.
		bool keepsGroundClear(StructureBlueprint::BuildPhase phase) {
			return phase == StructureBlueprint::BuildPhase::Clearing || phase == StructureBlueprint::BuildPhase::AwaitingMaterials;
		}

		/// The floor of a part ordered away may be worked: it was bare, and is not looked over again. `goal` is the order's.
		bool floorWorkOpen(const StructureBlueprint& order, const GoalTask* goal) {
			return order.teardownBegun || (goal != nullptr && goal->status == GoalStatus::Available);
		}
	} // namespace

	ConstructionDecision
	decideConstructionPhase(const StructureBlueprint& blueprint, bool footprintClear, bool footprintBare, bool materialsComplete) {
		ConstructionDecision decision;

		// Forward build progression only. Demolishing is NOT handled here: callers MUST route a
		// demolishing blueprint to decideDeconstruct before reaching this helper (update() does
		// so). A demolishing blueprint passed in here would be mis-decided as a build.

		// Already done: no goals, stay Complete.
		if (blueprint.phase == StructureBlueprint::BuildPhase::Complete) {
			decision.nextPhase = StructureBlueprint::BuildPhase::Complete;
			return decision;
		}

		// Something stands on the footprint: it is marked for clearing and the materials wait. A site already waiting for its
		// materials keeps waiting rather than going back to Clearing.
		if (!footprintClear) {
			decision.nextPhase = blueprint.phase == StructureBlueprint::BuildPhase::AwaitingMaterials
									 ? StructureBlueprint::BuildPhase::AwaitingMaterials
									 : StructureBlueprint::BuildPhase::Clearing;
			decision.materialsHeld = true;
			return decision;
		}

		// With its materials all there, a site waits here for what lies on it to be carried off.
		if (!materialsComplete || !footprintBare) {
			decision.nextPhase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			decision.emitMaterialGoals = true;
			return decision;
		}

		decision.nextPhase = StructureBlueprint::BuildPhase::UnderConstruction;
		decision.emitBuildGoal = true;
		return decision;
	}

	void ConstructionSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		refreshWallStands();

		m_frameCounter++;
		if (m_frameCounter < kUpdateFrameInterval) {
			if (structureCompleted) {
				structureCompleted = false;
				openHostedSites();
			}
			if (!suppliedSites.empty()) {
				startSuppliedSites();
			}
			return;
		}
		m_frameCounter = 0;
		structureCompleted = false;
		suppliedSites.clear();
		sitesAwaitingHost.clear();

		auto& registry = GoalTaskRegistry::Get();

		// Track which blueprint entities currently own goals so we can clean up goals for
		// blueprints that vanished or completed (BuildGoalSystem's cleanup shape). A blueprint
		// can own several goals (those that supply it, a Build), so
		// this is the set of destination entities, not goal ids.
		std::unordered_set<EntityID> entitiesWithGoals;
		for (const auto* goal : registry.getGoalsByOwner(GoalOwner::ConstructionGoalSystem)) {
			entitiesWithGoals.insert(goal->destinationEntity);
		}

		// Read before the sites are gone over: a cancelled one is removed among them, after others were judged.
		const std::uint64_t structuresVersion = m_constructionWorld != nullptr ? m_constructionWorld->version() : 0;
		const std::uint64_t closedDoors = closedDoorsRevision();
		const std::uint64_t meshEpoch = navMeshEpoch();

		ColonySupply supply(*world);

		for (auto [entity, structure, blueprint] : world->view<Structure, StructureBlueprint>()) {
			if (keepSiteGoals(entity, structure, blueprint, supply)) {
				entitiesWithGoals.erase(entity);
			}
		}

		// Any construction-owned goals left over belong to blueprints that disappeared
		// (demolished, completed and removed). Drop them and their children.
		for (EntityID stale : entitiesWithGoals) {
			resetBlueprintGoals(stale);
		}

		clearDoorways();

		setDownSpotsVersion = structuresVersion;
		setDownSpotsClosedDoors = closedDoors;
		setDownSpotsMeshEpoch = meshEpoch;
		bareSites();
	}

	void ConstructionSystem::openHostedSites() {
		ColonySupply supply(*world);
		for (const EntityID site : std::exchange(sitesAwaitingHost, {})) {
			const auto* structure = world->getComponent<Structure>(site);
			auto*		blueprint = world->getComponent<StructureBlueprint>(site);
			if (structure == nullptr || blueprint == nullptr || blueprint->demolishing) {
				continue;
			}
			if (awaitsHost(*structure)) {
				sitesAwaitingHost.push_back(site);
			} else {
				keepSiteGoals(site, *structure, *blueprint, supply);
			}
		}
	}

	void ConstructionSystem::startSuppliedSites() {
		ColonySupply supply(*world);
		for (const EntityID site : std::exchange(suppliedSites, {})) {
			const auto* structure = world->getComponent<Structure>(site);
			auto*		blueprint = world->getComponent<StructureBlueprint>(site);
			if (structure != nullptr && blueprint != nullptr && !blueprint->demolishing) {
				keepSiteGoals(site, *structure, *blueprint, supply);
			}
		}
		bareSites();
	}

	void ConstructionSystem::clearDoorways() {
		const auto* doors = world->tryGetSystem<DoorSystem>();
		if (doors == nullptr || m_constructionWorld == nullptr) {
			return;
		}
		struct Doorstep {
			FootprintBounds ground;
			SiteScan		scan;
		};
		std::map<EntityID, Doorstep> lying; // by the door, those with something in them alone
		if (doors->isAnyDoorwayReached()) {
			scanLoose([&](EntityID thing, const world::WorldPoint&) -> ScannedGround {
				const std::optional<construction::OpeningId> door = doors->doorwayReachedBy(thing);
				const auto*									 opening = door.has_value() ? m_constructionWorld->getOpening(*door) : nullptr;
				if (opening == nullptr) {
					return {};
				}
				const auto* blueprint = world->getComponent<StructureBlueprint>(opening->entity);
				const std::optional<Doorway> doorway = Doorway::of(*m_constructionWorld, *opening);
				if (blueprint == nullptr || blueprint->demolishing || !doorway.has_value()) {
					return {};
				}
				Doorstep& each = lying.try_emplace(opening->entity, Doorstep{.ground = FootprintBounds{doorway->corners}, .scan = {}}).first->second;
				return {.bounds = &each.ground, .scan = &each.scan};
			});
		}
		for (const EntityID door : std::exchange(doorwaysMarked, {})) {
			if (const auto found = lying.find(door); found == lying.end() || found->second.scan.loose.empty()) {
				dropSiteMarks(door);
			}
		}
		for (const auto& [door, each] : lying) {
			if (!each.scan.loose.empty()) {
				markSite(door, each.ground, std::nullopt, each.scan);
				doorwaysMarked.push_back(door);
			}
		}
	}

	bool ConstructionSystem::awaitsHost(const Structure& structure) const {
		return (structure.kind == StructureKind::Wall && !isWallHostBuilt(structure.graphId)) ||
			   (structure.kind == StructureKind::Opening && !isOpeningHostSegmentBuilt(structure.graphId));
	}

	bool ConstructionSystem::keepSiteGoals(EntityID entity, const Structure& structure, StructureBlueprint& blueprint, ColonySupply& supply) {
		// Foundations, walls, openings, and floor removals all flow through; rooms are not blueprints.
		if (structure.kind == StructureKind::Room) {
			return false;
		}
		const bool isWall = (structure.kind == StructureKind::Wall);
		const bool isOpening = (structure.kind == StructureKind::Opening);

		const uint64_t graphId = structure.graphId;

		// A demolishing blueprint is owned by the Deconstruct path: drop any leftover Build
		// goals and drive its Deconstruct goal (gated by the cascade order). Return true so update()
		// doesn't tear down the Deconstruct goal we just emitted.
		if (blueprint.demolishing) {
			decideDeconstruct(entity, structure, blueprint);
			return true;
		}

		// A completed blueprint emits nothing; return false so update() drops any lingering goals
		// (the Build goal never self-retires via delivery).
		// Completion itself is flipped by ActionSystem's callback.
		if (blueprint.phase == StructureBlueprint::BuildPhase::Complete) {
			return false;
		}

		// DEV/TEST free-build: drive every non-Complete blueprint straight to Built, skipping
		// clear/haul/build entirely. Inert unless the flag is set, so normal play is untouched.
		// Returning false has update() drop its leftover goals; completion fires the SAME callback
		// a normal build uses.
		if (m_freeBuild) {
			completeBlueprintNow(entity, blueprint);
			return false;
		}

		// Host gate: a wall waits on its host foundation being Built; an opening waits
		// on its host wall segment being Built. While gated the blueprint holds nothing
		// but a Blocked umbrella, and no haul/build goals emit (design: Walls /
		// Prerequisites; an opening sits on a wall and is built only once the wall is Built).
		// This is the front of the pipeline.
		if (awaitsHost(structure)) {
			ensureUmbrellaGoal(entity, structure, blueprint, GoalStatus::Blocked);
			sitesAwaitingHost.push_back(entity);
			return true;
		}

		// Walls and openings have no clear phase: they sit on a cleared, built host, so
		// the footprint is clear by construction. A foundation keeps its footprint clear until its
		// building starts: while it is Clearing or AwaitingMaterials it is scanned every pass, and
		// what turns up on it (flora placed late, a plant spawned there, a pile set down) is marked at once.
		const bool materialsDone = blueprint.materialsComplete();
		const bool isFoundation = !isWall && !isOpening;
		const bool keepsClear = isFoundation && keepsGroundClear(blueprint.phase);
		if (keepsClear) {
			m_spawned.refresh(*world, assets::AssetRegistry::Get());
		}
		std::optional<FootprintBounds> scanned;
		SiteScan					   scan;
		if (keepsClear && m_constructionWorld != nullptr) {
			scanned = footprintBounds(graphId);
			scan = scanSite(*scanned, blueprint);
		}

		const ConstructionDecision decision = decideConstructionPhase(blueprint, scan.clear(), scan.loose.empty(), materialsDone);

		// Advance the phase (idempotent). ActionSystem flips Complete itself on the last
		// Build tick, so we never downgrade out of Complete here.
		if (blueprint.phase != StructureBlueprint::BuildPhase::Complete) {
			// A foundation is built on bare ground: the groundcover left on its footprint goes as building starts.
			// Keep-clear ends there, and the site's marks go with it.
			if (isFoundation && m_constructionWorld != nullptr && blueprint.phase != StructureBlueprint::BuildPhase::UnderConstruction &&
				decision.nextPhase == StructureBlueprint::BuildPhase::UnderConstruction) {
				m_sitesEnteringConstruction.push_back(footprintBounds(graphId));
				dropSiteMarks(entity);
			}
			blueprint.phase = decision.nextPhase;
		}

		// One umbrella Build goal per blueprint owns the destination slot and parents every
		// phase goal. It is Available only once materials are staged (UnderConstruction),
		// matching the build work entry's gate; otherwise Blocked so builders aren't dispatched
		// while the site still needs clearing or materials. The umbrella persists across phases
		// so the goals that supply it never collide on the single-top-level-per-destination
		// guard.
		const GoalStatus umbrellaStatus = decision.emitBuildGoal ? GoalStatus::Available : GoalStatus::Blocked;
		const uint64_t	 umbrellaId = ensureUmbrellaGoal(entity, structure, blueprint, umbrellaStatus);

		// The site's marks follow what the scan found, each a child of the umbrella.
		if (scanned.has_value() && decision.nextPhase != StructureBlueprint::BuildPhase::UnderConstruction) {
			markSite(entity, *scanned, umbrellaId, scan);
		}
		if (decision.materialsHeld) {
			holdSupplyGoals(umbrellaId);
		} else if (decision.emitMaterialGoals) {
			requestMaterials(blueprint, umbrellaId, supply);
		} else if (decision.emitBuildGoal) {
			// Materials staged: nothing is asked for; the umbrella is now Available
			// and ActionSystem advances workDone directly.
			supply.keepGoals(umbrellaId, {});
		}

		return true;
	}

	void ConstructionSystem::bareSites() {
		if (m_sitesEnteringConstruction.empty()) {
			return;
		}
		removeStaticsFromSites();
		movePilesOffSites(sitesCompletedAtOnce);
		movePackagedOffSites(sitesCompletedAtOnce);
		sitesCompletedAtOnce.clear();
		m_sitesEnteringConstruction.clear();
	}

	void ConstructionSystem::removeStaticsFromSites() {
		if (m_placementExecutor == nullptr) {
			return;
		}
		struct Standing {
			std::string		  defName;
			world::WorldPoint point;
		};
		const auto&			  assetRegistry = assets::AssetRegistry::Get();
		const float			  reach = siteScanReachMeters();
		std::vector<Standing> standing;
		for (const FootprintBounds& site : m_sitesEnteringConstruction) {
			const bool atOnce =
				std::ranges::any_of(sitesCompletedAtOnce, [&site](const FootprintBounds& each) { return each.sameOutline(site); });
			const world::PointRing corners = siteCorners(site, reach);
			const world::CornerBox box = world::boxRound(corners);
			for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
				// Copied out first: a removal moves the entities the query points at.
				standing.clear();
				for (const assets::PlacementExecutor::PlacedHit& hit : m_placementExecutor->placedIn(coord, box.low, glm::vec2(box.size))) {
					if (site.overlappedBy(assetRegistry, hit.point, *hit.entity)) {
						standing.push_back({hit.entity->defName, hit.point});
					}
				}
				for (const Standing& gone : standing) {
					const auto* def = assetRegistry.getDefinition(gone.defName);
					const bool	carried = def != nullptr && def->capabilities.carryable.has_value();
					if (carried && (!atOnce || !m_onDropResource)) {
						continue;
					}
					m_placementExecutor->removeEntity(coord, gone.point, gone.defName);
					if (carried) {
						m_onDropResource(
							makeGoods(*world, gone.defName, def->capabilities.carryable->quantity), pastSites(gone.point, site), gone.point
						);
					}
				}
			}
		}
	}

	void ConstructionSystem::movePilesOffSites(const std::vector<FootprintBounds>& sites) {
		// With nowhere to drop them (no drop path wired), the piles stay where they are.
		if (!m_onDropResource || sites.empty()) {
			return;
		}
		struct Moved {
			EntityID		  pile;
			Goods			  goods;
			world::WorldPoint to;
			world::WorldPoint from;
		};
		std::vector<Moved> moved;
		for (auto [pile, stack, location, appearance] : world->view<ResourceStack, Location, Appearance>()) {
			for (const FootprintBounds& site : sites) {
				if (stack.quantity > 0 && site.contains(location.point)) {
					moved.push_back(
						{pile, liftFromPile(stack, appearance.defName, stack.quantity), pastSites(location.point, site), location.point}
					);
					break;
				}
			}
		}
		for (Moved& move : moved) {
			destroyWorldEntity(*world, move.pile);
			LOG_DEBUG(
				Engine, "[Construction] Moving %u x %s off a site about to be built, to %s", move.goods.quantity(),
				move.goods.defName().c_str(), pointText(move.to).c_str()
			);
			// The old spot is on the site, so the drop never lands there: it is where the search for
			// ground restarts when none lies past the nearest edge.
			m_onDropResource(std::move(move.goods), move.to, move.from);
		}
	}

	std::vector<FootprintBounds> ConstructionSystem::groundKeptClear() const {
		std::vector<FootprintBounds> grounds = constructionSiteFootprints(*m_constructionWorld);
		std::ranges::move(builtDoorways(*m_constructionWorld), std::back_inserter(grounds));
		return grounds;
	}

	world::WorldPoint
	ConstructionSystem::pastSites(const world::WorldPoint& from, const FootprintBounds& site) const {
		std::vector<FootprintBounds> sites = groundKeptClear();
		sites.push_back(site);
		return groundOffSites(from, sites, *m_constructionWorld, world->tryGetSystem<NavigationSystem>(), kPileMoveMargin, true)
			.value_or(site.nearestOutside(from, kPileMoveMargin));
	}

	void ConstructionSystem::movePackagedOffSites(const std::vector<FootprintBounds>& sites) {
		if (!m_packagedSetDown) {
			return;
		}
		struct Lying {
			EntityID		  item;
			world::WorldPoint to;
		};
		std::vector<Lying> lying;
		for (auto [item, packaged, location] : world->view<Packaged, Location>()) {
			for (const FootprintBounds& site : sites) {
				// A carried item's position is where it was picked up, not where it is. One whose placement is on the
				// footprint is installed there; moving it off gains nothing.
				if (!packaged.beingCarried && site.contains(location.point) &&
					(!packaged.targetPosition.has_value() || !site.contains(*packaged.targetPosition))) {
					lying.push_back({item, pastSites(location.point, site)});
					break;
				}
			}
		}
		// One at a time, so each set-down sees where the one before it went.
		for (const Lying& move : lying) {
			const world::WorldPoint setDownAt = m_packagedSetDown(move.to);
			setPosition(*world, move.item, setDownAt);
			if (world->hasComponent<StorageConfiguration>(move.item)) {
				storageChanged(*world);
			}
			LOG_DEBUG(
				Engine, "[Construction] Moved packaged entity %u off a site completed at once, to %s",
				static_cast<uint32_t>(move.item), pointText(setDownAt).c_str()
			);
		}
	}

	void ConstructionSystem::dropSiteMarks(EntityID blueprintEntity) {
		if (auto* marks = world->tryGetSystem<MarkSystem>()) {
			marks->registry().dropRegion(blueprintEntity);
		}
	}

	void ConstructionSystem::markSite(
		EntityID blueprintEntity, const FootprintBounds& footprint, std::optional<uint64_t> rootGoalId, const SiteScan& scan
	) {
		auto* marks = world->tryGetSystem<MarkSystem>();
		if (marks == nullptr) {
			// What stands on the site still holds it, so with no mark system nothing would ever clear it.
			if (!m_warnedNoMarks) {
				LOG_WARNING(Engine, "[Construction] No mark system: a site's ground is never marked for clearing");
				m_warnedNoMarks = true;
			}
			return;
		}
		std::vector<RegionThing> things;
		things.reserve(scan.things.size() + scan.loose.size());
		for (const OnSite& thing : scan.things) {
			things.push_back({.kind = marks->regionKindOf(thing.defNameId), .defNameId = thing.defNameId, .position = thing.position});
		}
		const bool					 structuresChanged =
			m_constructionWorld->version() != setDownSpotsVersion || closedDoorsRevision() != setDownSpotsClosedDoors;
		const bool					 meshChanged = navMeshEpoch() != setDownSpotsMeshEpoch;
		std::vector<FootprintBounds> sites;
		for (const OnSite& thing : scan.loose) {
			const Mark* mark = marks->registry().find(placeKey(thing.position, thing.defNameId));
			std::optional<world::WorldPoint> setDownAt = mark != nullptr && !structuresChanged ? mark->setDownAt : std::nullopt;
			const bool foundNone = mark != nullptr && !structuresChanged && !meshChanged &&
								   std::ranges::find(mark->regions, blueprintEntity) != mark->regions.end();
			if (!setDownAt.has_value() && !foundNone) {
				++setDownSearchCount;
				if (sites.empty()) {
					sites = groundKeptClear();
				}
				// A doorway, the one region no goal waits on, is mostly indoors: the floor beside it will do.
				setDownAt = groundOffSites(
					thing.position, sites, *m_constructionWorld, world->tryGetSystem<NavigationSystem>(), kPileMoveMargin, rootGoalId.has_value()
				);
			}
			things.push_back({
				.kind = thing.crate != kInvalidEntity ? marks->crateKind() : marks->regionKindOf(thing.defNameId),
				.defNameId = thing.defNameId,
				.position = thing.position,
				.setDownAt = setDownAt,
				.crate = thing.crate,
			});
		}
		marks->registry().keepRegion(
			MarkRegion{.owner = blueprintEntity, .rootGoalId = rootGoalId, .footprint = footprint}, things, simulationSeconds(*world)
		);
	}

	void ConstructionSystem::resetBlueprintGoals(EntityID blueprintEntity) {
		dropSiteMarks(blueprintEntity);
		auto&		registry = GoalTaskRegistry::Get();
		const auto* goal = registry.getGoalByDestination(blueprintEntity);
		while (goal != nullptr) {
			registry.removeGoalWithChildren(goal->id);
			goal = registry.getGoalByDestination(blueprintEntity);
		}
	}

	void ConstructionSystem::followReshapedFoundation(EntityID blueprintEntity) {
		auto&		registry = GoalTaskRegistry::Get();
		const auto* structure = world->getComponent<Structure>(blueprintEntity);
		const auto* position = world->getComponent<Location>(blueprintEntity);
		const auto* umbrella = registry.getGoalByDestination(blueprintEntity);
		if (structure == nullptr || position == nullptr || umbrella == nullptr || umbrella->type != GoalType::Build ||
			m_constructionWorld == nullptr) {
			return;
		}
		const world::WorldPoint				 site = position->point;
		const uint64_t						 umbrellaId = umbrella->id;
		const std::vector<world::WorldPoint> spots =
			umbrella->builderSpots.empty() ? std::vector<world::WorldPoint>{} : foundationBuilderSpots(*structure);
		registry.updateGoal(umbrellaId, [&site, &spots](GoalTask& goal) {
			goal.destinationPosition = site;
			goal.builderSpots = spots;
		});
		std::vector<uint64_t> children;
		for (const auto* child : registry.getChildGoals(umbrellaId)) {
			// The site's marks are the mark registry's, and follow the rescan below.
			if (child->type != GoalType::Marked) {
				children.push_back(child->id);
			}
		}
		for (const uint64_t child : children) {
			registry.updateGoal(child, [&site](GoalTask& goal) { goal.destinationPosition = site; });
		}
		// The new outline is scanned at once: marks outside it go, and what the added ground holds is marked.
		const auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
		if (blueprint == nullptr || !keepsGroundClear(blueprint->phase)) {
			dropSiteMarks(blueprintEntity);
			return;
		}
		m_spawned.refresh(*world, assets::AssetRegistry::Get());
		const FootprintBounds footprint = footprintBounds(structure->graphId);
		markSite(blueprintEntity, footprint, umbrellaId, scanSite(footprint, *blueprint));
	}

	std::vector<FootprintBounds> constructionSiteFootprints(const construction::ConstructionWorld& world) {
		std::vector<FootprintBounds> sites;
		for (const auto& foundation : world.foundations()) {
			if (foundation.state != construction::FoundationState::Built) {
				sites.emplace_back(foundation.ring, foundation.holes);
			}
		}
		for (const auto& removal : world.removals()) {
			sites.emplace_back(removal.piece, removal.pieceHoles);
		}
		return sites;
	}

	std::vector<FootprintBounds> builtDoorways(const construction::ConstructionWorld& world) {
		std::vector<FootprintBounds> doorways;
		for (const construction::Opening& opening : world.openings()) {
			if (const std::optional<Doorway> doorway = Doorway::of(world, opening)) {
				doorways.emplace_back(doorway->corners);
			}
		}
		return doorways;
	}

	std::vector<FootprintBounds> sitesBeingCleared(const World& world, const construction::ConstructionWorld& constructionWorld) {
		std::vector<FootprintBounds> sites;
		for (const auto& foundation : constructionWorld.foundations()) {
			const auto* blueprint = world.getComponent<StructureBlueprint>(foundation.entity);
			if (blueprint != nullptr && !blueprint->demolishing && keepsGroundClear(blueprint->phase)) {
				sites.emplace_back(foundation.ring, foundation.holes);
			}
		}
		return sites;
	}

	std::vector<FootprintBounds> partsBeingCleared(const World& world, const construction::ConstructionWorld& constructionWorld) {
		std::vector<FootprintBounds> parts;
		for (const auto& removal : constructionWorld.removals()) {
			const auto* blueprint = world.getComponent<StructureBlueprint>(removal.entity);
			if (blueprint != nullptr && !floorWorkOpen(*blueprint, GoalTaskRegistry::Get().getGoalByDestination(removal.entity))) {
				parts.emplace_back(removal.piece, removal.pieceHoles);
			}
		}
		return parts;
	}

	std::vector<FootprintBounds>
	sitesToKeepOff(world::WorldPoint at, std::vector<FootprintBounds> sites, std::span<const FootprintBounds> cleared) {
		std::erase_if(sites, [&](const FootprintBounds& site) {
			return site.contains(at) && std::ranges::any_of(cleared, [&site](const FootprintBounds& each) { return each.sameOutline(site); });
		});
		return sites;
	}

	std::uint64_t ConstructionSystem::navMeshEpoch() const {
		const auto* navigation = world->tryGetSystem<NavigationSystem>();
		return navigation != nullptr ? navigation->navMesh().epoch() : 0;
	}

	std::uint64_t ConstructionSystem::closedDoorsRevision() const {
		const auto* navigation = world->tryGetSystem<NavigationSystem>();
		return navigation != nullptr ? navigation->closedDoorsRevision() : 0;
	}

	FootprintBounds ConstructionSystem::footprintBounds(uint64_t foundationId) const {
		const auto* foundation = m_constructionWorld->get(foundationId);
		return foundation != nullptr ? FootprintBounds{foundation->ring, foundation->holes} : FootprintBounds{world::PointRing{}};
	}

	bool ConstructionSystem::canBeCarriedOff(uint32_t defNameId) const {
		const auto& assetRegistry = assets::AssetRegistry::Get();
		auto*		marks = world->tryGetSystem<MarkSystem>();
		return !assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) &&
			   assetRegistry.hasCapability(defNameId, assets::CapabilityType::Carryable) && marks != nullptr && marks->regionKindOf(defNameId).valid();
	}

	template <typename GroundAt>
	void ConstructionSystem::scanLoose(const GroundAt& groundAt) const {
		scanPiles(groundAt);
		scanCrates(groundAt);
	}

	template <typename GroundAt>
	void ConstructionSystem::scanPiles(const GroundAt& groundAt) const {
		const auto& assetRegistry = assets::AssetRegistry::Get();
		for (const auto& [pile, stack, location, appearance] : world->view<ResourceStack, Location, Appearance>()) {
			const ScannedGround ground = stack.quantity > 0 ? groundAt(pile, location.point) : ScannedGround{};
			if (ground.scan != nullptr) {
				// Somebody's own thing is no material, and stays his where it is set down.
				const uint32_t defNameId = assetRegistry.getDefNameId(appearance.defName);
				const bool	   shared = mayTake(*world, kInvalidEntity, stack.uniqueItem);
				if (canBeCarriedOff(defNameId) && !(shared && ground.wanted != nullptr && ground.wanted->remaining(appearance.defName) > 0)) {
					ground.scan->loose.push_back({.defNameId = defNameId, .position = location.point});
				}
			}
		}
	}

	ConstructionSystem::SiteScan ConstructionSystem::scanPart(const FootprintBounds& part) const {
		SiteScan scan;
		scanLoose([&](EntityID, const world::WorldPoint& point) {
			return part.contains(point) ? ScannedGround{.bounds = &part, .scan = &scan} : ScannedGround{};
		});
		return scan;
	}

	bool ConstructionSystem::carriedElsewhere(EntityID crate, uint64_t goalId) const {
		for (const auto& [colonist, inventory, task] : world->view<Inventory, Task>()) {
			if (inventory.carryingPackagedEntity == static_cast<uint64_t>(crate)) {
				return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.target.entity() == crate &&
					   task.chain.goal.goalId != goalId;
			}
		}
		return true;
	}

	template <typename GroundAt>
	void ConstructionSystem::scanCrates(const GroundAt& groundAt) const {
		const auto* marks = world->tryGetSystem<MarkSystem>();
		if (marks == nullptr || !marks->crateKind().valid()) {
			return;
		}
		for (const auto& [crate, packaged, location, appearance] : world->view<Packaged, Location, Appearance>()) {
			const ScannedGround ground = groundAt(crate, location.point);
			if (ground.scan == nullptr) {
				continue;
			}
			// A crate this near its placement counts as there already (haveMet), so nobody would lift it.
			if (const auto& bound = packaged.targetPosition;
				bound.has_value() && (ground.bounds->contains(*bound) || world::distanceMeters(*bound, location.point) <= ActionSystem::kSameSpotMeters)) {
				continue;
			}
			const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(appearance.defName);
			if (packaged.beingCarried) {
				const Mark* mark = marks->registry().find(placeKey(location.point, defNameId));
				if (mark == nullptr || mark->crate != crate || carriedElsewhere(crate, mark->goalId)) {
					continue;
				}
			}
			ground.scan->loose.push_back({.defNameId = defNameId, .position = location.point, .crate = crate});
		}
	}

	ConstructionSystem::SiteScan ConstructionSystem::scanSite(const FootprintBounds& bounds, const StructureBlueprint& blueprint) const {
		auto&	 assetRegistry = assets::AssetRegistry::Get();
		SiteScan scan;
		const auto wanted = [&](uint32_t defNameId) { return blueprint.remaining(assetRegistry.getDefName(defNameId)) > 0; };
		// Inside the ring, or with a body reaching over its edge from outside.
		const auto check = [&](uint32_t defNameId, world::WorldPoint at, const assets::PlacedEntity& placed) {
			const bool stands = assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable);
			if ((stands || (canBeCarriedOff(defNameId) && !wanted(defNameId))) && bounds.overlappedBy(assetRegistry, at, placed)) {
				(stands ? scan.things : scan.loose).push_back({.defNameId = defNameId, .position = at});
			}
		};

		scanLoose([&](EntityID, const world::WorldPoint& point) {
			return bounds.contains(point) ? ScannedGround{.bounds = &bounds, .wanted = &blueprint, .scan = &scan} : ScannedGround{};
		});

		for (const SpawnedHarvestables::Entry& spawned : m_spawned.all()) {
			check(spawned.defNameId, spawned.point, spawned.placed);
		}

		if (m_placementExecutor == nullptr || ground == nullptr) {
			return scan;
		}

		const float reach = siteScanReachMeters();
		const world::PointRing corners = siteCorners(bounds, reach);
		const world::CornerBox box = world::boxRound(corners);
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
			// A chunk whose flora isn't placed yet may hold a blocker: not known clear, so the site waits.
			if (!ground->isPlaced(coord, world::globe::GroundScope::Simulation) || m_placementExecutor->getChunkIndex(coord) == nullptr) {
				scan.unplacedChunk = true;
				continue;
			}
			for (const assets::PlacementExecutor::PlacedHit& hit : m_placementExecutor->placedIn(coord, box.low, glm::vec2(box.size))) {
				check(assetRegistry.getDefNameId(hit.entity->defName), hit.point, *hit.entity);
			}
		}
		return scan;
	}

	bool ConstructionSystem::isWallHostBuilt(uint64_t segmentId) const {
		if (m_constructionWorld == nullptr) {
			// No topology wired (headless/unit context): ungate so the lifecycle still runs.
			return true;
		}
		const auto* segment = m_constructionWorld->getSegment(segmentId);
		if (segment == nullptr) {
			return false; // unknown segment: keep it gated until the topology catches up
		}
		const auto* host = m_constructionWorld->get(segment->hostFoundation);
		// A freestanding wall (no host) is ungated; a hosted wall waits for Built.
		if (host == nullptr) {
			return segment->hostFoundation == construction::kInvalidFoundation;
		}
		return host->state == construction::FoundationState::Built;
	}

	bool ConstructionSystem::isOpeningHostSegmentBuilt(uint64_t openingId) const {
		if (m_constructionWorld == nullptr) {
			// No topology wired (headless/unit context): ungate so the lifecycle still runs.
			return true;
		}
		const auto* opening = m_constructionWorld->getOpening(openingId);
		if (opening == nullptr) {
			return false; // unknown opening: keep it gated until the topology catches up
		}
		const auto* segment = m_constructionWorld->getSegment(opening->segment);
		if (segment == nullptr) {
			return false; // unknown host segment: stay gated
		}
		return segment->state == construction::FoundationState::Built;
	}

	void ConstructionSystem::requestMaterials(const StructureBlueprint& blueprint, uint64_t umbrellaGoalId, ColonySupply& supply) {
		std::vector<uint32_t> due;
		for (const auto& [defName, requiredQty] : blueprint.required) {
			const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(defName);
			if (defNameId != 0 && blueprint.remaining(defName) > 0) {
				due.push_back(defNameId);
			}
		}
		// Accepted first: the umbrella's remaining need, which its supply is opened for, counts only what it accepts.
		GoalTaskRegistry::Get().updateGoal(umbrellaGoalId, [&due](GoalTask& goal) { goal.acceptedDefNameIds = due; });
		supply.keepGoals(umbrellaGoalId, due);
	}

	std::vector<world::WorldPoint> ConstructionSystem::foundationBuilderSpots(const Structure& structure) const {
		if (structure.kind != StructureKind::Foundation || m_constructionWorld == nullptr) {
			return {};
		}
		const auto* foundation = m_constructionWorld->get(structure.graphId);
		if (foundation == nullptr) {
			return {};
		}
		const FootprintBounds bounds{foundation->ring, foundation->holes};
		const auto&			 constraints = assets::ConstructionRegistry::Get().constraints();
		const int			  count = construction::builderSpotCount(
			geometry::regionAreaSquareMeters(bounds.millimeters),
			construction::ringPerimeterMeters(bounds.millimeters),
			constraints.builderCapBase,
			constraints.builderCapPerSquareMeter,
			constraints.builderSpotMinSpacingMeters
		);
		return construction::builderSpots(
			foundation->ring, count, kBuilderSpotInsetMeters, constraints.builderSpotMinSpacingMeters, foundation->holes
		);
	}

	std::vector<construction::WallStand> ConstructionSystem::wallStandsFor(const Structure& structure) const {
		if (structure.kind != StructureKind::Wall || m_constructionWorld == nullptr) {
			return {};
		}
		return construction::wallStands(*m_constructionWorld, structure.graphId);
	}

	std::vector<construction::WallStand>
	ConstructionSystem::wallStandsFor(const Structure& structure, const construction::BuiltSeamClosures& builtClosures) const {
		if (structure.kind != StructureKind::Wall || m_constructionWorld == nullptr) {
			return {};
		}
		return construction::wallStands(*m_constructionWorld, structure.graphId, builtClosures);
	}

	std::uint64_t ConstructionSystem::wallSidesInputs() const {
		std::uint64_t hash = 14695981039346656037ULL;
		const auto	  mix = [&hash](std::uint64_t value) {
			   hash ^= value;
			   hash *= 1099511628211ULL;
		};
		for (const construction::WallSegment& segment : m_constructionWorld->segments()) {
			mix(segment.id * 2 + (construction::isBuilt(segment) ? 1 : 0));
		}
		mix(0);
		for (const construction::Opening& opening : m_constructionWorld->openings()) {
			mix(opening.id * 4 + (opening.state == construction::FoundationState::Built ? 1 : 0) +
				(opening.setting == construction::DoorSetting::LockedClosed ? 2 : 0));
		}
		return hash;
	}

	void ConstructionSystem::refreshWallStands() {
		if (m_constructionWorld == nullptr || (m_constructionWorld->version() == wallSidesVersion &&
											   m_constructionWorld->doorSettingVersion() == wallSidesDoorSettingVersion)) {
			return;
		}
		wallSidesVersion = m_constructionWorld->version();
		wallSidesDoorSettingVersion = m_constructionWorld->doorSettingVersion();
		const std::uint64_t inputs = wallSidesInputs();
		if (inputs == wallSidesHash) {
			return;
		}
		wallSidesHash = inputs;
		auto&																	registry = GoalTaskRegistry::Get();
		std::vector<std::pair<uint64_t, std::vector<construction::WallStand>>> refreshed;
		// The built walls' closures, worked out once for each structure a wall goal stands in.
		const std::vector<construction::StructureGroup>&				 groups = m_constructionWorld->structures();
		std::vector<std::optional<construction::BuiltSeamClosures>> builtClosures(groups.size());
		registry.forEachGoalOfType(GoalType::Build, [&](const GoalTask& goal) {
			const auto* structure = world->getComponent<Structure>(goal.destinationEntity);
			if (goal.owner != GoalOwner::ConstructionGoalSystem || goal.status != GoalStatus::Available || structure == nullptr ||
				structure->kind != StructureKind::Wall) {
				return;
			}
			const construction::StructureGroup* group = m_constructionWorld->structureOfWall(structure->graphId);
			if (group == nullptr) {
				refreshed.emplace_back(goal.id, std::vector<construction::WallStand>{});
				return;
			}
			std::optional<construction::BuiltSeamClosures>& closures = builtClosures[static_cast<std::size_t>(group - groups.data())];
			if (!closures) {
				closures.emplace(*m_constructionWorld, *group);
			}
			refreshed.emplace_back(goal.id, wallStandsFor(*structure, *closures));
		});
		for (auto& [goalId, stands] : refreshed) {
			registry.updateGoal(goalId, [&stands](GoalTask& goal) { goal.wallStands = std::move(stands); });
		}
	}

	uint64_t ConstructionSystem::ensureUmbrellaGoal(
		EntityID blueprintEntity, const Structure& structure, const StructureBlueprint& blueprint, GoalStatus status
	) {
		auto& registry = GoalTaskRegistry::Get();

		const world::WorldPoint sitePos = placeOf(*world, blueprintEntity);

		// The umbrella owns the destination slot. Because every child carries parentGoalId it is
		// always the (only) goal getGoalByDestination returns for this blueprint.
		const auto* existing = registry.getGoalByDestination(blueprintEntity);
		if (existing != nullptr && existing->type == GoalType::Build) {
			// Spots are placed only as the goal turns Available, never while it stays Available: claims hold
			// them by index.
			const bool			   becomingAvailable = status == GoalStatus::Available && existing->status != GoalStatus::Available;
			std::vector<world::WorldPoint> spots = becomingAvailable ? foundationBuilderSpots(structure) : std::vector<world::WorldPoint>{};
			std::vector<construction::WallStand> stands = becomingAvailable ? wallStandsFor(structure) : std::vector<construction::WallStand>{};
			// Materials are accepted only while due; requestMaterials names them again each pass.
			registry.updateGoal(existing->id, [status, becomingAvailable, &spots, &stands](GoalTask& g) {
				g.status = status;
				g.acceptedDefNameIds.clear();
				if (status != GoalStatus::Available) {
					g.builderSpots.clear();
					g.wallStands.clear();
				} else if (becomingAvailable) {
					g.builderSpots = std::move(spots);
					g.wallStands = std::move(stands);
				}
			});
			return existing->id;
		}

		// No umbrella yet (first tick for this blueprint). A stray non-Build top-level goal here
		// would be a bug from an earlier owner; createGoal updates the destination slot in place,
		// so this both creates the umbrella and reclaims the slot if needed.
		GoalTask buildGoal;
		buildGoal.type = GoalType::Build;
		buildGoal.owner = GoalOwner::ConstructionGoalSystem;
		buildGoal.destinationEntity = blueprintEntity;
		buildGoal.destinationPosition = sitePos;
		buildGoal.status = status;
		if (status == GoalStatus::Available) {
			buildGoal.builderSpots = foundationBuilderSpots(structure);
			buildGoal.wallStands = wallStandsFor(structure);
		}
		const uint64_t umbrellaId = registry.createGoal(std::move(buildGoal));

		LOG_DEBUG(
			Engine,
			"[Construction] Umbrella Build goal %llu for blueprint %u (status %d, work %.0f/%.0f)",
			static_cast<unsigned long long>(umbrellaId),
			static_cast<uint32_t>(blueprintEntity),
			static_cast<int>(status),
			static_cast<double>(blueprint.workDone),
			static_cast<double>(blueprint.workTotal)
		);
		return umbrellaId;
	}

	bool ConstructionSystem::deconstructDependentsCleared(const Structure& structure) const {
		if (m_constructionWorld == nullptr) {
			// No topology wired (headless/unit context): nothing to cascade-gate on.
			return true;
		}
		switch (structure.kind) {
			case StructureKind::Foundation:
				// A foundation may not deconstruct while any wall still stands on it, nor
				// while an extension waits to merge into it (the extension goes first, so
				// it never outlives its target). foundationHasWalls is the allocation-free
				// early-exit query (this runs every tick for each demolishing foundation).
				return !m_constructionWorld->foundationHasWalls(structure.graphId) &&
					   m_constructionWorld->pendingExtensionOf(structure.graphId) == construction::kInvalidFoundation;
			case StructureKind::Wall: {
				// A wall may not deconstruct while any opening sits on it.
				for (const auto& opening : m_constructionWorld->openings()) {
					if (opening.segment == structure.graphId) {
						return false;
					}
				}
				return true;
			}
			case StructureKind::FloorRemoval: {
				// The floor goes once no wall hosted on its foundation reaches over the part: the walls the
				// cut took are demolished or cancelled first.
				const auto* removal = m_constructionWorld->getRemoval(structure.graphId);
				return removal == nullptr ||
					   construction::wallsOutsideOutline(
						   *m_constructionWorld, removal->target, m_constructionWorld->structureFrame(removal->structure), removal->outlineRegion()
					   )
						   .empty();
			}
			case StructureKind::Opening:
			case StructureKind::Room:
				// Openings (and the non-blueprint Room) have no structural dependents.
				return true;
		}
		return true;
	}

	void ConstructionSystem::dumpDeliveredToGround(EntityID blueprintEntity, StructureBlueprint& blueprint) {
		// Every staged material in full, for a cancel (removeCancelled): all of it returns to the ground, no
		// longer staged on this about-to-be-removed blueprint, whatever work was done on it.
		dropDelivered(blueprint, placeOf(*world, blueprintEntity), /*keepRequired=*/false);
	}

	void ConstructionSystem::dropDeliveredBeyondRequired(EntityID blueprintEntity, world::WorldPoint at) {
		if (auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity)) {
			dropDelivered(*blueprint, at, /*keepRequired=*/true);
		}
	}

	void ConstructionSystem::dropDelivered(StructureBlueprint& blueprint, world::WorldPoint at, bool keepRequired) {
		const std::vector<std::pair<std::string, uint32_t>> held = blueprint.delivered;
		for (const auto& [defName, qty] : held) {
			uint32_t keep = 0;
			if (keepRequired) {
				for (const auto& [requiredName, requiredQty] : blueprint.required) {
					if (requiredName == defName) {
						keep = std::min(qty, requiredQty);
					}
				}
			}
			if (qty <= keep) {
				continue;
			}
			// The drop callback splits each quantity into stacks and scatters them, so one call per material is enough.
			Goods returned = liftDelivered(blueprint, defName, qty - keep);
			if (m_onDropResource) {
				m_onDropResource(std::move(returned), at, at);
			} else {
				LOG_WARNING(Engine, "[Construction] No drop callback: %u x %s a site gives back are lost", returned.quantity(), defName.c_str());
				spend(*world, std::move(returned));
			}
		}
	}

	void ConstructionSystem::cancelOpeningsOnWall(uint64_t segmentId, bool returnMaterials) {
		if (m_constructionWorld == nullptr) {
			return;
		}
		for (const auto& opening : m_constructionWorld->openings()) {
			if (opening.segment != segmentId || opening.entity == kInvalidEntity) {
				continue;
			}
			auto* openingBlueprint = world->getComponent<StructureBlueprint>(opening.entity);
			if (openingBlueprint == nullptr) {
				continue;
			}
			openingBlueprint->demolishing = true;
			if (returnMaterials) {
				dumpDeliveredToGround(opening.entity, *openingBlueprint);
				resetBlueprintGoals(opening.entity);
			}
		}
	}

	void ConstructionSystem::cancelBlueprint(EntityID blueprintEntity) {
		const auto* structure = world->getComponent<Structure>(blueprintEntity);
		auto*		blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
		if (structure == nullptr || blueprint == nullptr) {
			return;
		}
		blueprint->demolishing = true;
		removeCancelled(blueprintEntity, *structure, *blueprint);
	}

	bool ConstructionSystem::withdrawDemolition(EntityID blueprintEntity) {
		auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
		if (blueprint == nullptr || !blueprint->demolishing || blueprint->teardownBegun) {
			return false;
		}
		blueprint->demolishing = false;
		resetBlueprintGoals(blueprintEntity);
		return true;
	}

	bool ConstructionSystem::hasTopologyRecord(const Structure& structure) const {
		if (m_constructionWorld == nullptr) {
			return true;
		}
		switch (structure.kind) {
			case StructureKind::Wall:
				return m_constructionWorld->getSegment(structure.graphId) != nullptr;
			case StructureKind::Opening:
				return m_constructionWorld->getOpening(structure.graphId) != nullptr;
			case StructureKind::Foundation:
				return m_constructionWorld->get(structure.graphId) != nullptr;
			case StructureKind::FloorRemoval:
				return m_constructionWorld->getRemoval(structure.graphId) != nullptr;
			case StructureKind::Room:
				// A room is detected from walls, not kept in the topology, and is never a blueprint to cancel.
				return true;
		}
		return true;
	}

	void ConstructionSystem::removeCancelled(EntityID blueprintEntity, const Structure& structure, StructureBlueprint& blueprint) {
		if (structure.kind == StructureKind::Wall) {
			cancelOpeningsOnWall(structure.graphId, /*returnMaterials=*/true);
		}
		dumpDeliveredToGround(blueprintEntity, blueprint);
		resetBlueprintGoals(blueprintEntity);
		if (m_onStructureDeconstructed) {
			m_onStructureDeconstructed(blueprintEntity);
		} else if (m_warnedNoDeconstructCallback.insert(blueprintEntity).second) {
			// No callback: the blueprint stays demolishing and re-enters this branch every tick,
			// so warn once per entity instead of per tick.
			LOG_WARNING(
				Engine,
				"[Construction] Cancelled blueprint %u has no deconstructed callback set - not removed",
				static_cast<uint32_t>(blueprintEntity)
			);
		}
	}

	void ConstructionSystem::decideDeconstruct(EntityID blueprintEntity, const Structure& structure, StructureBlueprint& blueprint) {
		auto& registry = GoalTaskRegistry::Get();

		// Cancelled outside a tick (cancelBlueprint, a removal's cancel): already out of the topology, its entity destroyed
		// later. A goal left on it would be offered with nothing behind it.
		if (!hasTopologyRecord(structure)) {
			resetBlueprintGoals(blueprintEntity);
			return;
		}

		const bool ofFloor = structure.kind == StructureKind::FloorRemoval;
		if (blueprint.workDone <= 0.0F && !ofFloor) {
			// A demolishing structure with no work to undo can't be work-deconstructed (the `<work>` guards
			// refuse workDone <= 0). Remove it immediately through the SAME removal callback a worked
			// deconstruct fires, and retire any goals it owned. This is the cancel-a-blueprint case
			// (Clearing/AwaitingMaterials, workDone == 0): nothing was built, so ALL staged delivered[]
			// material is returned to the ground (fraction 1.0) at order-time, since the site is removed
			// promptly. A worked/built structure takes the path below; its salvage cut is dropped later,
			// when the tear-down work completes (the deconstructed-completion callback in GameScene).
			removeCancelled(blueprintEntity, structure, blueprint);
			return;
		}

		if (structure.kind == StructureKind::Wall) {
			cancelOpeningsOnWall(structure.graphId, /*returnMaterials=*/false);
		}

		// Worked/built teardown: leave delivered[] intact. The salvage drop (refundPercent% of the
		// manifest) happens when the tear-down WORK completes and the structure is actually removed,
		// via the deconstructed-completion callback in GameScene, NOT here at the order tick while the
		// structure is still standing.

		const world::WorldPoint sitePos = placeOf(*world, blueprintEntity);

		// One top-level Deconstruct goal owns the destination slot. If a stale Build umbrella (and
		// its children) is still parked there from before the demolish order, drop the whole tree
		// so the slot is free for the Deconstruct goal.
		const auto* existing = registry.getGoalByDestination(blueprintEntity);
		if (existing != nullptr && existing->type != GoalType::Deconstruct) {
			dropSiteMarks(blueprintEntity);
			registry.removeGoalWithChildren(existing->id);
			existing = nullptr;
		}

		// Cascade gate: a structure's Deconstruct goal goes Available only once its dependents are
		// gone (openings off a wall, walls off a foundation). Until then it holds a Blocked goal so
		// the building tears down in order: openings -> walls -> foundation.
		const bool cleared = deconstructDependentsCleared(structure);

		// A part of a floor is worked bare, like a site about to be built: what lies on it is carried off before its work
		// opens. Headless (no topology wired) there is no part to look over.
		const auto* removal = ofFloor && m_constructionWorld != nullptr ? m_constructionWorld->getRemoval(structure.graphId) : nullptr;
		const bool	open = floorWorkOpen(blueprint, existing);
		std::optional<FootprintBounds> part;
		SiteScan					   lying;
		if (removal != nullptr && cleared && !open) {
			part.emplace(removal->piece, removal->pieceHoles);
			lying = scanPart(*part);
		}
		const GoalStatus status = cleared && lying.loose.empty() ? GoalStatus::Available : GoalStatus::Blocked;

		if (part.has_value() && status == GoalStatus::Available) {
			dropSiteMarks(blueprintEntity);
		}

		// A floor removal with no work to undo completes as worked teardown does: its share is the floor's, salvaged by the
		// deconstructed callback, never dumped whole as a cancelled site's deliveries are.
		if (ofFloor && blueprint.workDone <= 0.0F && status == GoalStatus::Available) {
			resetBlueprintGoals(blueprintEntity);
			if (m_onStructureDeconstructed) {
				m_onStructureDeconstructed(blueprintEntity);
			}
			return;
		}

		if (existing != nullptr) {
			const uint64_t goalId = existing->id;
			if (existing->status != status) {
				registry.updateGoal(goalId, [status](GoalTask& g) { g.status = status; });
			}
			if (!lying.loose.empty()) {
				markSite(blueprintEntity, *part, goalId, lying);
			}
			return;
		}

		GoalTask deconstructGoal;
		deconstructGoal.type = GoalType::Deconstruct;
		deconstructGoal.owner = GoalOwner::ConstructionGoalSystem;
		deconstructGoal.destinationEntity = blueprintEntity;
		deconstructGoal.destinationPosition = sitePos;
		deconstructGoal.status = status;
		const uint64_t goalId = registry.createGoal(std::move(deconstructGoal));
		if (!lying.loose.empty()) {
			markSite(blueprintEntity, *part, goalId, lying);
		}

		LOG_DEBUG(
			Engine,
			"[Construction] Deconstruct goal %llu for blueprint %u (status %d, work %.0f/%.0f)",
			static_cast<unsigned long long>(goalId),
			static_cast<uint32_t>(blueprintEntity),
			static_cast<int>(status),
			static_cast<double>(blueprint.workDone),
			static_cast<double>(blueprint.workTotal)
		);
	}

	void ConstructionSystem::completeBlueprintNow(EntityID entity, StructureBlueprint& blueprint) {
		// Satisfy the manifest directly: delivered[] is the authoritative tracker (a build site
		// holds no Inventory), so a full build means delivered == required.
		blueprint.delivered = blueprint.required;

		// Finish the work and flip the phase exactly as the last Build tick would.
		blueprint.workDone = blueprint.workTotal;
		blueprint.phase = StructureBlueprint::BuildPhase::Complete;
		holdAsBuilt(*world, entity);

		// Retire every goal this blueprint owns (umbrella + children) so no Build goal lingers.
		resetBlueprintGoals(entity);

		// It skipped the clear and the start of building, so its ground is bared on the pass this
		// ends (or the next, from the dev endpoint): whatever stands there, trees included, with no yield.
		const auto* structure = world->getComponent<Structure>(entity);
		if (m_constructionWorld != nullptr && structure != nullptr && structure->kind == StructureKind::Foundation) {
			m_sitesEnteringConstruction.push_back(footprintBounds(structure->graphId));
			sitesCompletedAtOnce.push_back(m_sitesEnteringConstruction.back());
		}

		// Fire the SAME completion callback a real build uses (GameScene wires it to the same
		// lambda it gives ActionSystem), flipping ConstructionWorld state to Built and toasting.
		if (m_onStructureCompleted) {
			m_onStructureCompleted(entity);
		}

		LOG_INFO(Engine, "[Construction] DEV free-build completed blueprint %u", static_cast<uint32_t>(entity));
	}

	bool ConstructionSystem::forceCompleteBlueprint(EntityID blueprintEntity) {
		if (world == nullptr) {
			return false;
		}
		const auto* structure = world->getComponent<Structure>(blueprintEntity);
		auto*		blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
		if (structure == nullptr || blueprint == nullptr) {
			return false;
		}
		if (structure->kind != StructureKind::Foundation && structure->kind != StructureKind::Wall &&
			structure->kind != StructureKind::Opening) {
			return false;
		}
		if (blueprint->phase == StructureBlueprint::BuildPhase::Complete || blueprint->demolishing) {
			return false;
		}
		completeBlueprintNow(blueprintEntity, *blueprint);
		return true;
	}

	uint32_t ConstructionSystem::creditMaterialToSites(const std::string& defName, uint32_t amount) {
		if (world == nullptr || amount == 0) {
			return 0;
		}
		uint32_t credited = 0;
		for (auto [entity, structure, blueprint] : world->view<Structure, StructureBlueprint>()) {
			if (amount == 0) {
				break;
			}
			if (structure.kind != StructureKind::Foundation && structure.kind != StructureKind::Wall &&
				structure.kind != StructureKind::Opening) {
				continue;
			}
			if (blueprint.phase == StructureBlueprint::BuildPhase::Complete || blueprint.demolishing) {
				continue;
			}
			const uint32_t need = blueprint.remaining(defName);
			if (need == 0) {
				continue;
			}
			// Fill only this site's outstanding need, never more than we have left to hand out.
			// recordDelivery caps at the requirement, so this never over-fills the manifest.
			const uint32_t give = std::min(need, amount);
			const uint32_t recorded = blueprint.recordDelivery(defName, give);
			credited += recorded;
			amount -= recorded;
		}
		return credited;
	}

} // namespace ecs
