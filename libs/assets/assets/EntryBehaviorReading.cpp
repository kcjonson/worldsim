// FileReader's behavior files: the <behavior> root, its <need>, <idle>, <lowMood>, and <changeClothes> entries.

#include "assets/EntryLoading.h"

#include <algorithm>
#include <limits>

namespace assets::entry_loading {

	std::optional<NeedMove> FileReader::needMove(pugi::xml_node node, const std::string& label, bool isRequired) {
		const pugi::xml_node drains = node.child("drains");
		const pugi::xml_node setBy = node.child("setBy");
		const std::size_t given = static_cast<std::size_t>(std::distance(node.children("drains").begin(), node.children("drains").end())) +
								  static_cast<std::size_t>(std::distance(node.children("setBy").begin(), node.children("setBy").end()));
		if (given > 1) {
			failAt(label + " has more than one of <drains> and <setBy>; a level moves in exactly one way");
			return std::nullopt;
		}
		if (given == 0) {
			if (isRequired) {
				failAt(label + " has neither <drains> nor <setBy>; a level moves in exactly one way");
			}
			return std::nullopt;
		}
		NeedMove move;
		if (drains) {
			const std::string drainsLabel = label + " <drains>";
			attributesOnly(drains, {"perGameMinute"}, drainsLabel);
			childrenOnly(drains, {"rate"}, drainsLabel);
			move.kind = NeedMove::Kind::Drains;
			move.perGameMinute = boundedNumber(drains, "perGameMinute", drainsLabel, 0.0F, std::numeric_limits<float>::max());
			std::size_t row = 0;
			for (const pugi::xml_node rate : drains.children("rate")) {
				const std::string rateLabel = drainsLabel + " " + rowLabel(row++, "rate");
				attributesOnly(rate, {"when", "multiply"}, rateLabel);
				move.rates.push_back(
					RateRow{
						.when = required(rate, "when", rateLabel),
						.multiply = boundedNumber(rate, "multiply", rateLabel, 0.0F, kMostRateMultiply),
					}
				);
			}
			return move;
		}
		const std::string setByLabel = label + " <setBy>";
		attributesOnly(setBy, {"provider"}, setByLabel);
		childrenOnly(setBy, {}, setByLabel);
		move.kind = NeedMove::Kind::SetBy;
		if (const std::optional<std::size_t> provider = choice(setBy, "provider", setByLabel, kNeedProviders, true)) {
			move.provider = std::string(kNeedProviders[*provider]);
		}
		return move;
	}

	std::vector<SatisfiedBy> FileReader::satisfiedByRows(pugi::xml_node node, const std::string& label) {
		std::vector<SatisfiedBy> rows;
		std::size_t				 index = 0;
		for (const pugi::xml_node row : node.children("satisfiedBy")) {
			const std::string rowName = label + " " + rowLabel(index++, "satisfiedBy");
			attributesOnly(row, {"chain", "work", "when"}, rowName);
			childrenOnly(row, {}, rowName);
			SatisfiedBy satisfied;
			const bool	hasChain = !row.attribute("chain").empty();
			const bool	hasWork = !row.attribute("work").empty();
			if (hasChain == hasWork) {
				failAt(
					rowName + " names " + (hasChain ? "both a chain and a work entry" : "neither a chain nor a work entry") +
					"; give exactly one"
				);
			} else if (hasChain) {
				satisfied.chain = reference<ChainEntry>(row, "chain", rowName);
			} else {
				satisfied.work = reference<WorkEntry>(row, "work", rowName);
			}
			if (!row.attribute("when").empty()) {
				satisfied.when = required(row, "when", rowName);
			}
			rows.push_back(std::move(satisfied));
		}
		return rows;
	}

	void FileReader::levelOrder(pugi::xml_node node, const std::string& label, float seek, float urgent, float critical) {
		if (!std::isnan(seek) && !std::isnan(urgent) && urgent >= seek) {
			refuse(label, node, "urgent", "below seek (" + numberText(seek) + ")");
		}
		if (!std::isnan(urgent) && !std::isnan(critical) && critical >= urgent) {
			refuse(label, node, "critical", "below urgent (" + numberText(urgent) + ")");
		}
	}

	std::optional<NeedEntry> FileReader::need(pugi::xml_node node) {
		const std::string label = "<need id=" + inQuotes(node.attribute("id").value()) + ">";
		attributesOnly(node, {"id", "label", "seek", "urgent", "critical", "script"}, label);
		childrenOnly(node, {"drains", "setBy", "satisfiedBy"}, label);
		reserveScript(node, label);
		NeedEntry					entry;
		const std::optional<NeedId> id = needName(node, "id", "<need>");
		entry.label = required(node, "label", label);
		entry.seek = boundedNumber(node, "seek", label, 0.0F, 100.0F);
		entry.urgent = boundedNumber(node, "urgent", label, 0.0F, 100.0F);
		entry.critical = boundedNumber(node, "critical", label, 0.0F, 100.0F);
		levelOrder(node, label, entry.seek, entry.urgent, entry.critical);
		const std::optional<NeedMove> move = needMove(node, label, true);
		entry.satisfiedBy = satisfiedByRows(node, label);
		entry.file = source;
		if (!id || !move) {
			return std::nullopt;
		}
		entry.id = *id;
		entry.move = *move;
		return entry;
	}

	std::optional<LowMoodEntry> FileReader::lowMood(pugi::xml_node node, const std::string& behaviorLabel) {
		const std::string label = behaviorLabel + " <lowMood>";
		attributesOnly(node, {"rampStart", "rampFull", "base", "cooldownHours", "announce", "toast", "tendency", "card"}, label);
		childrenOnly(node, {"target", "weight", "requires", "effect", "bursts", "ends", "relief", "affinity"}, label);
		LowMoodEntry entry;
		// Every behavior is announced in the Log, says how loudly its act is told, has a name once it is a tendency, and a
		// short text the roster card's narrow meter holds whatever its target is called.
		entry.announce = required(node, "announce", label);
		if (const std::optional<std::size_t> toast = choice(node, "toast", label, kToastLevelNames, true)) {
			entry.toast = static_cast<ToastLevel>(*toast);
		}
		entry.tendency = required(node, "tendency", label);
		entry.card = required(node, "card", label);
		placeholdersOnly(entry.card, {}, "card", label);
		// Both ramp attributes left out is mood.md's "Ramp: any": full at every mood.
		const bool hasRampStart = !node.attribute("rampStart").empty();
		const bool hasRampFull = !node.attribute("rampFull").empty();
		if (hasRampStart != hasRampFull) {
			failAt(
				label + " gives " + (hasRampStart ? "rampStart without rampFull" : "rampFull without rampStart") +
				"; give both, or leave both out for a ramp full at every mood"
			);
		} else if (hasRampStart) {
			const LowMoodRamp ramp{
				.start = boundedNumber(node, "rampStart", label, 0.0F, 100.0F),
				.full = boundedNumber(node, "rampFull", label, 0.0F, 100.0F),
			};
			if (!std::isnan(ramp.start) && !std::isnan(ramp.full) && ramp.full >= ramp.start) {
				refuse(label, node, "rampFull", "below rampStart (" + numberText(ramp.start) + ")");
			}
			entry.ramp = ramp;
		}
		entry.base = boundedNumber(node, "base", label, 0.0F, std::numeric_limits<float>::max());
		// Every behavior rests for a time of its own after an episode, so none may leave it out or give none.
		entry.cooldownHours = boundedNumber(node, "cooldownHours", label, 0.0F, std::numeric_limits<float>::max(), true);
		const auto exactlyOne = [&](const char* element, bool isRequired) -> pugi::xml_node {
			const auto		  children = node.children(element);
			const std::size_t count = static_cast<std::size_t>(std::distance(children.begin(), children.end()));
			if (count > 1 || (count == 0 && isRequired)) {
				failAt(
					label + " has " + std::to_string(count) + " <" + element + "> rows; it takes " +
					(isRequired ? "exactly one" : "at most one")
				);
				return {};
			}
			return node.child(element);
		};
		if (const pugi::xml_node target = exactlyOne("target", false)) {
			attributesOnly(target, {"query"}, label + " <target>");
			entry.target = reference<QueryEntry>(target, "query", label + " <target>");
		}
		std::size_t row = 0;
		for (const pugi::xml_node weight : node.children("weight")) {
			const std::string where = label + " " + rowLabel(row++, "weight");
			attributesOnly(weight, {"when", "per", "multiply"}, where);
			WeightRow  weightRow;
			const bool hasWhen = !weight.attribute("when").empty();
			const bool hasPer = !weight.attribute("per").empty();
			if (hasWhen == hasPer) {
				failAt(where + " gives " + (hasWhen ? "both when and per" : "neither when nor per") + "; give exactly one");
			} else if (hasWhen) {
				weightRow.when = required(weight, "when", where);
			} else {
				weightRow.per = required(weight, "per", where);
			}
			// Bounded so that a weight, a `per` row's multiplier raised to its term's value included, stays a number a draw
			// can be made over.
			weightRow.multiply = boundedNumber(weight, "multiply", where, 0.0F, kMostLowMoodMultiply);
			entry.weights.push_back(std::move(weightRow));
		}
		row = 0;
		for (const pugi::xml_node requirement : node.children("requires")) {
			const std::string where = label + " " + rowLabel(row++, "requires");
			attributesOnly(requirement, {"when"}, where);
			entry.requirements.push_back(required(requirement, "when", where));
		}
		if (const pugi::xml_node effect = exactlyOne("effect", true)) {
			attributesOnly(effect, {"chain"}, label + " <effect>");
			entry.effect = reference<ChainEntry>(effect, "chain", label + " <effect>");
		}
		// One or more end conditions, each row one of them; the run stops at the first.
		if (!node.child("ends")) {
			failAt(label + " has no <ends> row; it takes an <ends> row");
		}
		row = 0;
		for (const pugi::xml_node ends : node.children("ends")) {
			const std::string								 where = label + " " + rowLabel(row++, "ends");
			static constexpr std::array<std::string_view, 1> kAfter = {"task"};
			attributesOnly(ends, {"after", "hours", "when"}, where);
			const int given = static_cast<int>(!ends.attribute("after").empty()) + static_cast<int>(!ends.attribute("hours").empty()) +
							  static_cast<int>(!ends.attribute("when").empty());
			if (given != 1) {
				failAt(where + " gives " + (given == 0 ? "none" : "more than one") + " of after, hours, and when; give exactly one");
			} else if (!ends.attribute("after").empty()) {
				if (choice(ends, "after", where, kAfter, true)) {
					if (entry.endsAfterTask) {
						fail(where, "after \"task\" is given twice");
					}
					entry.endsAfterTask = true;
				}
			} else if (!ends.attribute("hours").empty()) {
				const float hours = boundedNumber(ends, "hours", where, 0.0F, std::numeric_limits<float>::max(), true);
				if (entry.endsHours.has_value()) {
					fail(where, "hours is given twice; a run has one time cap");
				} else if (!std::isnan(hours)) {
					entry.endsHours = hours;
				}
			} else {
				entry.endsWhen.push_back(required(ends, "when", where));
			}
		}
		// A behavior in bursts runs its chain again while fewer than its count have landed, one burst an update at most, so its
		// count is bounded; one that cannot land them all (its receiver out of reach) is bounded by its hours alone.
		if (const pugi::xml_node bursts = exactlyOne("bursts", false)) {
			const std::string where = label + " <bursts>";
			attributesOnly(bursts, {"count"}, where);
			entry.bursts = static_cast<uint32_t>(std::max(reader.labeledInteger(where, bursts, "count", 1, kMostBursts), 0));
			const auto endsRows = node.children("ends");
			if (std::none_of(endsRows.begin(), endsRows.end(), [](pugi::xml_node ends) { return !ends.attribute("hours").empty(); })) {
				failAt(where + " is bounded by a time limit; give an <ends hours> row beside it");
			}
		}
		// Relief is a thought the colonist is given, so any relief names the thought type that gives its words.
		if (const pugi::xml_node relief = exactlyOne("relief", true)) {
			const std::string where = label + " <relief>";
			attributesOnly(relief, {"amount", "thought", "wanted"}, where);
			if (const std::optional<std::size_t> amount = choice(relief, "amount", where, kReliefNames, true)) {
				entry.relief = static_cast<Relief>(*amount);
				const bool named = !relief.attribute("thought").empty();
				if (entry.relief == Relief::None && named) {
					refuse(where, relief, "thought", "left out for amount \"none\", which gives no relief");
				} else if (entry.relief == Relief::None && !relief.attribute("wanted").empty()) {
					refuse(where, relief, "wanted", "left out for amount \"none\", which gives no relief");
				} else if (entry.relief != Relief::None) {
					entry.reliefThought = required(relief, "thought", where);
					entry.reliefWanted = relief.attribute("wanted").value();
				}
			}
		}
		// A shift reads an attribute's level or a trait, never a condition, so the baseline it makes moves only as they do.
		row = 0;
		for (const pugi::xml_node affinity : node.children("affinity")) {
			const std::string where = label + " " + rowLabel(row++, "affinity");
			attributesOnly(affinity, {"attribute", "from", "to", "trait", "add"}, where);
			AffinityShift shift;
			const bool	  hasAttribute = !affinity.attribute("attribute").empty();
			if (hasAttribute == !affinity.attribute("trait").empty()) {
				failAt(where + " gives " + (hasAttribute ? "both attribute and trait" : "neither attribute nor trait") + "; give exactly one");
			} else if (hasAttribute) {
				shift.attribute = required(affinity, "attribute", where);
				shift.from = number(affinity, "from", where);
				shift.to = number(affinity, "to", where);
				if (shift.from == shift.to) {
					refuse(where, affinity, "to", "a level other than from (" + numberText(shift.from) + ")");
				}
				shift.add = boundedNumber(affinity, "add", where, 0.0F, std::numeric_limits<float>::max(), true);
			} else {
				shift.trait = required(affinity, "trait", where);
				// Every trait shifts by the one size the episode tuning gives.
				for (const char* given : {"from", "to", "add"}) {
					if (!affinity.attribute(given).empty()) {
						refuse(where, affinity, given, "left out for a trait, which shifts by the tuning's traitShift");
					}
				}
			}
			entry.affinities.push_back(std::move(shift));
		}
		return entry;
	}

	ChangeClothesRow FileReader::changeClothes(pugi::xml_node node, const std::string& label) {
		attributesOnly(
			node,
			{"putOn", "takeOff", "putAway", "takeBack", "rung", "putAwayWithin", "stretchHours", "stretchWithin", "idleHours", "replacesWithin",
			 "lookAgainHours"},
			label
		);
		childrenOnly(node, {}, label);
		const auto above0 = [&](const char* name) { return boundedNumber(node, name, label, 0.0F, std::numeric_limits<float>::max(), true); };
		return {
			.putOn = reference<ChainEntry>(node, "putOn", label),
			.takeOff = reference<ChainEntry>(node, "takeOff", label),
			.putAway = reference<ChainEntry>(node, "putAway", label),
			.takeBack = reference<ChainEntry>(node, "takeBack", label),
			.rung = rung(node, label),
			.putAwayWithin = above0("putAwayWithin"),
			.stretchHours = above0("stretchHours"),
			.stretchWithin = above0("stretchWithin"),
			.idleHours = above0("idleHours"),
			.replacesWithin = above0("replacesWithin"),
			.lookAgainHours = above0("lookAgainHours"),
		};
	}

	void FileReader::readBehavior(pugi::xml_node root, std::string_view fullBehaviorId) {
		const std::string_view stem = shortOf(fullBehaviorId);
		const std::string	   label = entryLabel("behavior", root.attribute("id").value());
		attributesOnly(root, {"id", "label", "script"}, label);
		childrenOnly(root, {"need", "chain", "query", "action", "idle", "lowMood", "changeClothes"}, label);
		reserveScript(root, label);
		const std::string declared = required(root, "id", "<behavior>");
		if (!declared.empty() && declared != stem) {
			refuse(label, root, "id", "the file's name, " + inQuotes(stem));
		}
		BehaviorEntry behavior{.id = std::string(fullBehaviorId), .file = source, .label = root.attribute("label").value()};
		if (!root.attribute("label").empty() && behavior.label.empty()) {
			refuse(label, root, "label", "a label");
		}
		std::set<std::string> needIds;
		std::size_t			  idleRow = 0;
		for (const pugi::xml_node child : root.children()) {
			if (child.type() != pugi::node_element) {
				continue;
			}
			const std::string_view element = child.name();
			if (element == "need") {
				std::optional<NeedEntry> need = this->need(child);
				if (need) {
					const std::string id = child.attribute("id").value();
					if (!needIds.insert(id).second) {
						failAt(label + " <need id=" + inQuotes(id) + "> is given twice in one behavior");
					}
					need->behavior = EntryHandle<BehaviorEntry>{0};
					behavior.needs.push_back(EntryHandle<NeedEntry>{static_cast<uint32_t>(entries.needs.size())});
					entries.needs.push_back(std::move(*need));
				}
			} else if (element == "chain") {
				if (std::optional<ChainEntry> parsed = chain(child)) {
					entries.chains.push_back(std::move(*parsed));
				}
			} else if (element == "query") {
				if (std::optional<QueryEntry> parsed = query(child)) {
					entries.queries.push_back(std::move(*parsed));
				}
			} else if (element == "action") {
				if (std::optional<ActionEntry> parsed = action(child)) {
					entries.actions.push_back(std::move(*parsed));
				}
			} else if (element == "idle") {
				const std::string where = label + " " + rowLabel(idleRow++, "idle");
				attributesOnly(child, {"chain", "when", "label", "noRoom", "reserved", "regrowing", "noSource", "card", "about", "keepHours", "searchesFor"}, where);
				childrenOnly(child, {}, where);
				IdleRow	   row{.chain = reference<ChainEntry>(child, "chain", where)};
				const auto optional = [&](const char* name, std::string& into) {
					if (!child.attribute(name).empty()) {
						into = required(child, name, where);
					}
				};
				optional("when", row.when);
				optional("label", row.label);
				optional("noRoom", row.noRoom);
				optional("reserved", row.reserved);
				optional("regrowing", row.regrowing);
				optional("noSource", row.noSource);
				optional("card", row.card);
				const bool hasAbout = !child.attribute("about").empty();
				if (hasAbout != !child.attribute("keepHours").empty()) {
					failAt(where + " gives one of about and keepHours; give both or neither");
				} else if (hasAbout) {
					row.about = reference<QueryEntry>(child, "about", where);
					row.keepHours = boundedNumber(child, "keepHours", where, 0.0F, std::numeric_limits<float>::max(), true);
				}
				if (!child.attribute("searchesFor").empty()) {
					const std::vector<std::string> needs = splitNames(child.attribute("searchesFor").as_string());
					if (needs.empty()) {
						failAt(where + " searchesFor names no need");
					}
					for (const std::string& need : needs) {
						row.searchesFor.push_back(loader.intern(need));
					}
				}
				// An idle row's text is read whole: it names no placeholder.
				for (const auto& [attribute, text] : {std::pair<const char*, const std::string*>{"label", &row.label},
													  {"noRoom", &row.noRoom},
													  {"reserved", &row.reserved},
													  {"regrowing", &row.regrowing},
													  {"noSource", &row.noSource},
													  {"card", &row.card}}) {
					placeholdersOnly(*text, {}, attribute, where);
				}
				behavior.idle.push_back(std::move(row));
			} else if (element == "lowMood") {
				if (behavior.lowMood) {
					failAt(label + " has more than one <lowMood>; a low-mood behavior holds one");
					continue;
				}
				behavior.lowMood = lowMood(child, label);
			} else if (element == "changeClothes") {
				if (behavior.changeClothes) {
					failAt(label + " has more than one <changeClothes>; a behavior holds one");
					continue;
				}
				behavior.changeClothes = changeClothes(child, label + " <changeClothes>");
			}
		}
		// A label names its target only in a low-mood behavior that draws one.
		const bool drawsTarget = behavior.lowMood.has_value() && behavior.lowMood->target.has_value();
		placeholdersOnly(
			behavior.label, drawsTarget ? std::span<const std::string_view>(kLowMoodLabelPlaceholders) : std::span<const std::string_view>(), "label", label
		);
		entries.behaviors.push_back(std::move(behavior));
	}

} // namespace assets::entry_loading
