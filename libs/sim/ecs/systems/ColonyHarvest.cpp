#include "ColonyHarvest.h"

#include "GoalSystemHelpers.h"
#include "ObtainableTools.h"

#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace ecs {

	const std::string& ColonyHarvest::missingToolFor(uint32_t item) const {
		static const std::string kNone;
		const auto				 found = missingTool.find(item);
		return found != missingTool.end() ? found->second : kNone;
	}

	ColonyHarvest collectColonyHarvest(World& world, const assets::AssetRegistry& registry) {
		ColonyHarvest											harvest;
		std::vector<std::pair<uint32_t, const std::string*>> needingTool;
		ObtainableTools											tools(world, registry);
		// One member's answers, worked out once a tool type.
		std::vector<std::pair<const std::string*, bool>> answers;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			const Inventory* inventory = world.getComponent<Inventory>(colonist);
			answers.clear();
			const auto couldHave = [&](const std::string& toolType) {
				for (const auto& [type, answer] : answers) {
					if (*type == toolType) {
						return answer;
					}
				}
				return answers.emplace_back(&toolType, tools.couldHave(toolType, memory, inventory)).second;
			};
			// Memory keeps the definitions per capability, so no remembered entity is visited.
			for (const uint32_t harvestable : memory.definitionsWith(assets::CapabilityType::Harvestable)) {
				const assets::AssetDefinition* definition = registry.getDefinitionById(harvestable);
				const uint32_t				   yield = registry.harvestYieldId(harvestable);
				if (definition == nullptr || yield == 0) {
					continue;
				}
				const std::string& tool = toolToCut(definition);
				if (couldHave(tool)) {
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
