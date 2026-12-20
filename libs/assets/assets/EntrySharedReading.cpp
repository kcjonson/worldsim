// FileReader's shared folders other than actions/: the <colonyWork>, <orders>, and <facts> files.

#include "assets/EntryLoading.h"

namespace assets::entry_loading {

	std::optional<CategoryEntry> FileReader::category(pugi::xml_node node) {
		const std::string shortId = declaredId(node, "category");
		const std::string label = entryLabel("category", shortId);
		attributesOnly(node, {"id", "label", "order", "canDisable", "script"}, label);
		childrenOnly(node, {}, label);
		reserveScript(node, label);
		CategoryEntry entry{.id = shortId, .file = source, .label = required(node, "label", label)};
		entry.order = reader.labeledInteger(label, node, "order", 0, std::numeric_limits<int>::max());
		entry.canDisable = boolean(node, "canDisable", label).value_or(true);
		if (shortId.empty()) {
			return std::nullopt;
		}
		return entry;
	}

	std::optional<WorkEntry> FileReader::workEntry(pugi::xml_node node) {
		const std::string shortId = declaredId(node, "work");
		const std::string label = entryLabel("work", shortId);
		attributesOnly(
			node,
			{"id",
			 "goal",
			 "need",
			 "category",
			 "rung",
			 "gathers",
			 "source",
			 "label",
			 "carrying",
			 "noRoom",
			 "noRoomForCut",
			 "noContainerRoomForCut",
			 "regrowing",
			 "awaiting",
			 "unexplored",
			 "card",
			 "delivering",
			 "deliveringCard",
			 "ages",
			 "skill",
			 "mark",
			 "stopsWhenWithdrawn",
			 "script"},
			label
		);
		childrenOnly(node, {"source", "chain", "text"}, label);
		reserveScript(node, label);
		WorkEntry  entry{.id = shortId, .file = source};
		const auto optional = [&](pugi::xml_node from, const char* name, std::string& into, const std::string& where) {
			if (!from.attribute(name).empty()) {
				into = required(from, name, where);
			}
		};
		optional(node, "label", entry.label, label);
		optional(node, "carrying", entry.carrying, label);
		optional(node, "noRoom", entry.noRoom, label);
		optional(node, "noRoomForCut", entry.noRoomForCut, label);
		optional(node, "noContainerRoomForCut", entry.noContainerRoomForCut, label);
		optional(node, "regrowing", entry.regrowing, label);
		optional(node, "awaiting", entry.awaiting, label);
		optional(node, "unexplored", entry.unexplored, label);
		optional(node, "card", entry.card, label);
		optional(node, "delivering", entry.delivering, label);
		optional(node, "deliveringCard", entry.deliveringCard, label);
		for (const pugi::xml_node row : node.children("text")) {
			const std::string where = label + " <text>";
			attributesOnly(row, {"root", "label", "noRoom", "category"}, where);
			childrenOnly(row, {}, where);
			const std::optional<std::size_t> root = choice(row, "root", where, kWorkRootNames, true);
			if (!root) {
				continue;
			}
			WorkRootText text{.root = static_cast<WorkRoot>(*root)};
			if (std::ranges::any_of(entry.rootTexts, [&text](const WorkRootText& given) { return given.root == text.root; })) {
				failAt(where + " gives root " + inQuotes(std::string(kWorkRootNames[*root])) + " a second time; give one row a root kind");
				continue;
			}
			optional(row, "label", text.label, where);
			optional(row, "noRoom", text.noRoom, where);
			if (!row.attribute("category").empty()) {
				text.category = reference<CategoryEntry>(row, "category", where);
			}
			entry.rootTexts.push_back(std::move(text));
		}
		optional(node, "skill", entry.skill, label);
		entry.ages = boolean(node, "ages", label).value_or(true);
		entry.stopsWhenWithdrawn = boolean(node, "stopsWhenWithdrawn", label).value_or(false);
		const std::optional<std::size_t> goal = choice(node, "goal", label, kWorkGoalNames, true);
		if (goal) {
			entry.goal = static_cast<WorkGoal>(*goal);
		}
		// Whether `need` belongs depends on the goal, so a goal that is wrong or missing says nothing about it.
		if (goal && entry.goal == WorkGoal::Care) {
			entry.need = needName(node, "need", label);
		} else if (goal && !node.attribute("need").empty()) {
			refuse(label, node, "need", "left out; it names the need of a care goal");
		}
		// A marked entry works one kind of mark, and only a marked entry names one.
		if (goal && entry.goal == WorkGoal::Marked) {
			entry.mark = reference<MarkEntry>(node, "mark", label);
		} else if (goal && !node.attribute("mark").empty()) {
			refuse(label, node, "mark", "left out; it names the kind of mark a marked goal's work works");
		}
		entry.category = reference<CategoryEntry>(node, "category", label);
		const std::string rung = required(node, "rung", label);
		if (rung == kReservedRung) {
			refuse(label, node, "rung", "a rung other than survival, which is reserved");
		} else if (const std::optional<std::size_t> position = indexIn(loader.rungs(), rung); position) {
			entry.rung = static_cast<uint8_t>(*position);
		} else if (!rung.empty()) {
			refuse(label, node, "rung", "a rung of the ladder (" + joined(loader.rungs()) + ")");
		}
		entry.gathers = boolean(node, "gathers", label).value_or(false);
		// A marked goal's options are ranked by score alone, which the decision's reading of the marks nearest first relies on
		// (AIDecisionSystem::offerMarkedWork); a gathering leg ranks ahead of the score.
		if (entry.gathers && goal && entry.goal == WorkGoal::Marked) {
			refuse(label, node, "gathers", "left out; a marked goal's work is no leg of a gathering");
		}
		const auto sources = node.children("source");
		const auto sourceCount = std::distance(sources.begin(), sources.end());
		if (!node.attribute("source").empty()) {
			static constexpr std::array<std::string_view, 1> kCarried = {"carried"};
			entry.sourceCarried = choice(node, "source", label, kCarried, true).has_value();
			if (sourceCount > 0) {
				failAt(label + " gives both source=\"carried\" and a <source> row; give one");
			}
		} else if (sourceCount > 1) {
			failAt(label + " has more than one <source> row");
		} else if (sourceCount == 1) {
			const pugi::xml_node row = node.child("source");
			attributesOnly(row, {"query"}, label + " <source>");
			entry.source = reference<QueryEntry>(row, "query", label + " <source>");
		}
		// `{source}` names the source a query picked, so only an entry with a source query may name it; a card names none.
		static constexpr std::array<std::string_view, 2> kNoSourcePlaceholders = {"{}", "{item}"};
		const std::span<const std::string_view>			 placeholders =
			entry.source.has_value() ? std::span<const std::string_view>(kWorkTextPlaceholders) : std::span<const std::string_view>(kNoSourcePlaceholders);
		const std::pair<const char*, const std::string*> texts[] = {
			{"label", &entry.label},
			{"carrying", &entry.carrying},
			{"noRoom", &entry.noRoom},
			{"noRoomForCut", &entry.noRoomForCut},
			{"noContainerRoomForCut", &entry.noContainerRoomForCut},
			{"regrowing", &entry.regrowing},
			{"awaiting", &entry.awaiting},
			{"unexplored", &entry.unexplored},
			{"delivering", &entry.delivering},
		};
		for (const auto& [attribute, text] : texts) {
			placeholdersOnly(*text, placeholders, attribute, label);
		}
		for (const WorkRootText& row : entry.rootTexts) {
			placeholdersOnly(row.label, placeholders, "label", label + " <text>");
			placeholdersOnly(row.noRoom, placeholders, "noRoom", label + " <text>");
		}
		placeholdersOnly(entry.card, {}, "card", label);
		placeholdersOnly(entry.deliveringCard, {}, "deliveringCard", label);
		const auto chains = node.children("chain");
		if (std::distance(chains.begin(), chains.end()) != 1) {
			failAt(label + " has " + std::to_string(std::distance(chains.begin(), chains.end())) + " <chain> rows; it names exactly one");
		} else {
			attributesOnly(node.child("chain"), {"id"}, label + " <chain>");
			entry.chain = reference<ChainEntry>(node.child("chain"), "id", label + " <chain>");
		}
		if (shortId.empty()) {
			return std::nullopt;
		}
		return entry;
	}

	void FileReader::readWork(pugi::xml_node root) {
		attributesOnly(root, {}, "<colonyWork>");
		childrenOnly(root, {"category", "work", "chain", "query", "action"}, "<colonyWork>");
		for (const pugi::xml_node child : root.children()) {
			const std::string_view element = child.name();
			if (element == "category") {
				if (std::optional<CategoryEntry> parsed = category(child)) {
					entries.categories.push_back(std::move(*parsed));
				}
			} else if (element == "work") {
				if (std::optional<WorkEntry> parsed = workEntry(child)) {
					entries.work.push_back(std::move(*parsed));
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
			}
		}
	}

	std::optional<OrderEntry> FileReader::order(pugi::xml_node node) {
		const std::string shortId = declaredId(node, "order");
		const std::string label = entryLabel("order", shortId);
		attributesOnly(node, {"id", "label", "on", "chain", "script"}, label);
		childrenOnly(node, {}, label);
		reserveScript(node, label);
		OrderEntry		  entry{.id = shortId, .file = source, .label = required(node, "label", label)};
		const std::string on = required(node, "on", label);
		if (on == "ground") {
			entry.on = OrderTarget{.kind = OrderTarget::Kind::Ground};
		} else if (const std::optional<CapabilityType> named = capabilityFromName(on)) {
			entry.on = OrderTarget{.kind = OrderTarget::Kind::Capability, .capability = *named};
		} else if (!on.empty()) {
			refuse(label, node, "on", "a capability (" + capabilityNames() + ") or ground");
		}
		entry.chain = reference<ChainEntry>(node, "chain", label);
		if (shortId.empty()) {
			return std::nullopt;
		}
		return entry;
	}

	std::optional<MarkEntry> FileReader::mark(pugi::xml_node node) {
		const std::string shortId = declaredId(node, "mark");
		const std::string label = entryLabel("mark", shortId);
		attributesOnly(node, {"id", "label", "icon", "colour", "on", "row"}, label);
		childrenOnly(node, {}, label);
		MarkEntry entry{.id = shortId, .file = source, .label = required(node, "label", label)};
		entry.icon = required(node, "icon", label);
		entry.colour = required(node, "colour", label);
		const std::string on = required(node, "on", label);
		if (const std::optional<CapabilityType> named = capabilityFromName(on)) {
			entry.on = *named;
		} else if (!on.empty()) {
			refuse(label, node, "on", "a capability (" + capabilityNames() + ")");
		}
		entry.row = required(node, "row", label);
		if (shortId.empty()) {
			return std::nullopt;
		}
		return entry;
	}

	void FileReader::readOrders(pugi::xml_node root) {
		attributesOnly(root, {}, "<orders>");
		childrenOnly(root, {"order", "mark", "chain"}, "<orders>");
		for (const pugi::xml_node child : root.children()) {
			if (std::string_view(child.name()) == "order") {
				if (std::optional<OrderEntry> parsed = order(child)) {
					entries.orders.push_back(std::move(*parsed));
				}
			} else if (std::string_view(child.name()) == "mark") {
				if (std::optional<MarkEntry> parsed = mark(child)) {
					entries.marks.push_back(std::move(*parsed));
				}
			} else if (std::string_view(child.name()) == "chain") {
				if (std::optional<ChainEntry> parsed = chain(child)) {
					entries.chains.push_back(std::move(*parsed));
				}
			}
		}
	}

	void FileReader::readFacts(pugi::xml_node root) {
		attributesOnly(root, {}, "<facts>");
		childrenOnly(root, {"fact"}, "<facts>");
		std::set<uint16_t> given;
		for (const pugi::xml_node node : root.children("fact")) {
			const std::string id = node.attribute("id").value();
			const std::string label = "<fact id=" + inQuotes(id) + ">";
			childrenOnly(node, {}, label);
			if (node.attribute("id").empty()) {
				refuse("<fact>", node, "id", "");
				continue;
			}
			const std::optional<uint16_t> index = factIndex(id);
			if (!index) {
				refuse("<fact>", node, "id", "a fact the sim provides");
				continue;
			}
			const FactDeclaration& declaration = kFacts[*index];
			if (declaration.tuning.empty()) {
				failAt(label + " reads no tuning value, so it has no row here");
				continue;
			}
			const std::string tuning(declaration.tuning);
			attributesOnly(node, {"id", declaration.tuning}, label);
			if (!given.insert(*index).second) {
				failAt(label + " is given twice in one file");
				continue;
			}
			const float value = tuning == "ground"
									? boundedNumber(node, tuning.c_str(), label, 0.0F, 1.0F)
									: boundedNumber(node, tuning.c_str(), label, 0.0F, std::numeric_limits<float>::max(), true);
			entries.factValues.emplace_back(*index, value);
		}
	}

} // namespace assets::entry_loading
