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
//
// Example rules:
// - {"Stick", RawMaterial, High, min=10, max=0} = Keep at least 10 sticks, no limit
// - {"*", Tool, Medium, min=0, max=0} = Accept all tools at medium priority
// - {"Berry", Food, Critical, min=5, max=20} = Always keep 5-20 berries

#include "assets/AssetDefinition.h" // For ItemCategory

#include <algorithm>
#include <cstdint>
#include <string>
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

/// Storage configuration component - attached to storage container entities
/// Stores the player-configured rules for what this container should hold
struct StorageConfiguration {
	std::vector<StorageRule> rules;

	// ============================================================================
	// Query Methods
	// ============================================================================

	/// The rule governing this item: the one naming it, whose priority, minimum, and maximum replace the
	/// category wildcard's, else the wildcard; null when the container doesn't take it.
	[[nodiscard]] const StorageRule* governingRule(const std::string& defName, assets::ItemCategory category) const {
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

	/// Check if this container accepts a specific item
	/// Returns true if any rule matches the item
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

	/// Set the rule for an item, or for a category ("*"): drops every rule with the same defName and
	/// category, then adds this one. The only way a rule is added, so an item never has two. Returns how
	/// many it dropped.
	size_t setRule(StorageRule rule) {
		const size_t before = rules.size();
		std::erase_if(rules, [&](const StorageRule& existing) { return existing.defName == rule.defName && existing.category == rule.category; });
		const size_t dropped = before - rules.size();
		rules.push_back(std::move(rule));
		return dropped;
	}

	/// Remove a rule by index
	void removeRule(size_t index) {
		if (index < rules.size()) {
			rules.erase(rules.begin() + static_cast<std::ptrdiff_t>(index));
		}
	}

	/// Clear all rules
	void clear() { rules.clear(); }

	// ============================================================================
	// Factory Methods
	// ============================================================================

	/// Create configuration that accepts all items in specified categories
	/// Each category gets a wildcard rule at Medium priority, Unlimited
	static StorageConfiguration createAcceptAll(
		const std::vector<assets::ItemCategory>& categories) {
		StorageConfiguration config;
		for (auto category : categories) {
			config.setRule(StorageRule{
				.defName = "*",
				.category = category,
				.priority = StoragePriority::Medium,
				.minAmount = 0,
				.maxAmount = 0 // Unlimited
			});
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
