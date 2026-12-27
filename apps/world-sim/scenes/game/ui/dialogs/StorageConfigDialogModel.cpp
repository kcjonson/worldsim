#include "StorageConfigDialogModel.h"

#include <assets/AssetRegistry.h>
#include <ecs/Ownership.h>
#include <ecs/StorageChanges.h>
#include <ecs/StorageLevels.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/systems/ColonyHarvest.h>
#include <ecs/systems/ColonyStock.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace world_sim {

namespace {

	// The rule Add All sets for a category: every item in it, at Medium priority, unlimited.
	ecs::StorageRule acceptAll(assets::ItemCategory category) {
		return {.defName = "*", .category = category};
	}

	/// What a category's source and toast are kept under, beside those of items, which go by defName.
	std::string categoryKey(assets::ItemCategory category) {
		return std::string("*") + assets::itemCategoryName(category);
	}

} // namespace

std::string sourceLineText(const ItemSource& source) {
	switch (source.state) {
		case SourceState::Known:
			return "Source known [OK]";
		case SourceState::NoneToHaul:
			return "None to haul yet";
		case SourceState::NeedsTool:
			if (source.owned.empty()) {
				return "Needs a tool [no " + source.missingTool + "]";
			}
			[[fallthrough]];
		case SourceState::Owned: {
			std::string line = source.owned;
			if (!line.empty()) {
				line.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(line.front())));
			}
			return line;
		}
		case SourceState::NoRoom:
			return "No room for more";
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
	owned.clear();
	containerCategories.clear();

	// Reset known-source / toast de-dup state for the new container
	toastedReasons.clear();
	newlyUnobtainable.clear();
	sourceByKey.clear();

	// Reset change detection
	prevRuleCount = 0;
	prevCounts.clear();
	prevOwned.clear();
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
	owned.clear();
	containerCategories.clear();
	toastedReasons.clear();
	newlyUnobtainable.clear();
	sourceByKey.clear();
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
	updateContainerName(world);
	extractAvailableItems(registry);
	updateInventoryCounts(world);
	updateOwnedItems(world, registry);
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

	// The counts change as things come and go, and as one inside is given to somebody or shared
	if (!std::ranges::equal(items, prevCounts, {}, &AvailableItem::currentCount) || owned != prevOwned) {
		prevOwned = owned;
		prevCounts.clear();
		for (const AvailableItem& item : items) {
			prevCounts.push_back(item.currentCount);
		}
		return UpdateType::Inventory;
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
	config->takeCategory(itemData->category);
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
		config->takeCategory(category);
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
		for (auto& item : items) {
			item.currentCount = inventory->getQuantity(item.defName);
		}
	}

	// Update requested counts from StorageConfiguration
	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config != nullptr) {
		for (auto& item : items) {
			item.hasRules = config->acceptsItem(item.defName, item.category);
			const ecs::StorageRule* rule = config->governingRule(item.defName, item.category);
			item.requestedCount = rule != nullptr && !rule->isWildcard() ? rule->maxAmount : 0U;
		}
	}
}

void StorageConfigDialogModel::updateContainerName(const ecs::World& world) {
	containerLabel =
		oneLine({.kind = assets::AssetRegistry::Get().labelOf(currentContainerDefName), .owner = ownerMark(world, currentContainerId)});
}

void StorageConfigDialogModel::updateOwnedItems(const ecs::World& world, const assets::AssetRegistry& registry) {
	owned.clear();
	const auto* inventory = world.getComponent<ecs::Inventory>(currentContainerId);
	if (inventory == nullptr) {
		return;
	}
	std::map<std::tuple<std::string, std::string, std::string>, uint32_t> counts; // by defName, kind and owner
	for (const ecs::ItemStack& stack : inventory->items) {
		if (ecs::ownerOf(world, stack.uniqueItem) != ecs::kInvalidEntity) {
			const ItemName name = itemName(world, registry, stack);
			counts[{stack.defName, name.kind, name.owner}] += stack.quantity;
		}
	}
	for (const auto& [key, count] : counts) {
		const auto& [defName, kind, owner] = key;
		owned.push_back({.defName = defName, .name = {.kind = kind, .owner = owner}, .count = count});
	}
}

void StorageConfigDialogModel::updateKnownSources(ecs::World& world) {
	sourceByKey.clear();
	newlyUnobtainable.clear();

	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	// Only its owner stocks an owned container, so the colony's sources say nothing of it.
	if (config == nullptr || ecs::ownerOf(world, currentContainerId) != ecs::kInvalidEntity) {
		// Nothing here can be unknown; drop any stale toast state.
		toastedReasons.clear();
		return;
	}

	// What has a source to tell of this frame, so an item removed from config drops out of the toast set (and
	// re-toasts once if added back later while still unsourced).
	std::unordered_set<std::string> asked;

	// One memory walk for loose piles, one for cuts, one storage container listing, and one walk for owned things serve every
	// item this refresh asks about.
	std::optional<std::unordered_set<uint32_t>>	looseSources;
	std::vector<queries::KnownStorageContainer> stores;
	std::optional<std::unordered_set<uint32_t>>	ownedToHaul;
	std::optional<ecs::ColonyHarvest>			harvest;
	std::unordered_map<std::string, std::string> toolOwned; // toolOwnedText by tool type: rules share their tools
	const auto& registry = assets::AssetRegistry::Get();

	// Where any of `choices`, the items there is room for, can come from: a rule's one item, or any of a category's.
	const auto sourceOf = [&](const std::vector<uint32_t>& choices, bool isShort) -> ItemSource {
		if (choices.empty()) {
			return {.state = SourceState::NoRoom};
		}
		if (!looseSources.has_value()) {
			looseSources = ecs::collectLooseSources(world, ecs::collectKnownGone(world));
			stores = ecs::collectPullableStores(world, registry);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) {
				return isHaulSourceKnown(world, *looseSources, stores, currentContainerId, registry.getDefName(item));
			})) {
			return {.state = SourceState::Known};
		}
		if (!ownedToHaul.has_value()) {
			ownedToHaul = ecs::collectOwnedToHaul(world, registry, currentContainerId);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) { return ownedToHaul->contains(item); })) {
			return {.state = SourceState::Known};
		}
		if (!isShort) {
			return {.state = SourceState::NoneToHaul};
		}
		if (!harvest.has_value()) {
			harvest = ecs::collectColonyHarvest(world, registry);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) { return harvest->cuttable.contains(item); })) {
			return {.state = SourceState::Known};
		}
		for (const uint32_t item : choices) {
			if (const std::string& tool = harvest->missingToolFor(item); !tool.empty()) {
				return {.state = SourceState::NeedsTool, .missingTool = tool, .owned = toolOwnedOnce(world, toolOwned, tool)};
			}
		}
		for (const uint32_t item : choices) {
			if (const std::vector<ecs::EntityID> owners = ecs::ownersOfEveryKnown(world, registry, item); !owners.empty()) {
				return {.state = SourceState::Owned, .owned = ownedText(world, registry.labelOf(registry.getDefName(item)), owners)};
			}
		}
		return {.state = SourceState::Unknown};
	};
	const auto isMissing = [](const ItemSource& source) {
		return source.state == SourceState::NeedsTool || source.state == SourceState::Unknown;
	};
	const auto list = [&](const std::string& key, const ItemSource& source) {
		asked.insert(key);
		sourceByKey.insert_or_assign(key, source);
	};
	const auto warn = [&](const std::string& key, const std::string& label, const ItemSource& source, const std::string& reason) {
		if (!isMissing(source)) {
			// Nothing to warn of: erasing lets a future loss toast once.
			toastedReasons.erase(key);
			return;
		}
		if (const auto toasted = toastedReasons.find(key); toasted == toastedReasons.end() || toasted->second != reason) {
			// Newly without a source, or for another reason: flag for the view to toast, and remember it.
			newlyUnobtainable.push_back({.label = label, .missingTool = source.missingTool, .tooFewOfOne = {}, .toolOwned = source.owned});
			toastedReasons.insert_or_assign(key, reason);
		}
	};

	std::unordered_set<assets::ItemCategory> warnedByItem; // the categories of the items with no source
	std::optional<ecs::CategoryTotals>		 totals;
	const bool								 isPackaged = world.hasComponent<ecs::Packaged>(currentContainerId);
	const auto								 levelOf = [&](const std::string& defName) {
		return ecs::storageLevelOf(world, registry, currentContainerId, registry.getDefNameId(defName), &totals);
	};
	for (const auto& rule : config->rules) {
		if (rule.isWildcard()) {
			continue;
		}
		const ecs::StorageLevel level = levelOf(rule.defName);
		std::vector<uint32_t>	choices;
		if (!isPackaged && level.room() > 0) {
			choices.push_back(registry.getDefNameId(rule.defName));
		}
		const ItemSource source = sourceOf(choices, level.ownShortage() > 0);
		if (isMissing(source)) {
			warnedByItem.insert(rule.category);
		}
		list(rule.defName, source);
		// The tool type, and whether its tools are all somebody's: the same reason however they are counted.
		warn(rule.defName, registry.labelOf(rule.defName), source, source.missingTool + (source.owned.empty() ? "" : " owned"));
	}
	for (const ecs::StorageLevel& category : ecs::categoriesKept(world, registry, currentContainerId, &totals)) {
		std::vector<uint32_t> choices;
		for (const AvailableItem& item : items) {
			if (item.category == category.category && !isPackaged && levelOf(item.defName).room() > 0) {
				choices.push_back(registry.getDefNameId(item.defName));
			}
		}
		const std::string key = categoryKey(category.category);
		const ItemSource  source = sourceOf(choices, category.categoryShort() > 0);
		list(key, source);
		// What an item under it waits on would fill the category too, so the item's toast speaks for both.
		if (isMissing(source) && warnedByItem.contains(category.category)) {
			continue;
		}
		// Which of several tools is named first changes as sources are learned of, and is no news.
		warn(key, assets::itemCategoryLabel(category.category), source, source.missingTool.empty() ? "" : "a tool");
	}

	// Forget toast state for what is no longer configured here.
	std::erase_if(toastedReasons, [&](const auto& toasted) { return !asked.contains(toasted.first); });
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

	// No rule takes a ruled-out item, its category's included
	if (!config->acceptsItem(selectedItem, selectedCategory)) {
		return;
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
		display.minAmount = rule.keptMinimum();
		display.maxAmount = rule.maxAmount;
		display.isWildcard = rule.isWildcard();
		display.category = rule.category;
		// Only what updateKnownSources() computed has a line.
		const auto source = sourceByKey.find(rule.isWildcard() ? categoryKey(rule.category) : rule.defName);
		if (source != sourceByKey.end()) {
			display.source = source->second;
			display.hasSourceLine = true;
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
