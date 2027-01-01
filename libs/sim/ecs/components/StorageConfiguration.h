#pragma once

// StorageConfiguration Component - Per-instance storage rules
//
// This component stores the runtime configuration for a storage container.
// Unlike StorageCapability (in AssetDefinition), which defines what a container
// CAN hold based on its type, StorageConfiguration defines what it SHOULD hold
// based on player configuration.
//
// Key concepts:
// - Rules: Individual storage preferences (item + priority + min/max amounts)
// - Wildcards: Rules with defName="*" match entire categories
// - Priority: Higher priority containers "pull" items from lower priority ones
// - Min Amount: The colony fills the storage container up to this many; only a pull to another one leaves them there
// - Max Amount: Stop accepting after this many (0 = unlimited); a minimum above it counts as the maximum
// - A category's minimum and maximum are totals: they count everything under it together, taken by name or not, and hold
//   beside whatever an item has of its own. What they and an item's come to is worked out in one place, StorageLevels.h
// - An item follows its category in priority alone. One of a taken category with that priority and no numbers has no rule
// - An item can be ruled out by name while its category is taken
// - A category has its three values whether it is taken or not, and an item taken in it starts with its priority
// - An item with values of its own has them back when it is taken again, alone or with its category
// - Every rule in `rules` takes something: refusals and the values of what isn't taken are kept apart from it
//
// Example rules:
// - {"Stick", RawMaterial, High, min=10, max=0} = Keep at least 10 sticks, no limit
// - {"*", Tool, Medium, min=0, max=0} = Accept all tools at medium priority
// - {"Berry", Food, Critical, min=5, max=20} = Always keep 5-20 berries

#include "assets/AssetDefinition.h" // For ItemCategory

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

/// Priority level for storage rules
/// Higher priority containers pull items from lower priority ones
enum class StoragePriority : uint8_t {
	Low = 0,	 // Fill last
	Medium = 1,	 // Default
	High = 2,	 // Fill before normal
	Critical = 3 // Fill first, pull from lower
};

inline constexpr uint8_t kStoragePriorityLevels = static_cast<uint8_t>(StoragePriority::Critical) + 1;

/// Where a storage container of `priority` for an item ranks as somewhere to bring it: its level, and above every level
/// while it `refills` (it is short of its minimum of the item or of its category), those short still by level among
/// themselves. It pulls from storage containers whose own level is below it, so a short one from any. It is what may go where,
/// never which job comes first: that is a score (EvaluatedOption::computeScore).
[[nodiscard]] constexpr uint8_t destinationRank(StoragePriority priority, bool refills) {
	return static_cast<uint8_t>(static_cast<uint8_t>(priority) + (refills ? kStoragePriorityLevels : 0U));
}

/// Convert priority to display string
inline const char* storagePriorityToString(StoragePriority priority) {
	switch (priority) {
	case StoragePriority::Low:
		return "Low";
	case StoragePriority::Medium:
		return "Medium";
	case StoragePriority::High:
		return "High";
	case StoragePriority::Critical:
		return "Critical";
	default:
		return "Unknown";
	}
}

/// A single storage rule defining how to handle a specific item or category
struct StorageRule {
	std::string					   defName;	 // Item defName, or "*" for category wildcard
	assets::ItemCategory category; // Category this rule applies to
	StoragePriority				   priority = StoragePriority::Medium;
	uint32_t					   minAmount = 0; // Filled up to this many
	uint32_t					   maxAmount = 0; // Max to store (0 = unlimited)

	// Quality filtering (placeholder for future)
	// uint8_t minQuality = 0;   // 0 = Any
	// uint8_t maxQuality = 255; // 255 = Any

	/// The minimum the container is kept at: minAmount, or the maximum when that is lower, since it takes no more.
	[[nodiscard]] uint32_t keptMinimum() const { return maxAmount == 0 ? minAmount : std::min(minAmount, maxAmount); }

	/// Whether an item's rule says nothing its category's doesn't: the same priority, and no numbers of its own.
	[[nodiscard]] bool follows(const StorageRule& categoryValues) const {
		return priority == categoryValues.priority && minAmount == 0 && maxAmount == 0;
	}

	/// Check if this is a wildcard rule (matches entire category)
	[[nodiscard]] bool isWildcard() const { return defName == "*"; }

	/// Check if this rule matches a specific item
	[[nodiscard]] bool matches(const std::string& itemDefName,
							   assets::ItemCategory itemCategory) const {
		// Category must match
		if (category != itemCategory) {
			return false;
		}
		// Wildcard matches all items in category
		if (isWildcard()) {
			return true;
		}
		// Specific item match
		return defName == itemDefName;
	}
};

/// An item a storage container refuses though it takes the item's category
struct RefusedItem {
	std::string			 defName;
	assets::ItemCategory category = assets::ItemCategory::None;

	bool operator==(const RefusedItem&) const = default;
};

/// Storage configuration component - attached to storage container entities
/// Stores the player-configured rules for what this container should hold
struct StorageConfiguration {
	std::vector<StorageRule> rules;
	std::vector<RefusedItem> refusedItems; // Only of categories with a wildcard rule: elsewhere an item no rule names isn't taken anyway
	// The values of categories with no wildcard rule, one in neither having the default ones, and of items not taken that had
	// values of their own. Only a category's do anything: they hold for the items of it that rules name.
	std::vector<StorageRule> untakenCategories;

	// ============================================================================
	// Query Methods
	// ============================================================================

	/// The rule that takes this item and gives its priority: the one naming it, else the category wildcard; null when the
	/// container doesn't take it.
	[[nodiscard]] const StorageRule* governingRule(const std::string& defName, assets::ItemCategory category) const {
		if (std::ranges::any_of(refusedItems, [&](const RefusedItem& refused) { return refused.defName == defName && refused.category == category; })) {
			return nullptr;
		}
		const StorageRule* governing = nullptr;
		for (const auto& rule : rules) {
			if (rule.matches(defName, category)) {
				governing = &rule;
				if (!rule.isWildcard()) {
					break;
				}
			}
		}
		return governing;
	}

	/// The category's own rule; null when the container takes only the items of it that rules name, or none.
	[[nodiscard]] const StorageRule* categoryRule(assets::ItemCategory category) const {
		const auto found = std::ranges::find_if(rules, [&](const StorageRule& rule) { return rule.isWildcard() && rule.category == category; });
		return found != rules.end() ? &*found : nullptr;
	}

	/// The category's priority, minimum, and maximum, taken or not: Medium, none, and unlimited until they are set.
	[[nodiscard]] StorageRule categoryValues(assets::ItemCategory category) const {
		if (const StorageRule* taken = categoryRule(category); taken != nullptr) {
			return *taken;
		}
		const auto untaken =
			std::ranges::find_if(untakenCategories, [&](const StorageRule& kept) { return kept.isWildcard() && kept.category == category; });
		return untaken != untakenCategories.end() ? *untaken : StorageRule{.defName = "*", .category = category};
	}

	/// Check if this container accepts a specific item: some rule governs it
	[[nodiscard]] bool acceptsItem(const std::string& defName,
								   assets::ItemCategory category) const {
		return governingRule(defName, category) != nullptr;
	}

	/// The governing rule's priority; Low if none governs the item
	[[nodiscard]] StoragePriority getPriorityFor(
		const std::string& defName, assets::ItemCategory category) const {
		const StorageRule* rule = governingRule(defName, category);
		return rule != nullptr ? rule->priority : StoragePriority::Low;
	}

	/// Whether a rule names this item, which gets it pulled out of storage of a lower level though nothing is short. An item
	/// only its category's rule takes is pulled, as it is cut, while the category is short of its minimum.
	[[nodiscard]] bool seeksItem(const std::string& defName, assets::ItemCategory category) const {
		const StorageRule* rule = governingRule(defName, category);
		return rule != nullptr && !rule->isWildcard();
	}

	/// Check if any rules exist
	[[nodiscard]] bool hasRules() const { return !rules.empty(); }

	/// Get total rule count
	[[nodiscard]] size_t getRuleCount() const { return rules.size(); }

	// ============================================================================
	// Mutation Methods
	// ============================================================================

	/// Set an item's priority, minimum, and maximum, and take it if it wasn't; or a category's ("*"), which takes nothing that
	/// wasn't taken and moves each item at the category's priority to the new one, taken or not, leaving its numbers. The rule
	/// replaces the one for the same item or category, so neither ever has two. While the category is taken, an item at its
	/// priority with no numbers, whichever of the two is set last, has no rule of its own. Returns how many rules for the same
	/// item or category it dropped.
	size_t setRule(StorageRule rule) {
		if (rule.isWildcard()) {
			const StoragePriority before = categoryValues(rule.category).priority;
			for (std::vector<StorageRule>* items : {&rules, &untakenCategories}) {
				for (StorageRule& item : *items) {
					if (!item.isWildcard() && item.category == rule.category && item.priority == before) {
						item.priority = rule.priority;
					}
				}
			}
			std::erase_if(untakenCategories, [&](const StorageRule& item) {
				return !item.isWildcard() && item.category == rule.category && item.follows(rule);
			});
			if (categoryRule(rule.category) == nullptr) {
				keepUntaken(std::move(rule));
				return 0;
			}
		}
		const size_t dropped =
			std::erase_if(rules, [&](const StorageRule& existing) { return existing.defName == rule.defName && existing.category == rule.category; });
		if (rule.isWildcard()) {
			std::erase_if(rules, [&](const StorageRule& existing) { return existing.category == rule.category && existing.follows(rule); });
		} else {
			std::erase(refusedItems, RefusedItem{rule.defName, rule.category});
			dropUntaken(rule);
			if (const StorageRule* category = categoryRule(rule.category); category != nullptr && rule.follows(*category)) {
				return dropped;
			}
		}
		rules.push_back(std::move(rule));
		return dropped;
	}

	/// Take an item with the values of its own it last had, else at its category's priority, whether the category is taken or
	/// not. One taken already keeps its own values.
	void takeItem(std::string defName, assets::ItemCategory category) {
		const auto kept = std::ranges::find_if(untakenCategories, [&](const StorageRule& untaken) {
			return untaken.defName == defName && untaken.category == category;
		});
		if (kept != untakenCategories.end()) {
			setRule(StorageRule(*kept));
			return;
		}
		std::erase(refusedItems, RefusedItem{defName, category});
		if (!acceptsItem(defName, category)) {
			const StoragePriority priority = categoryValues(category).priority;
			rules.push_back({.defName = std::move(defName), .category = category, .priority = priority});
		}
	}

	/// Take none of an item, whatever its category's rule. Values of its own are kept for when it is taken again.
	void refuseItem(std::string defName, assets::ItemCategory category) {
		const auto own = std::ranges::find_if(rules, [&](const StorageRule& rule) { return rule.defName == defName && rule.category == category; });
		if (own != rules.end()) {
			keepItemUntaken(std::move(*own));
			rules.erase(own);
		}
		if (acceptsItem(defName, category)) {
			refusedItems.push_back({std::move(defName), category});
		}
	}

	/// Take every item of a category, the refused ones too. An item with a priority or numbers of its own keeps them, or has
	/// them back.
	void takeCategory(assets::ItemCategory category) {
		StorageRule values = categoryValues(category);
		std::erase_if(refusedItems, [&](const RefusedItem& refused) { return refused.category == category; });
		for (StorageRule& untaken : untakenCategories) {
			if (untaken.category == category && !untaken.isWildcard()) {
				rules.push_back(std::move(untaken));
			}
		}
		std::erase_if(untakenCategories, [&](const StorageRule& untaken) { return untaken.category == category; });
		std::erase_if(rules, [&](const StorageRule& rule) { return rule.category == category && (rule.isWildcard() || rule.follows(values)); });
		rules.push_back(std::move(values));
	}

	/// Take nothing of a category, the items rules name included. They and the category keep their own values.
	void refuseCategory(assets::ItemCategory category) {
		StorageRule values = categoryValues(category);
		for (StorageRule& rule : rules) {
			if (rule.category == category && !rule.isWildcard()) {
				keepItemUntaken(std::move(rule));
			}
		}
		std::erase_if(rules, [&](const StorageRule& rule) { return rule.category == category; });
		std::erase_if(refusedItems, [&](const RefusedItem& refused) { return refused.category == category; });
		keepUntaken(std::move(values));
	}

	/// Take nothing at all; each category and item keeps its own values
	void clear() {
		while (!rules.empty()) {
			refuseCategory(rules.front().category);
		}
	}

	// ============================================================================
	// Factory Methods
	// ============================================================================

	/// Create configuration that accepts all items in specified categories
	/// Each category gets a wildcard rule at Medium priority, Unlimited
	static StorageConfiguration createAcceptAll(
		const std::vector<assets::ItemCategory>& categories) {
		StorageConfiguration config;
		for (auto category : categories) {
			config.takeCategory(category);
		}
		return config;
	}

	/// The rules a container starts with: every category its definition holds, each at Medium priority, unlimited, but for
	/// waste, which goes into storage only where the player says so
	static StorageConfiguration createDefault(const assets::StorageCapability& capability) {
		std::vector<assets::ItemCategory> taken = capability.categories();
		std::erase(taken, assets::ItemCategory::Waste);
		return createAcceptAll(taken);
	}

	/// Create empty configuration (accepts nothing)
	static StorageConfiguration createEmpty() { return StorageConfiguration{}; }

  private:
	void dropUntaken(const StorageRule& values) {
		std::erase_if(untakenCategories, [&](const StorageRule& untaken) {
			return untaken.defName == values.defName && untaken.category == values.category;
		});
	}

	void keepUntaken(StorageRule values) {
		dropUntaken(values);
		untakenCategories.push_back(std::move(values));
	}

	/// Nothing is kept for an item that goes by its category's values.
	void keepItemUntaken(StorageRule values) {
		if (!values.follows(categoryValues(values.category))) {
			keepUntaken(std::move(values));
		}
	}
};

} // namespace ecs
