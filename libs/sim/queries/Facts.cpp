#include "Facts.h"

#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>
#include <ecs/ColonyMembership.h>

#include <algorithm>

namespace queries {

	namespace {

		[[nodiscard]] constexpr bool namesMatchTheLoaders() {
			for (std::size_t index = 0; index < kFactSpecs.size(); ++index) {
				if (kFactSpecs[index].name != assets::kFacts[index].name) {
					return false;
				}
			}
			return true;
		}
		static_assert(namesMatchTheLoaders(), "kFactSpecs lists assets::kFacts in the same order");

		/// A weigh or scale row on an unanswered fact gives every candidate the same 0; an exclude or prefer row
		/// would draw its line on a value the sim does not have, so the query is not walked.
		[[nodiscard]] std::string
		usedUnanswered(const assets::QueryEntry& query, uint16_t position, std::string_view element, uint16_t factIndex) {
			const std::string_view shortId = std::string_view(query.id).substr(query.id.rfind('/') + 1);
			const bool			   weighs = element == "weigh" || element == "scale";
			return query.file + ": <query id=\"" + std::string(shortId) + "\"> row " + std::to_string(position + 1) + " <" +
				   std::string(element) + "> fact \"" + std::string(kFactSpecs[factIndex].name) + "\" is answered by nothing" +
				   (weighs ? ", so it reads 0 for every candidate" : ", so the query answers that the fact is not answered");
		}

	} // namespace

	std::vector<std::string> unansweredFactUses(const assets::EntryLibrary& library) {
		std::vector<std::string> lines;
		for (const assets::QueryEntry& query : library.queries) {
			for (const assets::FactRow& row : query.rows) {
				if (!kFactSpecs[row.fact.fact].answered) {
					const char* element = row.kind == assets::FactRowKind::Weigh	 ? "weigh"
										  : row.kind == assets::FactRowKind::Exclude ? "exclude"
																					 : "prefer";
					lines.push_back(usedUnanswered(query, row.row, element, row.fact.fact));
				}
			}
			for (const assets::ScaleRow& scale : query.scales) {
				if (!kFactSpecs[scale.fact.fact].answered) {
					lines.push_back(usedUnanswered(query, scale.row, "scale", scale.fact.fact));
				}
			}
		}
		return lines;
	}

	std::vector<conditions::FactTerm> factTerms() {
		std::vector<conditions::FactTerm> terms;
		for (uint16_t index = 0; index < kFactSpecs.size(); ++index) {
			terms.push_back({.name = kFactSpecs[index].name, .fact = index, .answered = kFactSpecs[index].answered});
		}
		return terms;
	}

	namespace {

		/// Whether a `<from>` row draws movers: a `<from kind>` the vocabulary maps to a mover's definition, or the colonist
		/// kind it maps to nothing, which the engine answers with the colony's humans.
		[[nodiscard]] bool drawsMovers(const assets::FromRow& row, std::span<const assets::ConditionKindDef> kinds) {
			if (row.source != assets::CandidateSource::Kind) {
				return false;
			}
			const auto kind = std::ranges::find(kinds, row.kind, &assets::ConditionKindDef::name);
			return kind != kinds.end() && !kind->capability.has_value() && (!kind->mover.empty() || kind->name == ecs::kColonistKind);
		}

	} // namespace

	std::vector<std::string> targetFactErrors(
		const assets::EntryLibrary&				  library,
		const conditions::RowConditions&		  rowConditions,
		const conditions::ConditionVocabulary&	  vocabulary,
		std::span<const assets::ConditionKindDef> kinds
	) {
		std::vector<std::string> errors;
		for (std::size_t behavior = 0; behavior < library.behaviors.size(); ++behavior) {
			const assets::BehaviorEntry& entry = library.behaviors[behavior];
			if (!entry.lowMood || !entry.lowMood->target.has_value()) {
				continue;
			}
			const assets::QueryEntry& target = library.queries[entry.lowMood->target->handle.index];
			const bool movers = std::ranges::any_of(target.from, [kinds](const assets::FromRow& row) { return drawsMovers(row, kinds); });
			const std::string_view shortId = std::string_view(entry.id).substr(entry.id.rfind('/') + 1);
			const std::string	   where = entry.file + ": <behavior id=\"" + std::string(shortId) + "\"> <lowMood> ";
			const auto			   check = [&](std::optional<uint32_t> compiled, const std::string& row) {
				if (!compiled.has_value()) {
					return;
				}
				const conditions::Condition& condition = rowConditions.condition(*compiled);
				for (const conditions::ConditionNode& node : condition.nodes) {
					if (node.kind != conditions::NodeKind::Term) {
						continue;
					}
					const std::string& name = vocabulary.signature(node.term).name;
					const uint16_t	   fact = factIndex(name);
					if (fact >= kFactSpecs.size() || !kFactSpecs[fact].answered) {
						continue;
					}
					const bool ofTarget =
						node.childCount == 1 && condition.nodes[condition.children[node.firstChild]].kind == conditions::NodeKind::BoundTarget;
					if (!ofTarget) {
						errors.push_back(
							where + row + " reads the fact " + name + " of something other than target; a fact is of the candidate the <target> drew, as " +
							name + "(target)"
						);
					} else if (kFactSpecs[fact].humansOnly && !movers) {
						errors.push_back(
							where + row + " reads " + name + "(target), which only a human candidate answers, and query \"" + target.id +
							"\" draws none"
						);
					}
				}
			};
			const auto rowLabel = [](std::size_t row, const char* element) {
				return "row " + std::to_string(row + 1) + " <" + element + ">";
			};
			for (std::size_t row = 0; row < entry.lowMood->weights.size(); ++row) {
				check(rowConditions.ofLowMoodWeight(behavior, row), rowLabel(row, "weight"));
				check(rowConditions.perOfLowMoodWeight(behavior, row), rowLabel(row, "weight") + " per");
			}
			for (std::size_t row = 0; row < entry.lowMood->requirements.size(); ++row) {
				check(rowConditions.ofLowMoodRequirement(behavior, row), rowLabel(row, "requires"));
			}
		}
		return errors;
	}

} // namespace queries
