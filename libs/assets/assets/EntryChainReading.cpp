// FileReader's <chain> entries and their steps.

#include "assets/EntryLoading.h"

namespace assets::entry_loading {

	std::optional<ChainEntry> FileReader::chain(pugi::xml_node node) {
		const std::string shortId = declaredId(node, "chain");
		const std::string label = entryLabel("chain", shortId);
		attributesOnly(node, {"id", "script"}, label);
		reserveScript(node, label);
		ChainEntry	entry{.id = fullId(shortId), .file = source};
		std::size_t index = 0;
		bool		unknownStep = false;
		// The chain's latest walk ends where its creature stood (follow="false"): the place is what it acts at.
		bool walkStays = false;
		for (const pugi::xml_node stepNode : node.children()) {
			if (stepNode.type() != pugi::node_element) {
				continue;
			}
			const std::string_view element = stepNode.name();
			const std::string	   where = label + " " + stepLabel(index++, element);
			ChainStep			   step;
			if (element == "go") {
				attributesOnly(stepNode, {"query", "to", "follow"}, where);
				GoStep	   go{.follow = boolean(stepNode, "follow", where).value_or(true)};
				walkStays = !go.follow;
				const bool hasQuery = !stepNode.attribute("query").empty();
				const bool hasTo = !stepNode.attribute("to").empty();
				if (hasQuery == hasTo) {
					failAt(
						where + " names " + (hasQuery ? "both a query and a target" : "neither a query nor a target") +
						"; give exactly one of query and to"
					);
				} else if (hasQuery) {
					go.query = reference<QueryEntry>(stepNode, "query", where);
				} else if (const std::optional<std::size_t> target = choice(stepNode, "to", where, kStepTargetNames, true)) {
					go.to = static_cast<StepTarget>(*target);
				}
				step.step = std::move(go);
			} else if (element == "do") {
				attributesOnly(stepNode, {"action", "on", "claims", "amount", "every", "when"}, where);
				DoStep doStep{.action = reference<ActionEntry>(stepNode, "action", where), .when = stepNode.attribute("when").value()};
				if (!stepNode.attribute("when").empty() && doStep.when.empty()) {
					refuse(where, stepNode, "when", "a condition");
				}
				if (const std::optional<std::size_t> on = choice(stepNode, "on", where, kStepTargetNames, false)) {
					doStep.on = static_cast<StepTarget>(*on);
				}
				if (const std::optional<std::size_t> amount = choice(stepNode, "amount", where, kStepAmountNames, false)) {
					doStep.amount = static_cast<StepAmount>(*amount);
				}
				// The next item is found on the storage container the step's own walk reached, whose packful it goes on from.
				if (!stepNode.attribute("every").empty()) {
					doStep.every = capability(stepNode, "every", where, true);
					if (doStep.amount != StepAmount::Pack || doStep.on.has_value()) {
						fail(where, "every is for a take of amount \"pack\" from what its walk reached, with no on");
					}
				}
				if (!stepNode.attribute("claims").empty()) {
					const std::vector<std::string> claims = splitNames(stepNode.attribute("claims").value());
					if (claims.empty()) {
						refuse(where, stepNode, "claims", "claim kinds (" + joined(kClaimKindNames) + ")");
					}
					for (const std::string& claim : claims) {
						const std::optional<std::size_t> kindIndex = indexIn(kClaimKindNames, claim);
						if (!kindIndex) {
							fail(where, "claims " + inQuotes(claim) + " is not a claim kind (" + joined(kClaimKindNames) + ")");
							continue;
						}
						const auto bit = static_cast<uint8_t>(1U << *kindIndex);
						if ((doStep.claims & bit) != 0) {
							fail(where, "claims names " + inQuotes(claim) + " twice");
						}
						doStep.claims |= bit;
					}
				}
				step.step = std::move(doStep);
			} else if (element == "have") {
				attributesOnly(stepNode, {"item", "capability", "tool", "fetch"}, where);
				static constexpr std::array<std::string_view, 3> kHaveNames = {"item", "capability", "tool"};
				std::vector<std::string_view>					 given;
				for (const std::string_view name : kHaveNames) {
					if (!stepNode.attribute(std::string(name).c_str()).empty()) {
						given.push_back(name);
					}
				}
				HaveStep have;
				if (given.size() != 1) {
					failAt(
						where + (given.empty() ? " names nothing to have" : " names more than one thing to have (" + joined(given) + ")") +
						"; give exactly one of " + joined(kHaveNames)
					);
				} else if (given.front() == "item" && std::string_view(stepNode.attribute("item").value()) == "seed") {
					have.item = ItemArgument{.kind = ItemArgument::Kind::Seed, .written = "seed"};
					if (kind != FileKind::Work) {
						failAt(where + " item \"seed\" is that of the crop a work option's field grows, which only a chain in work/ has");
					}
				} else if (given.front() == "item") {
					have.item = itemArgument(stepNode, "item", where, false);
				} else if (given.front() == "capability") {
					have.capability = capability(stepNode, "capability", where, true);
				} else {
					// The source is a work option's, which only a chain in work/ runs for.
					have.sourceTool = true;
					if (kind != FileKind::Work) {
						failAt(where + " tool is the one a work option's source takes to cut, which only a chain in work/ has");
					} else if (std::string_view(stepNode.attribute("tool").value()) != "source") {
						refuse(where, stepNode, "tool", "\"source\", the tool the option's source takes to cut");
					}
				}
				have.fetch = reference<ChainEntry>(stepNode, "fetch", where);
				step.step = std::move(have);
			} else if (element == "think") {
				attributesOnly(stepNode, {"thought", "to"}, where);
				ThinkStep think{.thought = required(stepNode, "thought", where)};
				if (const std::optional<std::size_t> to = choice(stepNode, "to", where, kRecipientNames, true)) {
					think.to = static_cast<ThoughtRecipient>(*to);
				}
				step.step = std::move(think);
			} else if (element == "need") {
				attributesOnly(stepNode, {"id", "change"}, where);
				NeedStep needStep;
				if (const std::optional<NeedId> id = needName(stepNode, "id", where)) {
					needStep.need = *id;
				}
				needStep.change = number(stepNode, "change", where);
				step.step = needStep;
			} else if (element == "drop") {
				attributesOnly(stepNode, {"to"}, where);
				step.step = DropStep{.toGround = choice(stepNode, "to", where, kDropToNames, false).has_value()};
			} else if (element == "leave_colony") {
				attributesOnly(stepNode, {}, where);
				step.step = LeaveColonyStep{};
			} else if (element == "run") {
				attributesOnly(stepNode, {"chain"}, where);
				step.step = RunStep{.chain = reference<ChainEntry>(stepNode, "chain", where)};
			} else {
				failAt(label + ": unknown element <" + std::string(element) + ">");
				unknownStep = true;
				continue;
			}
			childrenOnly(stepNode, {"ends"}, where);
			for (const pugi::xml_node ends : stepNode.children("ends")) {
				const std::string endsLabel = where + " <ends>";
				attributesOnly(ends, {"on", "beyond"}, endsLabel);
				const std::optional<std::size_t> event = choice(ends, "on", endsLabel, kEndEventNames, true);
				if (event.has_value()) {
					const auto bit = static_cast<uint8_t>(1U << *event);
					if ((step.ends & bit) != 0) {
						fail(endsLabel, "on " + inQuotes(kEndEventNames[*event]) + " is given twice");
					}
					step.ends |= bit;
					// A target asleep is asked as a walk to a creature begins and as it arrives; nothing else asks it.
					if (static_cast<EndEvent>(*event) == EndEvent::TargetAsleep && element != "go") {
						fail(endsLabel, "on \"target_asleep\" is for a go step alone, which walks to the creature");
					}
					// After a walk that ends where its creature stood, the place is what he acts at, and the creature walking
					// on is no end of it.
					if (static_cast<EndEvent>(*event) == EndEvent::TargetLeft && element == "do" && walkStays) {
						fail(endsLabel, "on \"target_left\" follows a walk that ends where its creature stood (follow=\"false\"), so the creature leaving is no end");
					}
				}
				// Only a creature target's leaving a `do` is measured from him: the other events are no distance, and a `go`
				// follows the creature, so it never leaves one.
				if (!ends.attribute("beyond").empty()) {
					if ((event.has_value() && static_cast<EndEvent>(*event) != EndEvent::TargetLeft) || element != "do") {
						fail(endsLabel, "beyond is for a do step's on=\"target_left\" alone");
					} else {
						step.leftBeyond = boundedNumber(ends, "beyond", endsLabel, 0.0F, std::numeric_limits<float>::max(), true);
					}
				}
			}
			entry.steps.push_back(std::move(step));
		}
		if (entry.steps.empty() && !unknownStep) {
			failAt(label + " has no step");
		}
		if (shortId.empty()) {
			return std::nullopt;
		}
		return entry;
	}

} // namespace assets::entry_loading
