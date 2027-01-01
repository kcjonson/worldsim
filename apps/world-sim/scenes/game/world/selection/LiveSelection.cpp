#include "LiveSelection.h"

#include "WorldEntityResolve.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/TakeApart.h>
#include <ecs/WorkingStation.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/components/WildAnimal.h>

#include <algorithm>
#include <type_traits>
#include <variant>

namespace world_sim {

	namespace {

		/// A piece of furniture or a station, in its crate or out of it: one entity whichever it is.
		template <typename Item>
		Selection liveItem(const Item& item, const ecs::World& entities) {
			const ItemState state = itemState(entities, item.entityId);
			if (state == ItemState::Gone) {
				return NoSelection{};
			}
			const ecs::Location*	location = entities.getComponent<ecs::Location>(item.entityId);
			const world::WorldPoint point = location != nullptr ? location->point : item.point;
			if (state == ItemState::Station) {
				return CraftingStationSelection{.entityId = item.entityId, .defName = item.defName, .point = point};
			}
			return FurnitureSelection{
				.entityId = item.entityId,
				.defName = item.defName,
				.point = point,
				.isPackaged = state == ItemState::Crated,
			};
		}

		bool isIn(const ecs::World& entities, ecs::EntityID item, ecs::EntityID container) {
			const auto* stored = entities.getComponent<ecs::Inventory>(container);
			return stored != nullptr && std::ranges::find(stored->items, item, &ecs::ItemStack::uniqueItem) != stored->items.end();
		}

		template <typename>
		inline constexpr bool kUnhandled = false;

	} // namespace

	ItemState itemState(const ecs::World& entities, ecs::EntityID item) {
		if (!entities.isAlive(item)) {
			return ItemState::Gone;
		}
		if (entities.hasComponent<ecs::Packaged>(item)) {
			return ItemState::Crated;
		}
		return ecs::isInstalledStation(entities, item) ? ItemState::Station : ItemState::Furniture;
	}

	ecs::EntityID placedItem(const ecs::World& entities, const Selection& selection) {
		ecs::EntityID item = ecs::kInvalidEntity;
		if (const auto* furniture = std::get_if<FurnitureSelection>(&selection)) {
			item = furniture->entityId;
		} else if (const auto* station = std::get_if<CraftingStationSelection>(&selection)) {
			item = station->entityId;
		}
		return itemState(entities, item) != ItemState::Gone ? item : ecs::kInvalidEntity;
	}

	std::optional<MovableItem> movableItem(const ecs::World& entities, const Selection& selection) {
		MovableItem item;
		if (const auto* furniture = std::get_if<FurnitureSelection>(&selection)) {
			item = {.entityId = furniture->entityId, .defName = furniture->defName};
		} else if (const auto* station = std::get_if<CraftingStationSelection>(&selection)) {
			item = {.entityId = station->entityId, .defName = station->defName};
		} else {
			return std::nullopt;
		}
		const ItemState state = itemState(entities, item.entityId);
		if ((state != ItemState::Furniture && state != ItemState::Station) || ecs::isOrderedApart(entities, item.entityId)) {
			return std::nullopt;
		}
		const auto&					   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* definition = registry.getDefinition(item.defName);
		if ((definition != nullptr && definition->isSite()) || registry.siteOf(item.defName) != nullptr) {
			return std::nullopt;
		}
		return item;
	}

	Selection furnitureSelection(const ecs::World& entities, ecs::EntityID item) {
		const auto* appearance = entities.getComponent<ecs::Appearance>(item);
		return appearance != nullptr ? liveItem(FurnitureSelection{.entityId = item, .defName = appearance->defName, .point = {}, .isPackaged = false}, entities)
									 : NoSelection{};
	}

	Selection selectionAfterMerge(Selection selection, const construction::Merged& merged) {
		if (auto* foundation = std::get_if<FoundationSelection>(&selection)) {
			for (const construction::FloorMerge& foundations : merged.floors) {
				foundation->id = foundation->id == foundations.from ? foundations.into : foundation->id;
			}
		} else if (auto* wall = std::get_if<WallSegmentSelection>(&selection)) {
			const auto replaced = std::ranges::find(merged.replacedWalls, wall->id, &std::pair<construction::SegmentId, construction::SegmentId>::first);
			wall->id = replaced != merged.replacedWalls.end() ? replaced->second : wall->id;
		}
		return selection;
	}

	Selection liveSelection(const Selection& selection, const SelectableWorld& world) {
		return std::visit(
			[&](const auto& thing) -> Selection {
				using Kind = std::decay_t<decltype(thing)>;
				const auto keptIf = [&thing](bool there) { return there ? Selection{thing} : Selection{NoSelection{}}; };
				if constexpr (std::is_same_v<Kind, NoSelection>) {
					return thing;
				} else if constexpr (std::is_same_v<Kind, ColonistSelection>) {
					// One who leaves the colony is no longer one the player selects.
					return keptIf(ecs::isColonyMember(world.entities, thing.entityId));
				} else if constexpr (std::is_same_v<Kind, AnimalSelection>) {
					return keptIf(world.entities.hasComponent<ecs::WildAnimal>(thing.entityId));
				} else if constexpr (std::is_same_v<Kind, WorldEntitySelection>) {
					return keptIf(resolveWorldEntity(world.placement, thing) != nullptr);
				} else if constexpr (std::is_same_v<Kind, CraftingStationSelection> || std::is_same_v<Kind, FurnitureSelection>) {
					return liveItem(thing, world.entities);
				} else if constexpr (std::is_same_v<Kind, ResourcePileSelection>) {
					return keptIf(world.entities.hasComponent<ecs::ResourceStack>(thing.entityId));
				} else if constexpr (std::is_same_v<Kind, GroundThingSelection>) {
					return keptIf(world.entities.isAlive(thing.entityId));
				} else if constexpr (std::is_same_v<Kind, ItemSelection>) {
					if (!world.entities.hasComponent<ecs::UniqueItem>(thing.entityId)) {
						return NoSelection{};
					}
					return ItemSelection{
						.entityId = thing.entityId,
						.container = isIn(world.entities, thing.entityId, thing.container) ? thing.container : ecs::kInvalidEntity,
					};
				} else if constexpr (std::is_same_v<Kind, WallSegmentSelection>) {
					return keptIf(world.construction.getSegment(thing.id) != nullptr);
				} else if constexpr (std::is_same_v<Kind, OpeningSelection>) {
					return keptIf(world.construction.getOpening(thing.id) != nullptr);
				} else if constexpr (std::is_same_v<Kind, FoundationSelection>) {
					return keptIf(world.construction.get(thing.id) != nullptr);
				} else if constexpr (std::is_same_v<Kind, FloorRemovalSelection>) {
					return keptIf(world.construction.getRemoval(thing.id) != nullptr);
				} else if constexpr (std::is_same_v<Kind, FieldSelection>) {
					return keptIf(world.fields.get(thing.id) != nullptr);
				} else if constexpr (std::is_same_v<Kind, RoomSelection>) {
					return keptIf(std::ranges::find(world.rooms, thing.roomId, &ecs::RoomDetectionSystem::RoomRecord::roomId) != world.rooms.end());
				} else {
					static_assert(kUnhandled<Kind>, "a selection kind liveSelection does not know");
				}
			},
			selection
		);
	}

} // namespace world_sim
