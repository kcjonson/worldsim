#include "StorageLevels.h"

#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include <assets/AssetRegistry.h>

#include <algorithm>

namespace ecs {

	namespace {
		bool hasNumbers(const StorageRule& rule) { return rule.minAmount > 0 || rule.maxAmount > 0; }

		uint32_t limitOf(const StorageRule& rule) { return rule.maxAmount > 0 ? rule.maxAmount : StorageLevel::kNoLimit; }

		/// Tells the other items of `item`'s `category` from every other.
		auto othersOf(const assets::AssetRegistry& registry, assets::ItemCategory category, uint32_t item) {
			return [&registry, category, item](uint32_t each) {
				const auto* definition = each != item ? registry.getDefinitionById(each) : nullptr;
				return definition != nullptr && definition->category == category;
			};
		}

		/// Calls `visit(units, isItem, holder)` for each thing in `container`, one of `item` or of its category's others, that
		/// `claimed` has somebody on his way for by its id.
		template <typename Visit>
		void forEachClaimedById(
			const World& world, const assets::AssetRegistry& registry, assets::ItemCategory category, EntityID container, uint32_t item,
			const ItemsClaimed& claimed, Visit&& visit
		) {
			const auto* store = claimed.index != nullptr ? world.getComponent<Inventory>(container) : nullptr;
			if (store == nullptr) {
				return;
			}
			const auto isOther = othersOf(registry, category, item);
			for (const ItemStack& stack : store->items) {
				const auto holder = stack.uniqueItem != kInvalidEntity ? claimed.holderOf(stack.uniqueItem) : std::nullopt;
				if (!holder.has_value()) {
					continue;
				}
				const uint32_t each = registry.getDefNameId(stack.defName);
				if (each == item || isOther(each)) {
					visit(stack.quantity, each == item, *holder);
				}
			}
		}
	} // namespace

	CategoryTotals::CategoryTotals(const StorageConfiguration& config, const Inventory& inventory, const assets::AssetRegistry& registry) {
		const auto hasTotals = [](const StorageRule& rule) { return rule.isWildcard() && hasNumbers(rule); };
		isCounted = std::ranges::any_of(config.rules, hasTotals) || std::ranges::any_of(config.untakenCategories, hasTotals);
		if (!isCounted) {
			return;
		}
		for (const ItemStack& stack : inventory.items) {
			if (const assets::AssetDefinition* definition = registry.getDefinition(stack.defName)) {
				units[static_cast<std::size_t>(definition->category)] += stack.quantity;
			}
		}
	}

	StorageLevel storageLevel(
		const StorageConfiguration& config, const Inventory& inventory, const std::string& defName, assets::ItemCategory category,
		const CategoryTotals& totals
	) {
		StorageLevel level{.category = category, .held = inventory.getQuantity(defName)};
		if (const StorageRule* rule = config.governingRule(defName, category)) {
			level.takes = true;
			level.addable = inventory.addableCount(defName);
			if (!rule->isWildcard()) {
				level.minimum = rule->keptMinimum();
				level.maximum = limitOf(*rule);
			}
			if (totals.counted()) {
				const StorageRule values = config.categoryValues(category);
				level.categoryHeld = totals.of(category);
				level.categoryMinimum = values.keptMinimum();
				level.categoryMaximum = limitOf(values);
			}
		}
		return level;
	}

	StorageLevel storageLevelOf(
		const World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item, std::optional<CategoryTotals>* totals
	) {
		const auto* config = world.getComponent<StorageConfiguration>(container);
		const auto* inventory = world.getComponent<Inventory>(container);
		const auto* definition = registry.getDefinitionById(item);
		if (config == nullptr || inventory == nullptr || definition == nullptr) {
			return {};
		}
		std::optional<CategoryTotals>  counted;
		std::optional<CategoryTotals>& kept = totals != nullptr ? *totals : counted;
		if (!kept.has_value()) {
			kept.emplace(*config, *inventory, registry);
		}
		return storageLevel(*config, *inventory, definition->defName, definition->category, *kept);
	}

	std::vector<StorageLevel> categoriesKept(
		const World& world, const assets::AssetRegistry& registry, EntityID container, std::optional<CategoryTotals>* totals
	) {
		std::vector<StorageLevel> levels;
		const auto*				  config = world.getComponent<StorageConfiguration>(container);
		const auto*				  inventory = world.getComponent<Inventory>(container);
		if (config == nullptr || inventory == nullptr) {
			return levels;
		}
		std::optional<CategoryTotals>  counted;
		std::optional<CategoryTotals>& kept = totals != nullptr ? *totals : counted;
		for (uint8_t index = 1; index < static_cast<uint8_t>(assets::ItemCategory::Count); ++index) {
			const auto		  category = static_cast<assets::ItemCategory>(index);
			const StorageRule values = config->categoryValues(category);
			if (values.keptMinimum() == 0 || std::ranges::find(config->rules, category, &StorageRule::category) == config->rules.end()) {
				continue;
			}
			if (!kept.has_value()) {
				kept.emplace(*config, *inventory, registry);
			}
			levels.push_back({
				.takes = true,
				.category = category,
				.categoryHeld = kept->of(category),
				.categoryMinimum = values.keptMinimum(),
				.categoryMaximum = values.maxAmount > 0 ? values.maxAmount : StorageLevel::kNoLimit,
			});
		}
		return levels;
	}

	Moving arrivingAt(
		const ClaimIndex& claims, const assets::AssetRegistry& registry, const StorageLevel& level, uint64_t rootGoalId, uint32_t item,
		ClaimExclusion self, const Task* his
	) {
		const uint32_t ofItem = claims.inFlight(rootGoalId, item, self);
		if (!level.countsCategory()) {
			return {.ofItem = ofItem, .ofCategory = ofItem};
		}
		const auto isOther = othersOf(registry, level.category, item);
		return {
			.ofItem = ofItem,
			.ofCategory = ofItem + claims.inFlightOf(rootGoalId, self, isOther) + (his != nullptr ? claimedCargoOf(*his, rootGoalId, isOther) : 0U)
		};
	}

	Moving claimedByIdIn(
		const World& world, const assets::AssetRegistry& registry, const StorageLevel& level, EntityID container, uint32_t item,
		const ItemsClaimed& claimed
	) {
		Moving units;
		forEachClaimedById(world, registry, level.category, container, item, claimed, [&](uint32_t quantity, bool isItem, const ClaimHolder&) {
			units.ofItem += isItem ? quantity : 0U;
			units.ofCategory += quantity;
		});
		return units;
	}

	LeavingStorage leavingFrom(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, const StorageLevel& level, EntityID container,
		uint32_t item, ClaimExclusion self
	) {
		const ClaimTarget source = ClaimTarget::entity(container);
		LeavingStorage	  leaving{.byName = claims.sourceClaimed(source, item, self)};
		leaving.units = {.ofItem = leaving.byName, .ofCategory = leaving.byName};
		const bool countsOthers = level.categoryMinimum > 0;
		if (countsOthers) {
			const ClaimIndex::SourceShare others = claims.sourceClaimedOf(source, self, othersOf(registry, level.category, item));
			leaving.units.ofCategory += others.quantity;
			leaving.holderOfOthers = others.holder;
		}
		forEachClaimedById(
			world, registry, level.category, container, item, {.index = &claims, .self = self},
			[&](uint32_t quantity, bool isItem, const ClaimHolder& holder) {
				leaving.units.ofItem += isItem ? quantity : 0U;
				leaving.units.ofCategory += quantity;
				if ((isItem || countsOthers) && (!leaving.holderOfOthers.has_value() || outranks(holder, *leaving.holderOfOthers))) {
					leaving.holderOfOthers = holder;
				}
			}
		);
		return leaving;
	}

	HeldBack heldBackByOthers(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, EntityID container, uint32_t item, uint32_t free,
		uint32_t taken, ClaimExclusion self, std::optional<CategoryTotals>* totals
	) {
		const auto* config = world.getComponent<StorageConfiguration>(container);
		const auto* definition = registry.getDefinitionById(item);
		if (free == 0 || config == nullptr || definition == nullptr) {
			return {};
		}
		// Who takes anything is asked before what is there is counted.
		const StorageLevel asked{.category = definition->category, .categoryMinimum = config->categoryValues(definition->category).keptMinimum()};
		if (asked.categoryMinimum == 0 && !definition->isUniqueItem()) {
			return {};
		}
		const LeavingStorage leaving = leavingFrom(world, registry, claims, asked, container, item, self);
		if (!leaving.holderOfOthers.has_value()) {
			return {};
		}
		const uint32_t spare = storageLevelOf(world, registry, container, item, totals)
								   .spare(
									   {.ofItem = leaving.units.ofItem - leaving.byName + taken,
										.ofCategory = leaving.units.ofCategory - leaving.byName + taken}
								   );
		return {.units = free - std::min(free, spare), .holder = leaving.holderOfOthers};
	}

} // namespace ecs
