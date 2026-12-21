#include "ChunkHolds.h"

#include "World.h"
#include "components/Location.h"

#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace ecs {

	namespace {

		bool contains(const std::vector<world::ChunkCoordinate>& chunks, const world::ChunkCoordinate& chunk) {
			return std::find(chunks.begin(), chunks.end(), chunk) != chunks.end();
		}

		std::vector<world::ChunkCoordinate> coveredBy(world::WorldPoint at, const Footprint& footprint) {
			const glm::dvec2 low = glm::dvec2(footprint.lower) - glm::dvec2(footprint.marginMeters);
			const glm::dvec2 size = glm::dvec2(footprint.upper - footprint.lower) + glm::dvec2(2.0 * footprint.marginMeters);
			return world::WorldGrid::active().chunksCovering(at + low, size);
		}

		bool sameChunks(const std::vector<world::ChunkCoordinate>& held, const std::vector<world::ChunkCoordinate>& wanted) {
			return held.size() == wanted.size() &&
				   std::ranges::all_of(wanted, [&](const world::ChunkCoordinate& chunk) { return contains(held, chunk); });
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
			holder = &add(entity, world::HoldKind::Mover);
		}
		assert(!holder->footprint.has_value() && "a footprint holder registered as a mover");
		holder->nearMeters = world::moverNearRange(rangeMeters);
		holder->farMeters = world::moverFarRange(rangeMeters);
		reach(*holder, at);
	}

	ChunkHolds::Holder& ChunkHolds::add(EntityID entity, world::HoldKind kind) {
		const uint32_t index = getIndex(entity);
		if (index >= slotOfIndex.size()) {
			slotOfIndex.resize(index + 1, 0);
		}
		// A destroyed entity's index reused by a new one: the old holder was released when it was destroyed.
		holders.push_back({.entity = entity, .kind = kind});
		slotOfIndex[index] = static_cast<uint32_t>(holders.size());
		return holders.back();
	}

	void ChunkHolds::holdFootprint(EntityID entity, world::HoldKind kind, world::WorldPoint at, const Footprint& footprint) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			holder = &add(entity, kind);
		}
		assert((holder->footprint.has_value() || holder->chunks.empty()) && "a mover given a footprint");
		if (holder->kind != kind) {
			// Taken under the new kind before the old gives them back, so a chunk held under both never unloads between.
			if (manager != nullptr) {
				manager->hold(kind, holder->chunks);
				manager->release(holder->kind, holder->chunks);
			}
			holder->kind = kind;
		}
		holder->footprint = footprint;
		cover(*holder, at);
	}

	void ChunkHolds::cover(Holder& holder, world::WorldPoint at) {
		std::vector<world::ChunkCoordinate> covered = coveredBy(at, *holder.footprint);
		std::vector<world::ChunkCoordinate> givenBack;
		for (const world::ChunkCoordinate& chunk : holder.chunks) {
			if (!contains(covered, chunk)) {
				givenBack.push_back(chunk);
			}
		}
		std::vector<world::ChunkCoordinate> taken;
		for (const world::ChunkCoordinate& chunk : covered) {
			if (!contains(holder.chunks, chunk)) {
				taken.push_back(chunk);
			}
		}
		holder.chunks = std::move(covered);
		if (manager != nullptr) {
			manager->hold(holder.kind, taken);
			manager->release(holder.kind, givenBack);
		}
	}

	void ChunkHolds::moved(EntityID entity, world::WorldPoint at) {
		Holder* holder = find(entity);
		if (holder == nullptr) {
			return;
		}
		if (holder->footprint.has_value()) {
			cover(*holder, at);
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
			if (holder.footprint.has_value()) {
				const ChunkHolder* component = world.getComponent<ChunkHolder>(holder.entity);
				const bool written = component != nullptr && component->kind == holder.kind && component->footprint == *holder.footprint;
				if (!written || !sameChunks(holder.chunks, coveredBy(location->point, *holder.footprint))) {
					stray.push_back(holder.entity);
				}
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
		world.visitEach<ChunkHolder>([&](EntityID entity, const ChunkHolder&) {
			const Holder* holder = find(entity);
			if (holder == nullptr || !holder->footprint.has_value()) {
				stray.push_back(entity);
			}
			return true;
		});
		return stray;
	}

} // namespace ecs
