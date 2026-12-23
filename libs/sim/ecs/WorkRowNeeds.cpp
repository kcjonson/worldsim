#include "WorkRowNeeds.h"

#include "ChainEntries.h"
#include "InventoryMass.h"
#include "World.h"
#include "components/Inventory.h"

#include <assets/AssetRegistry.h>
#include <assets/WorkRows.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace ecs {

	namespace {

		using RowHandle = assets::EntryHandle<assets::WorkRow>;

		void addOnce(std::vector<std::string>& names, const std::string& name) {
			if (const auto at = std::ranges::lower_bound(names, name); at == names.end() || *at != name) {
				names.insert(at, name);
			}
		}

		/// What a work entry's cut can be for: the roots a goal it gathers for has, or, for a marked thing, a site it stands on
		/// or nothing.
		std::vector<std::optional<assets::WorkRoot>> rootsOf(const assets::WorkEntry& work) {
			if (work.goal == assets::WorkGoal::Marked) {
				return {std::nullopt, assets::WorkRoot::Build};
			}
			return {assets::WorkRoot::Build, assets::WorkRoot::Craft, assets::WorkRoot::Storage};
		}

		/// What a cut's row and its tool are read from.
		struct Harvestable {
			assets::EntryHandle<assets::MarkEntry> kind;
			std::optional<uint32_t>				   item;
			std::optional<assets::ItemCategory>	   itemCategory;
			std::string							   tool;
		};

		std::vector<Harvestable> harvestablesOf(const assets::EntryLibrary& library) {
			const auto&				 definitions = assets::AssetRegistry::Get();
			std::vector<Harvestable> harvestables;
			for (const std::string& name : definitions.getDefinitionNames()) {
				const assets::AssetDefinition* definition = definitions.getDefinition(name);
				if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
					continue;
				}
				Harvestable cut{.kind = library.findMark(definition->capabilities.harvestable->orderKind), .tool = toolToCut(definition)};
				if (const uint32_t item = definitions.harvestYieldId(definitions.getDefNameId(name)); item != 0) {
					cut.item = item;
					const assets::AssetDefinition* given = definitions.getDefinitionById(item);
					if (given != nullptr && given->category != assets::ItemCategory::None) {
						cut.itemCategory = given->category;
					}
				}
				harvestables.push_back(std::move(cut));
			}
			return harvestables;
		}

	} // namespace

	std::vector<WorkRowNeeds> workRowNeeds(const assets::EntryLibrary& library) {
		std::vector<WorkRowNeeds> needs(library.workRows.size());
		const auto				  upward = [&](RowHandle row, auto&& add) {
			   for (; row.valid(); row = library.workRows[row.index].parent) {
				   add(needs[row.index]);
			   }
		};
		const std::vector<Harvestable> harvestables = harvestablesOf(library);
		for (uint32_t index = 0; index < library.work.size(); ++index) {
			const assets::WorkEntry& work = library.work[index];
			const std::string*		 skill = scoredSkillOf(library, work);
			// Only a cut takes a tool; a hunted creature is marked, and no harvestable.
			const bool cuts = work.goal == assets::WorkGoal::Harvest ||
							  (work.goal == assets::WorkGoal::Marked && std::ranges::any_of(harvestables, [&](const Harvestable& each) {
								   return !work.mark.has_value() || work.mark->handle == each.kind;
							   }));
			const auto asks = [&](RowHandle row) {
				upward(row, [&](WorkRowNeeds& each) {
					addOnce(each.skills, skill != nullptr ? *skill : std::string{});
					if (!cuts) {
						addOnce(each.tools, {});
					}
				});
			};
			asks(work.category.handle);
			for (const assets::WorkRowMatch& match : work.rowMatches) {
				asks(match.row);
			}
			if (!cuts) {
				continue;
			}
			for (const Harvestable& cut : harvestables) {
				if (work.mark.has_value() && work.mark->handle != cut.kind) {
					continue;
				}
				assets::WorkTask task{.work = {index}, .item = cut.item, .itemCategory = cut.itemCategory, .cut = cut.kind};
				for (const std::optional<assets::WorkRoot>& root : rootsOf(work)) {
					task.root = root;
					upward(assets::workRowOf(library, task), [&](WorkRowNeeds& each) { addOnce(each.tools, cut.tool); });
				}
			}
		}
		return needs;
	}

	bool holdsTool(const World& world, EntityID colonist, const std::string& toolType) {
		const auto* inventory = world.getComponent<Inventory>(colonist);
		return inventory != nullptr && inventoryHoldsToolType(*inventory, assets::AssetRegistry::Get(), toolType);
	}

	bool couldHaveTool(const World& world, EntityID colonist, const std::string& toolType) {
		return holdsTool(world, colonist, toolType);
	}

} // namespace ecs
