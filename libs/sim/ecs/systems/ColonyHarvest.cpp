#include "ColonyHarvest.h"

#include "GoalSystemHelpers.h"

#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace ecs {

	namespace {

		// Whether one colonist holds a tool of each type, worked out once per type.
		class HeldTools {
		  public:
			HeldTools(const Inventory* colonistInventory, const assets::AssetRegistry& assetRegistry)
				: inventory(colonistInventory),
				  registry(assetRegistry) {}

			[[nodiscard]] bool holds(const std::string& toolType) {
				for (const auto& [type, answer] : answers) {
					if (*type == toolType) {
						return answer;
					}
				}
				const bool held = toolType.empty() || (inventory != nullptr && inventoryHoldsToolType(*inventory, registry, toolType));
				answers.emplace_back(&toolType, held);
				return held;
			}

		  private:
			const Inventory*								 inventory;
			const assets::AssetRegistry&					 registry;
			std::vector<std::pair<const std::string*, bool>> answers;
		};

	} // namespace

	const std::string& ColonyHarvest::missingToolFor(uint32_t item) const {
		static const std::string kNone;
		const auto				 found = missingTool.find(item);
		return found != missingTool.end() ? found->second : kNone;
	}

	ColonyHarvest collectColonyHarvest(World& world, const assets::AssetRegistry& registry) {
		std::vector<EntityID> members;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			members.push_back(colonist);
		}
		return collectHarvestOf(world, registry, members);
	}

	ColonyHarvest collectHarvestOf(const World& world, const assets::AssetRegistry& registry, std::span<const EntityID> colonists) {
		ColonyHarvest											harvest;
		std::vector<std::pair<uint32_t, const std::string*>> needingTool;
		for (const EntityID colonist : colonists) {
			const auto* memory = world.getComponent<Memory>(colonist);
			if (memory == nullptr) {
				continue;
			}
			HeldTools tools(world.getComponent<Inventory>(colonist), registry);
			// Memory keeps the definitions per capability, so no remembered entity is visited.
			for (const uint32_t harvestable : memory->definitionsWith(assets::CapabilityType::Harvestable)) {
				const assets::AssetDefinition* definition = registry.getDefinitionById(harvestable);
				const uint32_t				   yield = registry.harvestYieldId(harvestable);
				if (definition == nullptr || yield == 0) {
					continue;
				}
				const std::string& tool = toolToCut(definition);
				if (tools.holds(tool)) {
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
