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
// - A rule naming an item governs that item alone; a category wildcard governs the rest
// - An item whose priority, minimum, and maximum are its category's has no rule of its own, and follows the category
// - An item can be ruled out by name while its category is taken. A refusal is never in `rules`, so every rule takes something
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
/// while it `refills` (it is short of its minimum of the item), those short still by level among themselves. It pulls from
/// storage containers whose own level is below it, so a short one from any. Work toward it is chosen in the same order
/// (EvaluatedOption::fillsMinimum, then the level in its score).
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

	[[nodiscard]] bool sameValuesAs(const StorageRule& other) const {
		return priority == other.priority && minAmount == other.minAmount && maxAmount == other.maxAmount;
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

	// ============================================================================
	// Query Methods
	// ============================================================================

	/// The rule governing this item: the one naming it, whose priority, minimum, and maximum replace the
	/// category wildcard's, else the wildcard; null when the container doesn't take it.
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

	/// The max amount the governing rule allows; 0 when it is unlimited or none governs the item
	[[nodiscard]] uint32_t getMaxAmountFor(const std::string& defName,
										   assets::ItemCategory category) const {
		const StorageRule* rule = governingRule(defName, category);
		return rule != nullptr ? rule->maxAmount : 0U;
	}

	/// The min amount the governing rule sets; 0 when none governs the item
	[[nodiscard]] uint32_t getMinAmountFor(const std::string& defName,
										   assets::ItemCategory category) const {
		const StorageRule* rule = governingRule(defName, category);
		return rule != nullptr ? rule->keptMinimum() : 0U;
	}

	/// The min amount the rule naming this item sets, 0 when none does: a category wildcard never drives
	/// cutting, so its minimum is left out.
	[[nodiscard]] uint32_t getNamedMinAmountFor(const std::string& defName, assets::ItemCategory category) const {
		const StorageRule* rule = governingRule(defName, category);
		return rule != nullptr && !rule->isWildcard() ? rule->keptMinimum() : 0U;
	}

	/// Check if any rules exist
	[[nodiscard]] bool hasRules() const { return !rules.empty(); }

	/// Get total rule count
	[[nodiscard]] size_t getRuleCount() const { return rules.size(); }

	// ============================================================================
	// Mutation Methods
	// ============================================================================

	/// Set an item's priority, minimum, and maximum, or a category's ("*"), and take it if it wasn't. The rule replaces
	/// the one for the same item or category, and is the only way one is added, so neither ever has two. An item left with
	/// its category's three values, whichever of the two is set last, has no rule of its own. A category's leaves the items
	/// with other values, and the refused ones, as they are. Returns how many rules for the same item or category it dropped.
	size_t setRule(StorageRule rule) {
		const size_t dropped =
			std::erase_if(rules, [&](const StorageRule& existing) { return existing.defName == rule.defName && existing.category == rule.category; });
		if (rule.isWildcard()) {
			std::erase_if(rules, [&](const StorageRule& existing) { return existing.category == rule.category && existing.sameValuesAs(rule); });
		} else {
			std::erase(refusedItems, RefusedItem{rule.defName, rule.category});
			if (const StorageRule* followed = categoryRule(rule.category); followed != nullptr && followed->sameValuesAs(rule)) {
				return dropped;
			}
		}
		rules.push_back(std::move(rule));
		return dropped;
	}

	/// Take an item: with its category's values where the category is taken, else at Medium priority, unlimited. One taken
	/// already keeps its values.
	void takeItem(const std::string& defName, assets::ItemCategory category) {
		std::erase(refusedItems, RefusedItem{defName, category});
		if (!acceptsItem(defName, category)) {
			setRule(StorageRule{.defName = defName, .category = category});
		}
	}

	/// Take none of an item, whatever its category's rule.
	void refuseItem(const std::string& defName, assets::ItemCategory category) {
		std::erase_if(rules, [&](const StorageRule& rule) { return rule.defName == defName && rule.category == category; });
		if (acceptsItem(defName, category)) {
			refusedItems.push_back({defName, category});
		}
	}

	/// Take every item of a category with the category's values, Medium priority and unlimited where it has none yet: no
	/// item keeps a rule or a refusal of its own.
	void takeCategory(assets::ItemCategory category) {
		const StorageRule* existing = categoryRule(category);
		StorageRule		   rule = existing != nullptr ? *existing : StorageRule{.defName = "*", .category = category};
		refuseCategory(category);
		setRule(std::move(rule));
	}

	/// Take nothing of a category, the items rules name included.
	void refuseCategory(assets::ItemCategory category) {
		std::erase_if(rules, [&](const StorageRule& rule) { return rule.category == category; });
		std::erase_if(refusedItems, [&](const RefusedItem& refused) { return refused.category == category; });
	}

	/// Remove a rule by index: an item then goes by its category's, and a category is taken only for the items rules name
	void removeRule(size_t index) {
		if (index >= rules.size()) {
			return;
		}
		if (rules[index].isWildcard()) {
			std::erase_if(refusedItems, [category = rules[index].category](const RefusedItem& refused) { return refused.category == category; });
		}
		rules.erase(rules.begin() + static_cast<std::ptrdiff_t>(index));
	}

	/// Take nothing at all
	void clear() {
		rules.clear();
		refusedItems.clear();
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

	/// The rules a container starts with: every category its definition holds, each at Medium priority, unlimited
	static StorageConfiguration createDefault(const assets::StorageCapability& capability) {
		return createAcceptAll(capability.categories());
	}

	/// Create empty configuration (accepts nothing)
	static StorageConfiguration createEmpty() { return StorageConfiguration{}; }
};

} // namespace ecs
