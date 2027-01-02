// The load's ids and references: registering every entry's full id, resolving each reference to a handle, and the
// rules that need the whole library (chain cycles, claim counts, group coverage, chains nothing starts).

#include "assets/EntryLoading.h"

#include <algorithm>
#include <bit>
#include <map>
#include <set>
#include <tuple>
#include <type_traits>
#include <utility>

namespace assets {

	const ChangeClothesRow* changeClothesOf(const EntryLibrary& library, const CreatureEntry& creature) {
		for (const EntryHandle<BehaviorEntry> behavior : creature.behaviors) {
			if (const std::optional<ChangeClothesRow>& change = library.behaviors[behavior.index].changeClothes) {
				return &*change;
			}
		}
		return nullptr;
	}

	std::optional<StepFill> fillAfter(const EntryLibrary& library, const ChainEntry& chain, std::size_t step) {
		for (std::size_t later = step + 1; later < chain.steps.size(); ++later) {
			const auto* doStep = std::get_if<DoStep>(&chain.steps[later].step);
			if (doStep == nullptr || !doStep->action.handle.valid()) {
				continue;
			}
			for (const EffectRow& row : library.actions[doStep->action.handle.index].effects) {
				const auto* consume = std::get_if<ConsumeEffect>(&row);
				if (consume != nullptr && consume->upTo.has_value() && consume->need.has_value()) {
					return StepFill{.need = *consume->need, .upTo = *consume->upTo};
				}
			}
		}
		return std::nullopt;
	}

	namespace {
		/// The chains are walked this deep at most; the loader refuses a chain that runs itself, and the sim nests no deeper.
		constexpr std::size_t kMealDepth = 4;

		std::optional<StepFill> mealFillWithin(const EntryLibrary& library, EntryHandle<ChainEntry> chain, std::size_t depth) {
			if (!chain.valid() || depth >= kMealDepth) {
				return std::nullopt;
			}
			for (const ChainStep& step : library.chains[chain.index].steps) {
				if (const auto* doStep = std::get_if<DoStep>(&step.step); doStep != nullptr && doStep->action.handle.valid()) {
					for (const EffectRow& row : library.actions[doStep->action.handle.index].effects) {
						const auto* consume = std::get_if<ConsumeEffect>(&row);
						if (consume != nullptr && consume->upTo.has_value() && consume->need.has_value()) {
							return StepFill{.need = *consume->need, .upTo = *consume->upTo};
						}
					}
				} else if (std::optional<StepFill> nested = mealFillWithin(library, nestedChain(step), depth + 1)) {
					return nested;
				}
			}
			return std::nullopt;
		}

		bool takesMealWithin(const EntryLibrary& library, EntryHandle<ChainEntry> chain, std::size_t depth) {
			return chain.valid() && depth < kMealDepth && std::ranges::any_of(library.chains[chain.index].steps, [&](const ChainStep& step) {
					   const auto* doStep = std::get_if<DoStep>(&step.step);
					   return doStep != nullptr ? doStep->amount == StepAmount::Meal : takesMealWithin(library, nestedChain(step), depth + 1);
				   });
		}

		/// `action`, or each member of the group it is.
		std::vector<const ActionEntry*> performedBy(const EntryLibrary& library, const ActionEntry& action) {
			if (!action.group) {
				return {&action};
			}
			std::vector<const ActionEntry*> performed;
			for (const EntryReference<ActionEntry>& member : action.members) {
				if (member.handle.valid()) {
					performed.push_back(&library.actions[member.handle.index]);
				}
			}
			return performed;
		}

		bool takes(const ActionEntry& action) {
			return std::ranges::any_of(action.effects, [](const EffectRow& row) { return std::holds_alternative<TakeEffect>(row); });
		}

		/// What an action must act on to take what `from` draws; none for a row that draws nothing one acts on.
		std::optional<ActionTarget> targetDrawnBy(const FromRow& from) {
			switch (from.source) {
				case CandidateSource::Yields:
					return ActionTarget{.kind = ActionTarget::Kind::Capability, .capability = CapabilityType::Harvestable};
				case CandidateSource::Pile:
					return ActionTarget{.kind = ActionTarget::Kind::LooseItem};
				case CandidateSource::StorageContainer:
					return ActionTarget{.kind = ActionTarget::Kind::Capability, .capability = CapabilityType::Storage};
				case CandidateSource::Capability:
					return ActionTarget{.kind = ActionTarget::Kind::Capability, .capability = from.capability};
				default:
					return std::nullopt;
			}
		}

		/// The first action a chain does, in its own steps or in a chain it runs, which decides what the work is, and where the
		/// walk before it went, in whichever of those chains it is: a group is no one action, and getting the tool or the seed
		/// for the work is no part of it. With no action, where the chain's own walks end. It walks the runs, so no chain may run itself.
		struct FirstAction {
			const ActionEntry*		  action = nullptr;
			std::optional<StepTarget> at;
		};
		FirstAction firstActionOf(const EntryLibrary& library, uint32_t chain, std::optional<StepTarget> startsAt = {}) {
			FirstAction first{.at = startsAt};
			for (const ChainStep& step : library.chains[chain].steps) {
				if (const auto* go = std::get_if<GoStep>(&step.step)) {
					first.at = go->to;
				} else if (const auto* doStep = std::get_if<DoStep>(&step.step); doStep != nullptr && doStep->action.handle.valid()) {
					const ActionEntry& action = library.actions[doStep->action.handle.index];
					if (!action.group) {
						return {.action = &action, .at = doStep->on ? doStep->on : first.at};
					}
				} else if (const auto* have = std::get_if<HaveStep>(&step.step); have == nullptr || !have->isForTheWork()) {
					if (const EntryHandle<ChainEntry> nested = nestedChain(step); nested.valid()) {
						const FirstAction found = firstActionOf(library, nested.index, first.at);
						if (found.action != nullptr) {
							return found;
						}
						// A fetch is skipped when its `have` is met.
						if (have == nullptr) {
							first.at = found.at;
						}
					}
				}
			}
			return first;
		}

		bool cuts(const FirstAction& first) {
			return first.action != nullptr && first.action->on.has_value() && first.action->on->kind == ActionTarget::Kind::Capability &&
				   first.action->on->capability == CapabilityType::Harvestable && takes(*first.action);
		}

		/// The chains a creature's needs, idle rows, and low moods start.
		std::vector<EntryHandle<ChainEntry>> chainsRunBy(const EntryLibrary& library, const CreatureEntry& creature) {
			std::vector<EntryHandle<ChainEntry>> runs;
			for (const CreatureNeed& need : creature.needs) {
				for (const SatisfiedBy& row : need.satisfiedBy) {
					if (row.chain) {
						runs.push_back(row.chain->handle);
					}
				}
			}
			for (const EntryHandle<BehaviorEntry> included : creature.behaviors) {
				const BehaviorEntry& behavior = library.behaviors[included.index];
				for (const IdleRow& idle : behavior.idle) {
					runs.push_back(idle.chain.handle);
				}
				if (behavior.lowMood) {
					runs.push_back(behavior.lowMood->effect.handle);
				}
			}
			return runs;
		}

		/// The creature's own need an effect row runs an open-ended action toward.
		std::optional<NeedId> needRunToward(const EffectRow& row) {
			if (const auto* restore = std::get_if<RestoreEffect>(&row); restore != nullptr && restore->upTo && !restore->onTarget) {
				return restore->need;
			}
			const auto* consume = std::get_if<ConsumeEffect>(&row);
			return consume != nullptr && consume->upTo ? consume->need : std::nullopt;
		}

		/// The goal an effect row's work on a strip is for; none for any other row.
		std::optional<WorkGoal> stripGoalOf(const EffectRow& row) {
			return std::holds_alternative<TillEffect>(row)	 ? std::optional(WorkGoal::Till)
				   : std::holds_alternative<SowEffect>(row)	 ? std::optional(WorkGoal::Sow)
				   : std::holds_alternative<ReapEffect>(row) ? std::optional(WorkGoal::Reap)
															 : std::nullopt;
		}

		/// The first action of a chain, or of one it runs, that works a strip for a goal other than `goal`; null for none. It
		/// walks the runs, so no chain may run itself.
		const ActionEntry* stripActionNotFor(const EntryLibrary& library, EntryHandle<ChainEntry> chain, WorkGoal goal) {
			if (!chain.valid()) {
				return nullptr;
			}
			for (const ChainStep& step : library.chains[chain.index].steps) {
				if (const auto* doStep = std::get_if<DoStep>(&step.step); doStep != nullptr && doStep->action.handle.valid()) {
					for (const ActionEntry* action : performedBy(library, library.actions[doStep->action.handle.index])) {
						if (std::ranges::any_of(action->effects, [goal](const EffectRow& row) {
								return stripGoalOf(row).value_or(goal) != goal;
							})) {
							return action;
						}
					}
				} else if (const ActionEntry* const nested = stripActionNotFor(library, nestedChain(step), goal); nested != nullptr) {
					return nested;
				}
			}
			return nullptr;
		}

		/// Whether `work` takes a strip of its field as its source.
		bool worksStrip(const EntryLibrary& library, const WorkEntry& work) {
			return isWorkedInStrips(work.goal) && work.source && work.source->handle.valid() &&
				   std::ranges::all_of(library.queries[work.source->handle.index].from, [](const FromRow& from) {
					   return from.source == CandidateSource::GoalStrips;
				   });
		}

		/// Every chain something other than a chain starts, and what does.
		template <typename Visit> void forEachStarted(const EntryLibrary& library, Visit visit) {
			const auto rows = [&](const std::vector<SatisfiedBy>& satisfiedBy) {
				for (const SatisfiedBy& row : satisfiedBy) {
					if (row.chain) {
						visit(*row.chain, "a need");
					}
				}
			};
			for (const NeedEntry& need : library.needs) {
				rows(need.satisfiedBy);
			}
			for (const BehaviorEntry& behavior : library.behaviors) {
				for (const IdleRow& idle : behavior.idle) {
					visit(idle.chain, "an idle row");
				}
				if (behavior.lowMood) {
					visit(behavior.lowMood->effect, "a low mood");
				}
				if (const std::optional<ChangeClothesRow>& change = behavior.changeClothes) {
					for (const EntryReference<ChainEntry>* chain : {&change->putOn, &change->takeOff, &change->putAway, &change->takeBack}) {
						visit(*chain, "a change of clothes");
					}
				}
			}
			for (const WorkEntry& work : library.work) {
				visit(work.chain, "a work entry");
				if (work.chainWithoutHauling) {
					visit(*work.chainWithoutHauling, "a work entry");
				}
			}
			for (const OrderEntry& order : library.orders) {
				visit(order.chain, "an order");
			}
			for (const CreatureEntry& creature : library.creatures) {
				for (const CreatureNeed& need : creature.needs) {
					rows(need.satisfiedBy);
				}
			}
		}
	} // namespace

	std::optional<StepFill> mealFill(const EntryLibrary& library, EntryHandle<ChainEntry> chain) {
		return mealFillWithin(library, chain, 0);
	}

	bool takesMeal(const EntryLibrary& library, EntryHandle<ChainEntry> chain) {
		return takesMealWithin(library, chain, 0);
	}

} // namespace assets

namespace assets::entry_loading {

	// --- Ids -------------------------------------------------------------------------------------------------

	template <typename Entry>
	void
	Loader::registerEach(std::vector<Entry>& entries, EntryLibrary::IdIndex& index, std::string_view element, std::string_view typeName) {
		for (uint32_t position = 0; position < entries.size(); ++position) {
			const Entry& entry = entries[position];
			const auto [found, added] = index.try_emplace(entry.id, position);
			if (!added) {
				fail(
					entry.file + ": " + entryLabel(element, entry.id) + " " + std::string(typeName) + " " + inQuotes(entry.id) +
					" is defined twice, first in " + entries[found->second].file
				);
			}
		}
		for (const Entry& entry : entries) {
			if (folderOf(entry.id).empty()) {
				continue;
			}
			const auto topLevel = index.find(shortOf(entry.id));
			if (topLevel != index.end()) {
				warn(
					entry.file + ": " + entryLabel(element, entry.id) + " " + std::string(typeName) + " " + inQuotes(entry.id) +
					" hides the top-level " + std::string(typeName) + " " + inQuotes(shortOf(entry.id)) + " (" +
					entries[topLevel->second].file + ") inside " + std::string(folderOf(entry.id)) + "/"
				);
			}
		}
	}

	void Loader::layOutWorkRows() {
		EntryLibrary& library = result.library;
		const auto	  labelOf = [](const WrittenRow& row) { return row.file + ": " + entryLabel("row", row.id); };
		// An id given twice is registerIds' error, and leaves which row a parent names open.
		bool								  sound = true;
		std::map<std::string, std::size_t>	  positions;
		std::vector<std::size_t>			  topLevel;
		std::vector<std::vector<std::size_t>> under(writtenRows.size());
		for (std::size_t position = 0; position < writtenRows.size(); ++position) {
			sound = positions.try_emplace(writtenRows[position].id, position).second && sound;
		}
		for (const bool nested : {true, false}) {
			for (std::size_t position = 0; position < writtenRows.size(); ++position) {
				const WrittenRow& row = writtenRows[position];
				if (row.nested != nested) {
					continue;
				}
				if (row.parent.empty()) {
					topLevel.push_back(position);
				} else if (const auto parent = positions.find(row.parent); parent != positions.end()) {
					under[parent->second].push_back(position);
				} else {
					fail(labelOf(row) + " parent " + inQuotes(row.parent) + " names no row");
					sound = false;
				}
			}
		}
		const auto place = [&](auto& self, std::size_t position, EntryHandle<WorkRow> parent, uint32_t depth) -> void {
			const WrittenRow&		   written = writtenRows[position];
			const EntryHandle<WorkRow> row{static_cast<uint32_t>(library.workRows.size())};
			library.workRows.push_back(
				WorkRow{.id = written.id, .file = written.file, .label = written.label, .doing = written.doing, .parent = parent, .depth = depth}
			);
			for (const WrittenMatch& match : written.matches) {
				rowMatches.emplace_back(row, match);
			}
			for (const std::size_t child : under[position]) {
				self(self, child, row, depth + 1);
			}
			library.workRows[row.index].branchEnd = static_cast<uint32_t>(library.workRows.size());
		};
		if (sound) {
			for (const std::size_t position : topLevel) {
				place(place, position, {}, 0);
			}
			if (library.workRows.size() == writtenRows.size()) {
				return;
			}
			// A row no top-level row leads to is under itself, or under a row that is.
			std::vector<bool> placed(writtenRows.size(), false);
			for (const WorkRow& row : library.workRows) {
				placed[positions.at(row.id)] = true;
			}
			std::size_t at = static_cast<std::size_t>(std::ranges::find(placed, false) - placed.begin());
			std::set<std::size_t> seen;
			while (seen.insert(at).second) {
				at = positions.at(writtenRows[at].parent);
			}
			const std::size_t start = at;
			std::string		  loop = inQuotes(writtenRows[start].id);
			do {
				at = positions.at(writtenRows[at].parent);
				loop += " -> " + inQuotes(writtenRows[at].id);
			} while (at != start);
			fail(labelOf(writtenRows[start]) + " is under itself: " + loop);
		}
		// The load has failed; every row still stands, so nothing naming one is reported as well.
		library.workRows.clear();
		rowMatches.clear();
		under.assign(writtenRows.size(), {});
		for (std::size_t position = 0; position < writtenRows.size(); ++position) {
			place(place, position, {}, 0);
		}
	}

	void Loader::registerIds() {
		EntryLibrary& library = result.library;
		registerEach(library.behaviors, library.behaviorIds, "behavior", "behavior");
		registerEach(library.chains, library.chainIds, "chain", "chain");
		registerEach(library.queries, library.queryIds, "query", "query");
		for (uint32_t position = 0; position < library.actions.size(); ++position) {
			const ActionEntry& entry = library.actions[position];
			const char*		   element = entry.group ? "actionGroup" : "action";
			const auto [found, added] = library.actionIds.try_emplace(entry.id, position);
			if (!added) {
				fail(
					entry.file + ": " + entryLabel(element, entry.id) + " action " + inQuotes(entry.id) + " is defined twice, first in " +
					library.actions[found->second].file
				);
			}
		}
		for (const ActionEntry& entry : library.actions) {
			if (folderOf(entry.id).empty()) {
				continue;
			}
			const auto topLevel = library.actionIds.find(shortOf(entry.id));
			if (topLevel != library.actionIds.end()) {
				warn(
					entry.file + ": " + entryLabel(entry.group ? "actionGroup" : "action", entry.id) + " action " + inQuotes(entry.id) +
					" hides the top-level action " + inQuotes(shortOf(entry.id)) + " (" + library.actions[topLevel->second].file +
					") inside " + std::string(folderOf(entry.id)) + "/"
				);
			}
		}
		registerEach(library.workRows, library.workRowIds, "row", "row");
		registerEach(library.work, library.workIds, "work", "work entry");
		registerEach(library.orders, library.orderIds, "order", "order");
		registerEach(library.marks, library.markIds, "mark", "mark");
	}

	// --- References ------------------------------------------------------------------------------------------

	template <typename Entry>
	bool Loader::resolveReference(
		EntryReference<Entry>&		 reference,
		const EntryLibrary::IdIndex& index,
		std::string_view			 inFolder,
		const std::string&			 where,
		const char*					 attribute,
		std::string_view			 typeName
	) {
		if (reference.written.empty()) {
			return false;
		}
		auto found = index.end();
		if (reference.written.find('/') != std::string::npos) {
			found = index.find(reference.written);
		} else {
			if (!inFolder.empty()) {
				found = index.find(std::string(inFolder) + "/" + reference.written);
			}
			if (found == index.end()) {
				found = index.find(reference.written);
			}
		}
		if (found == index.end()) {
			fail(where + " " + attribute + " " + inQuotes(reference.written) + " names no " + std::string(typeName));
			return false;
		}
		reference.handle = EntryHandle<Entry>{found->second};
		return true;
	}

	void Loader::checkNeedDefined(NeedId need, const std::string& where, const char* attribute) {
		if (need.index < result.library.needIds.size() && !definedNeeds.contains(need.index)) {
			fail(
				where + " " + attribute + " " + inQuotes(result.library.needIds[need.index]) + " names no need of any behavior or creature"
			);
		}
	}

	void Loader::resolveSatisfiedBy(std::vector<SatisfiedBy>& rows, std::string_view inFolder, const std::string& where) {
		const EntryLibrary& library = result.library;
		for (std::size_t index = 0; index < rows.size(); ++index) {
			const std::string rowWhere = where + " " + rowLabel(index, "satisfiedBy");
			if (rows[index].chain) {
				resolveReference(*rows[index].chain, library.chainIds, inFolder, rowWhere, "chain", "chain");
			}
			if (rows[index].work) {
				resolveReference(*rows[index].work, library.workIds, inFolder, rowWhere, "work", "work entry");
			}
		}
	}

	void Loader::resolve() {
		EntryLibrary& library = result.library;
		for (ChainEntry& chain : library.chains) {
			const std::string_view inFolder = folderOf(chain.id);
			const std::string	   label = chain.file + ": " + entryLabel("chain", chain.id);
			for (std::size_t index = 0; index < chain.steps.size(); ++index) {
				std::visit(
					[&](auto& step) {
						using Step = std::decay_t<decltype(step)>;
						if constexpr (std::is_same_v<Step, GoStep>) {
							if (step.query) {
								resolveReference(
									*step.query, library.queryIds, inFolder, label + " " + stepLabel(index, "go"), "query", "query"
								);
							}
						} else if constexpr (std::is_same_v<Step, DoStep>) {
							resolveReference(
								step.action, library.actionIds, inFolder, label + " " + stepLabel(index, "do"), "action", "action"
							);
						} else if constexpr (std::is_same_v<Step, HaveStep>) {
							resolveReference(
								step.fetch, library.chainIds, inFolder, label + " " + stepLabel(index, "have"), "fetch", "chain"
							);
						} else if constexpr (std::is_same_v<Step, RunStep>) {
							resolveReference(
								step.chain, library.chainIds, inFolder, label + " " + stepLabel(index, "run"), "chain", "chain"
							);
						}
					},
					chain.steps[index].step
				);
			}
		}
		for (ActionEntry& action : library.actions) {
			const std::string label = action.file + ": " + entryLabel(action.group ? "actionGroup" : "action", action.id);
			if (!action.group) {
				continue;
			}
			std::vector<const ActionEntry*> members;
			for (EntryReference<ActionEntry>& member : action.members) {
				if (!resolveReference(member, library.actionIds, folderOf(action.id), label, "member", "action")) {
					continue;
				}
				const ActionEntry& resolved = library.actions[member.handle.index];
				if (resolved.group) {
					fail(label + " member " + inQuotes(member.written) + " is an action group; a group's members are actions");
				} else if (!resolved.on) {
					fail(label + " member " + inQuotes(member.written) + " has no on, so no target can choose it");
				} else {
					for (const ActionEntry* earlier : members) {
						if (sameTarget(*earlier->on, *resolved.on)) {
							fail(
								label + " members " + inQuotes(shortOf(earlier->id)) + " and " + inQuotes(member.written) +
								" both work on " + std::string(targetName(*resolved.on))
							);
						}
					}
					members.push_back(&resolved);
				}
			}
		}
		for (NeedEntry& need : library.needs) {
			const std::string_view inFolder = folderOf(library.behaviors[need.behavior.index].id);
			resolveSatisfiedBy(need.satisfiedBy, inFolder, need.file + ": <need id=" + inQuotes(library.needIds[need.id.index]) + ">");
		}
		for (BehaviorEntry& behavior : library.behaviors) {
			const std::string_view inFolder = folderOf(behavior.id);
			const std::string	   label = behavior.file + ": " + entryLabel("behavior", behavior.id);
			for (std::size_t index = 0; index < behavior.idle.size(); ++index) {
				resolveReference(
					behavior.idle[index].chain, library.chainIds, inFolder, label + " " + rowLabel(index, "idle"), "chain", "chain"
				);
				if (behavior.idle[index].about) {
					resolveReference(
						*behavior.idle[index].about, library.queryIds, inFolder, label + " " + rowLabel(index, "idle"), "about", "query"
					);
				}
			}
			if (behavior.lowMood) {
				if (behavior.lowMood->target) {
					resolveReference(
						*behavior.lowMood->target, library.queryIds, inFolder, label + " <lowMood> <target>", "query", "query"
					);
				}
				resolveReference(behavior.lowMood->effect, library.chainIds, inFolder, label + " <lowMood> <effect>", "chain", "chain");
			}
			if (std::optional<ChangeClothesRow>& change = behavior.changeClothes) {
				const std::string where = label + " <changeClothes>";
				resolveReference(change->putOn, library.chainIds, inFolder, where, "putOn", "chain");
				resolveReference(change->takeOff, library.chainIds, inFolder, where, "takeOff", "chain");
				resolveReference(change->putAway, library.chainIds, inFolder, where, "putAway", "chain");
				resolveReference(change->takeBack, library.chainIds, inFolder, where, "takeBack", "chain");
			}
		}
		for (WorkEntry& work : library.work) {
			const std::string label = work.file + ": " + entryLabel("work", work.id);
			resolveReference(work.category, library.workRowIds, "", label, "category", "row");
			if (work.source) {
				resolveReference(*work.source, library.queryIds, "", label + " <source>", "query", "query");
			}
			resolveReference(work.chain, library.chainIds, "", label + " <chain>", "id", "chain");
			if (work.chainWithoutHauling) {
				resolveReference(*work.chainWithoutHauling, library.chainIds, "", label + " <chain>", "withoutHauling", "chain");
			}
			if (work.mark) {
				resolveReference(*work.mark, library.markIds, "", label, "mark", "mark");
			}
		}
		for (OrderEntry& order : library.orders) {
			resolveReference(order.chain, library.chainIds, "", order.file + ": " + entryLabel("order", order.id), "chain", "chain");
		}
	}

	namespace {

		/// What a match names, a bit each, the narrowest the highest: of two that fit one task, the one with the higher number
		/// decides its row.
		unsigned int narrowness(const WorkRowMatch& match) {
			unsigned int bits = 0;
			for (const bool named :
				 {!match.recipe.empty(),
				  match.station.has_value(),
				  match.item.has_value(),
				  !match.skill.empty(),
				  match.root.has_value(),
				  match.itemCategory.has_value(),
				  match.cut.valid()}) {
				bits = (bits << 1U) | (named ? 1U : 0U);
			}
			return bits;
		}

		unsigned int narrowness(const NeedRowMatch& match) { return (match.chain.valid() ? 2U : 0U) | (match.need.has_value() ? 1U : 0U); }

		bool asksTheSame(const WorkRowMatch& left, const WorkRowMatch& right) {
			const auto asked = [](const WorkRowMatch& match) {
				return std::tie(match.recipe, match.station, match.item, match.skill, match.root, match.itemCategory, match.cut.index);
			};
			return asked(left) == asked(right);
		}

		bool asksTheSame(const NeedRowMatch& left, const NeedRowMatch& right) { return left.chain == right.chain && left.need == right.need; }

	} // namespace

	void Loader::resolveRowMatches() {
		EntryLibrary& library = result.library;
		const auto	  labelOf = [&](EntryHandle<WorkRow> row) {
			   return library.workRows[row.index].file + ": " + entryLabel("row", library.workRows[row.index].id) + " <match>";
		};
		// Into `matches`, before the first that is less narrow.
		const auto add = [&](auto& matches, auto match, const std::string& of) {
			const auto same = std::ranges::find_if(matches, [&](const auto& other) { return asksTheSame(other, match); });
			if (same != matches.end()) {
				fail(
					labelOf(match.row) + " asks the same of " + of + " as " + labelOf(same->row) + ", so neither is narrower; give one of them more to ask"
				);
				return;
			}
			matches.insert(
				std::ranges::find_if(matches, [&](const auto& other) { return narrowness(other) < narrowness(match); }), std::move(match)
			);
		};
		for (auto& [row, written] : rowMatches) {
			const std::string label = labelOf(row);
			if (written.chain || written.need) {
				NeedRowMatch match{.row = row, .chain = {}, .need = written.need};
				if (written.chain) {
					if (!resolveReference(*written.chain, library.chainIds, "", label, "chain", "chain")) {
						continue;
					}
					match.chain = written.chain->handle;
				}
				add(library.needRowMatches, match, "a need");
				continue;
			}
			written.match.row = row;
			if (written.cut) {
				if (!resolveReference(*written.cut, library.markIds, "", label, "cut", "mark")) {
					continue;
				}
				written.match.cut = written.cut->handle;
			}
			for (const std::string& name : written.work) {
				EntryReference<WorkEntry> work{.written = name, .handle = {}};
				if (resolveReference(work, library.workIds, "", label, "work", "work entry")) {
					add(library.work[work.handle.index].rowMatches, written.match, inQuotes(name));
				}
			}
		}
	}

	void Loader::checkNeedReferences() {
		const EntryLibrary& library = result.library;
		for (const ChainEntry& chain : library.chains) {
			for (std::size_t index = 0; index < chain.steps.size(); ++index) {
				if (const auto* needStep = std::get_if<NeedStep>(&chain.steps[index].step)) {
					checkNeedDefined(
						needStep->need, chain.file + ": " + entryLabel("chain", chain.id) + " " + stepLabel(index, "need"), "id"
					);
				}
			}
		}
		for (const ActionEntry& action : library.actions) {
			const std::string label = action.file + ": " + entryLabel("action", action.id);
			for (std::size_t index = 0; index < action.effects.size(); ++index) {
				const std::string where = label + " effect " + std::to_string(index + 1);
				if (const auto* restore = std::get_if<RestoreEffect>(&action.effects[index])) {
					checkNeedDefined(restore->need, where + " <restore>", "need");
				} else if (const auto* consume = std::get_if<ConsumeEffect>(&action.effects[index]); consume && consume->need) {
					checkNeedDefined(*consume->need, where + " <consume>", "need");
				}
			}
		}
		for (const BehaviorEntry& behavior : library.behaviors) {
			for (std::size_t index = 0; index < behavior.idle.size(); ++index) {
				for (const NeedId need : behavior.idle[index].searchesFor) {
					checkNeedDefined(need, behavior.file + ": " + entryLabel("behavior", behavior.id) + " " + rowLabel(index, "idle"), "searchesFor");
				}
			}
		}
		for (const WorkEntry& work : library.work) {
			if (work.need) {
				checkNeedDefined(*work.need, work.file + ": " + entryLabel("work", work.id), "need");
			}
		}
		for (const NeedRowMatch& match : library.needRowMatches) {
			if (match.need) {
				const WorkRow& row = library.workRows[match.row.index];
				checkNeedDefined(*match.need, row.file + ": " + entryLabel("row", row.id) + " <match>", "need");
			}
		}
	}

	// --- Chain rules -----------------------------------------------------------------------------------------

	void Loader::checkChains() {
		const EntryLibrary& library = result.library;
		const auto			childChains = [&](const ChainEntry& chain) {
			 std::vector<uint32_t> children;
			 for (const ChainStep& step : chain.steps) {
				 if (const auto* have = std::get_if<HaveStep>(&step.step); have && have->fetch.handle.valid()) {
					 children.push_back(have->fetch.handle.index);
				 } else if (const auto* run = std::get_if<RunStep>(&step.step); run && run->chain.handle.valid()) {
					 children.push_back(run->chain.handle.index);
				 }
			 }
			 return children;
		};

		// A chain that runs itself, through `run` or a `have` fetch, never ends.
		enum class Visit : uint8_t { New, Open, Done };
		std::vector<Visit>	  visits(library.chains.size(), Visit::New);
		std::vector<uint32_t> path;
		bool				  anyCycle = false;
		const auto			  visit = [&](auto& self, uint32_t chain) -> void {
			   visits[chain] = Visit::Open;
			   path.push_back(chain);
			   for (const uint32_t child : childChains(library.chains[chain])) {
				   if (visits[child] == Visit::Open) {
					   std::string loop;
					   const auto  start = std::ranges::find(path, child);
					   for (auto at = start; at != path.end(); ++at) {
						   loop += inQuotes(library.chains[*at].id) + " -> ";
					   }
					   anyCycle = true;
					   fail(
						   library.chains[child].file + ": " + entryLabel("chain", library.chains[child].id) + " runs itself: " + loop +
						   inQuotes(library.chains[child].id)
					   );
				   } else if (visits[child] == Visit::New) {
					   self(self, child);
				   }
			   }
			   path.pop_back();
			   visits[chain] = Visit::Done;
		};
		for (uint32_t chain = 0; chain < library.chains.size(); ++chain) {
			if (visits[chain] == Visit::New) {
				visit(visit, chain);
			}
		}

		// The claims a chain names in its own steps and in every chain it may run: four on a task, of which the
		// two that follow the goods (inbound, in-flight) are what a suspended record keeps. A step naming both use
		// and source_quantity holds the one that fits its target, so the two count once. The count walks the runs,
		// so it waits until no chain runs itself.
		constexpr uint8_t kGoodsClaims =
			(1U << static_cast<uint8_t>(ClaimKind::Inbound)) | (1U << static_cast<uint8_t>(ClaimKind::InFlight));
		constexpr uint8_t kTargetClaims =
			(1U << static_cast<uint8_t>(ClaimKind::Use)) | (1U << static_cast<uint8_t>(ClaimKind::SourceQuantity));
		std::vector<std::optional<std::pair<int, int>>> totals(library.chains.size());
		const auto										claimTotal = [&](auto& self, uint32_t chain) -> std::pair<int, int> {
			 if (totals[chain]) {
				 return *totals[chain];
			 }
			 std::pair<int, int> total{0, 0};
			 for (const ChainStep& step : library.chains[chain].steps) {
				 if (const auto* doStep = std::get_if<DoStep>(&step.step)) {
					 total.first += std::popcount(doStep->claims) - ((doStep->claims & kTargetClaims) == kTargetClaims ? 1 : 0);
					 total.second += std::popcount(static_cast<uint8_t>(doStep->claims & kGoodsClaims));
				 }
			 }
			 for (const uint32_t child : childChains(library.chains[chain])) {
				 const std::pair<int, int> childTotal = self(self, child);
				 total.first += childTotal.first;
				 total.second += childTotal.second;
			 }
			 totals[chain] = total;
			 return total;
		};
		for (uint32_t chain = 0; chain < library.chains.size(); ++chain) {
			const ChainEntry& entry = library.chains[chain];
			const std::string label = entry.file + ": " + entryLabel("chain", entry.id);
			if (!anyCycle) {
				const std::pair<int, int> total = claimTotal(claimTotal, chain);
				if (total.first > 4) {
					fail(label + " names " + std::to_string(total.first) + " claims with the chains it runs; a task holds four");
				}
				if (total.second > 2) {
					fail(
						label + " names " + std::to_string(total.second) +
						" inbound and in_flight claims with the chains it runs; a suspended record holds two"
					);
				}
			}

			for (std::size_t index = 0; index < entry.steps.size(); ++index) {
				const auto* doStep = std::get_if<DoStep>(&entry.steps[index].step);
				if (doStep == nullptr || !doStep->action.handle.valid()) {
					continue;
				}
				const ActionEntry&				action = library.actions[doStep->action.handle.index];
				const std::vector<const ActionEntry*> performed = performedBy(library, action);
				const std::string where = label + " " + stepLabel(index, "do");
				if (doStep->amount) {
					const bool movesGoods = std::ranges::any_of(performed, [](const ActionEntry* candidate) {
						return std::ranges::any_of(candidate->effects, [](const EffectRow& row) {
							return std::holds_alternative<TakeEffect>(row) || std::holds_alternative<PutEffect>(row);
						});
					});
					if (!movesGoods) {
						fail(
							where + " amount is for a step whose action takes or puts; " + inQuotes(doStep->action.written) +
							" does neither"
						);
					}
				}
				// `full` fills the need the eating after it eats toward, so that eating is what sizes it.
				if (doStep->amount == StepAmount::Full && !fillAfter(library, entry, index).has_value()) {
					fail(where + " amount \"full\" fills the need an open-ended <consume> after it eats toward, and no step after it eats one");
				}
				if (!action.group || index == 0) {
					continue;
				}
				// The group's members must cover every target the query of the go step before it can return.
				const GoStep* go = nullptr;
				for (std::size_t back = index; back-- > 0;) {
					if ((go = std::get_if<GoStep>(&entry.steps[back].step)) != nullptr) {
						break;
					}
				}
				if (go == nullptr || !go->query || !go->query->handle.valid()) {
					continue;
				}
				std::vector<std::string_view> uncovered;
				for (const FromRow& from : library.queries[go->query->handle.index].from) {
					const std::optional<ActionTarget> target = targetDrawnBy(from);
					if (!target) {
						continue;
					}
					const bool covered = std::ranges::any_of(performed, [&](const ActionEntry* member) {
						return member->on && sameTarget(*member->on, *target);
					});
					if (!covered && std::ranges::find(uncovered, targetName(*target)) == uncovered.end()) {
						uncovered.push_back(targetName(*target));
					}
				}
				if (!uncovered.empty()) {
					fail(
						where + " action group " + inQuotes(doStep->action.written) + " has no member for " + joined(uncovered) +
						", which query " + inQuotes(go->query->written) + " can return"
					);
				}
			}
		}

		// A cut whose goods are left claims nothing toward its goal: a claim would hold the goal's need from whoever may
		// carry while the goods lie where nobody is bringing them.
		const auto endsInADrop = [&library](uint32_t chain) {
			const auto& steps = library.chains[chain].steps;
			const auto* last = steps.empty() ? nullptr : std::get_if<DropStep>(&steps.back().step);
			return last != nullptr && last->toGround;
		};
		const std::string claimsANeed =
			" names an inbound or in_flight claim; its goods are left where they were cut, on their way to no goal";
		for (const WorkEntry& work : library.work) {
			if (const ActionEntry* const other = anyCycle ? nullptr : stripActionNotFor(library, work.chain.handle, work.goal)) {
				fail(
					work.file + ": " + entryLabel("work", work.id) + " <chain> " + inQuotes(work.chain.written) + " performs " +
					inQuotes(other->id) + ", whose <till>, <sow>, or <reap> is not for goal " +
					inQuotes(kWorkGoalNames[static_cast<std::size_t>(work.goal)])
				);
			}
			if (const uint32_t own = work.chain.handle.index; !anyCycle && work.chain.handle.valid() && cuts(firstActionOf(library, own)) &&
															  endsInADrop(own) && claimTotal(claimTotal, own).second > 0) {
				fail(work.file + ": " + entryLabel("work", work.id) + " <chain> " + inQuotes(work.chain.written) + claimsANeed);
			}
			if (!work.chainWithoutHauling || !work.chainWithoutHauling->handle.valid()) {
				continue;
			}
			const uint32_t	  leaving = work.chainWithoutHauling->handle.index;
			const std::string label = work.file + ": " + entryLabel("work", work.id) + " <chain> withoutHauling " +
									  inQuotes(work.chainWithoutHauling->written);
			if (!anyCycle && work.chain.handle.valid() && !cuts(firstActionOf(library, work.chain.handle.index))) {
				fail(label + " stands in for a cut, and chain " + inQuotes(work.chain.written) + " does not start by harvesting");
			} else if (!anyCycle && !cuts(firstActionOf(library, leaving))) {
				fail(label + " does not start by harvesting, so the plant is never cut");
			}
			if (!endsInADrop(leaving)) {
				fail(label + " does not end in <drop to=\"ground\"/>, so the goods stay with a colonist forbidden to carry them in");
			}
			if (!anyCycle && claimTotal(claimTotal, leaving).second > 0) {
				fail(label + claimsANeed);
			}
		}
	}

	void Loader::checkGearIsPutOnAgain() {
		const EntryLibrary& library = result.library;
		const auto			laysGearBy = [&library](const auto& self, EntryHandle<ChainEntry> chain) -> bool {
			 return chain.valid() && std::ranges::any_of(library.chains[chain.index].steps, [&](const ChainStep& step) {
						const auto* doStep = std::get_if<DoStep>(&step.step);
						if (doStep == nullptr) {
							return self(self, nestedChain(step));
						}
						return doStep->action.handle.valid() &&
							   std::ranges::any_of(performedBy(library, library.actions[doStep->action.handle.index]), [](const ActionEntry* action) {
								   return std::ranges::any_of(action->effects, [](const EffectRow& row) {
									   const auto* undress = std::get_if<UndressEffect>(&row);
									   return undress != nullptr && undress->gear;
								   });
							   });
					});
		};
		for (const CreatureEntry& creature : library.creatures) {
			if (changeClothesOf(library, creature) != nullptr) {
				continue;
			}
			const std::vector<EntryHandle<ChainEntry>> runs = chainsRunBy(library, creature);
			if (const auto lays = std::ranges::find_if(runs, [&](EntryHandle<ChainEntry> chain) { return laysGearBy(laysGearBy, chain); }); lays != runs.end()) {
				fail(
					creature.file + ": <creature> runs chain " + inQuotes(library.chains[lays->index].id) +
					", which takes its pack and armour off (<undress what=\"gear\">), and no behavior it includes has a <changeClothes> to put them on again"
				);
			}
		}
	}

	void Loader::checkRunTowardNeeds() {
		const EntryLibrary& library = result.library;
		for (const CreatureEntry& creature : library.creatures) {
			std::set<std::pair<uint32_t, uint16_t>> told;
			const auto check = [&](const auto& self, EntryHandle<ChainEntry> chain, const std::string& runs) -> void {
				if (!chain.valid()) {
					return;
				}
				for (const ChainStep& step : library.chains[chain.index].steps) {
					const auto* doStep = std::get_if<DoStep>(&step.step);
					if (doStep == nullptr) {
						self(self, nestedChain(step), runs);
						continue;
					}
					if (!doStep->action.handle.valid()) {
						continue;
					}
					for (const ActionEntry* action : performedBy(library, library.actions[doStep->action.handle.index])) {
						for (const EffectRow& row : action->effects) {
							const std::optional<NeedId> need = needRunToward(row);
							if (!need || std::ranges::any_of(creature.needs, [&](const CreatureNeed& has) { return has.id == *need; }) ||
								!told.emplace(static_cast<uint32_t>(action - library.actions.data()), need->index).second) {
								continue;
							}
							const std::string name = inQuotes(library.needIds[need->index]);
							fail(
								creature.file + ": <creature> runs chain " + inQuotes(runs) + ", whose action " + inQuotes(action->id) +
								" goes on until need " + name + " reaches a level, and the creature has no need " + name
							);
						}
					}
				}
			};
			for (const EntryHandle<ChainEntry> chain : chainsRunBy(library, creature)) {
				if (chain.valid()) {
					check(check, chain, library.chains[chain.index].id);
				}
			}
		}
	}

	void Loader::checkOrderChains() {
		const EntryLibrary& library = result.library;
		// Every `go` that can be the first a chain reaches, through `run` steps and `have` steps both met (skipped) and
		// unmet (its fetch run): the first of them asking a query, and whether every path walks. Each chain is walked
		// once; checkChains has refused any chain that runs itself.
		struct FirstWalk {
			const GoStep* queried = nullptr;
			bool		  alwaysWalks = false;
		};
		std::vector<std::optional<FirstWalk>> walks(library.chains.size());
		const auto							  firstWalk = [&](auto& self, EntryHandle<ChainEntry> chain) -> FirstWalk {
			  if (!chain.valid()) {
				  return {};
			  }
			  if (walks[chain.index]) {
				  return *walks[chain.index];
			  }
			  FirstWalk found;
			  const auto take = [&found](const FirstWalk& nested) {
				  found.queried = found.queried != nullptr ? found.queried : nested.queried;
			  };
			  for (const ChainStep& step : library.chains[chain.index].steps) {
				  if (const auto* go = std::get_if<GoStep>(&step.step)) {
					  take({.queried = go->query.has_value() ? go : nullptr});
					  found.alwaysWalks = true;
					  break;
				  }
				  if (const auto* run = std::get_if<RunStep>(&step.step)) {
					  const FirstWalk nested = self(self, run->chain.handle);
					  take(nested);
					  if (nested.alwaysWalks) {
						  found.alwaysWalks = true;
						  break;
					  }
				  } else if (const auto* have = std::get_if<HaveStep>(&step.step)) {
					  // Met, the fetch is skipped and the steps after it may walk first.
					  take(self(self, have->fetch.handle));
				  }
			  }
			  walks[chain.index] = found;
			  return found;
		};
		for (const OrderEntry& order : library.orders) {
			const GoStep* go = firstWalk(firstWalk, order.chain.handle).queried;
			if (go != nullptr) {
				fail(
					order.file + ": " + entryLabel("order", order.id) + " chain " + inQuotes(order.chain.written) + " walks first to query " +
					inQuotes(go->query->written) + "; an order's chain walks to the target it is given (go to=\"target\")"
				);
			}
		}
	}

	void Loader::checkToolFetches() {
		const EntryLibrary& library = result.library;
		const auto			asksForTool = [&](const std::optional<EntryReference<QueryEntry>>& query) {
			 return query && std::ranges::any_of(library.queries[query->handle.index].from, &FromRow::asksForTool);
		};
		std::vector<bool> fetchesTool(library.chains.size(), false);
		std::vector<bool> worked(library.chains.size(), false);
		for (const ChainEntry& chain : library.chains) {
			for (const ChainStep& step : chain.steps) {
				if (const auto* have = std::get_if<HaveStep>(&step.step); have != nullptr && have->sourceTool) {
					fetchesTool[have->fetch.handle.index] = true;
				}
			}
		}
		// What a chain that gets a tool is told only as such a fetch: which tool, and that it is his from then on.
		const std::string onlyAFetch = " gets a tool, which only the fetch of a <have tool=\"source\"> does; ";
		const auto		  chainLabel = [&](uint32_t index) {
			   return library.chains[index].file + ": " + entryLabel("chain", library.chains[index].id);
		};
		forEachStarted(library, [&](const EntryReference<ChainEntry>& chain, std::string_view starter) {
			if (fetchesTool[chain.handle.index]) {
				fail(chainLabel(chain.handle.index) + onlyAFetch + std::string(starter) + " starts it");
			}
		});
		for (const WorkEntry& work : library.work) {
			const std::string label = work.file + ": " + entryLabel("work", work.id);
			worked[work.chain.handle.index] = true;
			const HaveStep* const tool = toolStepOf(library, work.chain.handle);
			if (work.chainWithoutHauling) {
				worked[work.chainWithoutHauling->handle.index] = true;
				const HaveStep* const leaving = toolStepOf(library, work.chainWithoutHauling->handle);
				if ((tool != nullptr) != (leaving != nullptr) || (tool != nullptr && tool->fetch.handle != leaving->fetch.handle)) {
					fail(
						label + " chains " + inQuotes(work.chain.written) + " and " + inQuotes(work.chainWithoutHauling->written) +
						" make the same cut, so both begin with the same <have tool=\"source\"> or neither does"
					);
				}
			}
			const FirstAction first = firstActionOf(library, work.chain.handle.index);
			if (tool != nullptr && (!work.source || !cuts(first) || first.at != StepTarget::Source)) {
				fail(
					label + " chain " + inQuotes(work.chain.written) +
					" has the tool its source takes to cut, so the work has a <source> and the chain walks to it and harvests it"
				);
			}
			if (asksForTool(work.source)) {
				fail(
					label + " <source> query " + inQuotes(work.source->written) +
					" asks for a tool, which only the fetch of a <have tool=\"source\"> looks for"
				);
			}
		}
		for (uint32_t index = 0; index < library.chains.size(); ++index) {
			const ChainEntry& chain = library.chains[index];
			const std::string label = chainLabel(index);
			for (std::size_t position = 0; position < chain.steps.size(); ++position) {
				const ChainStep& step = chain.steps[position];
				const auto*		 have = std::get_if<HaveStep>(&step.step);
				if (have != nullptr && have->sourceTool && (position != 0 || !worked[index])) {
					fail(
						label + " " + stepLabel(position, "have") +
						" tool is chosen with the source, before he sets out, so it is the first step of a chain a work entry names"
					);
				}
				if (const auto* go = std::get_if<GoStep>(&step.step); go != nullptr && !fetchesTool[index] && asksForTool(go->query)) {
					fail(
						label + " " + stepLabel(position, "go") + " query " + inQuotes(go->query->written) +
						" asks for a tool, which only the fetch of a <have tool=\"source\"> looks for"
					);
				}
				if (const EntryHandle<ChainEntry> nested = nestedChain(step);
					nested.valid() && fetchesTool[nested.index] && (have == nullptr || !have->sourceTool)) {
					fail(chainLabel(nested.index) + onlyAFetch + entryLabel("chain", chain.id) + " step " + std::to_string(position + 1) + " runs it");
				}
				if (const EntryHandle<ChainEntry> nested = nestedChain(step); nested.valid() && toolStepOf(library, nested) != nullptr) {
					fail(
						label + " step " + std::to_string(position + 1) + " runs chain " + inQuotes(library.chains[nested.index].id) +
						", which begins with a <have tool=\"source\">; only a work entry runs one"
					);
				}
			}
			if (!fetchesTool[index]) {
				continue;
			}
			const auto* go = !chain.steps.empty() ? std::get_if<GoStep>(&chain.steps.front().step) : nullptr;
			const auto* take = chain.steps.size() == 2 ? std::get_if<DoStep>(&chain.steps[1].step) : nullptr;
			const bool	toolsOnly =
				 go != nullptr && go->query && std::ranges::all_of(library.queries[go->query->handle.index].from, &FromRow::asksForTool);
			const bool claimsIt = take != nullptr && !take->on && !take->amount && !take->every && take->when.empty() &&
								  take->claims == (1U << static_cast<uint8_t>(ClaimKind::SourceQuantity));
			if (!toolsOnly || !claimsIt) {
				fail(
					label + " gets a tool, so it is two steps: a <go> to a query whose every <from> is pile=\"tool\" or "
							"container=\"tool\", and a <do> with claims=\"source_quantity\" and nothing else"
				);
				continue;
			}
			const std::vector<const ActionEntry*> performed = performedBy(library, library.actions[take->action.handle.index]);
			for (const FromRow& from : library.queries[go->query->handle.index].from) {
				const ActionTarget target = *targetDrawnBy(from);
				const bool		   takesIt = std::ranges::any_of(performed, [&](const ActionEntry* action) {
					return action->on && sameTarget(*action->on, target) && takes(*action);
				});
				if (!takesIt) {
					fail(
						label + " " + stepLabel(1, "do") + " action " + inQuotes(take->action.written) + " takes nothing from " +
						std::string(targetName(target)) + ", which query " + inQuotes(go->query->written) + " can return"
					);
					break;
				}
			}
		}
	}

	void Loader::checkMealTakes() {
		const EntryLibrary& library = result.library;
		std::vector<bool>	checked(library.chains.size(), false);
		const auto			check = [&](const std::vector<SatisfiedBy>& rows) {
			for (const SatisfiedBy& row : rows) {
				if (!row.chain || !row.chain->handle.valid() || checked[row.chain->handle.index]) {
					continue;
				}
				checked[row.chain->handle.index] = true;
				if (takesMeal(library, row.chain->handle) && !mealFill(library, row.chain->handle).has_value()) {
					const ChainEntry& chain = library.chains[row.chain->handle.index];
					fail(
						chain.file + ": " + entryLabel("chain", chain.id) +
						" takes a meal, which fills the need an open-ended <consume> of the chain eats toward, and it eats none"
					);
				}
			}
		};
		for (const NeedEntry& need : library.needs) {
			check(need.satisfiedBy);
		}
		for (const CreatureEntry& creature : library.creatures) {
			for (const CreatureNeed& need : creature.needs) {
				check(need.satisfiedBy);
			}
		}
	}

	void Loader::checkLowMood() {
		const EntryLibrary& library = result.library;
		// Whether a chain uses `target`, through the chains it runs and the fetches of its `have` steps, and whether a go has
		// walked by its end. A think step's target is what the last go walked to, so one to `target` uses the option's target
		// only before any go, the go steps of the chain running it before its `<run>` included. Each chain is walked once for
		// each way it can be entered, walked or not; checkChains has refused any chain that runs itself. A fetch runs only
		// while its `have` is unmet, so a go inside it is not taken as having walked.
		struct Walk {
			bool usesTarget = false;
			bool walked = false;
		};
		std::vector<std::optional<Walk>> walks(library.chains.size() * 2);
		const auto						 walk = [&](auto& self, EntryHandle<ChainEntry> chain, bool walkedBefore) -> Walk {
			if (!chain.valid()) {
				return {.walked = walkedBefore};
			}
			std::optional<Walk>& kept = walks[(chain.index * 2) + (walkedBefore ? 1U : 0U)];
			if (kept) {
				return *kept;
			}
			Walk found{.walked = walkedBefore};
			for (const ChainStep& step : library.chains[chain.index].steps) {
				if (const auto* go = std::get_if<GoStep>(&step.step)) {
					found.usesTarget = go->to == StepTarget::Target;
					found.walked = true;
				} else if (const auto* think = std::get_if<ThinkStep>(&step.step)) {
					found.usesTarget = !found.walked && think->to == ThoughtRecipient::Target;
				} else if (const auto* act = std::get_if<DoStep>(&step.step)) {
					found.usesTarget = act->on == StepTarget::Target;
				} else if (const auto* run = std::get_if<RunStep>(&step.step)) {
					found = self(self, run->chain.handle, found.walked);
				} else if (const auto* have = std::get_if<HaveStep>(&step.step)) {
					found.usesTarget = self(self, have->fetch.handle, found.walked).usesTarget;
				}
				if (found.usesTarget) {
					break;
				}
			}
			kept = found;
			return found;
		};
		const auto uses = [&](EntryHandle<ChainEntry> chain) { return walk(walk, chain, false).usesTarget; };
		// Whether a chain acts: a `do` step in it or a chain it runs. A `have`'s fetch only readies the act, so its steps do
		// not count; checkChains has refused any chain that runs itself.
		const auto acts = [&](auto& self, EntryHandle<ChainEntry> chain) -> bool {
			return chain.valid() && std::ranges::any_of(library.chains[chain.index].steps, [&](const ChainStep& step) {
					   if (const auto* run = std::get_if<RunStep>(&step.step)) {
						   return self(self, run->chain.handle);
					   }
					   return std::holds_alternative<DoStep>(step.step);
				   });
		};
		// Whether a chain gives a thought to another, in its own steps or a chain it runs.
		const auto lands = [&](auto& self, EntryHandle<ChainEntry> chain) -> bool {
			return chain.valid() && std::ranges::any_of(library.chains[chain.index].steps, [&](const ChainStep& step) {
					   if (const auto* run = std::get_if<RunStep>(&step.step)) {
						   return self(self, run->chain.handle);
					   }
					   const auto* think = std::get_if<ThinkStep>(&step.step);
					   return think != nullptr && think->to != ThoughtRecipient::Self;
				   });
		};
		for (const BehaviorEntry& behavior : library.behaviors) {
			if (!behavior.lowMood) {
				continue;
			}
			const LowMoodEntry& lowMood = *behavior.lowMood;
			const std::string	label = behavior.file + ": " + entryLabel("behavior", behavior.id) + " <lowMood>";
			if (lowMood.target && lowMood.target->handle.valid() && library.queries[lowMood.target->handle.index].pick != QueryPick::Weighted) {
				fail(
					label + " <target> query " + inQuotes(lowMood.target->written) +
					" picks the best; a low-mood behavior's target is a weighted draw (pick=\"weighted\")"
				);
			}
			// `{target}` reads the target's name, which a drawn place does not have.
			if (lowMood.target && lowMood.target->handle.valid() && behavior.label.find(kLowMoodLabelPlaceholders[0]) != std::string::npos) {
				const QueryEntry& query = library.queries[lowMood.target->handle.index];
				const auto		  place = std::ranges::find_if(query.from, isPlace, &FromRow::source);
				if (place != query.from.end()) {
					fail(
						behavior.file + ": " + entryLabel("behavior", behavior.id) + " label names {target}, and its <target> query " +
						inQuotes(lowMood.target->written) + " " + rowLabel(place->row, "from") + " draws places, which have no name"
					);
				}
			}
			if (!lowMood.target && uses(lowMood.effect.handle)) {
				fail(label + " <effect> chain " + inQuotes(lowMood.effect.written) + " uses target, and the behavior has no <target> to draw one");
			}
			// Its hours count from the act, its chain's first `do` outside a fetch, so a chain with none never begins counting.
			if (lowMood.endsHours.has_value() && !acts(acts, lowMood.effect.handle)) {
				fail(
					label + " <ends> hours count from the act, the first <do> of its <effect> chain " + inQuotes(lowMood.effect.written) +
					" outside a fetch, which has none"
				);
			}
			// A burst lands when its thought is given to another, so a chain in bursts gives one every time it runs.
			if (lowMood.bursts > 0 && !lands(lands, lowMood.effect.handle)) {
				fail(
					label + " <bursts> count the thoughts its <effect> chain " + inQuotes(lowMood.effect.written) +
					" gives another, and it has no <think> to=\"target\" or to=\"witnesses\" outside a fetch"
				);
			}
		}
	}

	void Loader::checkQueryBounds() {
		const EntryLibrary& library = result.library;
		std::vector<bool>	ranked(library.queries.size(), false);
		// `trip_seconds` reads the trip of work fetching goods for a goal or working a strip, and 0 for any other asker, whose
		// search it then does not end. Whether a work entry's chain fetches from its source is ecs::resolveChainEntries's to check.
		std::vector<bool> askedForNoTrip(library.queries.size(), false);
		const auto		  ranks = [&](const std::optional<EntryReference<QueryEntry>>& query, bool forATrip = false) {
			 if (query && query->handle.valid()) {
				 ranked[query->handle.index] = true;
				 askedForNoTrip[query->handle.index] = askedForNoTrip[query->handle.index] || !forATrip;
			 }
		};
		// Work on a strip that begins with a fetch is offered with where its first walk goes, picked by the trip on to the
		// strip, and the chain never asks again. So that walk is asked with its trip, if nothing else runs the fetch.
		std::vector<int> runs(library.chains.size(), 0);
		std::vector<int> runsForAStrip(library.chains.size(), 0);
		forEachStarted(library, [&](const EntryReference<ChainEntry>& chain, std::string_view) {
			if (chain.handle.valid()) {
				++runs[chain.handle.index];
			}
		});
		for (const ChainEntry& chain : library.chains) {
			for (const ChainStep& step : chain.steps) {
				if (const EntryHandle<ChainEntry> nested = nestedChain(step); nested.valid()) {
					++runs[nested.index];
				}
			}
		}
		std::vector<int> startsForAStrip(library.chains.size(), 0);
		for (const WorkEntry& work : library.work) {
			if (worksStrip(library, work) && work.chain.handle.valid()) {
				++startsForAStrip[work.chain.handle.index];
			}
		}
		for (std::size_t index = 0; index < library.chains.size(); ++index) {
			if (startsForAStrip[index] == 0 || startsForAStrip[index] != runs[index]) {
				continue;
			}
			const std::vector<ChainStep>& steps = library.chains[index].steps;
			const auto*					  have = !steps.empty() ? std::get_if<HaveStep>(&steps.front().step) : nullptr;
			if (have != nullptr && have->fetch.handle.valid()) {
				++runsForAStrip[have->fetch.handle.index];
			}
		}
		for (std::size_t index = 0; index < library.chains.size(); ++index) {
			const std::vector<ChainStep>& steps = library.chains[index].steps;
			for (std::size_t position = 0; position < steps.size(); ++position) {
				if (const auto* go = std::get_if<GoStep>(&steps[position].step)) {
					ranks(go->query, position == 0 && runs[index] > 0 && runs[index] == runsForAStrip[index]);
				}
			}
		}
		for (const WorkEntry& work : library.work) {
			ranks(work.source, work.goal != WorkGoal::Marked);
		}
		for (const BehaviorEntry& behavior : library.behaviors) {
			if (behavior.lowMood) {
				ranks(behavior.lowMood->target);
			}
			for (const IdleRow& idle : behavior.idle) {
				ranks(idle.about);
			}
		}
		for (std::size_t index = 0; index < library.queries.size(); ++index) {
			const QueryEntry& query = library.queries[index];
			if (ranked[index] && !boundsDistance(query, FactRowKind::Weigh) && !boundsDistance(query, FactRowKind::Exclude) &&
				!(weighsTrips(query) && !askedForNoTrip[index]) && !query.boundsItself()) {
				fail(
					query.file + ": " + entryLabel("query", query.id) +
					" neither weighs distance by a negative number nor excludes it above a bound, so nothing ends its search"
				);
			}
			// Counting random points would use up the creature's draws and count a different set each time.
			const auto around = std::ranges::find(query.from, CandidateSource::PlaceAround, &FromRow::source);
			if (!ranked[index] && around != query.from.end()) {
				fail(
					query.file + ": " + entryLabel("query", query.id) + " " + rowLabel(around->row, "from") +
					" place \"around\" draws random points, which a query only counted (count_of) cannot have"
				);
			}
		}
	}

	void Loader::warnUnstarted() {
		const EntryLibrary&	  library = result.library;
		std::vector<bool>	  started(library.chains.size(), false);
		std::vector<uint32_t> pending;
		const auto			  start = [&](const EntryReference<ChainEntry>& chain) {
			   if (chain.handle.valid() && !started[chain.handle.index]) {
				   started[chain.handle.index] = true;
				   pending.push_back(chain.handle.index);
			   }
		};
		forEachStarted(library, [&](const EntryReference<ChainEntry>& chain, std::string_view) { start(chain); });
		while (!pending.empty()) {
			const uint32_t chain = pending.back();
			pending.pop_back();
			for (const ChainStep& step : library.chains[chain].steps) {
				if (const auto* have = std::get_if<HaveStep>(&step.step)) {
					start(have->fetch);
				} else if (const auto* run = std::get_if<RunStep>(&step.step)) {
					start(run->chain);
				}
			}
		}
		for (uint32_t chain = 0; chain < library.chains.size(); ++chain) {
			if (!started[chain]) {
				const ChainEntry& entry = library.chains[chain];
				warn(
					entry.file + ": " + entryLabel("chain", entry.id) + " chain " + inQuotes(entry.id) +
					" is started by nothing: no need, idle row, work entry, order, episode, or change of clothes names it"
				);
			}
		}
	}

} // namespace assets::entry_loading

namespace assets {

	std::vector<std::string> checkEntryNames(const EntryLibrary& library, const EntryNameSets& names) {
		using namespace entry_loading;
		std::vector<std::string> errors;
		for (const QueryEntry& query : library.queries) {
			const std::string label = query.file + ": " + entryLabel("query", query.id);
			for (const FromRow& from : query.from) {
				if (from.source == CandidateSource::Kind && !names.isKind(from.kind)) {
					errors.push_back(label + " " + rowLabel(from.row, "from") + " kind " + inQuotes(from.kind) + " names no kind");
				}
			}
			for (const ScaleRow& scale : query.scales) {
				if (!names.isTrait(scale.trait)) {
					errors.push_back(label + " " + rowLabel(scale.row, "scale") + " trait " + inQuotes(scale.trait) + " names no trait");
				}
			}
		}
		for (const ChainEntry& chain : library.chains) {
			for (std::size_t index = 0; index < chain.steps.size(); ++index) {
				const auto* think = std::get_if<ThinkStep>(&chain.steps[index].step);
				if (think != nullptr && !names.isThought(think->thought)) {
					errors.push_back(
						chain.file + ": " + entryLabel("chain", chain.id) + " " + stepLabel(index, "think") + " thought " +
						inQuotes(think->thought) + " names no thought type"
					);
				}
			}
		}
		for (const BehaviorEntry& behavior : library.behaviors) {
			if (!behavior.lowMood) {
				continue;
			}
			const std::string label = behavior.file + ": " + entryLabel("behavior", behavior.id) + " <lowMood> ";
			if (!behavior.lowMood->reliefThought.empty() && !names.isThought(behavior.lowMood->reliefThought)) {
				errors.push_back(label + "<relief> thought " + inQuotes(behavior.lowMood->reliefThought) + " names no thought type");
			}
			if (!behavior.lowMood->reliefWanted.empty() && !names.isThought(behavior.lowMood->reliefWanted)) {
				errors.push_back(label + "<relief> wanted " + inQuotes(behavior.lowMood->reliefWanted) + " names no thought type");
			}
			if (!names.isThought(behavior.lowMood->announce)) {
				errors.push_back(label + "announce " + inQuotes(behavior.lowMood->announce) + " names no thought type");
			}
			const std::vector<AffinityShift>& shifts = behavior.lowMood->affinities;
			for (std::size_t row = 0; row < shifts.size(); ++row) {
				if (!shifts[row].attribute.empty() && !names.isAttribute(shifts[row].attribute)) {
					errors.push_back(label + rowLabel(row, "affinity") + " attribute " + inQuotes(shifts[row].attribute) + " names no attribute");
				} else if (!shifts[row].trait.empty() && !names.isTrait(shifts[row].trait)) {
					errors.push_back(label + rowLabel(row, "affinity") + " trait " + inQuotes(shifts[row].trait) + " names no trait");
				}
			}
		}
		return errors;
	}

} // namespace assets
