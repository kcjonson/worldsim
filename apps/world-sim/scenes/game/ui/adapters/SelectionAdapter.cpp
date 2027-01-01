#include "SelectionAdapter.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/adapters/CraftingAdapter.h"
#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"
#include "scenes/game/ui/adapters/ItemLabel.h"
#include "scenes/game/ui/adapters/StorageAdapter.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/FieldClearing.h"
#include "scenes/game/world/construction/RowDirection.h"
#include "scenes/game/world/selection/LiveSelection.h"

#include <assets/ConstructionRegistry.h>
#include <assets/MoodConfig.h>
#include <boolean/RingBoolean.h>
#include <polygon/Polygon.h>
#include <core/BoxTree.h>
#include <cassert>
#include <construction/ConstructionValidator.h>
#include <construction/OpeningGeometry.h>
#include <construction/StructureFrame.h>
#include <core/Vec2i64.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/InventoryMass.h>
#include <ecs/Ownership.h>
#include <ecs/TakeApart.h>
#include <ecs/UniqueItems.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Room.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Task.h>
#include <ecs/components/Thoughts.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/ThoughtSystem.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace world_sim {

	namespace {
		// Format task description
		std::string formatTask(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task) {
			// A reason with no task is the hold with no option ("Waiting for the area to settle").
			if (std::string text = adapters::taskText(world, colonist, task); !text.empty()) {
				return text;
			}
			return task.isActive() ? ecs::kRunningChainLabel : "No task";
		}

	} // namespace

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
		data.moodLabel = assets::MoodConfig::Get().bands()[mood->band].name;
		// A cause is named for a low state (mood.md's "Low · crowded"): a content colonist's small worry is not one.
		const bool	low = mood->band > 0;
		const auto* moodNeeds = world.getComponent<ecs::NeedsComponent>(entityId);
		if (const auto* thoughtSystem = world.tryGetSystem<ecs::ThoughtSystem>(); low && thoughtSystem != nullptr && moodNeeds != nullptr) {
			data.moodCause = ecs::moodCauseLabel(*mood, *moodNeeds, world.getComponent<ecs::Thoughts>(entityId), thoughtSystem->types());
		}

		data.controlled = ecs::shownAsControlled(world, entityId);

		// Current task. Under direct player control the colonist's autonomous task is
		// suspended, so show "Controlled" rather than the cleared-task "Idle".
		if (data.controlled) {
			data.currentTask = "Controlled";
		} else if (auto* task = world.getComponent<ecs::Task>(entityId)) {
			data.currentTask = formatTask(world, entityId, *task);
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

		// Gear: hands line, belt lines, backpack lines, carry mass
		auto* inventory = world.getComponent<ecs::Inventory>(entityId);
		if (inventory != nullptr) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const auto					 labelled = [&](const ecs::ItemStack& stack) {
				  return oneLine(itemNameFor(world, registry, entityId, stack));
			};
			const bool hasLeft = inventory->leftHand.has_value();
			const bool hasRight = inventory->rightHand.has_value();
			if (hasLeft && hasRight && inventory->leftHand->defName == inventory->rightHand->defName &&
				ecs::itemIsTwoHand(registry, inventory->leftHand->defName)) {
				// Same item in both hands: a two-hand armful (counted once)
				data.hands = labelled(*inventory->leftHand);
				if (inventory->leftHand->quantity > 1) {
					data.hands += " x" + std::to_string(inventory->leftHand->quantity);
				}
				data.hands += " (both hands)";
			} else if (hasLeft || hasRight) {
				data.hands = "L: " + (hasLeft ? labelled(*inventory->leftHand) : std::string{"--"}) +
							 "  R: " + (hasRight ? labelled(*inventory->rightHand) : std::string{"--"});
			} else {
				data.hands = "(empty)";
			}

			for (const auto& slot : inventory->belt) {
				if (slot.has_value()) {
					data.belt.push_back(labelled(*slot));
				}
			}

			for (const auto& item : inventory->getAllItems()) {
				std::string line = labelled(item);
				if (item.quantity > 1) {
					line += " x" + std::to_string(item.quantity);
				}
				data.backpack.push_back(std::move(line));
			}

			data.carriedKg = ecs::carriedMassKg(*inventory, registry);
			data.capacityKg = inventory->carryCapacityKg;
		} else {
			data.hands = "(empty)";
		}

		content.colonist = std::move(data);
		return content;
	}

	namespace {
		/// The panel lines of a world entity of `def`: its subtitle and what its capabilities say.
		void describeWorldEntity(
			const assets::AssetRegistry&   registry,
			const WorldEntitySelection&	   selection,
			const assets::AssetDefinition& def,
			const ResourceQueryCallback&   queryResources,
			PanelContent&				   content
		) {
			const auto& capabilities = def.capabilities;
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
				} else if (!def.isSite()) {
					content.subtitle = "Harvestable";
				}
			} else if (capabilities.edible.has_value()) {
				content.subtitle = "Edible";
			} else if (capabilities.drinkable.has_value()) {
				content.subtitle = "Available";
			}
			if (!def.note.empty()) {
				content.slots.push_back(TextSlot{.label = {}, .value = def.note});
			}
		}
	} // namespace

	PanelContent adaptWorldEntity(const assets::AssetRegistry& registry, const WorldEntitySelection& selection, const WorldEntityPanelArgs& args) {
		PanelContent content;
		content.title = registry.labelOf(selection.defName);

		const auto* def = registry.getDefinition(selection.defName);
		if (def != nullptr) {
			describeWorldEntity(registry, selection, *def, args.queryResources, content);
		}
		if (args.markButton.has_value()) {
			content.slots.push_back(ActionButtonSlot{.role = "mark", .label = args.markButton->label, .onClick = args.onMarkButton});
		}
		return content;
	}

	namespace {
		/// "4 Stick, 1 Plant Fiber", or "nothing".
		std::string returnsText(const std::vector<std::pair<std::string, uint32_t>>& salvage) {
			std::string text;
			for (const auto& [defName, quantity] : salvage) {
				text += (text.empty() ? "" : ", ") + std::to_string(quantity) + " " + assets::AssetRegistry::Get().labelOf(defName);
			}
			return text.empty() ? "nothing" : text;
		}
	} // namespace

	void pushTakeApart(PanelContent& content, const ecs::World& world, ecs::EntityID item, const TakeApartActions& actions) {
		if (ecs::isOrderedApart(world, item)) {
			const auto& order = *world.getComponent<ecs::StructureBlueprint>(item);
			content.slots.push_back(TextSlot{"Status", order.teardownBegun ? "Being taken apart" : "Waiting to be taken apart"});
			content.slots.push_back(ProgressBarSlot{.label = "Work", .value = order.displayProgress(true) * 100.0F});
			content.slots.push_back(
				TextSlot{"Returns", returnsText(order.salvage(assets::ConstructionRegistry::Get().constraints().refundPercent))}
			);
			if (!order.teardownBegun && actions.onCancel) {
				content.slots.push_back(ActionButtonSlot{.role = "cancel_take_apart", .label = "Cancel", .onClick = actions.onCancel});
			}
			return;
		}
		if (actions.onTakeApart && ecs::canBeTakenApart(world, item)) {
			const bool removes = ecs::isMadeOfNothing(world.getComponent<ecs::Appearance>(item)->defName);
			content.slots.push_back(
				ActionButtonSlot{.role = "take_apart", .label = removes ? "Remove" : "Deconstruct", .onClick = actions.onTakeApart}
			);
		}
	}

	PanelContent adaptFurniture(
		ecs::World&							 world,
		const assets::AssetRegistry&		 registry,
		adapters::StorageSummaryModel&		 storageSummary,
		double								 nowMs,
		const FurnitureSelection&			 selection,
		const std::function<void()>&		 onPlace,
		const std::function<void()>&		 onMoveFurniture,
		const std::function<void()>&		 onConfigure,
		const OwnerChosenCallback&			 onOwnerChosen,
		const CommunalChosenCallback&		 onCommunalChosen,
		const std::function<void()>&		 onCancelInstall,
		const StorageSlot::OpenItemCallback& onOpenItem,
		const TakeApartActions&				 takeApart
	) {
		PanelContent content;
		const auto* def = registry.getDefinition(selection.defName);
		const bool	isStorage = def != nullptr && def->capabilities.storage.has_value();
		content.title = oneLine(
			{.kind = registry.labelOf(selection.defName), .owner = isStorage ? ownerMark(world, selection.entityId) : std::string{}}
		);

		const auto* packaged = world.getComponent<ecs::Packaged>(selection.entityId);
		const bool	isOrderedApart = ecs::isOrderedApart(world, selection.entityId);
		const bool	awaitsInstall = selection.isPackaged && packaged != nullptr && packaged->targetPosition.has_value();

		// A storage container's owner comes first, over its bar or, in its crate, over that.
		if (onOwnerChosen && isStorage) {
			content.slots.push_back(ownerChoice(world, selection.entityId, onOwnerChosen));
		}
		if (selection.isPackaged && !isOrderedApart) {
			content.slots.push_back(TextSlot{"Status", awaitsInstall ? "Packaged (waiting to be installed)" : "Packaged (ready to place)"});
		} else if (isStorage && !selection.isPackaged) {
			StorageSlot summary = storageSummary.refresh(world, registry, selection.entityId, nowMs);
			summary.onOpenItem = onOpenItem;
			content.slots.push_back(std::move(summary));
		} else if (!isOrderedApart) {
			content.slots.push_back(TextSlot{"Status", "Placed"});
		}
		if (onOwnerChosen && onCommunalChosen && ecs::isBed(world, selection.entityId)) {
			content.slots.push_back(ownerChoice(world, selection.entityId, onOwnerChosen, onCommunalChosen));
		}

		if (isOrderedApart) {
			pushTakeApart(content, world, selection.entityId, takeApart);
			return content;
		}

		// Configure button for storage containers (only when placed)
		if (isStorage && !selection.isPackaged && onConfigure) {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "configure",
					.label = "Configure",
					.onClick = onConfigure,
				}
			);
		}

		// Place (packaged) vs Move (installed, and movable). Move re-packages the item in place and immediately
		// enters relocation, so the player picks a new spot and a colonist carries + reinstalls it.
		if (selection.isPackaged) {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "place",
					.label = "Place",
					.onClick = onPlace,
				}
			);
			if (awaitsInstall && onCancelInstall) {
				content.slots.push_back(ActionButtonSlot{.role = "cancel_install", .label = "Cancel", .onClick = onCancelInstall});
			}
		} else if (movableItem(world, selection).has_value()) {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "move",
					.label = "Move",
					.onClick = onMoveFurniture,
				}
			);
		}
		pushTakeApart(content, world, selection.entityId, takeApart);

		return content;
	}

	namespace {
		/// The panel of `quantity` of `defName`; `item` is the thing itself when it is its own.
		PanelContent goodsPanel(
			const ecs::World&			 world,
			const assets::AssetRegistry& registry,
			const std::string&			 defName,
			uint32_t					 quantity,
			ecs::EntityID				 item,
			const OwnerChosenCallback&	 onOwnerChosen,
			const WearerChosenCallback&	 onWearerChosen
		) {
			PanelContent content;
			const auto*	 def = registry.getDefinition(defName);
			content.title = kindLabel(registry, defName, materialOf(world, item));
			content.slots.push_back(TextSlot{"Quantity", std::to_string(quantity)});
			if (item != ecs::kInvalidEntity && ecs::canHaveOwner(def) && onOwnerChosen) {
				content.slots.push_back(ownerChoice(world, item, onOwnerChosen));
			}
			if (onWearerChosen) {
				if (std::optional<ChoiceSlot> wornBy = wornByChoice(world, registry, item, onWearerChosen)) {
					content.slots.push_back(std::move(*wornBy));
				}
			}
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
	} // namespace

	PanelContent adaptResourcePile(
		const ecs::World&			 world,
		const assets::AssetRegistry& registry,
		const ResourcePileSelection& selection,
		const OwnerChosenCallback&	 onOwnerChosen,
		const WearerChosenCallback&	 onWearerChosen
	) {
		const auto*				 pile = world.getComponent<ecs::ResourceStack>(selection.entityId);
		const ecs::ResourceStack stack = pile != nullptr ? *pile : ecs::ResourceStack{};
		return goodsPanel(world, registry, selection.defName, stack.quantity, stack.uniqueItem, onOwnerChosen, onWearerChosen);
	}

	PanelContent adaptItem(
		const ecs::World&			 world,
		const assets::AssetRegistry& registry,
		const ItemSelection&		 selection,
		const OwnerChosenCallback&	 onOwnerChosen,
		const WearerChosenCallback&	 onWearerChosen
	) {
		const auto* item = world.getComponent<ecs::UniqueItem>(selection.entityId);
		return item != nullptr ? goodsPanel(world, registry, item->defName, 1, selection.entityId, onOwnerChosen, onWearerChosen) : PanelContent{};
	}

	PanelContent adaptGroundThing(const assets::AssetRegistry& registry, const GroundThingSelection& selection) {
		PanelContent content;
		content.title = registry.labelOf(selection.defName);
		return content;
	}

	PanelContent adaptAnimal(
		const ecs::World& world, const assets::AssetRegistry& registry, const AnimalSelection& selection, bool inSight,
		const std::optional<MarkButton>& markButton, const std::function<void()>& onMarkButton
	) {
		PanelContent content;
		const auto*	 appearance = world.getComponent<ecs::Appearance>(selection.entityId);
		content.title = appearance != nullptr ? registry.labelOf(appearance->defName) : "Animal";
		content.slots.push_back(TextSlot{"Status", "Wild"});
		const auto* task = world.getComponent<ecs::Task>(selection.entityId);
		std::string activity = "Out of sight";
		if (inSight) {
			activity = task != nullptr ? adapters::taskText(world, selection.entityId, *task) : std::string{};
			if (activity.empty()) {
				activity = "Standing";
			}
		}
		content.slots.push_back(TextSlot{"Activity", activity});
		if (markButton.has_value()) {
			content.slots.push_back(ActionButtonSlot{.role = "mark", .label = markButton->label, .onClick = onMarkButton});
		}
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

		// The materials the structure on `entity` waits for with no source of them known, by label.
		std::vector<std::string> unknownSources(ecs::EntityID entity) {
			const auto&				 goals = ecs::GoalTaskRegistry::Get();
			const auto&				 registry = assets::AssetRegistry::Get();
			std::vector<std::string> unknown;
			if (const ecs::GoalTask* site = goals.getGoalByDestination(entity); site != nullptr) {
				for (const ecs::GoalTask* child : goals.getChildGoals(site->id)) {
					// A thing to clear that no colonist has seen waits so too, and for no material.
					if (child->status == ecs::GoalStatus::NoSource && !child->acceptedDefNameIds.empty()) {
						unknown.push_back(registry.labelOf(registry.getDefName(child->acceptedDefNameIds.front())));
					}
				}
			}
			std::ranges::sort(unknown);
			return unknown;
		}

		// How far an unfinished structure has got: its state, its materials with those no source is known for, and its work.
		void pushBuildProgress(PanelContent& content, ecs::EntityID entity, const ecs::StructureBlueprint& blueprint, std::string state) {
			content.slots.push_back(TextSlot{"State", std::move(state)});
			content.slots.push_back(TextSlot{"Materials", materialsSummary(blueprint)});
			if (std::vector<std::string> unknown = unknownSources(entity); !unknown.empty()) {
				content.slots.push_back(TextListSlot{.header = kUnknownSourceHeading, .items = std::move(unknown)});
			}
			content.slots.push_back(ProgressBarSlot{.label = "Work", .value = blueprint.displayProgress(blueprint.demolishing) * 100.0F});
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
			return construction::wallsOutsideOutline(
				constructionWorld, removal.target, constructionWorld.structureFrame(removal.structure), removal.outlineRegion()
			);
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

		// What a mark of `site` waits to have cut with a tool nobody can use, and whose the only one is.
		void pushMissingTools(PanelContent& content, ecs::World& world, ecs::EntityID site) {
			std::vector<std::string>					 needingTool;
			std::unordered_map<std::string, std::string> toolOwned;
			for (const auto& [label, tool] : adapters::toolsSiteAwaits(world, site)) {
				const std::string& owned = toolOwnedOnce(world, toolOwned, tool);
				needingTool.push_back(label + ": " + (owned.empty() ? tool : owned));
			}
			if (!needingTool.empty()) {
				content.slots.push_back(TextListSlot{.header = kMissingToolHeading, .items = std::move(needingTool)});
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

		// Whether some ground is wider than what two floors that only touch may share (kFoundationTouchToleranceMm): the
		// rounding of a floor into the room's frame lays its edge a millimetre or two over.
		bool isMoreThanAnEdge(const geometry::RegionPolygon& ground) {
			double area = 0.0;
			double around = 0.0;
			const auto add = [&](const geometry::Ring& ring, double sign) {
				area += sign * std::abs(geometry::signedAreaDoubled(ring).toDouble()) * 0.5;
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const geometry::Vec2i64 side = ring[(index + 1) % ring.size()] - ring[index];
					around += std::hypot(static_cast<double>(side.x), static_cast<double>(side.y));
				}
			};
			add(ground.outer, 1.0);
			for (const geometry::Ring& hole : ground.holes) {
				add(hole, -1.0);
			}
			return area > 0.5 * around * static_cast<double>(construction::kFoundationTouchToleranceMm);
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
			for (const world::PointRing& hole : foundation.holes) {
				if (std::optional<geometry::Ring> open = construction::inFrame(record.frame, hole)) {
					rooms.push_back({std::move(*open)});
				}
			}
			return std::ranges::any_of(geometry::regionOfFills({{*outline}, {record.ring}}, rooms), isMoreThanAnEdge);
		}
	} // namespace

	PanelContent adaptFoundation(
		ecs::World&							   world,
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
			// Supplied, it waits only for what its marks have carried off.
			const auto* marks = world.tryGetSystem<ecs::MarkSystem>();
			const bool	carriedOff = blueprint->phase == ecs::StructureBlueprint::BuildPhase::AwaitingMaterials && blueprint->materialsComplete() &&
									marks != nullptr && marks->registry().regionMarkCount(foundation->entity) > 0;
			pushBuildProgress(
				content, foundation->entity, *blueprint,
				buildPhaseLabel(carriedOff ? ecs::StructureBlueprint::BuildPhase::Clearing : blueprint->phase, blueprint->demolishing)
			);
			pushMissingTools(content, world, foundation->entity);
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
			content.slots.push_back(ActionButtonSlot{.role = "modify", .label = "Modify", .onClick = actions.onModify});
		}

		// A foundation that still hosts walls (its own or its pending extension's) can't
		// be removed on its own (the walls would be orphaned), so the cascade takes the
		// button's place rather than a greyed-out Demolish foundation beside it; with no
		// onDemolishBuilding, Demolish foundation takes it. A blueprint with no build work in it is
		// cancelled by either order, so its button reads Cancel.
		const bool hasWalls = constructionWorld.foundationHasWalls(selection.id) || constructionWorld.foundationHasWalls(pendingExtension);
		const bool cancels = foundation != nullptr && orderDownCancels(world, foundation->entity);
		if (hasWalls && actions.onDemolishBuilding) {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "demolish_building",
					.label = cancels ? "Cancel" : "Demolish building",
					.onClick = actions.onDemolishBuilding,
				}
			);
		} else {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "demolish_foundation",
					.label = cancels ? "Cancel" : "Demolish foundation",
					.onClick = actions.onDemolish,
				}
			);
		}

		return content;
	}

	PanelContent adaptField(
		ecs::World&			  world,
		const fields::Field&  field,
		const ecs::FieldLeft& left,
		std::optional<int>	  percentTilled,
		std::int32_t		  rowMillidegrees,
		const FieldActions&	  actions
	) {
		PanelContent content;
		content.title = field.name;
		content.slots.push_back(TextSlot{"Area", areaText(geometry::signedAreaSquareMeters(field.ring))});
		if (left.isKnown) {
			const std::string text = leftText(left);
			content.slots.push_back(TextSlot{"State", text.empty() ? std::string{"Clear"} : "Clearing: " + text});
		}
		if (percentTilled) {
			content.slots.push_back(TextSlot{"Tilled", std::to_string(*percentTilled) + "%"});
		}
		pushMissingTools(content, world, field.entity);
		if (actions.onCropChosen) {
			content.slots.push_back(cropChoice(world, field, actions.onCropChosen));
		}
		if (std::optional<std::string> seed = seedText(world, field)) {
			content.slots.push_back(TextSlot{"Seed", std::move(*seed)});
		}
		content.slots.push_back(TextSlot{"Row direction", rowDirectionText(rowMillidegrees)});
		if (actions.onTurnRows) {
			content.slots.push_back(ActionButtonSlot{.role = "turn_rows", .label = "Turn rows", .onClick = actions.onTurnRows});
		}
		if (actions.onRename) {
			content.slots.push_back(ActionButtonSlot{.role = "rename_field", .label = "Rename", .onClick = actions.onRename});
		}
		if (actions.onRemove) {
			content.slots.push_back(
				ActionButtonSlot{
					.role = "remove_field",
					.label = actions.removalAsked ? "Confirm removal" : "Remove field",
					.onClick = actions.onRemove,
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
			pushBuildProgress(
				content, segment->entity, *blueprint,
				noGround ? std::string{"No ground to build from"} : buildPhaseLabel(blueprint->phase, blueprint->demolishing)
			);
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
				.role = "demolish_segment",
				.label = cancels ? "Cancel" : "Demolish segment",
				.onClick = onDemolish,
			}
		);

		return content;
	}

	namespace {

		// The design's labels (doors.md), in DoorSetting's order.
		RadioSlot doorSettingChoice(const construction::Opening& door, const OpeningPanelArgs& args) {
			static_assert(
				static_cast<int>(construction::DoorSetting::Ordinary) == 0 && static_cast<int>(construction::DoorSetting::AlwaysOpen) == 1 &&
				static_cast<int>(construction::DoorSetting::LockedClosed) == 2
			);
			return {
				.role = "door_setting",
				.options = {"Open and close", "Keep open", "Lock closed"},
				.selected = static_cast<int>(door.setting),
				.onChoose =
					[id = door.id, choose = args.onDoorSetting](int option) {
						if (choose) {
							choose(id, static_cast<construction::DoorSetting>(option));
						}
					},
			};
		}

	} // namespace

	PanelContent adaptOpening(
		const ecs::World&							   world,
		const construction::ConstructionWorld& constructionWorld,
		const OpeningSelection&						   selection,
		const OpeningPanelArgs&						   args
	) {
		PanelContent content;

		const auto*		  opening = constructionWorld.getOpening(selection.id);
		const std::string typeName = (opening != nullptr) ? opening->type : std::string{"Opening"};
		content.title = typeName;

		content.slots.push_back(TextSlot{"Type", typeName});

		// The material comes from the type def (the topology stores the
		// type NAME; resolve the rest through the registry, same as the renderer).
		const auto*		  type = (opening != nullptr) ? assets::ConstructionRegistry::Get().getOpeningType(opening->type) : nullptr;
		const std::string material = (type != nullptr) ? type->material : (opening != nullptr ? opening->material : std::string{"--"});
		content.slots.push_back(TextSlot{"Material", material});
		if (const construction::WallSegment* wall = opening != nullptr ? constructionWorld.getSegment(opening->segment) : nullptr;
			wall != nullptr) {
			content.slots.push_back(TextSlot{"Wall", wall->material + ", " + thicknessText(*wall)});
		}

		const bool built = (opening != nullptr && opening->state == construction::FoundationState::Built);
		if (opening != nullptr && construction::isDoor(*opening)) {
			if (built) {
				content.slots.push_back(TextSlot{"Door", args.showsOpen ? "Open" : "Closed"});
			}
			content.slots.push_back(doorSettingChoice(*opening, args));
		}

		// Build state + progress come from the ECS mirror's blueprint, exactly like a
		// wall: a built opening has no blueprint progress; a blueprint shows phase, a
		// 0-100 work bar, and the delivered/required materials summary.
		const ecs::StructureBlueprint* blueprint =
			opening != nullptr ? world.getComponent<ecs::StructureBlueprint>(opening->entity) : nullptr;

		// Progress (state, materials, work bar) only while building; a finished opening
		// shows none of it (its type and material already describe it). Same rule as
		// the foundation/wall panels.
		if (!built && blueprint != nullptr) {
			pushBuildProgress(content, opening->entity, *blueprint, buildPhaseLabel(blueprint->phase, blueprint->demolishing));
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
				.role = "demolish_opening",
				.label = cancels ? "Cancel" : "Demolish",
				.onClick = args.onDemolish,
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
		std::vector<std::pair<std::string, uint32_t>> returned;
		if (order != nullptr && floor != nullptr) {
			returned = floor->salvageOfPart(*order, assets::ConstructionRegistry::Get().constraints().refundPercent);
		}
		content.slots.push_back(TextSlot{"Returns", returnsText(returned)});

		if (onCancel && removalMayBeCancelled(world, constructionWorld, removal->id)) {
			content.slots.push_back(ActionButtonSlot{.role = "cancel_removal", .label = "Cancel", .onClick = onCancel});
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
