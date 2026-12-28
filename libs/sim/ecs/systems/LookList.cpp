#include "LookList.h"

#include "../EntityPosition.h"
#include "../components/Memory.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/SpatialIndex.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundKeeper.h>
#include <world/globe/ShorePoints.h>

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace ecs {

	namespace {

		// Two distances measured apart, on the ground and in a chunk's frame, differ by far less.
		constexpr float kMeasuringSlackMeters = 0.01F;

		// Two things with one key are in one cell, so no farther apart than this.
		constexpr float kSameKeyMeters = 2.0F * kPlaceKeyCentreReachMeters;

	} // namespace

	const LookList::Chunk* LookList::chunkAt(world::ChunkCoordinate coordinate) const {
		const auto found = std::ranges::find(nearChunks, coordinate, &Chunk::coordinate);
		return found != nearChunks.end() ? &*found : nullptr;
	}

	LookList::Chunk LookList::chunkNow(const Look& look, world::ChunkCoordinate coordinate) {
		constexpr auto kScope = world::globe::GroundScope::Simulation;
		Chunk		   chunk{.coordinate = coordinate};
		if (look.ground == nullptr) {
			return chunk;
		}
		if (look.ground->ground(coordinate, kScope) != nullptr) {
			chunk.groundVersion = look.ground->version(coordinate);
		}
		if (look.placement != nullptr && look.ground->isPlaced(coordinate, kScope)) {
			chunk.index = look.placement->getChunkIndex(coordinate);
			chunk.indexVersion = chunk.index != nullptr ? chunk.index->membershipVersion() : 0;
		}
		return chunk;
	}

	bool LookList::isGroundTheSame(const Look& look) const {
		return std::ranges::all_of(nearChunks, [&look](const Chunk& chunk) {
			const Chunk now = chunkNow(look, chunk.coordinate);
			return now.groundVersion == chunk.groundVersion && now.indexVersion == chunk.indexVersion;
		});
	}

	bool LookList::isPlaced(const PlaceKey& key, const world::WorldPoint& point, const Chunk& chunk) {
		if (chunk.index == nullptr) {
			return false;
		}
		const auto isIt = [&key, &chunk](const assets::PlacedEntity& placed) {
			return placed.defNameId == key.defNameId && placeKey(placed.point(chunk.coordinate), key.defNameId) == key;
		};
		return chunk.index->hasNearby(world::WorldGrid::active().metersFromMiddle(chunk.coordinate, point), kSameKeyMeters, isIt);
	}

	bool LookList::takeMemoryChanges(const Look& look, const Memory& memory) {
		bool	   isMissing = false;
		const bool isTold = memory.worldEntityChanges.forEachChangeSince(memoryRead, [&](const PlaceKey& key) {
			notPlaced.erase(key);
			const KnownWorldEntity* known = memory.getWorldEntity(key);
			const world::WorldPoint point = known != nullptr ? known->position : placeKeyCentre(key);
			if (isMissing || metersApart(gatheredFrom, point) > reach + kPlaceKeyCentreReachMeters) {
				return;
			}
			const bool isShore = key.defNameId == look.shoreDefNameId;
			if (known == nullptr) {
				isMissing = isShore || std::ranges::any_of(nearChunks, [&](const Chunk& chunk) { return isPlaced(key, point, chunk); });
			} else if (!isShore) {
				const world::ChunkCoordinate coordinate = point.chunk();
				if (const Chunk* chunk = chunkAt(coordinate); chunk != nullptr && !isPlaced(key, point, *chunk)) {
					notPlaced.emplace(key, Unplaced{.point = point, .chunk = coordinate});
				}
			}
		});
		return isTold && !isMissing;
	}

	void LookList::refresh(const Look& look, Memory& memory, SightClock& clock) {
		holdsKnownShore = holdsKnownShore && look.learnsShore;
		const bool isGood = isGathered && metersApart(gatheredFrom, look.center) + look.radiusMeters <= reach - kMeasuringSlackMeters &&
							(holdsKnownShore || !look.learnsShore) && isGroundTheSame(look) && takeMemoryChanges(look, memory);
		memory.worldEntityChanges.keep();
		memoryRead = memory.worldEntityChanges.version();
		clock.charge(SightPart::Remembered);
		if (!isGood) {
			gather(look, memory, clock);
		}
	}

	void LookList::gather(const Look& look, Memory& memory, SightClock& clock) {
		gatheredFrom = look.center;
		reach = look.radiusMeters + look.stepMeters + kMeasuringSlackMeters;
		holdsKnownShore = look.learnsShore;
		isGathered = true;
		++changeCount;

		const world::WorldGrid&				grid = world::WorldGrid::active();
		std::vector<world::ChunkCoordinate> coordinates;
		grid.chunksNear(look.center, reach + static_cast<float>(world::globe::kShorePointOffsetMeters), coordinates);
		nearChunks.clear();
		for (const world::ChunkCoordinate coordinate : coordinates) {
			nearChunks.push_back(chunkNow(look, coordinate));
		}

		// All he knows within reach is seen again here, so that at the cap what he was near longest ago goes first.
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::unordered_set<PlaceKey> placedKeys; // of what he knows, in the chunk he knows it in
		plants.clear();
		for (std::size_t index = 0; index < nearChunks.size(); ++index) {
			const Chunk& chunk = nearChunks[index];
			if (chunk.index == nullptr) {
				continue;
			}
			const geometry::globe::Frame frame = grid.chunkFrame(chunk.coordinate);
			for (const assets::PlacedEntity* placed : chunk.index->queryRadius(frame.toMeters(look.center.place()), reach)) {
				const std::uint16_t capabilityMask = registry.getCapabilityMask(placed->defNameId);
				if (placed->defNameId == 0 || capabilityMask == 0) {
					continue; // nothing he could know
				}
				const glm::dvec2		metersFromMiddle = placed->offset.meters();
				const world::WorldPoint point = frame.toPlace(metersFromMiddle);
				const PlaceKey			key = placeKey(point, placed->defNameId);
				if (const KnownWorldEntity* known = memory.getWorldEntity(key)) {
					memory.touch(key);
					if (known->position == point || known->position.chunk() == chunk.coordinate) {
						placedKeys.insert(key);
					}
					continue;
				}
				plants.push_back({
					.point = point,
					.metersFromMiddle = metersFromMiddle,
					.chunk = index,
					.defNameId = placed->defNameId,
					.capabilityMask = capabilityMask,
				});
			}
		}
		clock.charge(SightPart::Plants);

		notPlaced.clear();
		std::vector<world::WorldCell> cells;
		grid.cellsNear(look.center, reach, kMemoryCellSize, cells);
		std::vector<PlaceKey> notPlacedKeys;
		for (const auto& [defNameId, ofDefinition] : memory.worldEntitiesByDef) {
			if (defNameId == look.shoreDefNameId) {
				continue;
			}
			for (const world::WorldCell cell : cells) {
				const MemoryCell* remembered = ofDefinition.cellAt(cell);
				if (remembered == nullptr) {
					continue;
				}
				for (const PlaceKey& key : remembered->keys) {
					const world::WorldPoint& point = memory.getWorldEntity(key)->position;
					if (metersApart(look.center, point) <= reach && !placedKeys.contains(key)) {
						notPlaced.emplace(key, Unplaced{.point = point, .chunk = point.chunk()});
						notPlacedKeys.push_back(key);
					}
				}
			}
		}
		std::ranges::sort(notPlacedKeys);
		for (const PlaceKey& key : notPlacedKeys) {
			memory.touch(key);
		}
		clock.charge(SightPart::Remembered);

		shorePoints.clear();
		if (look.ground != nullptr && look.shoreDefNameId != 0) {
			for (const world::WorldPoint point : look.ground->shorePointsNear(look.center.place(), reach, world::globe::GroundScope::Simulation)) {
				if (!memory.touch(placeKey(point, look.shoreDefNameId)) || look.learnsShore) {
					shorePoints.push_back(point);
				}
			}
		}
		clock.charge(SightPart::Shore);
	}

	void LookList::takeRemoval(const assets::PlacementExecutor::RemovedEntity& removed, const PlaceKey& key, const Memory& memory) {
		const auto chunk = std::ranges::find(nearChunks, removed.coord, &Chunk::coordinate);
		// Another index than it knew: refresh finds that out, and goes through all of the chunk.
		if (chunk == nearChunks.end() || chunk->indexVersion != removed.indexBefore) {
			return;
		}
		chunk->indexVersion = removed.indexAfter;
		if (metersApart(gatheredFrom, removed.point) > reach + kSameKeyMeters) {
			return;
		}
		const auto listed = std::ranges::find_if(plants, [&](const Plant& plant) {
			return plant.point == removed.point && plant.defNameId == key.defNameId;
		});
		if (listed != plants.end()) {
			plants.erase(listed);
			++changeCount;
		}
		if (const KnownWorldEntity* known = memory.getWorldEntity(key)) {
			notPlaced.insert_or_assign(key, Unplaced{.point = known->position, .chunk = known->position.chunk()});
			++changeCount;
		}
	}

} // namespace ecs
