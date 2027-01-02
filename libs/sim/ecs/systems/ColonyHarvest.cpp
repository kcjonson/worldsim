#include "ColonyHarvest.h"

#include "ActionSystem.h"
#include "GoalSystemHelpers.h"
#include "ObtainableTools.h"

#include "../InventoryMass.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/WorkRows.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecs {

	namespace {

		/// The row of the work table a cut of `harvestable` for a goal falls under, whatever the goal is for; none with no
		/// library wired.
		std::optional<assets::EntryHandle<assets::WorkRow>>
		cutRowOf(const World& world, const assets::AssetRegistry& registry, uint32_t harvestable, uint32_t yield) {
			const auto*						  actions = world.tryGetSystem<ActionSystem>();
			const assets::EntryLibrary* const library = actions != nullptr ? actions->entries() : nullptr;
			if (library == nullptr) {
				return std::nullopt;
			}
			const auto cut = std::ranges::find(library->work, assets::WorkGoal::Harvest, &assets::WorkEntry::goal);
			if (cut == library->work.end()) {
				return std::nullopt;
			}
			assets::WorkTask task{.work = {static_cast<uint32_t>(cut - library->work.begin())}, .item = yield};
			task.cut = library->findMark(registry.getDefinitionById(harvestable)->capabilities.harvestable->orderKind);
			const assets::AssetDefinition* item = registry.getDefinitionById(yield);
			if (item != nullptr && item->category != assets::ItemCategory::None) {
				task.itemCategory = item->category;
			}
			return assets::workRowOf(*library, task);
		}

	} // namespace

	const std::string& ColonyHarvest::missingToolFor(uint32_t item) const {
		static const std::string kNone;
		const auto				 found = missingTool.find(item);
		return found != missingTool.end() ? found->second : kNone;
	}

	ColonyHarvest collectColonyHarvest(World& world, const assets::AssetRegistry& registry) {
		ColonyHarvest											harvest;
		std::vector<std::pair<uint32_t, const std::string*>> needingTool;
		ObtainableTools											tools(world, registry);

		struct Knower {
			EntityID	  colonist = kInvalidEntity;
			const Memory* memory = nullptr;
		};
		std::unordered_map<uint32_t, std::vector<Knower>> knowers;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			// Memory keeps the definitions per capability, so a remembered entity is visited only to see which is near enough by way
			// of a tool.
			for (const uint32_t harvestable : memory.definitionsWith(assets::CapabilityType::Harvestable)) {
				knowers[harvestable].push_back({.colonist = colonist, .memory = &memory});
			}
		}
		for (auto& [harvestable, each] : knowers) {
			const assets::AssetDefinition* definition = registry.getDefinitionById(harvestable);
			const uint32_t				   yield = registry.harvestYieldId(harvestable);
			if (definition == nullptr || yield == 0) {
				continue;
			}
			const std::string& tool = toolToCut(definition);
			if (const auto row = tool.empty() ? std::nullopt : cutRowOf(world, registry, harvestable, yield); row.has_value()) {
				std::vector<Knower> allowed;
				std::ranges::copy_if(each, std::back_inserter(allowed), [&](const Knower& knower) {
					return !workPriorityOf(world, knower.colonist, *row).setting.forbidden;
				});
				if (!allowed.empty()) {
					each = std::move(allowed);
				}
			}
			for (const Knower& knower : each) {
				if (tools.couldCut(harvestable, knower.colonist, *knower.memory)) {
					harvest.cuttable.insert(yield);
				} else {
					needingTool.emplace_back(yield, &tool);
				}
			}
		}
		// The same tool for an item every time, whatever order the memories were read in.
		std::sort(needingTool.begin(), needingTool.end(), [](const auto& left, const auto& right) {
			return left.first != right.first ? left.first < right.first : *left.second < *right.second;
		});
		for (const auto& [yield, tool] : needingTool) {
			if (!harvest.cuttable.contains(yield)) {
				harvest.missingTool.try_emplace(yield, *tool);
			}
		}
		return harvest;
	}

} // namespace ecs
