#include "ChunkHolding.h"

#include "EntityPosition.h"
#include "PlaceKey.h"
#include "PlacedItemIndex.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Structure.h"
#include "components/StructureBlueprint.h"
#include "components/Transform.h"
#include "systems/PlacedItemSystem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <glm/common.hpp>

#include <cassert>
#include <vector>

namespace ecs {

	namespace {

		// An item's body at its turn, round its pivot: Crate while Packaged, Furniture otherwise.
		ChunkHolder itemHolder(const World& world, EntityID entity) {
			const Appearance*			   appearance = world.getComponent<Appearance>(entity);
			const assets::AssetDefinition* def = appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
			const Rotation*				   rotation = world.getComponent<Rotation>(entity);
			ChunkHolder					   holder{.kind = world.hasComponent<Packaged>(entity) ? world::HoldKind::Crate : world::HoldKind::Furniture};
			if (def == nullptr) {
				return holder;
			}
			const ItemOutlines placed = placedOutlines(itemOutlines(*def), glm::vec2(0.0F), rotation != nullptr ? rotation->radians : 0.0F);
			for (const std::vector<std::vector<glm::vec2>>* rings : {&placed.collider, &placed.reserved, &placed.flat}) {
				for (const std::vector<glm::vec2>& ring : *rings) {
					for (const glm::vec2 point : ring) {
						holder.footprint.lower = glm::min(holder.footprint.lower, point);
						holder.footprint.upper = glm::max(holder.footprint.upper, point);
					}
				}
			}
			return holder;
		}

		world::WorldPoint locationOf(const World& world, EntityID entity) {
			const Location* location = world.getComponent<Location>(entity);
			assert(location != nullptr && "a chunk holder stands somewhere: setPosition first");
			return location->point;
		}

		// Whoever remembers the item where it stands knows it as a crate there, as if they had watched it packed; nobody else
		// learns of it. They go on remembering the item too, until they next see the place.
		void rememberAsCrate(World& world, EntityID entity) {
			const Appearance* appearance = world.getComponent<Appearance>(entity);
			if (appearance == nullptr) {
				return;
			}
			const PlaceKey place = placeKey(locationOf(world, entity), assets::AssetRegistry::Get().getDefNameId(appearance->defName));
			for (auto [holder, memory] : world.view<Memory>()) {
				if (memory.getWorldEntity(place) != nullptr) {
					memory.rememberCrate(entity, place);
				}
			}
		}

	} // namespace

	void setChunkHolder(World& world, EntityID entity, world::WorldPoint at, ChunkHolder holder) {
		if (ChunkHolder* held = world.getComponent<ChunkHolder>(entity)) {
			*held = holder;
		} else {
			world.addComponent<ChunkHolder>(entity, holder);
		}
		world.chunkHolds().holdFootprint(entity, holder.kind, at, holder.footprint);
		setPosition(world, entity, at);
	}

	Footprint footprintAround(world::WorldPoint position, std::span<const world::WorldPoint> outline, float marginMeters) {
		Footprint footprint;
		for (const world::WorldPoint& point : outline) {
			const glm::vec2 offset = world::offset(position, point);
			footprint.lower = glm::min(footprint.lower, offset);
			footprint.upper = glm::max(footprint.upper, offset);
		}
		footprint.marginMeters = marginMeters;
		return footprint;
	}

	world::HoldKind structureHoldKind(const World& world, EntityID entity) {
		const Structure*		  structure = world.getComponent<Structure>(entity);
		const StructureBlueprint* blueprint = world.getComponent<StructureBlueprint>(entity);
		const bool				  removalOrder = structure != nullptr && structure->kind == StructureKind::FloorRemoval;
		const bool				  unbuilt = blueprint != nullptr && blueprint->phase != StructureBlueprint::BuildPhase::Complete;
		return removalOrder || unbuilt ? world::HoldKind::Site : world::HoldKind::Building;
	}

	void placeStructure(World& world, EntityID entity, world::WorldPoint at, std::span<const world::WorldPoint> outline, float marginMeters) {
		assert(world.hasComponent<Structure>(entity) && "placeStructure on an entity with no Structure");
		setChunkHolder(world, entity, at, {.kind = structureHoldKind(world, entity), .footprint = footprintAround(at, outline, marginMeters)});
	}

	void holdAsBuilt(World& world, EntityID entity) {
		if (const ChunkHolder* holder = world.getComponent<ChunkHolder>(entity)) {
			Footprint		 footprint = holder->footprint;
			const Structure* structure = world.getComponent<Structure>(entity);
			// A built foundation never scans for blockers, so it holds only the chunks under its outline.
			if (structure != nullptr && structure->kind == StructureKind::Foundation) {
				footprint.marginMeters = 0.0F;
			}
			setChunkHolder(world, entity, locationOf(world, entity), {.kind = structureHoldKind(world, entity), .footprint = footprint});
		}
	}

	void holdAsItem(World& world, EntityID entity) {
		setChunkHolder(world, entity, locationOf(world, entity), itemHolder(world, entity));
	}

	void package(World& world, EntityID entity, Packaged packaged) {
		if (Packaged* existing = world.getComponent<Packaged>(entity)) {
			*existing = packaged;
		} else {
			world.addComponent<Packaged>(entity, packaged);
			rememberAsCrate(world, entity);
		}
		holdAsItem(world, entity);
		auto* items = world.tryGetSystem<PlacedItemSystem>();
		if (items == nullptr) {
			return;
		}
		items->items().takeOut(entity);
		const Appearance* appearance = world.getComponent<Appearance>(entity);
		if (packaged.targetPosition.has_value() && appearance != nullptr) {
			const Rotation* rotation = world.getComponent<Rotation>(entity);
			const float		turnRadians = packaged.targetRotation.value_or(rotation != nullptr ? rotation->radians : 0.0F);
			items->items().setTarget(entity, appearance->defName, *packaged.targetPosition, turnRadians, assets::AssetRegistry::Get());
		}
	}

	void install(World& world, EntityID entity, world::WorldPoint at, std::optional<float> turnRadians) {
		if (Rotation* rotation = world.getComponent<Rotation>(entity); rotation != nullptr && turnRadians.has_value()) {
			rotation->radians = *turnRadians;
		}
		world.removeComponent<Packaged>(entity);
		setChunkHolder(world, entity, at, itemHolder(world, entity));
		rememberOwnBed(world, entity);
	}

} // namespace ecs
