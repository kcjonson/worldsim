#include "ConstructionSystem.h"

#include "GoalSystemHelpers.h"
#include "MarkSystem.h"
#include "TimeSystem.h"

#include "../ColliderEntityIndex.h"
#include "../GoalTaskRegistry.h"
#include "../PointText.h"
#include "../StorageChanges.h"
#include "../EntityPosition.h"
#include <construction/StructureFrame.h>
#include "../components/Location.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Appearance.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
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
#include <world/coordinates/WorldGrid.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace ecs {

	namespace {
		// A site's box widened by `reach` on every side, as the placement indexes are queried: its low corner and its size.
		struct SiteBox {
			world::WorldPoint low;
			glm::vec2		  size;
		};
		SiteBox siteBoxOf(const FootprintBounds& site, float reach) {
			const world::WorldPoint lowest = site.frame.point(site.lowest);
			return {lowest + glm::vec2{-reach, -reach}, world::offset(lowest, site.frame.point(site.highest)) + glm::vec2{2.0F * reach, 2.0F * reach}};
		}

		// The chunks under a site's box widened by `reach` on every side, edges included, row by row.
		std::vector<world::ChunkCoordinate> chunksUnder(const FootprintBounds& site, float reach) {
			const glm::dvec2 widening(static_cast<double>(reach));
			const glm::dvec2 size = glm::dvec2(site.highest.x - site.lowest.x, site.highest.y - site.lowest.y) /
										static_cast<double>(geometry::kMillimetersPerMeter) +
									2.0 * widening;
			return world::WorldGrid::active().chunksCovering(site.frame.point(site.lowest) + (-widening), size);
		}
	} // namespace

	ConstructionDecision decideConstructionPhase(const StructureBlueprint& blueprint, bool footprintClear, bool materialsComplete) {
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

		if (!materialsComplete) {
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
			return;
		}
		m_frameCounter = 0;

		auto& registry = GoalTaskRegistry::Get();

		// Track which blueprint entities currently own goals so we can clean up goals for
		// blueprints that vanished or completed (BuildGoalSystem's cleanup shape). A blueprint
		// can own several goals (a Harvest per material, a Build), so
		// this is the set of destination entities, not goal ids.
		std::unordered_set<EntityID> entitiesWithGoals;
		for (const auto* goal : registry.getGoalsByOwner(GoalOwner::ConstructionGoalSystem)) {
			entitiesWithGoals.insert(goal->destinationEntity);
		}

		m_activeBlueprintCount = 0;
		bool gatheredSpawned = false;

		for (auto [entity, structure, blueprint] : world->view<Structure, StructureBlueprint>()) {
			// Foundations, walls, openings, and floor removals all flow through; rooms are not blueprints.
			if (structure.kind == StructureKind::Room) {
				continue;
			}
			const bool isWall = (structure.kind == StructureKind::Wall);
			const bool isOpening = (structure.kind == StructureKind::Opening);

			const uint64_t graphId = structure.graphId;

			// A demolishing blueprint is owned by the Deconstruct path: drop any leftover Build
			// goals and drive its Deconstruct goal (gated by the cascade order). Keep it OUT of the
			// stale set so the cleanup pass doesn't tear down the Deconstruct goal we just emitted.
			if (blueprint.demolishing) {
				decideDeconstruct(entity, structure, blueprint);
				entitiesWithGoals.erase(entity);
				m_activeBlueprintCount++;
				continue;
			}

			// A completed blueprint emits nothing; leave it in the stale set so the cleanup pass
			// below drops any lingering goals (the Build goal never self-retires via delivery).
			// Completion itself is flipped by ActionSystem's callback.
			if (blueprint.phase == StructureBlueprint::BuildPhase::Complete) {
				continue;
			}

			// DEV/TEST free-build: drive every non-Complete blueprint straight to Built, skipping
			// clear/haul/build entirely. Inert unless the flag is set, so normal play is untouched.
			// The entity is left in the stale set so its leftover goals are dropped by the cleanup
			// pass below; completion fires the SAME callback a normal build uses.
			if (m_freeBuild) {
				completeBlueprintNow(entity, blueprint);
				continue;
			}

			// Host gate: a wall waits on its host foundation being Built; an opening waits
			// on its host wall segment being Built. While gated the blueprint holds nothing
			// but a Blocked umbrella, and no haul/build goals emit (design: Walls /
			// Prerequisites; an opening sits on a wall and is built only once the wall is Built).
			// This is the front of the pipeline.
			const bool hostGated = (isWall && !isWallHostBuilt(graphId)) || (isOpening && !isOpeningHostSegmentBuilt(graphId));
			if (hostGated) {
				ensureUmbrellaGoal(entity, structure, blueprint, GoalStatus::Blocked);
				entitiesWithGoals.erase(entity);
				m_activeBlueprintCount++;
				continue;
			}

			// Walls and openings have no clear phase: they sit on a cleared, built host, so
			// the footprint is clear by construction. A foundation keeps its footprint clear until its
			// building starts: while it is Clearing or AwaitingMaterials it is scanned every pass, and
			// what turns up on it (flora placed late, a plant spawned there) is marked at once.
			const bool materialsDone = blueprint.materialsComplete();
			const bool isFoundation = !isWall && !isOpening;
			const bool keepsClear = isFoundation && (blueprint.phase == StructureBlueprint::BuildPhase::Clearing ||
													 blueprint.phase == StructureBlueprint::BuildPhase::AwaitingMaterials);
			if (keepsClear && !gatheredSpawned) {
				gatherSpawnedHarvestables();
				gatheredSpawned = true;
			}
			std::optional<FootprintBounds> scanned;
			SiteScan					   scan;
			if (keepsClear && m_constructionWorld != nullptr) {
				scanned = footprintBounds(graphId);
				scan = scanSite(*scanned);
			}
			const bool footprintClear = scan.clear();

			const ConstructionDecision decision = decideConstructionPhase(blueprint, footprintClear, materialsDone);

			// Advance the phase (idempotent). ActionSystem flips Complete itself on the last
			// Build tick, so we never downgrade out of Complete here.
			if (blueprint.phase != StructureBlueprint::BuildPhase::Complete) {
				// A foundation is built on bare ground: what is left on its footprint goes as building starts.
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
			// so the child Harvest goals never collide on the single-top-level-per-destination
			// guard.
			const GoalStatus umbrellaStatus = decision.emitBuildGoal ? GoalStatus::Available : GoalStatus::Blocked;
			const uint64_t	 umbrellaId = ensureUmbrellaGoal(entity, structure, blueprint, umbrellaStatus);

			// The site's marks follow what the scan found, each a child of the umbrella.
			if (scanned.has_value() && decision.nextPhase != StructureBlueprint::BuildPhase::UnderConstruction) {
				markSite(entity, *scanned, umbrellaId, scan.things);
			}
			if (decision.materialsHeld) {
				holdMaterialGoals(umbrellaId);
			} else if (decision.emitMaterialGoals) {
				emitMaterialGoals(entity, blueprint, umbrellaId);
			} else if (decision.emitBuildGoal) {
				// Materials staged: no material goals remain relevant; the umbrella is now Available
				// and ActionSystem advances workDone directly.
				retireMaterialGoals(entity, umbrellaId);
			}

			entitiesWithGoals.erase(entity);
			m_activeBlueprintCount++;
		}

		// Any construction-owned goals left over belong to blueprints that disappeared
		// (demolished, completed and removed). Drop them and their children.
		for (EntityID stale : entitiesWithGoals) {
			resetBlueprintGoals(stale);
		}

		bareSites();
		clearRemovedParts();
	}

	void ConstructionSystem::bareSites() {
		if (m_sitesEnteringConstruction.empty()) {
			return;
		}
		removeStaticsFromSites();
		movePilesOffSites(m_sitesEnteringConstruction);
		movePackagedOffSites(m_sitesEnteringConstruction);
		m_sitesEnteringConstruction.clear();
	}

	void ConstructionSystem::queuePartForClearing(const Structure& structure) {
		// Headless (no topology wired) there is no part to clear, as there is no footprint to bare.
		const auto* removal = m_constructionWorld != nullptr ? m_constructionWorld->getRemoval(structure.graphId) : nullptr;
		if (removal != nullptr) {
			partsOpeningForRemoval.emplace_back(removal->piece);
		}
	}

	void ConstructionSystem::clearRemovedParts() {
		if (partsOpeningForRemoval.empty()) {
			return;
		}
		movePilesOffSites(partsOpeningForRemoval);
		movePackagedOffSites(partsOpeningForRemoval);
		partsOpeningForRemoval.clear();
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
		const float			  reach = nav::placedObstacleReachMeters(assetRegistry);
		std::vector<Standing> standing;
		for (const FootprintBounds& site : m_sitesEnteringConstruction) {
			const SiteBox box = siteBoxOf(site, reach);
			for (const world::ChunkCoordinate& coord : chunksUnder(site, reach)) {
				const auto* chunkIndex = m_placementExecutor->getChunkIndex(coord);
				if (chunkIndex == nullptr) {
					continue;
				}
				// Copied out first: a removal moves the entities the query points at.
				standing.clear();
				const world::WorldGrid& grid = m_placementExecutor->placedGrid();
				for (const auto* placed : chunkIndex->queryBox(assets::metersInChunk(grid, coord, box.low), box.size)) {
					const world::WorldPoint at = placed->point(grid, coord);
					if (site.overlappedBy(assetRegistry, at, *placed)) {
						standing.push_back({placed->defName, at});
					}
				}
				for (const Standing& gone : standing) {
					const auto* def = assetRegistry.getDefinition(gone.defName);
					const bool	carried = def != nullptr && def->capabilities.carryable.has_value();
					if (carried && !m_onDropResource) {
						continue;
					}
					m_placementExecutor->removeEntity(coord, gone.point, gone.defName);
					if (carried) {
						m_onDropResource(gone.defName, site.nearestOutside(gone.point, kPileMoveMargin), def->capabilities.carryable->quantity, gone.point);
					}
				}
			}
		}
	}

	void ConstructionSystem::movePilesOffSites(const std::vector<FootprintBounds>& sites) {
		// With nowhere to drop them (no drop path wired), the piles stay where they are.
		if (!m_onDropResource) {
			return;
		}
		struct Moved {
			EntityID		  pile;
			std::string		  defName;
			uint32_t		  quantity;
			world::WorldPoint to;
			world::WorldPoint from;
		};
		std::vector<Moved> moved;
		for (auto [pile, stack, location, appearance] : world->view<ResourceStack, Location, Appearance>()) {
			for (const FootprintBounds& site : sites) {
				if (stack.quantity > 0 && site.contains(location.point)) {
					moved.push_back(
						{pile, appearance.defName, stack.quantity, site.nearestOutside(location.point, kPileMoveMargin), location.point}
					);
					break;
				}
			}
		}
		for (const Moved& move : moved) {
			destroyWorldEntity(*world, move.pile);
			// The old spot is on the site, so the drop never lands there: it is where the search for
			// ground restarts when none lies past the nearest edge.
			m_onDropResource(move.defName, move.to, move.quantity, move.from);
			LOG_DEBUG(
				Engine, "[Construction] Moved %u x %s off a site about to be built, to %s", move.quantity, move.defName.c_str(),
				pointText(move.to).c_str()
			);
		}
	}

	void ConstructionSystem::movePackagedOffSites(const std::vector<FootprintBounds>& sites) {
		if (!m_packagedSetDown) {
			return;
		}
		// One a colonist is on his way to fetch is left to him: moved, his pickup would land where it
		// was. He carries it off to its placement; once carrying it he sets it down off the site if he drops
		// the job, but if he drops the job before picking it up it stays on the site and is built over.
		std::unordered_set<uint64_t> fetched;
		for (auto [colonist, task] : world->view<Task>()) {
			(void)colonist;
			// A placement: work on a packaged thing (the loop below reads only packaged things).
			if (task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.target.entity() != kInvalidEntity) {
				fetched.insert(static_cast<uint64_t>(task.chain.target.entity()));
			}
		}
		struct Lying {
			EntityID		  item;
			world::WorldPoint to;
		};
		std::vector<Lying> lying;
		for (auto [item, packaged, location] : world->view<Packaged, Location>()) {
			// A carried item's position is where it was picked up, not where it is.
			if (packaged.beingCarried || fetched.contains(static_cast<uint64_t>(item))) {
				continue;
			}
			for (const FootprintBounds& site : sites) {
				// One whose placement is on the footprint is installed there; moving it off gains nothing.
				const bool placedOnSite = packaged.targetPosition.has_value() && site.contains(*packaged.targetPosition);
				if (site.contains(location.point) && !placedOnSite) {
					lying.push_back({item, site.nearestOutside(location.point, kPileMoveMargin)});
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
				Engine, "[Construction] Moved packaged entity %u off a site about to be built, to %s",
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
		EntityID blueprintEntity, const FootprintBounds& footprint, uint64_t umbrellaGoalId, std::span<const OnSite> onSite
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
		things.reserve(onSite.size());
		for (const OnSite& thing : onSite) {
			things.push_back({.kind = marks->regionKindOf(thing.defNameId), .defNameId = thing.defNameId, .position = thing.position});
		}
		marks->registry().keepRegion(
			MarkRegion{.owner = blueprintEntity, .rootGoalId = umbrellaGoalId, .footprint = footprint}, things, simulationSeconds(*world)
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
		if (blueprint == nullptr || (blueprint->phase != StructureBlueprint::BuildPhase::Clearing &&
									 blueprint->phase != StructureBlueprint::BuildPhase::AwaitingMaterials)) {
			dropSiteMarks(blueprintEntity);
			return;
		}
		gatherSpawnedHarvestables();
		const FootprintBounds footprint = footprintBounds(structure->graphId);
		markSite(blueprintEntity, footprint, umbrellaId, scanSite(footprint).things);
	}

	std::vector<FootprintBounds> constructionSiteFootprints(const construction::ConstructionWorld& world) {
		std::vector<FootprintBounds> sites;
		for (const auto& foundation : world.foundations()) {
			if (foundation.state != construction::FoundationState::Built) {
				sites.emplace_back(foundation.ring);
			}
		}
		for (const auto& removal : world.removals()) {
			sites.emplace_back(removal.piece);
		}
		return sites;
	}

	FootprintBounds ConstructionSystem::footprintBounds(uint64_t foundationId) const {
		const auto* foundation = m_constructionWorld->get(foundationId);
		return FootprintBounds{foundation != nullptr ? foundation->ring : world::PointRing{}};
	}

	void ConstructionSystem::gatherSpawnedHarvestables() {
		// A spawned plant neither moves nor changes kind, so the list stands until an entity with an Appearance is added or
		// any entity is destroyed.
		// The observer lives in the World that owns this system, which has no way to remove a system and destroys its
		// systems before its observers, so it never outlives the system it calls. A system put in another World watches
		// that one.
		if (m_watchedWorld != world) {
			world->addDestroyObserver([this](EntityID) { m_spawnedStale = true; });
			m_watchedWorld = world;
			m_spawnedStale = true;
		}
		const std::size_t appearances = world->count<Appearance>();
		if (!m_spawnedStale && appearances == m_appearanceCount) {
			return;
		}
		m_spawnedStale = false;
		m_appearanceCount = appearances;
		m_spawnedHarvestables.clear();
		const auto& assetRegistry = assets::AssetRegistry::Get();
		for (auto [entity, location, appearance] : world->view<Location, Appearance>()) {
			const uint32_t defNameId = assetRegistry.getDefNameId(appearance.defName);
			if (!assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable)) {
				continue;
			}
			m_spawnedHarvestables.push_back({defNameId, location.point, spawnedPlacement(*world, entity, location.point, appearance)});
		}
	}

	ConstructionSystem::SiteScan ConstructionSystem::scanSite(const FootprintBounds& bounds) const {
		auto&	 assetRegistry = assets::AssetRegistry::Get();
		SiteScan scan;
		// Inside the ring, or with a body reaching over its edge from outside.
		const auto check = [&](uint32_t defNameId, world::WorldPoint at, const assets::PlacedEntity& placed) {
			if (!assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) ||
				!bounds.overlappedBy(assetRegistry, at, placed)) {
				return;
			}
			scan.things.push_back({.defNameId = defNameId, .position = at});
		};

		for (const SpawnedHarvestable& spawned : m_spawnedHarvestables) {
			check(spawned.defNameId, spawned.point, spawned.placed);
		}

		if (m_placementExecutor == nullptr || m_processedChunks == nullptr) {
			return scan;
		}

		// Widened by the farthest any collider's outline reaches: a trunk standing outside may have its foot on the site.
		const float reach = nav::placedObstacleReachMeters(assetRegistry);
		const SiteBox box = siteBoxOf(bounds, reach);
		for (const world::ChunkCoordinate& coord : chunksUnder(bounds, reach)) {
			// A chunk whose flora isn't placed yet may hold a blocker: not known clear, so the site waits.
			const auto* chunkIndex = m_processedChunks->contains(coord) ? m_placementExecutor->getChunkIndex(coord) : nullptr;
			if (chunkIndex == nullptr) {
				scan.unplacedChunk = true;
				continue;
			}
			const world::WorldGrid& grid = m_placementExecutor->placedGrid();
			for (const auto* placed : chunkIndex->queryBox(assets::metersInChunk(grid, coord, box.low), box.size)) {
				check(assetRegistry.getDefNameId(placed->defName), placed->point(grid, coord), *placed);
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

	void ConstructionSystem::emitMaterialGoals(EntityID blueprintEntity, const StructureBlueprint& blueprint, uint64_t umbrellaGoalId) {
		auto& registry = GoalTaskRegistry::Get();
		auto& assetRegistry = assets::AssetRegistry::Get();

		const auto*		position = world->getComponent<Location>(blueprintEntity);
		const world::WorldPoint sitePos = position != nullptr ? position->point : world::WorldPoint{};

		// The umbrella accepts every material the site still lacks; its remaining need for each is
		// the manifest less delivered[], which any colonist holding the material may carry in. One
		// Harvest child per such material marks that cutting it is open; how much more to cut is the
		// umbrella's remaining need net of in-flight, and every cut carries its yield to the site.
		std::vector<uint32_t> due;
		for (const auto& [defName, requiredQty] : blueprint.required) {
			const uint32_t defNameId = assetRegistry.getDefNameId(defName);
			if (defNameId != 0 && blueprint.remaining(defName) > 0) {
				due.push_back(defNameId);
			}
		}
		registry.updateGoal(umbrellaGoalId, [&due](GoalTask& goal) { goal.acceptedDefNameIds = due; });

		std::vector<uint32_t> harvested;
		std::vector<uint64_t> retired;
		std::vector<uint64_t> reopened;
		for (const auto* child : registry.getChildGoals(umbrellaGoalId)) {
			if (child->type != GoalType::Harvest) {
				continue;
			}
			const bool wanted = std::find(due.begin(), due.end(), child->yieldDefNameId) != due.end() &&
								std::find(harvested.begin(), harvested.end(), child->yieldDefNameId) == harvested.end();
			if (wanted) {
				harvested.push_back(child->yieldDefNameId);
				if (child->status != GoalStatus::Available) {
					reopened.push_back(child->id);
				}
			} else {
				retired.push_back(child->id);
			}
		}
		for (uint64_t id : reopened) {
			registry.updateGoal(id, [](GoalTask& goal) { goal.status = GoalStatus::Available; });
		}
		for (uint64_t id : retired) {
			registry.removeGoal(id);
		}

		for (uint32_t defNameId : due) {
			if (std::find(harvested.begin(), harvested.end(), defNameId) != harvested.end()) {
				continue;
			}
			GoalTask harvestGoal;
			harvestGoal.type = GoalType::Harvest;
			harvestGoal.owner = GoalOwner::ConstructionGoalSystem;
			harvestGoal.destinationEntity = blueprintEntity;
			harvestGoal.destinationPosition = sitePos;
			harvestGoal.acceptedDefNameIds = {defNameId};
			harvestGoal.yieldDefNameId = defNameId;
			harvestGoal.parentGoalId = umbrellaGoalId; // child of umbrella: skips destination guard
			harvestGoal.status = GoalStatus::Available;
			registry.createGoal(std::move(harvestGoal));
			LOG_DEBUG(
				Engine,
				"[Construction] Harvest goal for blueprint %u: %s outstanding",
				static_cast<uint32_t>(blueprintEntity),
				assetRegistry.getDefName(defNameId).c_str()
			);
		}
	}

	std::vector<world::WorldPoint> ConstructionSystem::foundationBuilderSpots(const Structure& structure) const {
		if (structure.kind != StructureKind::Foundation || m_constructionWorld == nullptr) {
			return {};
		}
		const auto* foundation = m_constructionWorld->get(structure.graphId);
		if (foundation == nullptr) {
			return {};
		}
		const geometry::Ring ring = construction::ringFrame(foundation->ring).millimeters(foundation->ring);
		const auto&			 constraints = assets::ConstructionRegistry::Get().constraints();
		const int			 count = construction::builderSpotCount(
			 geometry::signedAreaSquareMeters(ring),
			 construction::ringPerimeterMeters(ring),
			  constraints.builderCapBase,
			  constraints.builderCapPerSquareMeter,
			  constraints.builderSpotMinSpacingMeters
		  );
		return construction::builderSpots(foundation->ring, count, kBuilderSpotInsetMeters);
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
			mix(opening.id * 2 + (opening.state == construction::FoundationState::Built ? 1 : 0));
		}
		return hash;
	}

	void ConstructionSystem::refreshWallStands() {
		if (m_constructionWorld == nullptr || m_constructionWorld->version() == wallSidesVersion) {
			return;
		}
		wallSidesVersion = m_constructionWorld->version();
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

		const auto*		position = world->getComponent<Location>(blueprintEntity);
		const world::WorldPoint sitePos = position != nullptr ? position->point : world::WorldPoint{};

		// The umbrella owns the destination slot. Because every child carries parentGoalId it is
		// always the (only) goal getGoalByDestination returns for this blueprint.
		const auto* existing = registry.getGoalByDestination(blueprintEntity);
		if (existing != nullptr && existing->type == GoalType::Build) {
			// Spots are placed only as the goal turns Available, never while it stays Available: claims hold
			// them by index.
			const bool			   becomingAvailable = status == GoalStatus::Available && existing->status != GoalStatus::Available;
			std::vector<world::WorldPoint> spots = becomingAvailable ? foundationBuilderSpots(structure) : std::vector<world::WorldPoint>{};
			std::vector<construction::WallStand> stands = becomingAvailable ? wallStandsFor(structure) : std::vector<construction::WallStand>{};
			// Materials are accepted only while due; emitMaterialGoals names them again each pass.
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
					   construction::wallsOutsideOutline(*m_constructionWorld, removal->target, removal->outline).empty();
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
		const auto* position = world->getComponent<Location>(blueprintEntity);
		dropDelivered(blueprint, position != nullptr ? position->point : world::WorldPoint{}, /*keepRequired=*/false);
	}

	void ConstructionSystem::dropDeliveredBeyondRequired(EntityID blueprintEntity, world::WorldPoint at) {
		if (auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity)) {
			dropDelivered(*blueprint, at, /*keepRequired=*/true);
		}
	}

	void ConstructionSystem::dropDelivered(StructureBlueprint& blueprint, world::WorldPoint at, bool keepRequired) {
		std::vector<std::pair<std::string, uint32_t>> kept;
		for (const auto& [defName, qty] : blueprint.delivered) {
			uint32_t keep = 0;
			if (keepRequired) {
				for (const auto& [requiredName, requiredQty] : blueprint.required) {
					if (requiredName == defName) {
						keep = std::min(qty, requiredQty);
					}
				}
			}
			// The drop callback splits each quantity into stacks and scatters them, so one call per material is enough.
			if (qty > keep && m_onDropResource) {
				m_onDropResource(defName, at, qty - keep, at);
			}
			if (keep > 0) {
				kept.emplace_back(defName, keep);
			}
		}
		blueprint.delivered = std::move(kept);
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

		// A floor removal with no work to undo still waits on its walls, then completes as worked teardown does: its share
		// is the floor's, salvaged by the deconstructed callback, never dumped whole as a cancelled site's deliveries are.
		if (structure.kind == StructureKind::FloorRemoval && blueprint.workDone <= 0.0F) {
			if (deconstructDependentsCleared(structure)) {
				resetBlueprintGoals(blueprintEntity);
				queuePartForClearing(structure);
				if (m_onStructureDeconstructed) {
					m_onStructureDeconstructed(blueprintEntity);
				}
				return;
			}
		} else if (blueprint.workDone <= 0.0F) {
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

		const auto*		position = world->getComponent<Location>(blueprintEntity);
		const world::WorldPoint sitePos = position != nullptr ? position->point : world::WorldPoint{};

		// Cascade gate: a structure's Deconstruct goal goes Available only once its dependents are
		// gone (openings off a wall, walls off a foundation). Until then it holds a Blocked goal so
		// the building tears down in order: openings -> walls -> foundation.
		const GoalStatus status = deconstructDependentsCleared(structure) ? GoalStatus::Available : GoalStatus::Blocked;

		// One top-level Deconstruct goal owns the destination slot. If a stale Build umbrella (and
		// its children) is still parked there from before the demolish order, drop the whole tree
		// so the slot is free for the Deconstruct goal.
		const auto* existing = registry.getGoalByDestination(blueprintEntity);
		if (existing != nullptr && existing->type != GoalType::Deconstruct) {
			dropSiteMarks(blueprintEntity);
			registry.removeGoalWithChildren(existing->id);
			existing = nullptr;
		}

		// A part of a floor is worked bare, like a site about to be built: what lies on it is set down off it as
		// its work opens.
		const bool opening = status == GoalStatus::Available && (existing == nullptr || existing->status != GoalStatus::Available);
		if (opening && structure.kind == StructureKind::FloorRemoval) {
			queuePartForClearing(structure);
		}

		if (existing != nullptr) {
			if (existing->status != status) {
				registry.updateGoal(existing->id, [status](GoalTask& g) { g.status = status; });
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

		// Retire every goal this blueprint owns (umbrella + children) so no Build goal lingers.
		resetBlueprintGoals(entity);

		// It skipped the clear and the start of building, so its ground is bared on the pass this
		// ends (or the next, from the dev endpoint): whatever stands there, trees included, with no yield.
		const auto* structure = world->getComponent<Structure>(entity);
		if (m_constructionWorld != nullptr && structure != nullptr && structure->kind == StructureKind::Foundation) {
			m_sitesEnteringConstruction.push_back(footprintBounds(structure->graphId));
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

	void ConstructionSystem::retireMaterialGoals(EntityID blueprintEntity, uint64_t umbrellaGoalId) {
		auto& registry = GoalTaskRegistry::Get();

		std::vector<uint64_t> toRemove;
		for (const auto* child : registry.getChildGoals(umbrellaGoalId)) {
			if (child->destinationEntity == blueprintEntity && child->type == GoalType::Harvest) {
				toRemove.push_back(child->id);
			}
		}
		for (uint64_t id : toRemove) {
			registry.removeGoalWithChildren(id);
		}
	}

	void ConstructionSystem::holdMaterialGoals(uint64_t umbrellaGoalId) {
		auto&				  registry = GoalTaskRegistry::Get();
		std::vector<uint64_t> held;
		for (const auto* child : registry.getChildGoals(umbrellaGoalId)) {
			if (child->type == GoalType::Harvest && child->status != GoalStatus::Blocked) {
				held.push_back(child->id);
			}
		}
		for (uint64_t id : held) {
			registry.updateGoal(id, [](GoalTask& goal) { goal.status = GoalStatus::Blocked; });
		}
	}

} // namespace ecs
