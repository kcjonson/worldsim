#include "StorageLevels.h"

#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include <assets/AssetRegistry.h>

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
	} // namespace

	CategoryTotals::CategoryTotals(const StorageConfiguration& config, const Inventory& inventory, const assets::AssetRegistry& registry) {
		isCounted = std::ranges::any_of(config.rules, [](const StorageRule& rule) { return rule.isWildcard() && hasNumbers(rule); }) ||
					std::ranges::any_of(config.untakenCategories, hasNumbers);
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
		Moving		units;
		const auto* store = claimed.index != nullptr ? world.getComponent<Inventory>(container) : nullptr;
		if (store == nullptr) {
			return units;
		}
		const auto isOther = othersOf(registry, level.category, item);
		for (const ItemStack& stack : store->items) {
			if (stack.uniqueItem == kInvalidEntity || !claimed.holderOf(stack.uniqueItem).has_value()) {
				continue;
			}
			const uint32_t each = registry.getDefNameId(stack.defName);
			units.ofItem += each == item ? stack.quantity : 0U;
			units.ofCategory += each == item || isOther(each) ? stack.quantity : 0U;
		}
		return units;
	}

	LeavingStorage leavingFrom(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, const StorageLevel& level, EntityID container,
		uint32_t item, ClaimExclusion self
	) {
		const ClaimTarget  source = ClaimTarget::entity(container);
		const ItemsClaimed byIds{.index = &claims, .self = self};
		LeavingStorage	   leaving{.units = claimedByIdIn(world, registry, level, container, item, byIds)};
		const uint32_t	   ofItem = claims.sourceClaimed(source, item, self);
		leaving.units.ofItem += ofItem;
		leaving.units.ofCategory += ofItem;
		if (level.categoryMinimum == 0) {
			return leaving;
		}
		const auto isOther = othersOf(registry, level.category, item);
		const ClaimIndex::SourceShare others = claims.sourceClaimedOf(source, self, isOther);
		leaving.units.ofCategory += others.quantity;
		leaving.holderOfOthers = others.holder;
		if (const auto* store = world.getComponent<Inventory>(container)) {
			for (const ItemStack& stack : store->items) {
				const auto holder = isOther(registry.getDefNameId(stack.defName)) ? byIds.holderOf(stack.uniqueItem) : std::nullopt;
				if (holder.has_value() && (!leaving.holderOfOthers.has_value() || outranks(*holder, *leaving.holderOfOthers))) {
					leaving.holderOfOthers = holder;
				}
			}
		}
		return leaving;
	}

	HeldBack heldBackByOthers(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, EntityID container, uint32_t item, ClaimExclusion self
	) {
		const auto* config = world.getComponent<StorageConfiguration>(container);
		const auto* definition = registry.getDefinitionById(item);
		if (config == nullptr || definition == nullptr || config->categoryValues(definition->category).keptMinimum() == 0) {
			return {};
		}
		const StorageLevel	 level = storageLevelOf(world, registry, container, item);
		const LeavingStorage leaving = leavingFrom(world, registry, claims, level, container, item, self);
		const uint32_t		 ofItem = leaving.units.ofItem;
		return {.units = level.spare({.ofItem = ofItem, .ofCategory = ofItem}) - level.spare(leaving.units), .holder = leaving.holderOfOthers};
	}

} // namespace ecs
