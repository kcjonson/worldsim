#include "StorageConfigDialogModel.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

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
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace world_sim {

namespace {

	/// What a category's need and toast are kept under, beside those of items, which go by defName.
	std::string categoryKey(assets::ItemCategory category) {
		return std::string("*") + assets::itemCategoryName(category);
	}

	/// `counted` of `all`.
	Taken takenOf(std::size_t counted, std::size_t all) {
		return counted == 0 ? Taken::None : counted < all ? Taken::Some : Taken::All;
	}

} // namespace

std::string problemText(const ItemSource& source) {
	switch (source.state) {
		case SourceState::NothingWrong:
			return {};
		case SourceState::NeedsTool:
			if (source.owned.empty()) {
				const bool startsWithVowel = std::string_view("AEIOUaeiou").find(source.missingTool.front()) != std::string_view::npos;
				return (startsWithVowel ? "Needs an " : "Needs a ") + source.missingTool;
			}
			[[fallthrough]];
		case SourceState::Owned: {
			std::string text = source.owned;
			if (!text.empty()) {
				text.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(text.front())));
			}
			return text;
		}
		case SourceState::NoRoom:
			return "No room for more";
		case SourceState::Unknown:
			break;
	}
	return "No known source";
}

void StorageConfigDialogModel::setContainer(ecs::EntityID containerId, const std::string& containerDefName) {
	clear();
	currentContainerId = containerId;
	currentContainerDefName = containerDefName;
	containerLabel = assets::AssetRegistry::Get().labelOf(containerDefName);
}

void StorageConfigDialogModel::clear() {
	currentContainerId = ecs::kInvalidEntity;
	currentContainerDefName.clear();
	containerLabel.clear();
	owned = false;
	listed.clear();
	shownRows.clear();
	needs.clear();
	toastedReasons.clear();
	newlyUnobtainable.clear();
}

bool StorageConfigDialogModel::refresh(ecs::World& world, const assets::AssetRegistry& registry, double nowMs) {
	if (currentContainerId == ecs::kInvalidEntity) {
		return false;
	}
	if (listed.empty() || registry.generation() != listedGeneration) {
		listItems(registry);
	}
	owned = ecs::ownerOf(world, currentContainerId) != ecs::kInvalidEntity;
	std::string name = oneLine({.kind = registry.labelOf(currentContainerDefName), .owner = ownerMark(world, currentContainerId)});
	updateNeeds(world, registry);
	const bool isAnyShort = std::ranges::any_of(needs, [](const auto& need) { return need.second.isShort; });
	arrivals.refresh(world, currentContainerId, isAnyShort, nowMs);
	std::vector<ConfigurationRow> now = readRows(world, registry);
	if (now == shownRows && name == containerLabel) {
		return false;
	}
	shownRows = std::move(now);
	containerLabel = std::move(name);
	return true;
}

Taken StorageConfigDialogModel::takenOfAll() const {
	std::size_t all = 0;
	std::size_t whole = 0;
	bool		isAny = false;
	for (const ConfigurationRow& row : shownRows) {
		if (row.key.isCategory()) {
			++all;
			whole += row.taken == Taken::All ? 1U : 0U;
			isAny = isAny || row.taken != Taken::None;
		}
	}
	return isAny && whole == 0 ? Taken::Some : takenOf(whole, all);
}

void StorageConfigDialogModel::take(ecs::World& world, const ConfigurationKey& key, bool takes) {
	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}
	if (key.isCategory()) {
		takes ? config->takeCategory(key.category) : config->refuseCategory(key.category);
	} else {
		takes ? config->takeItem(key.defName, key.category) : config->refuseItem(key.defName, key.category);
		// With all of its items ticked, or none, a category is as its own tick would have it.
		const auto under = std::ranges::find(listed, key.category, &ListedCategory::category);
		if (under != listed.end() && std::ranges::all_of(under->items, [&](const ListedItem& item) {
				return config->acceptsItem(item.defName, key.category) == takes;
			})) {
			takes ? config->takeCategory(key.category) : config->refuseCategory(key.category);
		}
	}
	ecs::storageChanged(world);
}

void StorageConfigDialogModel::takeEverything(ecs::World& world, bool takes) {
	for (const ListedCategory& category : listed) {
		take(world, {.category = category.category}, takes);
	}
}

void StorageConfigDialogModel::setPriority(ecs::World& world, const ConfigurationKey& key, ecs::StoragePriority priority) {
	change(world, key, [priority](ecs::StorageRule& rule) { rule.priority = priority; });
}

void StorageConfigDialogModel::setMinimum(ecs::World& world, const ConfigurationKey& key, uint32_t minimum) {
	change(world, key, [minimum](ecs::StorageRule& rule) { rule.minAmount = minimum; });
}

void StorageConfigDialogModel::setMaximum(ecs::World& world, const ConfigurationKey& key, uint32_t maximum) {
	change(world, key, [maximum](ecs::StorageRule& rule) { rule.maxAmount = maximum; });
}

void StorageConfigDialogModel::change(
	ecs::World& world, const ConfigurationKey& key, const std::function<void(ecs::StorageRule&)>& edit
) {
	auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	if (config == nullptr) {
		return;
	}
	ecs::StorageRule rule = config->categoryValues(key.category);
	if (!key.isCategory()) {
		const ecs::StorageRule* governing = config->governingRule(key.defName, key.category);
		if (governing == nullptr) {
			return;
		}
		rule = governing->isWildcard() ? ecs::StorageRule{.defName = key.defName, .category = key.category, .priority = governing->priority}
									   : *governing;
	}
	edit(rule);
	config->setRule(std::move(rule));
	ecs::storageChanged(world);
}

void StorageConfigDialogModel::listItems(const assets::AssetRegistry& registry) {
	listed.clear();
	listedGeneration = registry.generation();
	const auto* containerDef = registry.getDefinition(currentContainerDefName);
	if (containerDef == nullptr || !containerDef->capabilities.storage.has_value()) {
		return;
	}
	for (const assets::ItemCategory category : containerDef->capabilities.storage->categories()) {
		listed.push_back({.category = category});
	}
	for (const std::string& defName : registry.getDefinitionNames()) {
		const auto* definition = registry.getDefinition(defName);
		if (definition == nullptr || !definition->capabilities.carryable.has_value()) {
			continue;
		}
		if (const auto under = std::ranges::find(listed, definition->category, &ListedCategory::category); under != listed.end()) {
			under->items.push_back({.defName = defName, .label = registry.labelOf(defName)});
		}
	}
	for (ListedCategory& category : listed) {
		std::ranges::sort(category.items, {}, &ListedItem::label);
	}
}

std::vector<ConfigurationRow>
StorageConfigDialogModel::readRows(const ecs::World& world, const assets::AssetRegistry& registry) const {
	std::vector<ConfigurationRow> rows;
	const auto*					  config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	const auto*					  inventory = world.getComponent<ecs::Inventory>(currentContainerId);
	if (config == nullptr || inventory == nullptr) {
		return rows;
	}
	const auto fill = [&](ConfigurationRow& row, const std::string& needKey, const ecs::StorageRule& values) {
		row.priority = values.priority;
		row.minimum = values.keptMinimum();
		row.maximum = values.maxAmount;
		if (const auto need = needs.find(needKey); need != needs.end()) {
			row.isShort = need->second.isShort;
			row.source = need->second.source;
		}
	};
	for (const ListedCategory& category : listed) {
		const std::size_t		at = rows.size();
		const ecs::StorageRule	categoryValues = config->categoryValues(category.category);
		ConfigurationRow		whole{.key = {.category = category.category}, .label = assets::itemCategoryLabel(category.category)};
		fill(whole, categoryKey(category.category), categoryValues);
		whole.onTheWay = arrivals.ofCategory(registry, category.category);
		rows.push_back(std::move(whole));
		std::size_t taken = 0;
		for (const ListedItem& item : category.items) {
			ConfigurationRow row{.key = {.category = category.category, .defName = item.defName}, .label = item.label};
			row.current = inventory->getQuantity(item.defName);
			row.onTheWay = arrivals.ofItem(registry, item.defName);
			if (const ecs::StorageRule* rule = config->governingRule(item.defName, category.category); rule != nullptr) {
				++taken;
				row.taken = Taken::All;
				fill(
					row, item.defName,
					rule->isWildcard() ? ecs::StorageRule{.defName = item.defName, .category = category.category, .priority = rule->priority} : *rule
				);
			}
			rows[at].current += row.current;
			rows.push_back(std::move(row));
		}
		// A category with nothing in the game under it yet has a tick of its own.
		rows[at].taken = !category.items.empty() ? takenOf(taken, category.items.size())
						 : config->categoryRule(category.category) != nullptr ? Taken::All
																			  : Taken::None;
	}
	return rows;
}

void StorageConfigDialogModel::updateNeeds(ecs::World& world, const assets::AssetRegistry& registry) {
	needs.clear();
	newlyUnobtainable.clear();

	const auto* config = world.getComponent<ecs::StorageConfiguration>(currentContainerId);
	// Only its owner stocks an owned container, so the colony's sources say nothing of it.
	if (config == nullptr || owned) {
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

	// Where any of `choices`, the items there is room for, can come from, for a minimum that is short: a rule's one item, or
	// any of a category's.
	const auto sourceOf = [&](const std::vector<uint32_t>& choices, bool isFull) -> ItemSource {
		if (choices.empty()) {
			return {.state = isFull ? SourceState::NoRoom : SourceState::NothingWrong};
		}
		if (!looseSources.has_value()) {
			looseSources = ecs::collectLooseSources(world, ecs::collectKnownGone(world));
			stores = ecs::collectPullableStores(world, registry);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) {
				return isHaulSourceKnown(world, *looseSources, stores, currentContainerId, registry.getDefName(item));
			})) {
			return {.state = SourceState::NothingWrong};
		}
		if (!ownedToHaul.has_value()) {
			ownedToHaul = ecs::collectOwnedToHaul(world, registry, currentContainerId);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) { return ownedToHaul->contains(item); })) {
			return {.state = SourceState::NothingWrong};
		}
		if (!harvest.has_value()) {
			harvest = ecs::collectColonyHarvest(world, registry);
		}
		if (std::ranges::any_of(choices, [&](uint32_t item) { return harvest->cuttable.contains(item); })) {
			return {.state = SourceState::NothingWrong};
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
	const auto list = [&](const std::string& key, bool isShort, const ItemSource& source) {
		asked.insert(key);
		needs.insert_or_assign(key, Need{.isShort = isShort, .source = source});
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
		const bool		 isShort = level.ownShortage() > 0;
		const ItemSource source = isShort ? sourceOf(choices, !isPackaged && level.addable == 0) : ItemSource{};
		if (isMissing(source)) {
			warnedByItem.insert(rule.category);
		}
		list(rule.defName, isShort, source);
		// The tool type, and whether its tools are all somebody's: the same reason however they are counted.
		warn(rule.defName, registry.labelOf(rule.defName), source, source.missingTool + (source.owned.empty() ? "" : " owned"));
	}
	for (const ecs::StorageLevel& category : ecs::categoriesKept(world, registry, currentContainerId, &totals)) {
		const bool			  isShort = category.categoryShort() > 0;
		std::vector<uint32_t> choices;
		bool				  isFull = false; // there is an item that only wants a slot, as no maximum keeps it out
		const auto			  under = std::ranges::find(listed, category.category, &ListedCategory::category);
		if (isShort && under != listed.end() && !isPackaged) {
			for (const ListedItem& item : under->items) {
				const ecs::StorageLevel level = levelOf(item.defName);
				if (level.room() > 0) {
					choices.push_back(registry.getDefNameId(item.defName));
				}
				isFull = isFull || (level.shortage() > 0 && level.addable == 0);
			}
		}
		const std::string key = categoryKey(category.category);
		const ItemSource  source = isShort ? sourceOf(choices, isFull) : ItemSource{};
		list(key, isShort, source);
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

} // namespace world_sim
