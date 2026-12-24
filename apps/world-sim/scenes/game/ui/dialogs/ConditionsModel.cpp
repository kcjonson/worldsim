#include "ConditionsModel.h"

#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/TimeSystem.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <utility>

namespace world_sim {

	namespace {

		using outfits::ClothingCondition;
		using outfits::ConditionAsks;
		using outfits::ConditionId;
		using outfits::OutfitId;
		using outfits::TriggeringCondition;

		constexpr std::string_view kWork = "{work}";
		constexpr std::string_view kHours = "{hours}";

		std::string lowerCase(std::string_view text) {
			std::string lower(text);
			std::ranges::transform(lower, lower.begin(), [](unsigned char each) { return static_cast<char>(std::tolower(each)); });
			return lower;
		}

		bool says(std::string_view text, std::string_view search) {
			return lowerCase(text).find(lowerCase(search)) != std::string::npos;
		}

		std::string filledIn(std::string label, std::string_view placeholder, std::string_view with) {
			if (const std::size_t at = label.find(placeholder); at != std::string::npos) {
				label.replace(at, placeholder.size(), with);
			}
			return label;
		}

		std::string_view trimmed(std::string_view text) {
			const std::size_t first = text.find_first_not_of(' ');
			return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(' ') - first + 1);
		}

		// The hours that start in a day, but for one with less than a minute in it: the default planet's day is 24 hours and a
		// fraction of a second. A planet whose sun stands still has no clock, and reads as one of 24.
		int hoursInDayOf(const ecs::World& world) {
			const double seconds = world.getSystem<ecs::TimeSystem>().solarDaySeconds();
			return std::isfinite(seconds)
					   ? std::max(
							 2, static_cast<int>(std::ceil((seconds - ecs::kSimulationSecondsPerGameMinute) / ecs::kSimulationSecondsPerGameHour))
						 )
					   : 24;
		}

	} // namespace

	std::string ConditionsModel::clockOf(int hour) {
		return std::format("{:02}:00", hour);
	}

	bool ConditionsModel::refresh(ecs::World& world) {
		colony = ecs::colonyOutfits(world);
		std::vector<Colonist> now;
		for (auto [entity, each, member] : world.view<ecs::Colonist, ecs::ColonyMember>()) {
			now.push_back({.id = entity, .name = each.name});
		}
		const bool samePeople = now == people;
		people = std::move(now);
		if (colonist.has_value() && std::ranges::find(people, *colonist, &Colonist::id) == people.end()) {
			colonist.reset();
		}
		if (colony == nullptr) {
			return false;
		}
		hours = hoursInDayOf(world);
		if (samePeople && colonist == readFor && revision == colony->revision()) {
			return false;
		}
		readRows();
		return true;
	}

	void ConditionsModel::show(std::optional<ecs::EntityID> newColonist) {
		colonist = newColonist;
	}

	const ConditionsModel::Row* ConditionsModel::row(ConditionId id) const {
		const auto found = std::ranges::find(list, id, &Row::id);
		return found == list.end() ? nullptr : &*found;
	}

	bool ConditionsModel::differs() const {
		return std::ranges::any_of(list, [](const Row& each) { return each.difference != Difference::None; });
	}

	void ConditionsModel::readRows() {
		readFor = colonist;
		revision = colony->revision();
		list.clear();
		const auto addRow = [this](const TriggeringCondition& condition, std::span<const OutfitId> triggers, Difference difference, bool isOwn) {
			const ClothingCondition* definition = colony->definitions().find(condition.definition);
			Row						 row{
									 .id = condition.id,
									 .definition = condition.definition,
									 .statement = statementOf(condition),
									 .difference = difference,
									 .isOwn = isOwn,
									 .asks = definition != nullptr ? definition->asks : ConditionAsks::Nothing,
									 .work = condition.work,
									 .fromHour = static_cast<int>(condition.fromHour),
									 .toHour = static_cast<int>(condition.toHour),
			 };
			for (const OutfitId id : triggers) {
				row.outfitNames.push_back(colony->outfit(id)->name);
			}
			std::ranges::sort(row.outfitNames, {}, lowerCase);
			list.push_back(std::move(row));
		};
		if (!colonist.has_value()) {
			for (const TriggeringCondition& condition : colony->conditions()) {
				addRow(condition, condition.outfits, Difference::None, true);
			}
			return;
		}
		for (const outfits::ColonistCondition& each : colony->conditionsOf(*colonist)) {
			const bool isOwn = each.from == outfits::ConditionFrom::Colonist;
			addRow(
				*each.condition,
				each.outfits,
				isOwn											   ? Difference::Theirs
				: each.from == outfits::ConditionFrom::ColonyChanged ? Difference::Changed
																   : Difference::None,
				isOwn
			);
		}
	}

	std::string ConditionsModel::statementOf(const TriggeringCondition& condition) const {
		const ClothingCondition* definition = colony->definitions().find(condition.definition);
		if (definition == nullptr) {
			return condition.definition;
		}
		if (definition->asks == ConditionAsks::Work) {
			const auto row = std::ranges::find(workRows, condition.work, &assets::WorkRow::id);
			return filledIn(definition->label, kWork, row != workRows.end() ? row->doing : condition.work);
		}
		if (definition->asks == ConditionAsks::Hours) {
			return filledIn(
				definition->label,
				kHours,
				clockOf(static_cast<int>(condition.fromHour)) + " and " + clockOf(static_cast<int>(condition.toHour))
			);
		}
		return definition->label;
	}

	void ConditionsModel::move(ConditionId id, std::size_t to) {
		if (colonist.has_value()) {
			colony->moveCondition(*colonist, id, to);
		} else {
			colony->moveCondition(id, to);
		}
	}

	void ConditionsModel::remove(ConditionId id) {
		if (colonist.has_value()) {
			colony->sameAsColony(*colonist, id);
		} else {
			colony->removeCondition(id);
		}
	}

	void ConditionsModel::setWork(ConditionId id, const std::string& work) {
		if (colonist.has_value()) {
			colony->setWork(*colonist, id, work);
		} else {
			colony->setWork(id, work);
		}
	}

	ConditionsModel::Hours ConditionsModel::keptApart(Hours wanted, Hours before) const {
		if (wanted.from != wanted.to) {
			return wanted;
		}
		const bool fromIsNew = wanted.from != before.from;
		const bool wentUp = fromIsNew ? wanted.from > before.from : wanted.to > before.to;
		int&	   givesWay = fromIsNew ? wanted.to : wanted.from;
		givesWay = (givesWay + (wentUp ? 1 : hours - 1)) % hours;
		return wanted;
	}

	void ConditionsModel::setHours(ConditionId id, int from, int to) {
		const Row* now = row(id);
		if (now == nullptr) {
			return;
		}
		const Hours apart = keptApart({.from = from, .to = to}, {.from = now->fromHour, .to = now->toHour});
		if (colonist.has_value()) {
			colony->setHours(*colonist, id, apart.from, apart.to);
		} else {
			colony->setHours(id, apart.from, apart.to);
		}
	}

	std::optional<ConditionId> ConditionsModel::add(const Offer& offer) {
		TriggeringCondition condition{.definition = offer.definition, .work = offer.work};
		if (const ClothingCondition* definition = colony->definitions().find(offer.definition);
			definition != nullptr && definition->asks == ConditionAsks::Hours) {
			const Hours start = keptApart({.from = kNewFromHour % hours, .to = kNewToHour % hours}, {});
			condition.fromHour = start.from;
			condition.toHour = start.to;
		}
		return colonist.has_value() ? colony->addCondition(*colonist, std::move(condition))
									: std::optional(colony->addCondition(std::move(condition)));
	}

	std::vector<ConditionsModel::OutfitChoice> ConditionsModel::outfitsFor(ConditionId id) const {
		std::vector<OutfitId> triggered;
		if (colonist.has_value()) {
			for (const outfits::ColonistCondition& each : colony->conditionsOf(*colonist)) {
				if (each.condition->id == id) {
					triggered.assign(each.outfits.begin(), each.outfits.end());
				}
			}
		} else if (const auto found = std::ranges::find(colony->conditions(), id, &TriggeringCondition::id); found != colony->conditions().end()) {
			triggered = found->outfits;
		}
		std::vector<OutfitChoice> choices;
		for (const outfits::Outfit& each : colony->outfits()) {
			choices.push_back({.id = each.id, .name = each.name, .ticked = std::ranges::find(triggered, each.id) != triggered.end()});
		}
		std::ranges::stable_sort(choices, {}, [](const OutfitChoice& choice) { return lowerCase(choice.name); });
		return choices;
	}

	void ConditionsModel::tick(ConditionId id, OutfitId outfit, bool ticked) {
		std::vector<OutfitId> triggers;
		for (const OutfitChoice& choice : outfitsFor(id)) {
			if (choice.id == outfit ? ticked : choice.ticked) {
				triggers.push_back(choice.id);
			}
		}
		if (colonist.has_value()) {
			colony->setOutfits(*colonist, id, std::move(triggers));
		} else {
			colony->setOutfits(id, std::move(triggers));
		}
	}

	bool ConditionsModel::canName(std::string_view name) const {
		const std::string wanted = lowerCase(trimmed(name));
		return !wanted.empty() &&
			   std::ranges::none_of(colony->outfits(), [&](const outfits::Outfit& each) { return lowerCase(each.name) == wanted; });
	}

	void ConditionsModel::addNewOutfit(ConditionId id, const std::string& name) {
		if (canName(name)) {
			tick(id, colony->createOutfit(std::string(trimmed(name))), true);
		}
	}

	void ConditionsModel::copyTo(const std::vector<ecs::EntityID>& others) {
		if (!colonist.has_value()) {
			return; // gone since the player ticked the others
		}
		for (const ecs::EntityID other : others) {
			colony->copyClothing(*colonist, other);
		}
	}

	void ConditionsModel::sameAsEveryone() {
		if (colonist.has_value()) {
			colony->sameAsColony(*colonist);
		}
	}

	bool ConditionsModel::isListed(const ClothingCondition& definition, const std::string& work) const {
		if (definition.asks == ConditionAsks::Hours) {
			return false; // there may be several, each with its own
		}
		const auto isIt = [&](const TriggeringCondition& condition) { return condition.definition == definition.id && condition.work == work; };
		if (!colonist.has_value()) {
			return std::ranges::any_of(colony->conditions(), isIt);
		}
		const std::vector<outfits::ColonistCondition> theirs = colony->conditionsOf(*colonist);
		return std::ranges::any_of(theirs, [&](const outfits::ColonistCondition& each) { return isIt(*each.condition); });
	}

	void ConditionsModel::addWorkOffers(
		std::vector<Offer>& all, const ClothingCondition& definition, int depth, std::string_view search, bool unfolded
	) const {
		std::size_t position = 0;
		while (position < workRows.size()) {
			const assets::WorkRow& row = workRows[position];
			const auto			   branch = workRows.subspan(position, row.branchEnd - position);
			const bool			   found = std::ranges::any_of(branch, [&](const assets::WorkRow& each) {
				  return says(filledIn(definition.label, kWork, each.doing), search) || says(each.label, search);
			  });
			const std::string	   key = definition.id + "/" + row.id;
			const bool			   canFold = branch.size() > 1;
			const bool			   folded = canFold && !unfolded && isFolded(key, true);
			if (found) {
				all.push_back({
					.key = key,
					.text = filledIn(definition.label, kWork, row.doing),
					.depth = depth + static_cast<int>(row.depth),
					.canFold = canFold && !unfolded,
					.folded = folded,
					.canPick = true,
					.isListed = isListed(definition, row.id),
					.definition = definition.id,
					.work = row.id,
				});
			}
			position = folded || !found ? row.branchEnd : position + 1;
		}
	}

	std::vector<ConditionsModel::Offer> ConditionsModel::offers(std::string_view typed) const {
		const std::string_view				  search = trimmed(typed);
		const std::vector<ClothingCondition>& definitions = colony->definitions().all;
		std::vector<std::string>			  groups;
		for (const ClothingCondition& definition : definitions) {
			if (std::ranges::find(groups, definition.group) == groups.end()) {
				groups.push_back(definition.group);
			}
		}
		std::vector<Offer> all;
		for (const std::string& group : groups) {
			// A group that is one condition of the same name is a line, not a heading with itself under it.
			const auto isGroups = [&](const ClothingCondition& definition) { return definition.group == group; };
			const auto only = std::ranges::find_if(definitions, isGroups);
			const bool isOne = std::ranges::count_if(definitions, isGroups) == 1 && only->label == group;
			const std::string  key = "group/" + group;
			const bool		   folded = search.empty() && isFolded(key, false);
			const std::string_view inThis = says(group, search) ? std::string_view{} : search;
			std::vector<Offer> inGroup;
			for (const ClothingCondition& definition : definitions) {
				if (!isGroups(definition) || folded) {
					continue;
				}
				if (definition.asks == ConditionAsks::Work) {
					addWorkOffers(inGroup, definition, 1, inThis, !search.empty());
				} else if (const std::string text = filledIn(definition.label, kHours, "two hours"); says(text, inThis)) {
					inGroup.push_back({
						.key = definition.id,
						.text = text,
						.depth = isOne ? 0 : 1,
						.canPick = true,
						.isListed = isListed(definition, ""),
						.definition = definition.id,
					});
				}
			}
			if (!isOne && (folded || !inGroup.empty())) {
				all.push_back({.key = key, .text = group, .canFold = search.empty(), .folded = folded});
			}
			all.insert(all.end(), inGroup.begin(), inGroup.end());
		}
		return all;
	}

	std::vector<ConditionsModel::Offer> ConditionsModel::workOffers(ConditionId id, std::string_view typed) const {
		const std::string_view search = trimmed(typed);
		std::vector<Offer>	   all;
		const Row*			   condition = row(id);
		if (const ClothingCondition* definition = condition != nullptr ? colony->definitions().find(condition->definition) : nullptr) {
			addWorkOffers(all, *definition, 0, search, !search.empty());
		}
		return all;
	}

	void ConditionsModel::toggleFold(const std::string& key) {
		if (toggled.erase(key) == 0) {
			toggled.insert(key);
		}
	}

} // namespace world_sim
