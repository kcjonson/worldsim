#include "SelectionAdapter.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"
#include "scenes/game/world/construction/DrawingSystem.h"

#include <assets/ConstructionRegistry.h>
#include <assets/MoodConfig.h>
#include <boolean/RingBoolean.h>
#include <core/BoxTree.h>
#include <cassert>
#include <construction/ConstructionValidator.h>
#include <construction/StructureFrame.h>
#include <core/Vec2i64.h>
#include <ecs/InventoryMass.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Room.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Task.h>
#include <ecs/components/Thoughts.h>
#include <ecs/systems/ThoughtSystem.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace world_sim {

	namespace {
		// Format task description
		std::string formatTask(const ecs::Task& task) {
			// A reason with no task is the hold with no option ("Waiting for the area to settle").
			if (!task.reason.empty()) {
				return task.reason;
			}
			return task.isActive() ? ecs::kRunningChainLabel : "No task";
		}

	} // namespace

	std::optional<PanelContent> adaptSelection(
		const Selection&							   selection,
		const ecs::World&							   world,
		const assets::AssetRegistry&		   registry,
		const construction::ConstructionWorld* constructionWorld,
		const std::function<void()>&				   onDemolishWallSegment,
		const std::function<void()>&				   onDemolishOpening
	) {
		return std::visit(
			[&world, &registry, constructionWorld, &onDemolishWallSegment, &onDemolishOpening](auto&& sel)
				-> std::optional<PanelContent> {
				using T = std::decay_t<decltype(sel)>;
				if constexpr (std::is_same_v<T, NoSelection>) {
					return std::nullopt;
				} else if constexpr (std::is_same_v<T, ColonistSelection>) {
					// Colonists need a non-const world (activity progress);
					// EntityInfoModel::refresh calls adaptColonistStatus directly.
					// This arm just keeps the visit exhaustive.
					return std::nullopt;
				} else if constexpr (std::is_same_v<T, WorldEntitySelection>) {
					// A world entity's order button asks the game for its mark; EntityInfoModel::refresh calls
					// adaptWorldEntity directly. This arm just keeps the visit exhaustive.
					return std::nullopt;
				} else if constexpr (std::is_same_v<T, FoundationSelection>) {
					// A foundation's panel counts the rooms on it from the RoomDetectionSystem records (not available
					// on this path); EntityInfoModel::refresh calls adaptFoundation directly. This arm just keeps the
					// visit exhaustive.
					return std::nullopt;
				} else if constexpr (std::is_same_v<T, WallSegmentSelection>) {
					if (constructionWorld == nullptr || constructionWorld->getSegment(sel.id) == nullptr) {
						return std::nullopt;
					}
					return adaptWallSegment(world, *constructionWorld, sel, onDemolishWallSegment);
				} else if constexpr (std::is_same_v<T, OpeningSelection>) {
					if (constructionWorld == nullptr || constructionWorld->getOpening(sel.id) == nullptr) {
						return std::nullopt;
					}
					return adaptOpening(world, *constructionWorld, sel, onDemolishOpening);
				} else if constexpr (std::is_same_v<T, FloorRemovalSelection>) {
					if (constructionWorld == nullptr || constructionWorld->getRemoval(sel.id) == nullptr) {
						return std::nullopt;
					}
					return adaptFloorRemoval(world, *constructionWorld, sel);
				} else if constexpr (std::is_same_v<T, CraftingStationSelection>) {
					// Validate entity still exists
					if (!world.isAlive(sel.entityId)) {
						return std::nullopt;
					}
					// For now, show basic station info - will be expanded with CraftingAdapter
					PanelContent content;
					content.title = registry.labelOf(sel.defName);
					content.slots.push_back(TextSlot{"Type", "Crafting Station"});
					content.slots.push_back(TextSlot{"Status", "Ready"});
					return content;
				} else if constexpr (std::is_same_v<T, FurnitureSelection>) {
					// Validate entity still exists
					if (!world.isAlive(sel.entityId)) {
						return std::nullopt;
					}
					return adaptFurniture(registry, sel);
				} else if constexpr (std::is_same_v<T, ResourcePileSelection>) {
					if (world.getComponent<ecs::ResourceStack>(sel.entityId) == nullptr) {
						return std::nullopt;
					}
					return adaptResourcePile(world, registry, sel);
				} else if constexpr (std::is_same_v<T, GroundThingSelection>) {
					if (!world.isAlive(sel.entityId)) {
						return std::nullopt;
					}
					return adaptGroundThing(registry, sel);
				} else if constexpr (std::is_same_v<T, AnimalSelection>) {
					if (!world.isAlive(sel.entityId)) {
						return std::nullopt;
					}
					return adaptAnimal(world, registry, sel);
				} else if constexpr (std::is_same_v<T, RoomSelection>) {
					// Rooms need the RoomDetectionSystem records (not available on this
					// path); EntityInfoModel::refresh resolves the record and calls
					// adaptRoom directly. This arm just keeps the visit exhaustive.
					return std::nullopt;
				}
			},
			selection
		);
	}

	PanelContent adaptColonistStatus(ecs::World& world, ecs::EntityID entityId) {
		PanelContent content;

		ColonistPanelData data;
		data.id = entityId;

		auto* colonist = world.getComponent<ecs::Colonist>(entityId);
		data.name = colonist ? colonist->name : "Colonist";
		content.title = data.name;

		const auto* mood = world.getComponent<ecs::Mood>(entityId);
		assert(mood != nullptr && "Every colonist is given a Mood at spawn");
		data.moodValue = mood->value;
		data.moodLabel = assets::MoodConfig::Get().bandFor(data.moodValue).name;
		// A cause is named for a low state (mood.md's "Low · crowded"): a content colonist's small worry is not one.
		const bool	low = assets::MoodConfig::Get().bandIndexFor(data.moodValue) > 0;
		const auto* moodNeeds = world.getComponent<ecs::NeedsComponent>(entityId);
		if (const auto* thoughtSystem = world.tryGetSystem<ecs::ThoughtSystem>(); low && thoughtSystem != nullptr && moodNeeds != nullptr) {
			data.moodCause = ecs::moodCauseLabel(*mood, *moodNeeds, world.getComponent<ecs::Thoughts>(entityId), thoughtSystem->types());
		}

		data.controlled = world.getComponent<ecs::PlayerControlled>(entityId) != nullptr;

		// Current task. Under direct player control the colonist's autonomous task is
		// suspended, so show "Controlled" rather than the cleared-task "Idle".
		if (data.controlled) {
			data.currentTask = "Controlled";
		} else if (auto* task = world.getComponent<ecs::Task>(entityId)) {
			data.currentTask = formatTask(*task);
			// An episode in bursts reads how many have landed beside its label once the first has ("Venting to Rin, 2 of 6").
			const auto* episode = world.getComponent<ecs::LowMoodEpisode>(entityId);
			if (episode != nullptr && episode->bursts > 0 && episode->landed > 0 && task->chain.active() &&
				task->chain.entryKind == ecs::ChainEntryKind::LowMood && task->chain.lowMood == episode->behavior) {
				data.currentTask += ", " + std::to_string(std::min(episode->landed, episode->bursts)) + " of " + std::to_string(episode->bursts);
			}
		} else {
			data.currentTask = "Idle";
		}
		// Running action progress for the header task meter (blueprint-aware; <0 while
		// traveling or idle, which the meter renders as an empty track).
		data.taskProgress = adapters::getColonistActivity(world, entityId).progress;

		// Needs bars, one per need of the colonist's list
		if (auto* needs = world.getComponent<ecs::NeedsComponent>(entityId)) {
			data.needs.reserve(needs->all().size());
			for (size_t slot = 0; slot < needs->all().size(); ++slot) {
				data.needs.push_back(ProgressBarSlot{.label = needs->labelOf(slot), .value = needs->at(slot).value});
			}
		}

		// Gear: hands line, belt chips, backpack lines, carry mass
		auto* inventory = world.getComponent<ecs::Inventory>(entityId);
		if (inventory != nullptr) {
			const bool hasLeft = inventory->leftHand.has_value();
			const bool hasRight = inventory->rightHand.has_value();
			if (hasLeft && hasRight && inventory->leftHand->defName == inventory->rightHand->defName &&
				ecs::itemIsTwoHand(assets::AssetRegistry::Get(), inventory->leftHand->defName)) {
				// Same item in both hands: a two-hand armful (counted once)
				data.hands = assets::AssetRegistry::Get().labelOf(inventory->leftHand->defName);
				if (inventory->leftHand->quantity > 1) {
					data.hands += " x" + std::to_string(inventory->leftHand->quantity);
				}
				data.hands += " (both hands)";
			} else if (hasLeft || hasRight) {
				data.hands = "L: " + (hasLeft ? assets::AssetRegistry::Get().labelOf(inventory->leftHand->defName) : std::string{"--"}) +
							 "  R: " + (hasRight ? assets::AssetRegistry::Get().labelOf(inventory->rightHand->defName) : std::string{"--"});
			} else {
				data.hands = "(empty)";
			}

			for (const auto& slot : inventory->belt) {
				if (slot.has_value()) {
					data.belt.push_back(assets::AssetRegistry::Get().labelOf(slot->defName));
				}
			}

			for (const auto& item : inventory->getAllItems()) {
				std::string line = assets::AssetRegistry::Get().labelOf(item.defName);
				if (item.quantity > 1) {
					line += " x" + std::to_string(item.quantity);
				}
				data.backpack.push_back(std::move(line));
			}

			data.carriedKg = ecs::carriedCargoMassKg(*inventory, assets::AssetRegistry::Get());
			data.capacityKg = inventory->carryCapacityKg;
		} else {
			data.hands = "(empty)";
		}

		content.colonist = std::move(data);
		return content;
	}

	PanelContent adaptWorldEntity(
		const assets::AssetRegistry& registry,
		const WorldEntitySelection&			 selection,
		const ResourceQueryCallback&		 queryResources,
		const std::optional<MarkButton>&	 markButton,
		const std::function<void()>&		 onMarkButton
	) {
		PanelContent content;
		content.title = registry.labelOf(selection.defName);

		const auto* def = registry.getDefinition(selection.defName);
		if (def == nullptr) {
			return content;
		}
		const auto& capabilities = def->capabilities;

		if (capabilities.harvestable.has_value()) {
			const auto& harvestable = capabilities.harvestable.value();
			std::optional<uint32_t> resourceCount;
			if (queryResources) {
				resourceCount = queryResources(selection.defName, selection.point);
			}
			if (resourceCount.has_value()) {
				// "X remaining (ItemName)" avoids naive pluralization issues
				content.subtitle =
					std::to_string(resourceCount.value()) + " remaining (" + registry.labelOf(harvestable.yieldDefName) + ")";
				if (harvestable.totalResourceMax > 0) {
					content.slots.push_back(
						ProgressBarSlot{
							.label = "Resources",
							.value = (static_cast<float>(resourceCount.value()) /
									  static_cast<float>(harvestable.totalResourceMax)) *
									 100.0F,
						}
					);
				}
			} else {
				content.subtitle = "Harvestable";
			}
		} else if (capabilities.edible.has_value()) {
			content.subtitle = "Edible";
		} else if (capabilities.drinkable.has_value()) {
			content.subtitle = "Available";
		}

		if (markButton.has_value()) {
			content.slots.push_back(ActionButtonSlot{.label = markButton->label, .onClick = onMarkButton});
		}

		return content;
	}

	PanelContent adaptFurniture(
		const assets::AssetRegistry& registry,
		const FurnitureSelection&			 selection,
		const std::function<void()>&		 onPlace,
		const std::function<void()>&		 onMoveFurniture,
		const std::function<void()>&		 onConfigure
	) {
		PanelContent content;
		content.title = registry.labelOf(selection.defName);

		// Look up asset definition for properties
		const auto* def = registry.getDefinition(selection.defName);

		// Show type info
		if (selection.isPackaged) {
			content.slots.push_back(TextSlot{"Status", "Packaged (ready to place)"});
		} else {
			content.slots.push_back(TextSlot{"Status", "Placed"});
		}

		// Check if this is a storage container
		bool isStorage = (def != nullptr && def->capabilities.storage.has_value());

		// Show storage info if it's a storage container
		if (isStorage) {
			const auto&		   storage = def->capabilities.storage.value();
			std::ostringstream oss;
			oss << storage.maxCapacity << " slots";
			content.slots.push_back(TextSlot{"Capacity", oss.str()});
		}

		// Configure button for storage containers (only when placed)
		if (isStorage && !selection.isPackaged && onConfigure) {
			content.slots.push_back(
				ActionButtonSlot{
					.label = "Configure",
					.onClick = onConfigure,
				}
			);
		}

		// Place (packaged) vs Move (installed). Move re-packages the item in place and immediately
		// enters relocation, so the player picks a new spot and a colonist carries + reinstalls it.
		if (selection.isPackaged) {
			content.slots.push_back(
				ActionButtonSlot{
					.label = "Place",
					.onClick = onPlace,
				}
			);
		} else {
			content.slots.push_back(
				ActionButtonSlot{
					.label = "Move",
					.onClick = onMoveFurniture,
				}
			);
		}

		return content;
	}

	PanelContent adaptResourcePile(
		const ecs::World&			 world,
		const assets::AssetRegistry& registry,
		const ResourcePileSelection& selection
	) {
		PanelContent content;
		const auto*	 def = registry.getDefinition(selection.defName);
		content.title = registry.labelOf(selection.defName);

		const auto*	   stack = world.getComponent<ecs::ResourceStack>(selection.entityId);
		const uint32_t quantity = (stack != nullptr) ? stack->quantity : 0U;
		content.slots.push_back(TextSlot{"Quantity", std::to_string(quantity)});

		if (def != nullptr && def->itemProperties.has_value()) {
			std::ostringstream oss;
			oss << std::fixed << std::setprecision(1) << def->itemProperties->massKg * static_cast<float>(quantity) << " kg";
			content.slots.push_back(TextSlot{"Mass", oss.str()});
			if (def->itemProperties->edible.has_value()) {
				content.slots.push_back(TextSlot{"Quality", std::string(assets::qualityTierLabel(def->itemProperties->edible->quality))});
			}
		}
		return content;
	}

	PanelContent adaptGroundThing(const assets::AssetRegistry& registry, const GroundThingSelection& selection) {
		PanelContent content;
		content.title = registry.labelOf(selection.defName);
		return content;
	}

	PanelContent adaptAnimal(const ecs::World& world, const assets::AssetRegistry& registry, const AnimalSelection& selection) {
		PanelContent content;
		const auto*	 appearance = world.getComponent<ecs::Appearance>(selection.entityId);
		content.title = appearance != nullptr ? registry.labelOf(appearance->defName) : "Animal";
		content.slots.push_back(TextSlot{"Status", "Wild"});
		const auto* task = world.getComponent<ecs::Task>(selection.entityId);
		content.slots.push_back(TextSlot{"Activity", task != nullptr && !task->reason.empty() ? task->reason : "Standing"});
		return content;
	}

	namespace {
		// "AwaitingMaterials" -> "Awaiting Materials" is overkill; the design panel
		// wants a state word, so map the build phase to a plain label.
		std::string buildPhaseLabel(ecs::StructureBlueprint::BuildPhase phase, bool demolishing) {
			if (demolishing) {
				return "Demolishing";
			}
			switch (phase) {
				case ecs::StructureBlueprint::BuildPhase::Clearing:
					return "Clearing site";
				case ecs::StructureBlueprint::BuildPhase::AwaitingMaterials:
					return "Awaiting materials";
				case ecs::StructureBlueprint::BuildPhase::UnderConstruction:
					return "Under construction";
				case ecs::StructureBlueprint::BuildPhase::Complete:
					return "Built";
			}
			return "Unknown";
		}

		// "2/5 Wood, 1/3 Stone" style summary of delivered vs required materials.
		std::string materialsSummary(const ecs::StructureBlueprint& blueprint) {
			if (blueprint.required.empty()) {
				return "none";
			}
			std::ostringstream oss;
			bool first = true;
			for (const auto& [defName, need] : blueprint.required) {
				uint32_t have = need - blueprint.remaining(defName); // clamps internally
				if (!first) {
					oss << ", ";
				}
				oss << have << "/" << need << " " << assets::AssetRegistry::Get().labelOf(defName);
				first = false;
			}
			return oss.str();
		}

		// "16.0 m²" ("m\xC2\xB2" is UTF-8 for "m²", matching ConstructionConfigStrip's readout).
		std::string areaText(double squareMeters) {
			std::ostringstream text;
			text << std::fixed << std::setprecision(1) << squareMeters << " m\xC2\xB2";
			return text.str();
		}

		// The walls that still reach over the part a removal takes off: what its floor work waits on.
		std::vector<construction::SegmentId>
		wallsOverPart(const construction::ConstructionWorld& constructionWorld, const construction::FloorRemoval& removal) {
			return construction::wallsOutsideOutline(constructionWorld, removal.target, removal.outline);
		}

		constexpr float kPercentPerFraction = 100.0F;

		// "640/640", whole hit points left of the most it has, in the materials row's style.
		std::string hitPointsText(const ecs::StructureHealth& health) {
			return std::to_string(std::lround(health.hp)) + "/" + std::to_string(std::lround(health.maxHp));
		}

		// "80%" from the material's 0 (fireproof) to 1 (highly flammable).
		std::string flammabilityText(float flammability) {
			return std::to_string(std::lround(flammability * kPercentPerFraction)) + "%";
		}

		// A config value as the file gives it ("0.4"), with no trailing zeros.
		std::string configValueText(float value) {
			std::ostringstream text;
			text << value;
			return text.str();
		}

		// "Wood, Stone": each name once, in the order first met.
		std::string namesText(const std::vector<std::string>& names) {
			std::vector<std::string> distinct;
			for (const std::string& name : names) {
				if (std::find(distinct.begin(), distinct.end(), name) == distinct.end()) {
					distinct.push_back(name);
				}
			}
			std::string text;
			for (const std::string& name : distinct) {
				text += (text.empty() ? "" : ", ") + name;
			}
			return text;
		}

		void pushHitPoints(PanelContent& content, const ecs::World& world, ecs::EntityID entity) {
			if (const auto* health = world.getComponent<ecs::StructureHealth>(entity); health != nullptr) {
				content.slots.push_back(TextSlot{"Hit points", hitPointsText(*health)});
			}
		}

		void pushFlammability(PanelContent& content, const std::string& material) {
			if (const auto* definition = assets::ConstructionRegistry::Get().getMaterial(material); definition != nullptr) {
				content.slots.push_back(TextSlot{"Flammability", flammabilityText(definition->flammability)});
			}
		}

		// "Standard (0.20 m)": the topology stores the preset NAME; the meters value resolves through the registry
		// (the same lookup the band render and hit-test use).
		std::string thicknessText(const construction::WallSegment& wall) {
			std::ostringstream text;
			text << wall.thicknessPreset;
			if (const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
				preset != nullptr) {
				text << " (" << std::fixed << std::setprecision(2) << preset->thicknessMeters << " m)";
			}
			return text.str();
		}

		geometry::TreeBox boxOf(const geometry::Ring& ring) {
			geometry::TreeBox box{
				.lowX = std::numeric_limits<double>::max(),
				.lowY = std::numeric_limits<double>::max(),
				.highX = std::numeric_limits<double>::lowest(),
				.highY = std::numeric_limits<double>::lowest(),
			};
			for (const geometry::Vec2i64& point : ring) {
				box.lowX = std::min(box.lowX, static_cast<double>(point.x));
				box.lowY = std::min(box.lowY, static_cast<double>(point.y));
				box.highX = std::max(box.highX, static_cast<double>(point.x));
				box.highY = std::max(box.highY, static_cast<double>(point.y));
			}
			return box;
		}

		// Whether the built floor of `foundation` shares area with room `record`, the rooms inside it (its holes) left
		// out. Sharing only an edge is not sharing area. A room's ring is the face its walls bound, walked out and back
		// along any wall that runs into it and stops, so it can touch itself: regionOfFills takes such a ring, where
		// ringsInteriorOverlap refuses anything not simple.
		// Read in the room's frame: a foundation it does not reach is in another structure.
		bool floorUnderRoom(const construction::Foundation& foundation, const ecs::RoomDetectionSystem::RoomRecord& record) {
			if (foundation.state != construction::FoundationState::Built) {
				return false;
			}
			const std::optional<geometry::Ring> outline = construction::inFrame(record.frame, foundation.ring);
			if (!outline || !boxOf(*outline).meets(boxOf(record.ring))) {
				return false;
			}
			std::vector<std::vector<geometry::Ring>> rooms;
			rooms.reserve(record.holes.size());
			for (const geometry::Ring& hole : record.holes) {
				rooms.push_back({hole});
			}
			return !geometry::regionOfFills({{*outline}, {record.ring}}, rooms).empty();
		}
	} // namespace

	PanelContent adaptFoundation(
		const ecs::World&							   world,
		const construction::ConstructionWorld& constructionWorld,
		const FoundationSelection&					   selection,
		const FoundationActions&					   actions,
		std::span<const ecs::RoomDetectionSystem::RoomRecord> rooms
	) {
		PanelContent content;

		const auto* foundation = constructionWorld.get(selection.id);
		const std::string material = (foundation != nullptr) ? foundation->material : std::string{"Foundation"};
		const bool		  isExtension = foundation != nullptr && foundation->mergeTarget != construction::kInvalidFoundation;
		content.title = material + (isExtension ? " Foundation Extension" : " Foundation");

		content.slots.push_back(TextSlot{"Material", material});
		if (isExtension) {
			content.slots.push_back(TextSlot{"Extends", "Foundation #" + std::to_string(foundation->mergeTarget) + " (merges when built)"});
		}
		const construction::FoundationId pendingExtension = constructionWorld.pendingExtensionOf(selection.id);
		if (pendingExtension != construction::kInvalidFoundation) {
			content.slots.push_back(TextSlot{"Extension", "#" + std::to_string(pendingExtension) + " under construction"});
		}
		const construction::FloorRemoval* removal = constructionWorld.getRemoval(constructionWorld.pendingRemovalOf(selection.id));
		const bool						  removalPending = removal != nullptr;
		if (removalPending) {
			const bool waiting = !wallsOverPart(constructionWorld, *removal).empty();
			content.slots.push_back(
				TextSlot{
					"Removal",
					areaText(constructionWorld.removalAreaSquareMeters(removal->id)) +
						(waiting ? " (waiting on walls)" : " (removing floor)")
				}
			);
		}

		content.slots.push_back(TextSlot{"Area", areaText(constructionWorld.areaSquareMeters(selection.id))});

		const bool built =
			(foundation != nullptr && foundation->state == construction::FoundationState::Built);

		// Build state + progress (phase, delivered/required materials, work bar) come
		// from the ECS mirror's blueprint and are only meaningful WHILE BUILDING. A
		// finished foundation shows none of them -- its title, material, and area say
		// what it is; State/Materials/Work would just be noise.
		const ecs::StructureBlueprint* blueprint =
			(foundation != nullptr) ? world.getComponent<ecs::StructureBlueprint>(foundation->entity) : nullptr;

		if (!built && blueprint != nullptr) {
			content.slots.push_back(TextSlot{"State", buildPhaseLabel(blueprint->phase, blueprint->demolishing)});
			content.slots.push_back(TextSlot{"Materials", materialsSummary(*blueprint)});
			content.slots.push_back(ProgressBarSlot{.label = "Work", .value = blueprint->displayProgress(blueprint->demolishing) * 100.0F});
		}

		if (built) {
			pushHitPoints(content, world, foundation->entity);
			if (const auto* definition = assets::ConstructionRegistry::Get().getMaterial(material); definition != nullptr) {
				content.slots.push_back(TextSlot{"Beauty", configValueText(definition->beauty) + " per m\xC2\xB2"});
			}
			const std::string walls = wallsStandingText(constructionWorld.segmentsOnFoundation(selection.id), constructionWorld);
			content.slots.push_back(TextSlot{"Walls", walls.empty() ? std::string{"none"} : walls});
			const auto roomsOnFloor = std::count_if(rooms.begin(), rooms.end(), [&](const ecs::RoomDetectionSystem::RoomRecord& record) {
				return floorUnderRoom(*foundation, record);
			});
			content.slots.push_back(TextSlot{"Rooms", std::to_string(roomsOnFloor)});
		}

		// Modify. Like Demolish below, a button that doesn't apply is left out
		// (ActionButtonSlot has no disabled flag): a pending extension itself is
		// cancel-and-redraw, nothing marked for demolition is modified, and a foundation
		// losing a part waits for it to go. What the tool then refuses (delivered
		// materials, a pending extension) it says itself.
		const bool demolishing = blueprint != nullptr && blueprint->demolishing;
		if (foundation != nullptr && !isExtension && !demolishing && !removalPending && actions.onModify) {
			content.slots.push_back(ActionButtonSlot{.label = "Modify", .onClick = actions.onModify});
		}

		// A foundation that still hosts walls (its own or its pending extension's) can't
		// be removed on its own (the walls would be orphaned), so the cascade takes the
		// button's place rather than a greyed-out Demolish foundation beside it. The
		// adaptSelection fallback path passes no onDemolishBuilding, so a dead button
		// there gives way to Demolish foundation. A blueprint with no build work in it is
		// cancelled by either order, so its button reads Cancel.
		const bool hasWalls = constructionWorld.foundationHasWalls(selection.id) || constructionWorld.foundationHasWalls(pendingExtension);
		const bool cancels = foundation != nullptr && orderDownCancels(world, foundation->entity);
		if (hasWalls && actions.onDemolishBuilding) {
			content.slots.push_back(
				ActionButtonSlot{
					.label = cancels ? "Cancel" : "Demolish building",
					.onClick = actions.onDemolishBuilding,
				}
			);
		} else {
			content.slots.push_back(
				ActionButtonSlot{
					.label = cancels ? "Cancel" : "Demolish foundation",
					.onClick = actions.onDemolish,
				}
			);
		}

		return content;
	}

	PanelContent adaptWallSegment(
		const ecs::World&								world,
		const construction::ConstructionWorld& constructionWorld,
		const WallSegmentSelection&						selection,
		const std::function<void()>&					onDemolish,
		bool											noGroundToBuildFrom
	) {
		PanelContent content;

		const auto* segment = constructionWorld.getSegment(selection.id);
		const std::string material = (segment != nullptr) ? segment->material : std::string{"Wall"};
		content.title = material + " Wall";

		content.slots.push_back(TextSlot{"Material", material});

		if (segment != nullptr) {
			content.slots.push_back(TextSlot{"Thickness", thicknessText(*segment)});
		}

		// Length from the segment's two vertices (integer mm -> meters).
		const construction::Vertex* v0 = (segment != nullptr) ? constructionWorld.getVertex(segment->v0) : nullptr;
		const construction::Vertex* v1 = (segment != nullptr) ? constructionWorld.getVertex(segment->v1) : nullptr;
		if (v0 != nullptr && v1 != nullptr) {
			const geometry::Vec2i64 run = construction::millimetersBetween(v0->point, v1->point);
			const double			dx = static_cast<double>(run.x);
			const double			dy = static_cast<double>(run.y);
			const double lengthMeters = std::sqrt(dx * dx + dy * dy) / 1000.0;
			std::ostringstream lengthText;
			lengthText << std::fixed << std::setprecision(2) << lengthMeters << " m";
			content.slots.push_back(TextSlot{"Length", lengthText.str()});
		}

		const bool built =
			(segment != nullptr && segment->state == construction::FoundationState::Built);

		// Build state + progress (phase, materials, work bar) are only meaningful WHILE
		// BUILDING; a finished wall shows none of them (its material, thickness, and
		// length already say what it is). Same rule as the foundation panel.
		const ecs::StructureBlueprint* blueprint =
			(segment != nullptr) ? world.getComponent<ecs::StructureBlueprint>(segment->entity) : nullptr;

		if (!built && blueprint != nullptr) {
			const bool noGround =
				noGroundToBuildFrom && blueprint->phase == ecs::StructureBlueprint::BuildPhase::UnderConstruction && !blueprint->demolishing;
			content.slots.push_back(
				TextSlot{"State", noGround ? std::string{"No ground to build from"} : buildPhaseLabel(blueprint->phase, blueprint->demolishing)}
			);
			content.slots.push_back(TextSlot{"Materials", materialsSummary(*blueprint)});
			content.slots.push_back(ProgressBarSlot{.label = "Work", .value = blueprint->displayProgress(blueprint->demolishing) * 100.0F});
		}

		if (built) {
			pushHitPoints(content, world, segment->entity);
			if (const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(segment->material, segment->thicknessPreset);
				preset != nullptr) {
				content.slots.push_back(TextSlot{"Insulation", configValueText(preset->insulation)});
			}
			pushFlammability(content, segment->material);
		}

		// The segment is the design's wall demolition unit: DrawingSystem::demolishWall orders down only this segment
		// and the openings on it.
		const bool cancels = segment != nullptr && orderDownCancels(world, segment->entity);
		content.slots.push_back(
			ActionButtonSlot{
				.label = cancels ? "Cancel" : "Demolish segment",
				.onClick = onDemolish,
			}
		);

		return content;
	}

	PanelContent adaptOpening(
		const ecs::World&							   world,
		const construction::ConstructionWorld& constructionWorld,
		const OpeningSelection&						   selection,
		const std::function<void()>&				   onDemolish
	) {
		PanelContent content;

		const auto*		  opening = constructionWorld.getOpening(selection.id);
		const std::string typeName = (opening != nullptr) ? opening->type : std::string{"Opening"};
		content.title = typeName;

		content.slots.push_back(TextSlot{"Type", typeName});

		// Material and pathability come from the type def (the topology stores the
		// type NAME; resolve the rest through the registry, same as the renderer).
		const auto*		  type = (opening != nullptr) ? assets::ConstructionRegistry::Get().getOpeningType(opening->type) : nullptr;
		const std::string material = (type != nullptr) ? type->material : (opening != nullptr ? opening->material : std::string{"--"});
		content.slots.push_back(TextSlot{"Material", material});
		if (type != nullptr) {
			content.slots.push_back(TextSlot{"Pathable", type->pathable ? "Yes" : "No"});
		}
		if (const construction::WallSegment* wall = opening != nullptr ? constructionWorld.getSegment(opening->segment) : nullptr;
			wall != nullptr) {
			content.slots.push_back(TextSlot{"Wall", wall->material + ", " + thicknessText(*wall)});
		}

		const bool built = (opening != nullptr && opening->state == construction::FoundationState::Built);

		// Build state + progress come from the ECS mirror's blueprint, exactly like a
		// wall: a built opening has no blueprint progress; a blueprint shows phase, a
		// 0-100 work bar, and the delivered/required materials summary.
		const ecs::StructureBlueprint* blueprint =
			opening != nullptr ? world.getComponent<ecs::StructureBlueprint>(opening->entity) : nullptr;

		// Progress (state, materials, work bar) only while building; a finished opening
		// shows none of it (type, material, pathable already describe it). Same rule as
		// the foundation/wall panels.
		if (!built && blueprint != nullptr) {
			content.slots.push_back(TextSlot{"State", buildPhaseLabel(blueprint->phase, blueprint->demolishing)});
			content.slots.push_back(TextSlot{"Materials", materialsSummary(*blueprint)});
			content.slots.push_back(ProgressBarSlot{.label = "Work", .value = blueprint->displayProgress(blueprint->demolishing) * 100.0F});
		}

		if (built) {
			pushHitPoints(content, world, opening->entity);
			pushFlammability(content, material);
		}

		// The opening is its own demolition unit, independent of the wall it sits on: DrawingSystem::demolishOpening
		// orders down just this opening.
		const bool cancels = opening != nullptr && orderDownCancels(world, opening->entity);
		content.slots.push_back(
			ActionButtonSlot{
				.label = cancels ? "Cancel" : "Demolish",
				.onClick = onDemolish,
			}
		);

		return content;
	}

	PanelContent adaptFloorRemoval(
		const ecs::World&					   world,
		const construction::ConstructionWorld& constructionWorld,
		const FloorRemovalSelection&		   selection,
		const std::function<void()>&		   onCancel
	) {
		PanelContent					  content;
		const construction::FloorRemoval* removal = constructionWorld.getRemoval(selection.id);
		const construction::Foundation*	  target = removal != nullptr ? constructionWorld.get(removal->target) : nullptr;
		content.title = (target != nullptr ? target->material + " " : std::string{}) + "Floor Removal";
		if (removal == nullptr) {
			return content;
		}

		content.slots.push_back(TextSlot{"Area", areaText(constructionWorld.removalAreaSquareMeters(removal->id))});
		content.slots.push_back(TextSlot{"From", "Foundation #" + std::to_string(removal->target)});

		const std::vector<construction::SegmentId> standing = wallsOverPart(constructionWorld, *removal);
		const ecs::StructureBlueprint*			   order = world.getComponent<ecs::StructureBlueprint>(removal->entity);
		if (!standing.empty()) {
			content.slots.push_back(TextSlot{"State", "Waiting on walls (" + wallsStandingText(standing, constructionWorld) + " left)"});
		} else {
			content.slots.push_back(TextSlot{"State", "Removing floor"});
			if (order != nullptr) {
				content.slots.push_back(ProgressBarSlot{.label = "Work", .value = order->displayProgress(true) * 100.0F});
			}
		}

		const ecs::StructureBlueprint* floor = target != nullptr ? world.getComponent<ecs::StructureBlueprint>(target->entity) : nullptr;
		std::string					   returns;
		if (order != nullptr && floor != nullptr) {
			for (const auto& [defName, quantity] :
				 floor->salvageOfPart(*order, assets::ConstructionRegistry::Get().constraints().refundPercent)) {
				returns += (returns.empty() ? "" : ", ") + std::to_string(quantity) + " " + assets::AssetRegistry::Get().labelOf(defName);
			}
		}
		content.slots.push_back(TextSlot{"Returns", returns.empty() ? std::string{"nothing"} : returns});

		if (onCancel && removalMayBeCancelled(world, constructionWorld, removal->id)) {
			content.slots.push_back(ActionButtonSlot{.label = "Cancel", .onClick = onCancel});
		}
		return content;
	}

	PanelContent adaptRoom(
		const ecs::World&							 world,
		const construction::ConstructionWorld&		 constructionWorld,
		const ecs::RoomDetectionSystem::RoomRecord& record
	) {
		PanelContent content;
		content.title = record.name;

		content.slots.push_back(TextSlot{"Name", record.name});
		content.slots.push_back(TextSlot{"Area", areaText(record.area)});

		// The walls come from the Room ECS component on the record's mirror entity: it carries the bounding segment
		// ids, the record does not. A record whose entity has been destroyed shows no walls.
		const ecs::Room* room = world.getComponent<ecs::Room>(record.entity);
		if (room != nullptr) {
			content.slots.push_back(TextSlot{"Enclosing walls", std::to_string(room->boundingSegmentIds.size())});
			std::vector<std::string> wallMaterials;
			for (const construction::SegmentId wall : room->boundingSegmentIds) {
				if (const construction::WallSegment* segment = constructionWorld.getSegment(wall); segment != nullptr) {
					wallMaterials.push_back(segment->material);
				}
			}
			if (!wallMaterials.empty()) {
				content.slots.push_back(TextSlot{"Wall material", namesText(wallMaterials)});
			}
			const std::string openings = builtOpeningsText(room->boundingSegmentIds, constructionWorld);
			content.slots.push_back(TextSlot{"Openings", openings.empty() ? std::string{"none"} : openings});
		}

		// The floor is every built foundation under the room's area, whichever foundation its walls stand on.
		std::vector<std::string> floorMaterials;
		for (const construction::Foundation& foundation : constructionWorld.foundations()) {
			if (floorUnderRoom(foundation, record)) {
				floorMaterials.push_back(foundation.material);
			}
		}
		if (!floorMaterials.empty()) {
			content.slots.push_back(TextSlot{"Floor material", namesText(floorMaterials)});
		}

		// Read-only: a room is demolished by removing its walls, not the room itself,
		// so there is no demolish action here.
		return content;
	}

} // namespace world_sim
