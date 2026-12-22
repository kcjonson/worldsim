#include "StorageConfigDialogModel.h"

#include <assets/AssetRegistry.h>
#include <ecs/StorageChanges.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/systems/ColonyHarvest.h>

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace world_sim {

namespace {

	// The rule Add All sets for a category: every item in it, at Medium priority, unlimited.
	ecs::StorageRule acceptAll(assets::ItemCategory category) {
		return {.defName = "*", .category = category};
	}

} // namespace

std::string sourceLineText(const ItemSource& source) {
	switch (source.state) {
		case SourceState::Known:
			return "Source known [OK]";
		case SourceState::NoneToHaul:
			return "None to haul yet";
		case SourceState::NeedsTool:
			return "Needs a tool [no " + source.missingTool + "]";
		case SourceState::Unknown:
			break;
	}
	return "No known source [X]";
}

void StorageConfigDialogModel::setContainer(ecs::EntityID containerId,
											const std::string& containerDefName) {
	currentContainerId = containerId;
	currentContainerDefName = containerDefName;

	// The container's display name, its def's <label>.
	containerLabel = assets::AssetRegistry::Get().labelOf(containerDefName);

	// Reset selection and pending form state
	selectedItem.clear();
	selectedItemRules.clear();
	pendingPriority = ecs::StoragePriority::Medium;
	pendingMinAmount = 0;
	pendingMaxAmount = 0;
	pendingUnlimited = true;
	valid = false;

	// Clear cached data
	groups.clear();
	items.clear();
	containerCategories.clear();

	// Reset known-source / toast de-dup state for the new container
	toastedMissingTools.clear();
	newlyUnobtainable.clear();
	sourceByDefName.clear();

	// Reset change detection
	prevRuleCount = 0;
	prevTotalItems = 0;
}

void StorageConfigDialogModel::clear() {
	currentContainerId = ecs::EntityID{0};
	currentContainerDefName.clear();
	containerLabel.clear();
	valid = false;
	selectedItem.clear();
	selectedItemRules.clear();
	groups.clear();
	items.clear();
	containerCategories.clear();
	toastedMissingTools.clear();
	newlyUnobtainable.clear();
	sourceByDefName.clear();
}

StorageConfigDialogModel::UpdateType StorageConfigDialogModel::refresh(
	ecs::World& world, const assets::AssetRegistry& registry) {
	if (currentContainerId == ecs::EntityID{0}) {
		valid = false;
		return UpdateType::None;
	}

	bool wasValid = valid;
	valid = true;

	// Get container's accepted categories from asset definition
	const auto* containerDef = registry.getDefinition(currentContainerDefName);
	if (containerDef != nullptr && containerDef->capabilities.storage.has_value()) {
		containerCategories = containerDef->capabilities.storage->categories();
	}

	// Extract all data
	extractAvailableItems(registry);
	updateInventoryCounts(world);
	updateKnownSources(world);
	const std::vector<DisplayRule> previousRules = selectedItemRules;
	updateSelectedItemRules(world);

	// If we just became valid, it's a full update
	if (!wasValid) {
		return UpdateType::Full;
	}

	// Check for rule changes
	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config != nullptr) {
		if (config->getRuleCount() != prevRuleCount) {
			prevRuleCount = config->getRuleCount();
			return UpdateType::Rules;
		}
	}

	// What the colony can source moves while the dialog is open (a tool picked up, a tree seen), and the
	// selected item's rules say so.
	if (selectedItemRules != previousRules) {
		return UpdateType::Rules;
	}

	// Check for inventory changes
	const auto* inventory = world.getComponent<ecs::Inventory>(currentContainerId);
	if (inventory != nullptr) {
		uint32_t totalItems = 0;
		for (const auto& stack : inventory->items) {
			totalItems += stack.quantity;
		}
		if (totalItems != prevTotalItems) {
			prevTotalItems = totalItems;
			return UpdateType::Inventory;
		}
	}

	return UpdateType::None;
}

void StorageConfigDialogModel::selectItem(const std::string& defName) {
	if (defName != selectedItem) {
		selectedItem = defName;
		// Reset pending form to defaults when selection changes
		pendingPriority = ecs::StoragePriority::Medium;
		pendingMinAmount = 0;
		pendingMaxAmount = 0;
		pendingUnlimited = true;
	}
}

void StorageConfigDialogModel::clearSelection() {
	selectedItem.clear();
	selectedItemRules.clear();
}

const AvailableItem* StorageConfigDialogModel::selectedItemData() const {
	if (selectedItem.empty()) {
		return nullptr;
	}
	for (const auto& item : items) {
		if (item.defName == selectedItem) {
			return &item;
		}
	}
	return nullptr;
}

bool StorageConfigDialogModel::addRule(ecs::World& world) {
	if (selectedItem.empty()) {
		return false;
	}

	const AvailableItem* itemData = selectedItemData();
	if (itemData == nullptr) {
		return false;
	}

	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return false;
	}

	// Auto-remove category wildcards when adding a specific item rule
	// This provides better UX: adding "Stone: max 10" removes "All Raw Materials: unlimited"
	// Iterate backwards to safely remove multiple wildcards if they exist
	for (size_t i = config->rules.size(); i > 0; --i) {
		const auto& existingRule = config->rules[i - 1];
		if (existingRule.isWildcard() && existingRule.category == itemData->category) {
			config->removeRule(i - 1);
		}
	}

	ecs::StorageRule rule{
		.defName = selectedItem,
		.category = itemData->category,
		.priority = pendingPriority,
		.minAmount = pendingMinAmount,
		.maxAmount = pendingUnlimited ? 0 : pendingMaxAmount,
	};

	config->setRule(rule);
	ecs::storageChanged(world);
	return true;
}

bool StorageConfigDialogModel::addCategoryWildcard(ecs::World& world) {
	const AvailableItem* itemData = selectedItemData();
	if (itemData == nullptr) {
		return false;
	}

	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return false;
	}

	config->setRule(acceptAll(itemData->category));
	ecs::storageChanged(world);
	return true;
}

void StorageConfigDialogModel::removeRule(ecs::World& world, size_t ruleIndex) {
	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}
	config->removeRule(ruleIndex);
	ecs::storageChanged(world);
}

void StorageConfigDialogModel::addAllCategories(ecs::World& world) {
	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}

	for (const auto category : containerCategories) {
		config->setRule(acceptAll(category));
	}
	ecs::storageChanged(world);
}

void StorageConfigDialogModel::removeAllRules(ecs::World& world) {
	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}
	config->clear();
	ecs::storageChanged(world);
}

void StorageConfigDialogModel::extractAvailableItems(
	const assets::AssetRegistry& registry) {
	items.clear();
	groups.clear();

	// Build category groups for accepted categories
	for (auto category : containerCategories) {
		ItemCategoryGroup group;
		group.category = category;
		group.label = assets::itemCategoryLabel(category);
		group.expanded = true;
		groups.push_back(group);
	}

	// Get all asset definitions and filter to storable items
	const auto* containerDef = registry.getDefinition(currentContainerDefName);
	const auto& defNames = registry.getDefinitionNames();
	for (const auto& defName : defNames) {
		const auto* defPtr = registry.getDefinition(defName);
		if (defPtr == nullptr) {
			continue;
		}
		const auto& def = *defPtr;
		// Only items in a category the container's definition holds: the test every rule passes
		if (containerDef == nullptr || !containerDef->capabilities.storageHolds(def.category)) {
			continue;
		}

		// Skip non-carryable items (can't be stored)
		if (!def.capabilities.carryable.has_value()) {
			continue;
		}

		AvailableItem item;
		item.defName = defName;
		item.label = def.label.empty() ? defName : def.label;
		item.category = def.category;
		item.currentCount = 0;	   // Updated in updateInventoryCounts
		item.requestedCount = 0;   // Updated in updateInventoryCounts
		item.hasRules = false;	   // Updated in updateInventoryCounts

		size_t itemIndex = items.size();
		items.push_back(item);

		// Add to appropriate group
		for (auto& group : groups) {
			if (group.category == def.category) {
				group.itemIndices.push_back(itemIndex);
				break;
			}
		}
	}

	// Sort items within each group alphabetically
	for (auto& group : groups) {
		std::sort(group.itemIndices.begin(), group.itemIndices.end(),
				  [this](size_t a, size_t b) { return items[a].label < items[b].label; });
	}
}

void StorageConfigDialogModel::updateInventoryCounts(const ecs::World& world) {
	// Reset all counts
	for (auto& item : items) {
		item.currentCount = 0;
		item.requestedCount = 0;
		item.hasRules = false;
	}

	// Update current counts from Inventory
	const auto* inventory = world.getComponent<ecs::Inventory>(currentContainerId);
	if (inventory != nullptr) {
		for (const auto& stack : inventory->items) {
			for (auto& item : items) {
				if (item.defName == stack.defName) {
					item.currentCount = stack.quantity;
					break;
				}
			}
		}
	}

	// Update requested counts from StorageConfiguration
	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config != nullptr) {
		for (auto& item : items) {
			item.hasRules = config->acceptsItem(item.defName, item.category);
			item.requestedCount = config->getMaxAmountFor(item.defName, item.category);
		}
	}
}

void StorageConfigDialogModel::updateKnownSources(ecs::World& world) {
	sourceByDefName.clear();
	newlyUnobtainable.clear();

	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		// No rules => nothing configured can be unknown; drop any stale toast state.
		toastedMissingTools.clear();
		return;
	}

	// Which specific items are still configured this frame, so an item removed from config drops
	// out of the toast set (and re-toasts once if added back later while still unsourced).
	std::unordered_set<std::string> configuredSpecificItems;

	// One memory walk for loose piles, one for cuts, and one storage container memo serve every item this refresh asks about.
	std::optional<std::unordered_set<uint32_t>> looseSources;
	std::optional<ecs::ColonyHarvest>			harvest;
	storageKnowledge.invalidate();
	const auto&			  registry = assets::AssetRegistry::Get();
	const ecs::Inventory* stored = world.getComponent<ecs::Inventory>(currentContainerId);

	const auto sourceOf = [&](const ecs::StorageRule& rule) -> ItemSource {
		if (!looseSources.has_value()) {
			looseSources = collectLooseSources(world);
		}
		if (isHaulSourceKnown(world, *looseSources, storageKnowledge, currentContainerId, rule.defName)) {
			return {.state = SourceState::Known};
		}
		if (rule.minAmount <= (stored != nullptr ? stored->getQuantity(rule.defName) : 0U)) {
			return {.state = SourceState::NoneToHaul};
		}
		if (!harvest.has_value()) {
			harvest = ecs::collectColonyHarvest(world, registry);
		}
		const uint32_t item = registry.getDefNameId(rule.defName);
		if (harvest->cuttable.contains(item)) {
			return {.state = SourceState::Known};
		}
		const std::string& tool = harvest->missingToolFor(item);
		return {.state = tool.empty() ? SourceState::Unknown : SourceState::NeedsTool, .missingTool = tool};
	};

	for (const auto& rule : config->rules) {
		if (rule.isWildcard()) {
			continue; // a wildcard names no single item to source
		}
		configuredSpecificItems.insert(rule.defName);
		const ItemSource source = sourceOf(rule);
		sourceByDefName.emplace(rule.defName, source);

		if (source.state == SourceState::Known || source.state == SourceState::NoneToHaul) {
			// Nothing to warn of: erasing lets a future loss toast once.
			toastedMissingTools.erase(rule.defName);
		} else if (const auto toasted = toastedMissingTools.find(rule.defName);
				   toasted == toastedMissingTools.end() || toasted->second != source.missingTool) {
			// Newly without a source, or for another reason: flag for the view to toast, and remember it.
			newlyUnobtainable.push_back({.defName = rule.defName, .missingTool = source.missingTool});
			toastedMissingTools.insert_or_assign(rule.defName, source.missingTool);
		}
	}

	// Forget toast state for items no longer configured here.
	std::erase_if(toastedMissingTools, [&](const auto& toasted) { return !configuredSpecificItems.contains(toasted.first); });
}

void StorageConfigDialogModel::updateSelectedItemRules(const ecs::World& world) {
	selectedItemRules.clear();

	if (selectedItem.empty()) {
		return;
	}

	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}

	// Find the selected item's category
	assets::ItemCategory selectedCategory = assets::ItemCategory::None;
	for (const auto& item : items) {
		if (item.defName == selectedItem) {
			selectedCategory = item.category;
			break;
		}
	}

	// Find all rules that match the selected item
	// This includes both specific rules and wildcard rules for the category
	for (size_t i = 0; i < config->rules.size(); ++i) {
		const auto& rule = config->rules[i];

		// Check if rule matches this item
		if (!rule.matches(selectedItem, selectedCategory)) {
			continue;
		}

		DisplayRule display;
		display.ruleIndex = i;
		display.defName = rule.defName;
		display.priority = rule.priority;
		display.minAmount = rule.minAmount;
		display.maxAmount = rule.maxAmount;
		display.isWildcard = rule.isWildcard();
		display.category = rule.category;
		// Specific-item rules carry the source computed in updateKnownSources(); wildcards name no
		// single item to source, so they keep the default (known) and render no affordance.
		if (const auto source = sourceByDefName.find(rule.defName); source != sourceByDefName.end()) {
			display.source = source->second;
		}

		// Create display label
		if (display.isWildcard) {
			display.label = std::string("All ") + assets::itemCategoryLabel(rule.category);
		} else {
			// Find the item's label
			for (const auto& item : items) {
				if (item.defName == rule.defName) {
					display.label = item.label;
					break;
				}
			}
			if (display.label.empty()) {
				display.label = assets::AssetRegistry::Get().labelOf(rule.defName);
			}
		}

		selectedItemRules.push_back(display);
	}
}

} // namespace world_sim
