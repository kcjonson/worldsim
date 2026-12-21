#include "ChunkHolds.h"

#include "World.h"
#include "components/Location.h"

#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <utility>

namespace ecs {

	namespace {

		bool contains(const std::vector<world::ChunkCoordinate>& chunks, const world::ChunkCoordinate& chunk) {
			return std::find(chunks.begin(), chunks.end(), chunk) != chunks.end();
		}

	} // namespace

	ChunkHolds::ChunkHolds(ChunkHolds&& other) noexcept
		: slotOfIndex(std::move(other.slotOfIndex)),
		  holders(std::move(other.holders)),
		  manager(std::exchange(other.manager, nullptr)) {}

	ChunkHolds& ChunkHolds::operator=(ChunkHolds&& other) noexcept {
		if (this != &other) {
			releaseAll();
			slotOfIndex = std::move(other.slotOfIndex);
			holders = std::move(other.holders);
			manager = std::exchange(other.manager, nullptr);
		}
		return *this;
	}

	ChunkHolds::~ChunkHolds() { releaseAll(); }

	void ChunkHolds::releaseAll() {
		if (manager == nullptr) {
			return;
		}
		for (const Holder& holder : holders) {
			manager->release(holder.kind, holder.chunks);
		}
	}

	void ChunkHolds::attach(world::ChunkManager* to) {
		if (to == manager) {
			return;
		}
		releaseAll();
		manager = to;
		if (manager != nullptr) {
			for (const Holder& holder : holders) {
				manager->hold(holder.kind, holder.chunks);
			}
		}
	}

	const ChunkHolds::Holder* ChunkHolds::find(EntityID entity) const {
		const uint32_t index = getIndex(entity);
		if (index >= slotOfIndex.size() || slotOfIndex[index] == 0) {
			return nullptr;
		}
		const Holder& holder = holders[slotOfIndex[index] - 1];
		return holder.entity == entity ? &holder : nullptr;
	}

	ChunkHolds::Holder* ChunkHolds::find(EntityID entity) {
		return const_cast<Holder*>(std::as_const(*this).find(entity));
	}

	void ChunkHolds::holdAsMover(EntityID entity, world::WorldPoint at, float rangeMeters) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			const uint32_t index = getIndex(entity);
			if (index >= slotOfIndex.size()) {
				slotOfIndex.resize(index + 1, 0);
			}
			// A destroyed entity's index reused by a new one: the old holder was released when it was destroyed.
			holders.push_back({.entity = entity, .kind = world::HoldKind::Mover});
			slotOfIndex[index] = static_cast<uint32_t>(holders.size());
			holder = &holders.back();
		}
		holder->nearMeters = world::moverNearRange(rangeMeters);
		holder->farMeters = world::moverFarRange(rangeMeters);
		reach(*holder, at);
	}

	void ChunkHolds::moved(EntityID entity, world::WorldPoint at) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			return;
		}
		if (world::chunksWithin(at, holder->nearMeters) == holder->nearSpan && world::chunksWithin(at, holder->farMeters) == holder->farSpan) {
			return;
		}
		reach(*holder, at);
	}

	void ChunkHolds::reach(Holder& holder, world::WorldPoint at) {
		const world::WorldGrid& grid = world::WorldGrid::active();
		holder.nearSpan = world::chunksWithin(at, holder.nearMeters);
		holder.farSpan = world::chunksWithin(at, holder.farMeters);
		std::vector<world::ChunkCoordinate> nearChunks;
		std::vector<world::ChunkCoordinate> farChunks;
		world::appendSpan(grid, holder.nearSpan, nearChunks);
		world::appendSpan(grid, holder.farSpan, farChunks);

		std::vector<world::ChunkCoordinate> givenBack;
		std::erase_if(holder.chunks, [&](const world::ChunkCoordinate& chunk) {
			if (contains(farChunks, chunk)) {
				return false;
			}
			givenBack.push_back(chunk);
			return true;
		});
		std::vector<world::ChunkCoordinate> taken;
		for (const world::ChunkCoordinate& chunk : nearChunks) {
			if (!contains(holder.chunks, chunk)) {
				taken.push_back(chunk);
			}
		}
		holder.chunks.insert(holder.chunks.end(), taken.begin(), taken.end());
		if (manager != nullptr) {
			manager->hold(holder.kind, taken);
			manager->release(holder.kind, givenBack);
		}
	}

	void ChunkHolds::release(EntityID entity) {
		const Holder* holder = find(entity);
		if (holder == nullptr) {
			return;
		}
		if (manager != nullptr) {
			manager->release(holder->kind, holder->chunks);
		}
		const uint32_t slot = slotOfIndex[getIndex(entity)];
		slotOfIndex[getIndex(entity)] = 0;
		if (slot != holders.size()) {
			holders[slot - 1] = std::move(holders.back());
			slotOfIndex[getIndex(holders[slot - 1].entity)] = slot;
		}
		holders.pop_back();
	}

	std::span<const world::ChunkCoordinate> ChunkHolds::chunksOf(EntityID entity) const {
		const Holder* holder = find(entity);
		return holder != nullptr ? std::span<const world::ChunkCoordinate>(holder->chunks) : std::span<const world::ChunkCoordinate>();
	}

	std::vector<EntityID> ChunkHolds::strayHolders(const World& world) const {
		const world::WorldGrid& grid = world::WorldGrid::active();
		std::vector<EntityID>	stray;
		for (const Holder& holder : holders) {
			const Location* location = world.getComponent<Location>(holder.entity);
			if (location == nullptr) {
				stray.push_back(holder.entity);
				continue;
			}
			std::vector<world::ChunkCoordinate> nearChunks;
			std::vector<world::ChunkCoordinate> farChunks;
			world::appendSpan(grid, world::chunksWithin(location->point, holder.nearMeters), nearChunks);
			world::appendSpan(grid, world::chunksWithin(location->point, holder.farMeters), farChunks);
			const bool nearHeld = std::ranges::all_of(nearChunks, [&](const world::ChunkCoordinate& chunk) { return contains(holder.chunks, chunk); });
			const bool insideFar = std::ranges::all_of(holder.chunks, [&](const world::ChunkCoordinate& chunk) { return contains(farChunks, chunk); });
			if (!nearHeld || !insideFar) {
				stray.push_back(holder.entity);
			}
		}
		return stray;
	}

} // namespace ecs
