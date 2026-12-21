#include "ChunkHolds.h"

#include "PlacedItemIndex.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/Structure.h"
#include "components/StructureBlueprint.h"
#include "components/Transform.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cassert>
#include <utility>

namespace ecs {

	namespace {

		bool contains(const std::vector<world::ChunkCoordinate>& chunks, const world::ChunkCoordinate& chunk) {
			return std::find(chunks.begin(), chunks.end(), chunk) != chunks.end();
		}

		std::vector<world::ChunkCoordinate> coveredBy(world::WorldPoint at, const Footprint& footprint) {
			return world::WorldGrid::active().chunksCovering(at + glm::dvec2(footprint.lower), glm::dvec2(footprint.upper - footprint.lower));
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

	void setChunkHolder(World& world, EntityID entity, ChunkHolder holder) {
		const Location* location = world.getComponent<Location>(entity);
		assert(location != nullptr && "a chunk holder stands somewhere: setPosition first");
		const world::WorldPoint at = location->point;
		if (ChunkHolder* held = world.getComponent<ChunkHolder>(entity)) {
			*held = holder;
		} else {
			world.addComponent<ChunkHolder>(entity, holder);
		}
		world.chunkHolds().holdFootprint(entity, holder.kind, at, holder.footprint);
	}

	Footprint footprintAround(world::WorldPoint position, std::span<const world::WorldPoint> outline, float marginMeters) {
		Footprint footprint;
		for (const world::WorldPoint& point : outline) {
			const glm::vec2 offset = world::offset(position, point);
			footprint.lower = glm::min(footprint.lower, offset);
			footprint.upper = glm::max(footprint.upper, offset);
		}
		footprint.lower -= glm::vec2(marginMeters);
		footprint.upper += glm::vec2(marginMeters);
		return footprint;
	}

	world::HoldKind structureHoldKind(const World& world, EntityID entity) {
		const Structure*		  structure = world.getComponent<Structure>(entity);
		const StructureBlueprint* blueprint = world.getComponent<StructureBlueprint>(entity);
		const bool				  removalOrder = structure != nullptr && structure->kind == StructureKind::FloorRemoval;
		const bool				  unbuilt = blueprint != nullptr && blueprint->phase != StructureBlueprint::BuildPhase::Complete;
		return removalOrder || unbuilt ? world::HoldKind::Site : world::HoldKind::Building;
	}

	void holdAsStructure(World& world, EntityID entity, std::span<const world::WorldPoint> outline, float marginMeters) {
		assert(world.hasComponent<Structure>(entity) && "holdAsStructure on an entity with no Structure");
		const world::WorldPoint position = world.getComponent<Location>(entity)->point;
		setChunkHolder(world, entity, {.kind = structureHoldKind(world, entity), .footprint = footprintAround(position, outline, marginMeters)});
	}

	void holdAsBuilt(World& world, EntityID entity) {
		if (const ChunkHolder* holder = world.getComponent<ChunkHolder>(entity)) {
			setChunkHolder(world, entity, {.kind = structureHoldKind(world, entity), .footprint = holder->footprint});
		}
	}

	void holdAsItem(World& world, EntityID entity) {
		const Appearance*			   appearance = world.getComponent<Appearance>(entity);
		const assets::AssetDefinition* def = appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
		const Rotation*				   rotation = world.getComponent<Rotation>(entity);
		Footprint					   footprint;
		if (def != nullptr) {
			const ItemOutlines placed = placedOutlines(itemOutlines(*def), glm::vec2(0.0F), rotation != nullptr ? rotation->radians : 0.0F);
			for (const std::vector<std::vector<glm::vec2>>* rings : {&placed.collider, &placed.reserved, &placed.flat}) {
				for (const std::vector<glm::vec2>& ring : *rings) {
					for (const glm::vec2 point : ring) {
						footprint.lower = glm::min(footprint.lower, point);
						footprint.upper = glm::max(footprint.upper, point);
					}
				}
			}
		}
		const world::HoldKind kind = world.hasComponent<Packaged>(entity) ? world::HoldKind::Crate : world::HoldKind::Furniture;
		setChunkHolder(world, entity, {.kind = kind, .footprint = footprint});
	}

} // namespace ecs
