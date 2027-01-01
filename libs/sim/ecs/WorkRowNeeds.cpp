#include "WorkRowNeeds.h"

#include "ChainEntries.h"
#include "FieldSeed.h"
#include "InventoryMass.h"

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

		/// What a work entry's cut can be for: the roots a goal it gathers for has, a field for seed, or, for a marked thing, a site or a
		/// field it stands on or nothing.
		std::vector<std::optional<assets::WorkRoot>> rootsOf(const assets::WorkEntry& work) {
			if (work.goal == assets::WorkGoal::Marked) {
				return {std::nullopt, assets::WorkRoot::Build, assets::WorkRoot::Field};
			}
			if (work.goal == assets::WorkGoal::Seed) {
				return {assets::WorkRoot::Field};
			}
			return {assets::WorkRoot::Build, assets::WorkRoot::Craft, assets::WorkRoot::Storage};
		}

		/// What a cut's row and its tool are read from.
		struct Harvestable {
			assets::EntryHandle<assets::MarkEntry> kind;
			std::optional<uint32_t>				   item;
			std::optional<assets::ItemCategory>	   itemCategory;
			std::string							   tool;
			bool								   givesSeed = false; // some crop is sown with its item
		};

		std::vector<Harvestable> harvestablesOf(const assets::EntryLibrary& library) {
			const auto&				 definitions = assets::AssetRegistry::Get();
			std::vector<uint32_t>	 seeds;
			for (const std::string& name : definitions.getDefinitionNames()) {
				if (const auto seed = seedOf(definitions.getDefNameId(name)); seed.has_value()) {
					seeds.push_back(seed->item);
				}
			}
			std::vector<Harvestable> harvestables;
			for (const std::string& name : definitions.getDefinitionNames()) {
				const assets::AssetDefinition* definition = definitions.getDefinition(name);
				if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
					continue;
				}
				Harvestable cut{.kind = library.findMark(definition->capabilities.harvestable->orderKind), .tool = toolToCut(definition)};
				if (const uint32_t item = definitions.harvestYieldId(definitions.getDefNameId(name)); item != 0) {
					cut.item = item;
					cut.givesSeed = std::ranges::find(seeds, item) != seeds.end();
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
			const bool cuts = work.goal == assets::WorkGoal::Harvest || work.goal == assets::WorkGoal::Seed ||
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
				if ((work.mark.has_value() && work.mark->handle != cut.kind) || (work.goal == assets::WorkGoal::Seed && !cut.givesSeed)) {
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

} // namespace ecs
