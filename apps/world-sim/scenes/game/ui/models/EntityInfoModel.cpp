#include "EntityInfoModel.h"

#include "scenes/game/ui/adapters/CraftingAdapter.h"
#include "scenes/game/ui/adapters/SelectionAdapter.h"
#include "scenes/game/world/PlayerSight.h"
#include "scenes/game/world/selection/LiveSelection.h"

#include <ecs/SpawnedThings.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/TakeApart.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/StripSystem.h>
#include <ecs/systems/WallStandPoint.h>

#include <algorithm>
#include <utility>

namespace world_sim {

namespace {

	/// What is wrong with an item a colonist can't use (rotatable-placed-items 12) and what to do about it, first in
	/// its panel; nothing while it is usable.
	void prependUseNote(ecs::World& world, ecs::EntityID entity, PanelContent& content) {
		const ecs::PlacedItemSystem*	   items = world.tryGetSystem<ecs::PlacedItemSystem>();
		const ecs::PlacedItemIndex::Entry* entry = items != nullptr ? items->items().find(entity) : nullptr;
		if (entry == nullptr || entry->pending || entry->use == ecs::UseState::Usable) {
			return;
		}
		std::vector<InfoSlot> note;
		if (entry->use == ecs::UseState::Blocked) {
			note.emplace_back(TextSlot{.label = "Blocked", .value = "nowhere to stand"});
			note.emplace_back(TextSlot{
				.label = {},
				.value = "Something is in the way of where a colonist stands to use this. Move it, or move this somewhere with room; its "
						 "orders wait until then.",
			});
		} else {
			note.emplace_back(TextSlot{.label = "Use area", .value = "unexplored"});
			note.emplace_back(TextSlot{.label = {}, .value = "Nobody has seen where a colonist would stand to use this. It can be used once a colonist sees that ground."});
		}
		content.slots.insert(content.slots.begin(), note.begin(), note.end());
	}

} // namespace

// ============================================================================
// CachedSelection implementation
// ============================================================================

bool CachedSelection::matches(const Selection& selection) const {
	return std::visit(
		[this](const auto& sel) -> bool {
			using T = std::decay_t<decltype(sel)>;
			if constexpr (std::is_same_v<T, NoSelection>) {
				return type == Type::None;
			} else if constexpr (std::is_same_v<T, ColonistSelection>) {
				return type == Type::Colonist && colonistId == sel.entityId;
			} else if constexpr (std::is_same_v<T, AnimalSelection>) {
				return type == Type::Animal && animalId == sel.entityId;
			} else if constexpr (std::is_same_v<T, WorldEntitySelection>) {
				return type == Type::WorldEntity && worldEntityDef == sel.defName && worldEntityPoint == sel.point;
			} else if constexpr (std::is_same_v<T, CraftingStationSelection>) {
				return type == Type::CraftingStation && stationId == sel.entityId;
			} else if constexpr (std::is_same_v<T, FurnitureSelection>) {
				return type == Type::Furniture && furnitureId == sel.entityId && furniturePackaged == sel.isPackaged;
			} else if constexpr (std::is_same_v<T, ResourcePileSelection>) {
				return type == Type::ResourcePile && pileId == sel.entityId;
			} else if constexpr (std::is_same_v<T, GroundThingSelection>) {
				return type == Type::GroundThing && groundThingId == sel.entityId;
			} else if constexpr (std::is_same_v<T, ItemSelection>) {
				return type == Type::Item && itemId == sel.entityId;
			} else if constexpr (std::is_same_v<T, WallSegmentSelection>) {
				return type == Type::WallSegment && wallSegmentId == sel.id;
			} else if constexpr (std::is_same_v<T, OpeningSelection>) {
				return type == Type::Opening && openingId == sel.id;
			} else if constexpr (std::is_same_v<T, FoundationSelection>) {
				return type == Type::Foundation && foundationId == sel.id;
			} else if constexpr (std::is_same_v<T, FloorRemovalSelection>) {
				return type == Type::FloorRemoval && removalId == sel.id;
			} else if constexpr (std::is_same_v<T, FieldSelection>) {
				return type == Type::Field && fieldId == sel.id;
			} else if constexpr (std::is_same_v<T, RoomSelection>) {
				return type == Type::Room && roomId == sel.roomId;
			}
			return false;
		},
		selection
	);
}

void CachedSelection::update(const Selection& selection) {
	std::visit(
		[this](const auto& sel) {
			using T = std::decay_t<decltype(sel)>;
			// Reset all identity fields, then set the ones the active variant needs.
			colonistId = ecs::EntityID{0};
			stationId = ecs::EntityID{0};
			furnitureId = ecs::EntityID{0};
			pileId = ecs::EntityID{0};
			groundThingId = ecs::EntityID{0};
			itemId = ecs::EntityID{0};
			animalId = ecs::EntityID{0};
			worldEntityDef.clear();
			stationDefName.clear();
			furnitureDefName.clear();
			worldEntityPoint = {};
			furniturePackaged = false;
			foundationId = construction::kInvalidFoundation;
			wallSegmentId = construction::kInvalidSegment;
			openingId = construction::kInvalidOpening;
			removalId = construction::kInvalidRemoval;
			fieldId = fields::kInvalidField;
			roomId = 0;

			if constexpr (std::is_same_v<T, NoSelection>) {
				type = Type::None;
			} else if constexpr (std::is_same_v<T, ColonistSelection>) {
				type = Type::Colonist;
				colonistId = sel.entityId;
			} else if constexpr (std::is_same_v<T, AnimalSelection>) {
				type = Type::Animal;
				animalId = sel.entityId;
			} else if constexpr (std::is_same_v<T, WorldEntitySelection>) {
				type = Type::WorldEntity;
				worldEntityDef = sel.defName;
				worldEntityPoint = sel.point;
			} else if constexpr (std::is_same_v<T, CraftingStationSelection>) {
				type = Type::CraftingStation;
				stationId = sel.entityId;
				stationDefName = sel.defName;
			} else if constexpr (std::is_same_v<T, FurnitureSelection>) {
				type = Type::Furniture;
				furnitureId = sel.entityId;
				furnitureDefName = sel.defName;
				furniturePackaged = sel.isPackaged;
			} else if constexpr (std::is_same_v<T, ResourcePileSelection>) {
				type = Type::ResourcePile;
				pileId = sel.entityId;
			} else if constexpr (std::is_same_v<T, GroundThingSelection>) {
				type = Type::GroundThing;
				groundThingId = sel.entityId;
			} else if constexpr (std::is_same_v<T, ItemSelection>) {
				type = Type::Item;
				itemId = sel.entityId;
			} else if constexpr (std::is_same_v<T, WallSegmentSelection>) {
				type = Type::WallSegment;
				wallSegmentId = sel.id;
			} else if constexpr (std::is_same_v<T, OpeningSelection>) {
				type = Type::Opening;
				openingId = sel.id;
			} else if constexpr (std::is_same_v<T, FoundationSelection>) {
				type = Type::Foundation;
				foundationId = sel.id;
			} else if constexpr (std::is_same_v<T, FloorRemovalSelection>) {
				type = Type::FloorRemoval;
				removalId = sel.id;
			} else if constexpr (std::is_same_v<T, FieldSelection>) {
				type = Type::Field;
				fieldId = sel.id;
			} else if constexpr (std::is_same_v<T, RoomSelection>) {
				type = Type::Room;
				roomId = sel.roomId;
			}
		},
		selection
	);
}

// ============================================================================
// EntityInfoModel implementation
// ============================================================================

EntityInfoModel::UpdateType EntityInfoModel::refresh(
	const Selection&							   selection,
	ecs::World&									   world,
	const worldview::DrawnMovers&				   movers,
	const assets::AssetRegistry&		   assetRegistry,
	const assets::RecipeRegistry&		   recipeRegistry,
	const Callbacks&							   callbacks,
	double										   nowMs,
	const construction::ConstructionWorld* constructionWorld,
	const ecs::RoomDetectionSystem*				   roomDetection,
	const fields::FieldStore*					   fieldStore,
	const std::optional<FieldRowTurn>& fieldRowTurn
) {
	if (std::holds_alternative<NoSelection>(selection)) {
		if (visible) {
			visible = false;
			cachedSelection.update(selection);
			return UpdateType::Hide;
		}
		return UpdateType::None;
	}

	const auto* const colonistSel = std::get_if<ColonistSelection>(&selection);

	// Determine if panel needs to show
	bool wasVisible = visible;
	visible = true;

	// Track layout mode change
	bool wasColonist = isColonistFlag;
	isColonistFlag = colonistSel != nullptr;

	// Check if selection identity changed
	bool selectionChanged = !cachedSelection.matches(selection);
	if (selectionChanged) {
		cachedSelection.update(selection);
		fieldRemovalAsked = false;
	}

	// Determine update type (structure update if selection changed or layout mode changed)
	bool needsStructure = selectionChanged || wasColonist != isColonistFlag;

	// A selection's order button and its press (MarkOrder.h): a world thing's, or a wild animal's.
	std::optional<MarkButton> markButton;
	std::function<void()>	  onMarkButton;
	const auto orderOf = [&](const Selection& thing) {
		if (callbacks.markOrders.buttonFor) {
			markButton = callbacks.markOrders.buttonFor(thing);
		}
		if (callbacks.markOrders.toggle) {
			onMarkButton = [toggle = callbacks.markOrders.toggle, thing]() { toggle(thing); };
		}
	};
	// A world thing's panel: what is left on it, and its order button. A harvestable that is an entity (a dev-spawned
	// rock, a sapling, a site to be dug) has the one it would have if world generation had put it down.
	const auto worldThingContent = [&](const WorldEntitySelection& thing) {
		orderOf(thing);
		return adaptWorldEntity(
			assetRegistry, thing, {.queryResources = callbacks.queryResources, .markButton = markButton, .onMarkButton = onMarkButton}
		);
	};

	// Generate content
	if (colonistSel != nullptr) {
		contentData = adaptColonistStatus(world, colonistSel->entityId);
	} else if (const auto* stationSel = std::get_if<CraftingStationSelection>(&selection)) {
		contentData = getCraftingStationContent(
			world, stationSel->entityId, stationSel->defName, callbacks
		);
		prependUseNote(world, stationSel->entityId, contentData);
	} else if (const auto* harvestableSel = std::get_if<FurnitureSelection>(&selection);
			   harvestableSel != nullptr && ecs::isSpawnedHarvestable(world, harvestableSel->entityId, assetRegistry)) {
		contentData = worldThingContent(WorldEntitySelection{.defName = harvestableSel->defName, .point = harvestableSel->point});
	} else if (const auto* furnitureSel = std::get_if<FurnitureSelection>(&selection)) {
		// Create onConfigure callback that captures entity info for storage config dialog
		std::function<void()> onConfigure;
		if (callbacks.onOpenStorageConfig) {
			auto entityId = furnitureSel->entityId;
			auto defName = furnitureSel->defName;
			onConfigure = [cb = callbacks.onOpenStorageConfig, entityId, defName]() {
				cb(entityId, defName);
			};
		}
		StorageSlot::OpenItemCallback onOpenItem;
		if (callbacks.onOpenStorageContents) {
			onOpenItem = [open = callbacks.onOpenStorageContents, container = furnitureSel->entityId, containerDefName = furnitureSel->defName](
							 const std::string& item
						 ) { open(container, containerDefName, item); };
		}
		contentData = adaptFurniture(
			world, assetRegistry, storageSummary, nowMs, *furnitureSel, callbacks.onPlace, callbacks.onMoveFurniture, onConfigure,
			callbacks.onOwnerChosen, callbacks.onCommunalChosen, callbacks.onCancelInstall, onOpenItem,
			{.onTakeApart = callbacks.onTakeApart, .onCancel = callbacks.onCancelTakeApart}
		);
		prependUseNote(world, furnitureSel->entityId, contentData);
	} else if (const auto* pileSel = std::get_if<ResourcePileSelection>(&selection)) {
		contentData = adaptResourcePile(world, assetRegistry, *pileSel, callbacks.onOwnerChosen, callbacks.onWearerChosen);
	} else if (const auto* itemSel = std::get_if<ItemSelection>(&selection)) {
		contentData = adaptItem(world, assetRegistry, *itemSel, callbacks.onOwnerChosen, callbacks.onWearerChosen);
		if (itemSel->container != ecs::kInvalidEntity && callbacks.onSelected) {
			contentData.onBack = [select = callbacks.onSelected, container = furnitureSelection(world, itemSel->container)] { select(container); };
		}
	} else if (const auto* groundSel = std::get_if<GroundThingSelection>(&selection)) {
		if (ecs::isSpawnedHarvestable(world, groundSel->entityId, assetRegistry)) {
			contentData = worldThingContent(WorldEntitySelection{.defName = groundSel->defName, .point = groundSel->point});
		} else {
			contentData = adaptGroundThing(assetRegistry, *groundSel);
		}
	} else if (const auto* animalSel = std::get_if<AnimalSelection>(&selection)) {
		orderOf(selection);
		contentData = adaptAnimal(
			world, assetRegistry, *animalSel, PlayerSight::of(world).seesCreature(world, movers, animalSel->entityId), markButton,
			onMarkButton
		);
	} else if (const auto* wallSel = std::get_if<WallSegmentSelection>(&selection); wallSel != nullptr && constructionWorld != nullptr) {
		const auto* segment = constructionWorld->getSegment(wallSel->id);
		contentData = adaptWallSegment(
			world, *constructionWorld, *wallSel, callbacks.onDemolishWallSegment,
			segment != nullptr && wallHasNoGround(world, *constructionWorld, segment->entity)
		);
	} else if (const auto* openingSel = std::get_if<OpeningSelection>(&selection); openingSel != nullptr && constructionWorld != nullptr) {
		contentData = adaptOpening(
			world,
			*constructionWorld,
			*openingSel,
			{.showsOpen = ecs::PlayerVisibilitySystem::showsDoorOpen(world, openingSel->id),
			 .onDemolish = callbacks.onDemolishOpening,
			 .onDoorSetting = callbacks.onDoorSetting}
		);
	} else if (const auto* foundationSel = std::get_if<FoundationSelection>(&selection);
			   foundationSel != nullptr && constructionWorld != nullptr) {
		contentData = adaptFoundation(
			world,
			*constructionWorld,
			*foundationSel,
			{.onDemolish = callbacks.onDemolishFoundation,
			 .onDemolishBuilding = callbacks.onDemolishBuilding,
			 .onModify = callbacks.onModifyFoundation},
			roomDetection != nullptr ? std::span<const ecs::RoomDetectionSystem::RoomRecord>(roomDetection->rooms())
									 : std::span<const ecs::RoomDetectionSystem::RoomRecord>{}
		);
	} else if (const auto* removalSel = std::get_if<FloorRemovalSelection>(&selection); removalSel != nullptr && constructionWorld != nullptr) {
		contentData = adaptFloorRemoval(world, *constructionWorld, *removalSel, callbacks.onCancelRemoval);
	} else if (const auto* fieldSel = std::get_if<FieldSelection>(&selection); fieldSel != nullptr && fieldStore != nullptr) {
		if (const fields::Field* field = fieldStore->get(fieldSel->id); field != nullptr) {
			FieldActions actions{.removalAsked = fieldRemovalAsked};
			actions.onCropChosen = callbacks.onCropChosen;
			if (callbacks.onTurnFieldRows) {
				actions.onTurnRows = [turnRows = callbacks.onTurnFieldRows, id = field->id] { turnRows(id); };
			}
			if (callbacks.onRenameField) {
				actions.onRename = [rename = callbacks.onRenameField, id = field->id, name = field->name] { rename(id, name); };
			}
			if (callbacks.onRemoveField) {
				actions.onRemove = [this, remove = callbacks.onRemoveField, id = field->id] {
					if (std::exchange(fieldRemovalAsked, !fieldRemovalAsked)) {
						remove(id);
					}
				};
			}
			const bool turning = fieldRowTurn && fieldRowTurn->field == field->id;
			ecs::FieldLeft left;
			if (auto* construction = world.tryGetSystem<ecs::ConstructionSystem>(); construction != nullptr) {
				left = construction->leftOn(field->entity);
				if (!left.isKnown) {
					left = fieldLook.over(field->outline, /*held=*/false, std::chrono::steady_clock::now(), [&] {
						return construction->wouldClear(field->outline);
					});
				}
			}
			const auto* strips = world.tryGetSystem<ecs::StripSystem>();
			const auto	percentTilled = strips != nullptr ? strips->percentWorked(field->entity) : std::nullopt;
			contentData =
				adaptField(world, *field, left, percentTilled, turning ? fieldRowTurn->rowMillidegrees : field->rowMillidegrees, actions);
		}
	} else if (const auto* roomSel = std::get_if<RoomSelection>(&selection);
			   roomSel != nullptr && roomDetection != nullptr && constructionWorld != nullptr) {
		const auto& rooms = roomDetection->rooms();
		if (const auto record = std::ranges::find(rooms, roomSel->roomId, &ecs::RoomDetectionSystem::RoomRecord::roomId); record != rooms.end()) {
			contentData = adaptRoom(world, *constructionWorld, *record);
		}
	} else if (const auto* worldSel = std::get_if<WorldEntitySelection>(&selection)) {
		contentData = worldThingContent(*worldSel);
	}

	// Return appropriate update type
	if (!wasVisible) {
		return UpdateType::Show;
	}
	if (needsStructure) {
		return UpdateType::Structure;
	}
	return UpdateType::Values;
}

bool EntityInfoModel::wallHasNoGround(ecs::World& world, const construction::ConstructionWorld& constructionWorld, ecs::EntityID wallEntity) {
	const auto* navigation = world.tryGetSystem<ecs::NavigationSystem>();
	if (navigation == nullptr) {
		return false;
	}
	const auto*			goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(wallEntity);
	const WallGroundKey key{
		.wallEntity = wallEntity,
		.constructionVersion = constructionWorld.version(),
		.navigationGeneration = navigation->generation(),
		.navigationConnectivity = navigation->connectivityEpoch(),
		.goalId = goal != nullptr ? goal->id : 0,
		.goalStatus = goal != nullptr ? static_cast<int>(goal->status) : -1,
	};
	if (key != wallGroundKey) {
		wallGroundKey = key;
		// Asked for a colonist's default radius, as a builder of the wall would be.
		wallNoGround = goal != nullptr && goal->type == ecs::GoalType::Build &&
					   ecs::noGroundToBuildFrom(goal->wallStands, ecs::AgentRadius{}.radiusMeters, *navigation);
	}
	return wallNoGround;
}

PanelContent EntityInfoModel::getCraftingStationContent(
	ecs::World& world,
	ecs::EntityID entityId,
	const std::string& stationDefName,
	const Callbacks& callbacks
) const {
	const TakeApartActions takeApart{.onTakeApart = callbacks.onTakeApart, .onCancel = callbacks.onCancelTakeApart};
	if (ecs::isOrderedApart(world, entityId)) {
		PanelContent ordered;
		ordered.title = assets::AssetRegistry::Get().labelOf(stationDefName);
		pushTakeApart(ordered, world, entityId, takeApart);
		return ordered;
	}

	// Get base status content (shows queue status, not recipes)
	PanelContent content = adaptCraftingStatus(world, entityId, stationDefName);

	// Add "Open Crafting Menu" button
	content.slots.push_back(ActionButtonSlot{
		.role = "open_crafting",
		.label = "Open Crafting Menu",
		.onClick = [open = callbacks.onOpenCraftingDialog, entityId, stationDefName]() {
			if (open) {
				open(entityId, stationDefName);
			}
		}
	});
	if (movableItem(world, CraftingStationSelection{.entityId = entityId, .defName = stationDefName, .point = {}}).has_value()) {
		content.slots.push_back(ActionButtonSlot{.role = "move", .label = "Move", .onClick = callbacks.onMoveFurniture});
	}
	pushTakeApart(content, world, entityId, takeApart);

	return content;
}

} // namespace world_sim
