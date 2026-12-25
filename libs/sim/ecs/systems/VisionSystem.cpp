#include "VisionSystem.h"

#include "TimeSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Knowledge.h"
#include "../components/Memory.h"
#include "../components/Location.h"
#include "../components/Packaged.h"

#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <construction/StructureFrame.h>

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"
#include "assets/placement/PlacementExecutor.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"
#include "world/globe/GroundKeeper.h"

#include <predicates/Predicates.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>

namespace ecs {

	namespace {
		// Synthetic definition name for shore points, the land beside water where
		// colonists stand to drink
		constexpr const char* kShoreDefName = "Terrain_Shore";

		/// The recipe learning `newlyLearnedId` unlocks: one that is not innate, has an input he knew nothing for until now, and
		/// whose inputs the colonist now all knows, a group by any one of its items. None when there is none.
		const assets::RecipeDef* recipeUnlockedBy(
			const Knowledge& knowledge,
			uint32_t newlyLearnedId,
			const assets::RecipeRegistry& recipeRegistry
		) {
			for (const auto& [defName, recipe] : recipeRegistry.allRecipes()) {
				if (recipe.innate) {
					continue;
				}
				const auto knows = [&](uint32_t item) { return knowledge.knows(item); };
				if (recipe.isUnlockedBy(newlyLearnedId, knows)) {
					return &recipe;
				}
			}
			return nullptr;
		}
	} // namespace

	void VisionSystem::ensureTerrainDefinitionsRegistered() {
		if (m_terrainDefsRegistered) {
			return;
		}

		auto& registry = assets::AssetRegistry::Get();

		// Colonists drink and wash AT the shore
		m_shoreCapabilityMask = static_cast<uint16_t>(
			(1U << static_cast<size_t>(assets::CapabilityType::Drinkable)) | (1U << static_cast<size_t>(assets::CapabilityType::Washable))
		);

		// Register synthetic shore definition
		m_shoreDefNameId = registry.registerSyntheticDefinition(kShoreDefName, m_shoreCapabilityMask);

		m_terrainDefsRegistered = true;
	}

	bool VisionSystem::SightShape::holds(world::WorldPoint standing, world::WorldPoint point) const {
		return metersApart(standing, point) <= radius;
	}

	std::optional<VisionSystem::SightShape> VisionSystem::sightShape(EntityID observer) const {
		const auto found = shapes.find(observer);
		return found != shapes.end() ? std::optional<SightShape>(found->second) : std::nullopt;
	}

	void VisionSystem::update(float /*deltaTime*/) {
		// Throttle: only run every N frames to reduce CPU overhead
		// Colonists walk 2 m/s, so a pass every 5 frames (12 a second at 60 fps, 24 at 120) is plenty
		m_frameCounter++;
		if (m_frameCounter < m_updateInterval) {
			return;
		}
		m_frameCounter = 0;
		m_sightingTime.reset();
		m_lastPassAt = world->getSystem<TimeSystem>().simulationSeconds();
		ensureTerrainDefinitionsRegistered();

		gatherSeeables();
		shapes.clear();
		for (auto [entity, location, memory] : world->view<Location, Memory>()) {
			shapes.insert_or_assign(entity, SightShape{.center = location.point, .radius = memory.sightRadius});
			rememberStructures(location.point, memory.sightRadius, memory);
			lookOver(entity, location.point, memory.sightRadius, memory, world->getComponent<Knowledge>(entity));
		}

		for (const Discovery& discovery : m_learnedScratch) {
			for (const DiscoveryObserver& listener : m_discoveryObservers) {
				listener(discovery);
			}
		}
		m_learnedScratch.clear();

	}

	void VisionSystem::rememberArea(EntityID observer, world::WorldPoint center, float radiusMeters) {
		auto* memory = world->getComponent<Memory>(observer);
		if (memory == nullptr) {
			return;
		}
		ensureTerrainDefinitionsRegistered();
		m_sightingTime.reset();
		gatherSeeables();
		lookOver(observer, center, radiusMeters, *memory, world->getComponent<Knowledge>(observer));
		m_learnedScratch.clear();
	}

	void VisionSystem::gatherSeeables() {
		seeables.clear();
		seeableIndex.clear();
		for (auto [entity, location, appearance] : world->view<Location, Appearance>()) {
			seeableIndex.insert(seeables.size(), location.point);
			seeables.push_back({.entity = entity, .point = location.point, .appearance = &appearance});
		}
	}

	void VisionSystem::rememberStructures(world::WorldPoint center, float radiusMeters, Memory& memory) const {
		if (constructionWorld == nullptr) {
			return;
		}
		const world::Frame frame = world::Frame::at(center);
		const auto		   radiusMm = static_cast<double>(radiusMeters) * 1000.0;
		const auto		   isNear = [&](geometry::Vec2i64 from, geometry::Vec2i64 to, std::int64_t halfThickness) {
			return geometry::distanceToSegment({0, 0}, from, to) <= radiusMm + static_cast<double>(halfThickness);
		};
		for (const construction::WallSegment& wall : constructionWorld->segments()) {
			if (!construction::isBuilt(wall)) {
				continue;
			}
			const std::optional<construction::WallInFrame> line = construction::inFrame(frame, *constructionWorld, wall);
			if (line.has_value() && isNear(line->start, line->end, construction::halfThicknessMm(wall))) {
				memory.rememberSegment(wall.id);
			}
		}
		for (const construction::Opening& opening : constructionWorld->openings()) {
			if (opening.state != construction::FoundationState::Built) {
				continue;
			}
			const geometry::Ring footprint = construction::openingFootprint(*constructionWorld, frame, opening);
			for (std::size_t corner = 0; corner < footprint.size(); ++corner) {
				if (isNear(footprint[corner], footprint[(corner + 1) % footprint.size()], 0)) {
					memory.rememberOpening(opening.id);
					break;
				}
			}
		}
	}

	void VisionSystem::learn(EntityID observer, Knowledge& knowledge, uint32_t defNameId) {
		if (!knowledge.learn(defNameId)) {
			return;
		}
		auto& registry = assets::AssetRegistry::Get();
		m_learnedScratch.push_back({.colonist = observer, .kind = DiscoveryKind::NewKind, .definition = defNameId});
		const assets::RecipeDef* recipe = recipeUnlockedBy(knowledge, defNameId, assets::RecipeRegistry::Get());
		if (recipe == nullptr) {
			return;
		}
		m_learnedScratch.push_back({
			.colonist = observer,
			.kind = DiscoveryKind::Recipe,
			.definition = recipe->outputs.empty() ? 0U : registry.getDefNameId(recipe->outputs.front().defName),
			.recipeLabel = recipe->label,
		});
	}

	void VisionSystem::lookOver(EntityID observer, world::WorldPoint center, float radiusMeters, Memory& memory, Knowledge* knowledge) {
		auto& registry = assets::AssetRegistry::Get();

		const auto inRadius = [&](world::WorldPoint candidate) { return metersApart(center, candidate) <= radiusMeters; };

		// Reconciliation (vision-architecture D4): a remembered entity whose position
		// the observer can see RIGHT NOW, but which is neither in the placement index
		// nor among the ECS entities pass 2 sees this tick, is stale -- forget it so
		// tasks fail gracefully and belief replans trigger. This is the continuous, look-and-correct corrector for
		// targets the colonist is away from; ActionSystem keeps its at-target
		// forgets (the synchronous backstop that closes the 0-5 frame throttle
		// window where AIDecision could re-select a just-failed phantom).
		//
		// Gate cheaply: the radius before the index query (the costly step). The index check distinguishes
		// destructive harvest/pickup (removeEntity drops it from the index ->
		// forget) from a regrowth cooldown (entity stays in the index, only a
		// separate cooldown map flips -> keep). Shore entries are synthetic
		// terrain, not placement entities; they never disappear, so skip them.
		//
		// Entries absent from the index are only candidates: piles, storage containers, stations and
		// spawned flora live in the ECS alone, so pass 2 strikes off each one it sees,
		// and what is left after it is forgotten. An unchanged pile in view then costs
		// no memory write. Forgetting a SET of keys is order-independent (no LRU/
		// capability state read here depends on order), so this stays deterministic
		// regardless of unordered_map traversal order.
		//
		// Null placement data -> can't verify -> forget nothing (same guard as
		// pass 1). Cost: one pass over knownWorldEntities per observer per tick
		// (throttled to every m_updateInterval frames); a colonist's remembered
		// set is realistically dozens-to-hundreds, and most entries fail the cheap
		// radius gate before ever touching the index.
		//
		// Looked for in every placed chunk in sight, which hold all of it: a thing's own chunk is asked for only when
		// some chunk in sight is not placed and none of the rest holds it.
		const bool readsPlaced = m_placementExecutor != nullptr && ground != nullptr;
		const bool readsShore  = ground != nullptr && m_shoreDefNameId != 0;
		std::vector<world::ChunkCoordinate>& chunksInSight = chunksInSightScratch;
		chunksInSight.clear();
		if (readsPlaced) {
			world::WorldGrid::active().chunksNear(center, radiusMeters, chunksInSight);
		}
		std::vector<PlacedChunk>& placedInSight = placedInSightScratch;
		placedInSight.clear();
		if (readsPlaced) {
			for (const world::ChunkCoordinate coord : chunksInSight) {
				if (const auto* index = ground->isPlaced(coord, world::globe::GroundScope::Simulation) ? m_placementExecutor->getChunkIndex(coord) : nullptr) {
					placedInSight.push_back({coord, index});
				}
			}
		}
		std::vector<StaleCandidate>& stale = m_staleScratch;
		stale.clear();
		if (!placedInSight.empty()) {
			for (const auto& [key, known] : memory.knownWorldEntities) {
				// Shore points are terrain, not placement entities -- never reconcile.
				if (known.defNameId == m_shoreDefNameId) {
					continue;
				}

				if (!inRadius(known.position)) {
					continue; // out of sight radius
				}

				// Existence check: is a PlacedEntity of the same defName still in the
				// index near the remembered position? Query a tiny radius (the position
				// is the entity's own, quantized only by memory's 0.1 m cell), then
				// match by defName.
				const std::string& defName = registry.getDefName(known.defNameId);
				if (defName.empty()) {
					continue; // unknown id -> can't verify -> keep
				}

				constexpr float kPresenceEpsilon = 0.2F; // tiles; covers the 0.1m memory quantization
				// hasNearby is the allocation-free presence check (queryRadius would
				// build a vector just to test emptiness).
				const bool present = std::ranges::any_of(placedInSight, [&](const PlacedChunk& chunk) {
					return chunk.index->hasNearby(
						world::WorldGrid::active().metersFromMiddle(chunk.coordinate, known.position), kPresenceEpsilon, defName
					);
				});
				if (present) {
					continue;
				}
				if (placedInSight.size() < chunksInSight.size() &&
					std::ranges::find(placedInSight, known.position.chunk(), &PlacedChunk::coordinate) == placedInSight.end()) {
					continue; // chunk not placed -> can't verify -> keep
				}
				stale.push_back({key, known.position, known.defNameId, false});
			}
			std::ranges::sort(stale, {}, &StaleCandidate::key);
		}

		// Pass 1: placed entities from world generation (needs placement data wired).
		if (readsPlaced) {
			for (const auto& [coord, chunkIndex] : placedInSight) {
				// Remember each discovered entity
				for (const auto* placedEntity : chunkIndex->queryRadius(world::WorldGrid::active().metersFromMiddle(coord, center), radiusMeters)) {
					const world::WorldPoint placedAt = placedEntity->point(coord);

					// Get defNameId and capability mask for registry notification
					uint32_t defNameId = registry.getDefNameId(placedEntity->defName);
					if (defNameId == 0) {
						continue;
					}
					uint16_t capabilityMask = registry.getCapabilityMask(defNameId);

					// Remember in colonist's memory (returns true only for NEW discoveries)
					bool isNewDiscovery = memory.rememberWorldEntity(placedAt, defNameId, capabilityMask);

					if (isNewDiscovery && knowledge != nullptr) {
						learn(observer, *knowledge, defNameId);
					}
				}
			}
		}

		// Pass 2: ECS entities with Appearance (e.g., bio piles created by ActionSystem).
		// These are runtime-spawned entities, as opposed to those placed during world generation, movers
		// (other colonists) among them.
		// The index finds a candidate by float distance; the margin keeps every one inRadius takes.
		constexpr float kSeeableMarginMeters = 1.0F;
		nearSeeables.clear();
		seeableIndex.within(center, radiusMeters + kSeeableMarginMeters, nearSeeables);
		std::ranges::sort(nearSeeables);
		for (const std::uint64_t nearIndex : nearSeeables) {
			const auto& [otherEntity, otherAt, appearancePointer] = seeables[nearIndex];
			const Appearance& appearance = *appearancePointer;
			// Don't "see" yourself
			if (otherEntity == observer) {
				continue;
			}

			if (!inRadius(otherAt)) {
				continue;
			}

			// Get defNameId and capability mask from registry
			uint32_t defNameId = registry.getDefNameId(appearance.defName);
			if (defNameId != 0 && world->hasComponent<AgentRadius>(otherEntity)) {
				// A mover (a Location and an AgentRadius): remembered where and when it was seen,
				// its kind the def it appears as. Never a world entity, which is keyed by where it stands.
				if (!m_sightingTime.has_value()) {
					m_sightingTime = simulationSeconds(*world);
				}
				memory.rememberDynamicEntity(otherEntity, defNameId, otherAt, *m_sightingTime);
				continue;
			}
			// A crated item is used for nothing until it is set up: a crated bed is no bed. Not counted as
			// seen either, so an item the player re-crates where it stood is forgotten.
			if (world->hasComponent<Packaged>(otherEntity)) {
				continue;
			}
			if (defNameId != 0) {
				if (!stale.empty()) {
					const PlaceKey key = placeKey(otherAt, defNameId);
					const auto	   it  = std::ranges::lower_bound(stale, key, {}, &StaleCandidate::key);
					if (it != stale.end() && it->key == key) {
						it->seen = true; // here in the ECS, so not gone
					}
				}

				uint16_t capabilityMask = registry.getCapabilityMask(defNameId);

				// Remember in colonist's memory (returns true only for NEW discoveries)
				bool isNewDiscovery = memory.rememberWorldEntity(otherAt, defNameId, capabilityMask);

				if (isNewDiscovery && knowledge != nullptr) {
					learn(observer, *knowledge, defNameId);
				}
			}
		}

		for (const StaleCandidate& candidate : stale) {
			if (!candidate.seen) {
				memory.forgetWorldEntity(candidate.position, candidate.defNameId);
			}
		}

		// Pass 3: the places at the shore one can drink from.
		if (readsShore) {
			for (const world::WorldPoint shoreAt : ground->shorePointsNear(center.place(), radiusMeters, world::globe::GroundScope::Simulation)) {
				if (!inRadius(shoreAt)) {
					continue;
				}
				memory.rememberWorldEntity(shoreAt, m_shoreDefNameId, m_shoreCapabilityMask);
				if (knowledge != nullptr) {
					learn(observer, *knowledge, m_shoreDefNameId);
				}
			}
		}
	}

} // namespace ecs
